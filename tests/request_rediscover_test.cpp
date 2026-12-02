// A client whose requests cannot reach its endpoint looks for another (0.96.0,
// cks-minecraft-mod MC-42).
//
// On 2026-12-01 an API instance was removed while app tokens still named it. A game server
// held one CrowdyClient per player that only made requests: no subscription socket, no
// realtime connection. Each failed every request ("Could not resolve hostname") until its
// token could not be refreshed, and 268 players were signed in again. Nothing on the
// request path asked the shared origin where to go, and such a client knew no app to ask
// about. Measured afterwards with both instance names unreachable, the shared origin's
// answer named an address the client had just failed to reach, or the one it was on.
//
// Everything here runs on a transport that answers by URL, with no network.
#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "crowdy/client.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

namespace {

const std::string kApp = "107209219611648";
const std::string kOne = "https://ck-va-1.game.invalid";
const std::string kTwo = "https://ck-va-2.game.invalid";
const std::string kShared = "https://ck.game.invalid";

/// Answers by URL: a host in `down` gives no answer (as libcurl reports a name that does not
/// resolve), gameClientBootstrap names `names`, anything else is data.
class RoutedHttp final : public graphql::IHttpTransport {
 public:
  struct Call {
    std::string url;
    bool bootstrap = false;
    std::string body;
    std::string authorization;
    long timeoutMs = 0;
    long connectTimeoutMs = 0;
  };

  void setDown(std::vector<std::string> hosts) {
    std::lock_guard lock(mutex_);
    down_ = std::move(hosts);
  }
  /// The origin gameClientBootstrap names; empty, it names none.
  void setNames(std::string origin) {
    std::lock_guard lock(mutex_);
    names_ = std::move(origin);
  }
  /// Called on the transport's thread before a bootstrap is answered.
  std::function<void()> beforeBootstrap;

  std::vector<Call> calls() const {
    std::lock_guard lock(mutex_);
    return calls_;
  }
  int bootstraps() const {
    std::lock_guard lock(mutex_);
    int n = 0;
    for (const Call& call : calls_) n += call.bootstrap ? 1 : 0;
    return n;
  }
  std::string lastUrl() const {
    std::lock_guard lock(mutex_);
    return calls_.empty() ? std::string() : calls_.back().url;
  }

  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    return sendOutcome(request).response;
  }

  graphql::HttpOutcome sendOutcome(const graphql::HttpRequest& request) noexcept override {
    Call call;
    call.url = request.url;
    call.body = request.body;
    call.bootstrap = request.body.find("GameClientRediscover") != std::string::npos;
    call.timeoutMs = request.timeoutMs;
    call.connectTimeoutMs = request.connectTimeoutMs;
    for (const auto& [name, value] : request.headers) {
      if (name == "Authorization") call.authorization = value;
    }
    std::string names;
    bool down = false;
    {
      std::lock_guard lock(mutex_);
      calls_.push_back(call);
      names = names_;
      for (const std::string& host : down_) {
        if (request.url.find(host) != std::string::npos) down = true;
      }
    }
    if (down) return {Errc::SocketError, {}, "HTTP request failed: Could not resolve hostname"};
    if (call.bootstrap) {
      if (beforeBootstrap) beforeBootstrap();
      const std::string url = names.empty() ? std::string("null") : "\"" + names + "\"";
      return {Errc::Ok,
              {200, R"({"data":{"gameClientBootstrap":{"applicationApiUrl":)" + url +
                        R"(,"gameApiUrl":)" + url +
                        R"(,"applicationApiWsUrl":null,"gameApiWsUrl":null,"discoveryUrl":")" +
                        kShared + R"("}}})"},
              {}};
    }
    return {Errc::Ok, {200, R"({"data":{"ok":true}})"}, {}};
  }

 private:
  mutable std::mutex mutex_;
  std::vector<std::string> down_;
  std::string names_;
  std::vector<Call> calls_;
};

/// A per-player client as a game server builds one from an app token: the instance the token
/// named, the shared origin, the app, and nothing but requests.
ClientConfig requestOnly(const std::shared_ptr<RoutedHttp>& http) {
  ClientConfig config;
  config.httpUrl = kOne;
  config.wsUrl = "wss://ck-va-1.game.invalid";
  config.discoveryUrl = kShared;
  config.appId = kApp;
  config.transport = http;
  return config;
}

bool ask(CrowdyClient& client) {
  return client.graphqlClient().requestOutcome("query Ping { ok }").ok();
}

void testThreeUnreachableRequestsRediscover() {
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid"});
  http->setNames(kTwo);
  CrowdyClient client(requestOnly(http));
  client.setToken(std::string(64, 'a'));
  CHECK(client.canRediscover());
  // No realtime connection, and the client still knows its app.
  CHECK_EQ(client.activeAppId(), kApp);

  CHECK(!ask(client));
  CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 0);
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");

  // The third asks the shared origin once, about the app, with the client's own token.
  CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 1);
  const auto calls = http->calls();
  CHECK_EQ(calls.size(), std::size_t{4});
  CHECK_EQ(calls.at(3).url, kShared + "/graphql");
  CHECK(calls.at(3).bootstrap);
  CHECK(calls.at(3).body.find("\"appId\":\"" + kApp + "\"") != std::string::npos);
  CHECK_EQ(calls.at(3).authorization, "Bearer " + std::string(64, 'a'));

  // The client moved, its subscription endpoint with it, and its next request goes there.
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(client.websocketEndpoint(), std::string("wss://ck-va-2.game.invalid/graphql"));
  CHECK_EQ(client.config().httpUrl, kTwo);
  CHECK(ask(client));
  CHECK_EQ(http->lastUrl(), kTwo + "/graphql");
  CHECK_EQ(http->bootstraps(), 1);
}

void testAnAnswerInBetweenStartsTheCountAgain() {
  auto http = std::make_shared<RoutedHttp>();
  http->setNames(kTwo);
  CrowdyClient client(requestOnly(http));
  http->setDown({"ck-va-1.game.invalid"});
  CHECK(!ask(client));
  CHECK(!ask(client));
  http->setDown({});
  CHECK(ask(client));
  http->setDown({"ck-va-1.game.invalid"});
  CHECK(!ask(client));
  CHECK(!ask(client));
  // Two, an answer, two: the instance blinked, and nobody was asked where else to go.
  CHECK_EQ(http->bootstraps(), 0);
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");
  CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 1);
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");
}

void testWithoutAnAppThereIsNothingToAsk() {
  // What 0.95 did for every request-only client, and what a client without
  // ClientConfig::appId still does: the shared origin answers about an app.
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid"});
  http->setNames(kTwo);
  ClientConfig config = requestOnly(http);
  config.appId.clear();
  CrowdyClient client(std::move(config));
  CHECK(client.activeAppId().empty());
  for (int i = 0; i < 6; ++i) CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 0);
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");
  const RediscoverResult result = client.rediscoverEndpoint(client.activeAppId(), {});
  CHECK(!result.moved);
  CHECK(result.nowhereElse);

  // rediscoverAfterFailures 0 switches the request path's signal off.
  auto quiet = std::make_shared<RoutedHttp>();
  quiet->setDown({"ck-va-1.game.invalid"});
  quiet->setNames(kTwo);
  ClientConfig off = requestOnly(quiet);
  off.rediscoverAfterFailures = 0;
  CrowdyClient never(std::move(off));
  for (int i = 0; i < 6; ++i) CHECK(!ask(never));
  CHECK_EQ(quiet->bootstraps(), 0);
}

void testAnAnswerNamingAFailedAddressFallsBackToTheSharedOrigin() {
  // Both instance names are gone, and the shared origin still names one of them.
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid", "ck-va-2.game.invalid"});
  http->setNames(kTwo);
  CrowdyClient client(requestOnly(http));

  // The first answer names an address this client has not tried: it is followed.
  for (int i = 0; i < 3; ++i) CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 1);
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");

  // It does not answer either, and the shared origin names it again: the address the client
  // is on, which it has just failed to reach three times. The shared origin answered the
  // question, so it is the endpoint now.
  for (int i = 0; i < 3; ++i) CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 2);
  CHECK_EQ(client.graphqlClient().endpoint(), kShared + "/graphql");
  CHECK_EQ(client.websocketEndpoint(), std::string("wss://ck.game.invalid/graphql"));
  CHECK(ask(client));
  CHECK_EQ(http->lastUrl(), kShared + "/graphql");

  // On the shared origin, an answer naming either remembered address moves the client nowhere.
  http->setNames(kOne);
  RediscoverResult stay = client.rediscoverEndpoint(kApp, {});
  CHECK(!stay.moved);
  CHECK(stay.nowhereElse);
  CHECK(stay.onSharedOrigin);
  CHECK_EQ(stay.endpoint, kShared + "/graphql");
  // The older form shares what is remembered: it does not follow that answer either.
  CHECK(!client.rediscoverEndpoint(kApp));
  CHECK_EQ(client.graphqlClient().endpoint(), kShared + "/graphql");

  // An address the client has not failed to reach is followed from there.
  http->setNames("https://ck-va-3.game.invalid");
  RediscoverResult on = client.rediscoverEndpoint(kApp, {});
  CHECK(on.moved);
  CHECK(!on.onSharedOrigin);
  CHECK(!on.nowhereElse);
  CHECK_EQ(on.endpoint, std::string("https://ck-va-3.game.invalid/graphql"));
}

void testAnAnswerNamingARememberedAddressWhileOnAnother() {
  // The client is on the second instance, which fails; the shared origin names the first,
  // which this client could not reach a moment ago.
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid"});
  http->setNames(kTwo);
  CrowdyClient client(requestOnly(http));
  for (int i = 0; i < 3; ++i) CHECK(!ask(client));
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");

  http->setDown({"ck-va-1.game.invalid", "ck-va-2.game.invalid"});
  http->setNames(kOne);
  for (int i = 0; i < 3; ++i) CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 2);
  CHECK_EQ(client.graphqlClient().endpoint(), kShared + "/graphql");
}

void testTheCallerSaysWhatItCouldNotReach() {
  // A caller with evidence of its own names the addresses, as URLs or as hosts.
  for (const std::string& named : {kTwo + "/graphql", std::string("wss://ck-va-2.game.invalid/graphql"),
                                   std::string("ck-va-2.game.invalid"),
                                   std::string("https://CK-VA-2.game.invalid:443/graphql")}) {
    auto http = std::make_shared<RoutedHttp>();
    http->setNames(kTwo);
    CrowdyClient client(requestOnly(http));
    const RediscoverResult result = client.rediscoverEndpoint(kApp, {named});
    CHECK(result.moved);
    CHECK(result.onSharedOrigin);
    CHECK(!result.nowhereElse);
    CHECK_EQ(result.endpoint, kShared + "/graphql");
    CHECK_EQ(client.graphqlClient().endpoint(), kShared + "/graphql");
    CHECK_EQ(http->bootstraps(), 1);
  }

  // The address in use counts as one the caller could not reach: that is why it asks. An
  // answer naming it goes to the shared origin, where the older form reports no move.
  auto http = std::make_shared<RoutedHttp>();
  http->setNames(kOne);
  CrowdyClient asked(requestOnly(http));
  const RediscoverResult fallback = asked.rediscoverEndpoint(kApp, {});
  CHECK(fallback.moved);
  CHECK(fallback.onSharedOrigin);
  CrowdyClient older(requestOnly(http));
  CHECK(!older.rediscoverEndpoint(kApp));
  CHECK_EQ(older.graphqlClient().endpoint(), kOne + "/graphql");

  // An answer naming an address nobody failed to reach is followed, and the result says where.
  http->setNames(kTwo);
  CrowdyClient healthy(requestOnly(http));
  const RediscoverResult moved = healthy.rediscoverEndpoint(kApp, {"https://ck-va-9.game.invalid"});
  CHECK(moved.moved);
  CHECK(!moved.onSharedOrigin);
  CHECK(!moved.nowhereElse);
  CHECK_EQ(moved.endpoint, kTwo + "/graphql");
}

void testNowhereElseToGo() {
  // The shared origin gives no answer: the client stays, and says there was nowhere to go.
  auto silent = std::make_shared<RoutedHttp>();
  silent->setDown({"ck.game.invalid"});
  CrowdyClient alone(requestOnly(silent));
  RediscoverResult result = alone.rediscoverEndpoint(kApp, {kOne});
  CHECK(!result.moved);
  CHECK(result.nowhereElse);
  CHECK(!result.onSharedOrigin);
  CHECK_EQ(result.endpoint, kOne + "/graphql");

  // It answers, and names no address.
  auto mute = std::make_shared<RoutedHttp>();
  CrowdyClient unnamed(requestOnly(mute));
  result = unnamed.rediscoverEndpoint(kApp, {kOne});
  CHECK(!result.moved);
  CHECK(result.nowhereElse);

  // No re-discovery configured at all.
  auto http = std::make_shared<RoutedHttp>();
  http->setNames(kTwo);
  ClientConfig bare = requestOnly(http);
  bare.discoveryUrl.clear();
  CrowdyClient pinned(std::move(bare));
  CHECK(!pinned.canRediscover());
  result = pinned.rediscoverEndpoint(kApp, {kOne});
  CHECK(!result.moved);
  CHECK(result.nowhereElse);
  CHECK_EQ(http->bootstraps(), 0);
  for (int i = 0; i < 6; ++i) (void)ask(pinned);
  CHECK_EQ(http->bootstraps(), 0);

  // A re-discovery of the caller's own (a re-mint) with no shared origin to fall back to.
  ClientConfig minting = requestOnly(http);
  minting.discoveryUrl.clear();
  int minted = 0;
  minting.rediscover = [&](const std::string& appId) {
    CHECK_EQ(appId, kApp);
    ++minted;
    graphql::RediscoveredEndpoint endpoint;
    endpoint.httpUrl = kTwo;
    return endpoint;
  };
  CrowdyClient reminted(std::move(minting));
  result = reminted.rediscoverEndpoint(kApp, {kTwo});
  CHECK_EQ(minted, 1);
  CHECK(!result.moved);
  CHECK(result.nowhereElse);
  CHECK_EQ(result.endpoint, kOne + "/graphql");

  // The same-estate rule holds for the fallback: a shared origin outside the client's
  // estate is asked (the caller configured it) but never moved to.
  auto foreign = std::make_shared<RoutedHttp>();
  foreign->setNames(kTwo);
  ClientConfig offEstate = requestOnly(foreign);
  offEstate.discoveryUrl = "https://ck.elsewhere.invalid";
  CrowdyClient bounded(std::move(offEstate));
  result = bounded.rediscoverEndpoint(kApp, {kTwo});
  CHECK_EQ(foreign->bootstraps(), 1);
  CHECK(!result.moved);
  CHECK(result.nowhereElse);
  CHECK_EQ(result.endpoint, kOne + "/graphql");
}

void testTheProbeIsNotCounted() {
  // The shared origin is unreachable too. The probe is another client's request: its
  // failures neither count toward this client's three nor ask again from inside the asking.
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid", "ck.game.invalid"});
  http->setNames(kTwo);
  CrowdyClient client(requestOnly(http));
  for (int i = 0; i < 9; ++i) CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 3);  // one for every three of the client's own
  CHECK_EQ(http->calls().size(), std::size_t{12});
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");

  // The shared origin comes back: the next three move the client.
  http->setDown({"ck-va-1.game.invalid"});
  for (int i = 0; i < 3; ++i) CHECK(!ask(client));
  CHECK_EQ(http->bootstraps(), 4);
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK(ask(client));
}

void testFailuresThatArriveTogetherRediscoverOnce() {
  // Sixteen of a game server's threads fail on one client at once. One of them asks the
  // shared origin; the bootstrap is held until every other request has returned, so none
  // of them can be what makes the count again afterwards.
  constexpr int kRequests = 16;
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid"});
  http->setNames(kTwo);
  std::atomic<int> returned{0};
  http->beforeBootstrap = [&] {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (returned.load() < kRequests - 1 && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::yield();
    }
  };
  CrowdyClient client(requestOnly(http));
  std::vector<std::thread> threads;
  for (int i = 0; i < kRequests; ++i) {
    threads.emplace_back([&] {
      (void)ask(client);
      ++returned;
    });
  }
  for (std::thread& thread : threads) thread.join();
  CHECK_EQ(returned.load(), kRequests);
  CHECK_EQ(http->bootstraps(), 1);
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK(ask(client));
  CHECK_EQ(http->bootstraps(), 1);
}

void testAMovedClientStillRediscovers() {
  // The handler captures the client, and a move leaves the GraphQL client it is set on in
  // place: it is bound again to the client that owns it now.
  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid"});
  http->setNames(kTwo);
  CrowdyClient first(requestOnly(http));
  CHECK(!ask(first));
  CrowdyClient second(std::move(first));
  CHECK(!ask(second));
  CHECK(!ask(second));
  CHECK_EQ(http->bootstraps(), 1);
  CHECK_EQ(second.graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(second.config().httpUrl, kTwo);
  CHECK_EQ(second.activeAppId(), kApp);
}

void testEveryRequestCarriesTheConnectTimeout() {
  // cks-minecraft-mod MC-42, ask 4: ClientConfig::connectTimeoutMs, apart from timeoutMs,
  // reaches the transport on the client's own requests and on the re-discovery probe, so
  // an address where nothing answers costs that long a call and not the whole timeout.
  CHECK_EQ(ClientConfig{}.connectTimeoutMs, 5000L);
  CHECK_EQ(ClientConfig{}.connectTimeoutMs, graphql::kDefaultConnectTimeoutMs);

  auto http = std::make_shared<RoutedHttp>();
  http->setDown({"ck-va-1.game.invalid"});
  http->setNames(kTwo);
  ClientConfig config = requestOnly(http);
  config.timeoutMs = 15000;
  config.connectTimeoutMs = 1500;
  CrowdyClient client(std::move(config));
  client.setToken(std::string(64, 'a'));
  for (int i = 0; i < 3; ++i) CHECK(!ask(client));
  CHECK(ask(client));
  const auto calls = http->calls();
  CHECK_EQ(calls.size(), std::size_t{5});
  for (const auto& call : calls) CHECK_EQ(call.connectTimeoutMs, 1500L);
  // The probe is the fourth: its own, shorter, request timeout and the same connect timeout.
  CHECK(calls.at(3).bootstrap);
  CHECK_EQ(calls.at(3).timeoutMs, graphql::kRediscoverProbeTimeoutMs);
  CHECK_EQ(calls.at(0).timeoutMs, 15000L);

  // By default, five seconds; and 0 is handed on as 0, which sets none.
  auto plain = std::make_shared<RoutedHttp>();
  CrowdyClient byDefault(requestOnly(plain));
  CHECK(ask(byDefault));
  CHECK_EQ(plain->calls().at(0).connectTimeoutMs, 5000L);
  auto none = std::make_shared<RoutedHttp>();
  ClientConfig off = requestOnly(none);
  off.connectTimeoutMs = 0;
  CrowdyClient without(std::move(off));
  CHECK(ask(without));
  CHECK_EQ(none->calls().at(0).connectTimeoutMs, 0L);
}

}  // namespace

int main() {
  testThreeUnreachableRequestsRediscover();
  testAnAnswerInBetweenStartsTheCountAgain();
  testWithoutAnAppThereIsNothingToAsk();
  testAnAnswerNamingAFailedAddressFallsBackToTheSharedOrigin();
  testAnAnswerNamingARememberedAddressWhileOnAnother();
  testTheCallerSaysWhatItCouldNotReach();
  testNowhereElseToGo();
  testTheProbeIsNotCounted();
  testFailuresThatArriveTogetherRediscoverOnce();
  testAMovedClientStillRediscovers();
  testEveryRequestCarriesTheConnectTimeout();
  std::puts("request_rediscover_test OK");
  return 0;
}
