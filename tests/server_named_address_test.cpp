// Every path that moves a client on a server's word asks one rule (0.96.0):
// graphql::whyNotFollow, in crowdy/graphql/estate.hpp.
//
// A client now sends a player's bearer token to an address a server answer names in more
// ways than before: a WRONG_DATACENTER refusal, the shared origin's answer to a
// re-discovery (and the fall back to the shared origin itself), and the address a token
// refresh answers. The security reviews of CrowdyJS and CrowdyPy found the same two gaps
// in their same-estate rule (a move from https to http, and two IP literals counted as one
// estate) and one path with no check at all. Here every path is held to the same list, and
// the proof for each refusal is the transport's own record: nothing was sent to the
// address, with or without the bearer.
//
// estate_test holds the rule itself, case by case. This file holds the paths.
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "crowdy/client.hpp"
#include "crowdy/game_session.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

namespace {

const std::string kApp = "107209219611648";
const std::string kOne = "https://ck-va-1.prod.crowdedkingdoms.com";
const std::string kOneWs = "wss://ck-va-1.prod.crowdedkingdoms.com";
const std::string kTwo = "https://ck-va-2.prod.crowdedkingdoms.com";
const std::string kTwoWs = "wss://ck-va-2.prod.crowdedkingdoms.com";
const std::string kShared = "https://ck.prod.crowdedkingdoms.com";
const std::string kToken(64, 'a');
const std::string kNewToken(64, 'b');

std::string jsonUrl(const std::string& url) { return url.empty() ? "null" : "\"" + url + "\""; }

/// Speaks with each voice a server has: a WRONG_DATACENTER refusal to the next request, the
/// shared origin's answer to a re-discovery, and a refresh's answer. Records every URL it
/// was sent a request for.
class Voices final : public graphql::IHttpTransport {
 public:
  /// The addresses the next answer of each kind names (API address, WebSocket address).
  std::string redirectHttp, redirectWs;
  std::string discoveryHttp, discoveryWs;
  std::string refreshHttp, refreshWs;
  std::vector<std::string> down;

  std::vector<std::string> urls() const {
    std::lock_guard lock(mutex_);
    return urls_;
  }
  /// Whether any request, of any kind, was sent to a URL containing `host`.
  bool sentTo(const std::string& host) const {
    std::lock_guard lock(mutex_);
    for (const std::string& url : urls_) {
      if (url.find(host) != std::string::npos) return true;
    }
    return false;
  }
  std::size_t count() const {
    std::lock_guard lock(mutex_);
    return urls_.size();
  }

  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    return sendOutcome(request).response;
  }

  graphql::HttpOutcome sendOutcome(const graphql::HttpRequest& request) noexcept override {
    std::string redirect;
    {
      std::lock_guard lock(mutex_);
      urls_.push_back(request.url);
      if (!redirectHttp.empty() && request.body.find("Ping") != std::string::npos) {
        redirect = redirectHttp;
        redirectHttp.clear();  // one refusal, so a retry that follows it is answered
      }
    }
    for (const std::string& host : down) {
      if (request.url.find(host) != std::string::npos) {
        return {Errc::SocketError, {}, "HTTP request failed: Could not resolve hostname"};
      }
    }
    if (!redirect.empty()) {
      return {Errc::Ok,
              {200, R"({"errors":[{"message":"wrong datacenter","extensions":{"code":"WRONG_DATACENTER","appId":")" +
                        kApp + R"(","appDatacenter":"va","applicationApiUrl":)" + jsonUrl(redirect) +
                        R"(,"applicationApiWsUrl":)" + jsonUrl(redirectWs) + "}}]}"},
              {}};
    }
    if (request.body.find("GameClientRediscover") != std::string::npos) {
      return {Errc::Ok,
              {200, R"({"data":{"gameClientBootstrap":{"applicationApiUrl":)" + jsonUrl(discoveryHttp) +
                        R"(,"applicationApiWsUrl":)" + jsonUrl(discoveryWs) + R"(,"discoveryUrl":")" +
                        kShared + R"("}}})"},
              {}};
    }
    if (request.body.find("RefreshAppToken") != std::string::npos) {
      return {Errc::Ok,
              {200, R"({"data":{"refreshAppToken":{"token":")" + kNewToken +
                        R"(","gameTokenId":"7","userId":"9","appId":")" + kApp +
                        R"(","expiresAt":"2099-01-01T00:00:00.000Z","applicationApiUrl":)" +
                        jsonUrl(refreshHttp) + R"(,"applicationApiWsUrl":)" + jsonUrl(refreshWs) +
                        R"(,"discoveryUrl":")" + kShared + R"(","launchUrl":null,"runtimeGate":null}}})"},
              {}};
    }
    return {Errc::Ok, {200, R"({"data":{"ok":true}})"}, {}};
  }

 private:
  mutable std::mutex mutex_;
  std::vector<std::string> urls_;
};

std::unique_ptr<CrowdyClient> clientOn(const std::shared_ptr<Voices>& http,
                                       const std::string& httpUrl = kOne,
                                       const std::string& wsUrl = kOneWs,
                                       const std::string& discoveryUrl = kShared) {
  ClientConfig config;
  config.httpUrl = httpUrl;
  config.wsUrl = wsUrl;
  config.discoveryUrl = discoveryUrl;
  config.appId = kApp;
  config.transport = http;
  auto client = std::make_unique<CrowdyClient>(std::move(config));
  client->setToken(kToken);
  return client;
}

graphql::GraphQLOutcome ask(CrowdyClient& client) {
  return client.graphqlClient().requestOutcome("query Ping { ok }");
}

/// An address a server must not be able to move a client to, as the API address or as the
/// WebSocket address of an otherwise good answer, and the host nothing may be sent to.
struct Refused {
  const char* what;
  std::string http;
  std::string ws;
  const char* host;
};

std::vector<Refused> refusedFromHttps() {
  return {
      {"another estate", "https://ck.evil.tld", "", "evil.tld"},
      {"a look-alike that ends with the estate's letters", "https://evil-crowdedkingdoms.com", "",
       "evil-crowdedkingdoms.com"},
      {"a look-alike that begins with the estate", "https://ck.prod.crowdedkingdoms.com.evil.tld", "",
       "evil.tld"},
      {"userinfo that spells the estate", "https://ck.prod.crowdedkingdoms.com@evil.tld", "", "evil.tld"},
      {"a trailing dot", "https://ck-va-2.prod.crowdedkingdoms.com.", "", "crowdedkingdoms.com."},
      {"an upper-case look-alike", "HTTPS://CK.EVIL-CROWDEDKINGDOMS.COM", "", "EVIL-CROWDEDKINGDOMS"},
      {"http from https", "http://ck-va-2.prod.crowdedkingdoms.com", "", "http://"},
      {"an IP literal from a name", "https://203.0.113.7", "", "203.0.113.7"},
      {"a WebSocket address in another estate", kTwo, "wss://ck.evil.tld", "evil.tld"},
      {"a ws address from https", kTwo, "ws://ck-va-2.prod.crowdedkingdoms.com", "ws://"},
      {"a WebSocket address on an IP literal", kTwo, "wss://203.0.113.7", "203.0.113.7"},
      // A host is compared as it is written and never decoded, so one that an HTTP stack
      // would decode or convert is refused (the security review of 0.96.0).
      {"an encoded dot", "https://ck%2eevil.com", "", "evil.com"},
      {"an encoded dot that would decode into the estate", "https://ck-va-2%2eprod.crowdedkingdoms.com", "",
       "%2e"},
      {"an encoded label inside the estate", "https://ck-va-%32.prod.crowdedkingdoms.com", "", "%32"},
      {"a host outside ASCII", "https://ck-v\xC3\xA1-2.prod.crowdedkingdoms.com", "", "\xC3\xA1"},
      {"an IPv6 literal with a zone id", "https://[fe80::1%25eth0]", "", "fe80"},
      {"a WebSocket address with an encoded dot", kTwo, "wss://ck%2eevil.com", "evil.com"},
      {"a WebSocket address outside ASCII", kTwo, "wss://ck-v\xC3\xA1-2.prod.crowdedkingdoms.com", "\xC3\xA1"},
  };
}

void checkStayed(CrowdyClient& client, const Voices& http, const Refused& refused) {
  if (client.graphqlClient().endpoint() != kOne + "/graphql" ||
      client.websocketEndpoint() != kOneWs + "/graphql" ||
      client.subscriptions().endpoint() != kOneWs + "/graphql" || client.config().httpUrl != kOne ||
      http.sentTo(refused.host)) {
    std::fprintf(stderr, "followed %s: %s %s\n", refused.what, refused.http.c_str(), refused.ws.c_str());
    std::exit(1);
  }
  // When the API address was good and only the WebSocket address was refused, the whole
  // move was refused: nothing went to the good address either.
  if (refused.http == kTwo) CHECK(!http.sentTo("ck-va-2."));
}

void testAWrongDatacenterAnswerIsHeldToTheRule() {
  for (const Refused& refused : refusedFromHttps()) {
    auto http = std::make_shared<Voices>();
    http->redirectHttp = refused.http;
    http->redirectWs = refused.ws;
    auto client = clientOn(http);
    const graphql::GraphQLOutcome out = ask(*client);
    // The caller sees the server's refusal, and the request was not sent anywhere else.
    CHECK(!out.ok());
    CHECK(out.kind == graphql::GraphQLErrorKind::GraphQL);
    CHECK_EQ(out.errors.front().code, std::string("WRONG_DATACENTER"));
    CHECK_EQ(http->count(), std::size_t{1});
    checkStayed(*client, *http, refused);
    // moveToDatacenter(), which the handler calls, says no to the same addresses directly.
    CHECK(!client->moveToDatacenter(refused.http, refused.ws));
    checkStayed(*client, *http, refused);
  }

  // An address on the estate, over https, is followed, and the request is sent once more
  // there with the same bearer.
  auto http = std::make_shared<Voices>();
  http->redirectHttp = kTwo;
  http->redirectWs = kTwoWs;
  auto client = clientOn(http);
  CHECK(ask(*client).ok());
  CHECK_EQ(http->count(), std::size_t{2});
  CHECK_EQ(http->urls().back(), kTwo + "/graphql");
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(client->websocketEndpoint(), kTwoWs + "/graphql");
}

void testARediscoveryAnswerIsHeldToTheRule() {
  for (const Refused& refused : refusedFromHttps()) {
    auto http = std::make_shared<Voices>();
    http->discoveryHttp = refused.http;
    http->discoveryWs = refused.ws;
    // Both forms of the call, and the request path's own (three requests with no answer).
    auto older = clientOn(http);
    CHECK(!older->rediscoverEndpoint(kApp));
    checkStayed(*older, *http, refused);
    auto asked = clientOn(http);
    const RediscoverResult result = asked->rediscoverEndpoint(kApp, {});
    CHECK(!result.moved);
    CHECK(result.nowhereElse);
    CHECK_EQ(result.endpoint, kOne + "/graphql");
    checkStayed(*asked, *http, refused);
  }

  // The request path: three unanswered requests ask the shared origin, which names an
  // address in another estate. The client stays, and its token went to the instance it was
  // on and to the shared origin only.
  auto http = std::make_shared<Voices>();
  http->down = {"ck-va-1."};
  http->discoveryHttp = "https://ck.evil.tld";
  auto failing = clientOn(http);
  for (int i = 0; i < 3; ++i) CHECK(!ask(*failing).ok());
  CHECK_EQ(http->count(), std::size_t{4});
  CHECK_EQ(http->urls().back(), kShared + "/graphql");
  CHECK(!http->sentTo("evil.tld"));
  CHECK_EQ(failing->graphqlClient().endpoint(), kOne + "/graphql");

  // An answer on the estate is followed.
  auto good = std::make_shared<Voices>();
  good->discoveryHttp = kTwo;
  good->discoveryWs = kTwoWs;
  auto moved = clientOn(good);
  CHECK(moved->rediscoverEndpoint(kApp));
  CHECK_EQ(moved->graphqlClient().endpoint(), kTwo + "/graphql");
}

void testTheFallBackToTheSharedOriginIsHeldToTheRule() {
  // The answer names an address the client could not reach, so the client would fall back
  // to the shared origin itself. A shared origin over http is no fall back for a client on
  // https, one in another estate is none, and one on an IP literal is none.
  for (const std::string& shared : {std::string("http://ck.prod.crowdedkingdoms.com"),
                                    std::string("https://ck.evil.tld"), std::string("https://203.0.113.7")}) {
    auto http = std::make_shared<Voices>();
    http->discoveryHttp = kTwo;
    auto client = clientOn(http, kOne, kOneWs, shared);
    const RediscoverResult result = client->rediscoverEndpoint(kApp, {kTwo});
    CHECK(!result.moved);
    CHECK(result.nowhereElse);
    CHECK_EQ(client->graphqlClient().endpoint(), kOne + "/graphql");
    // The probe was sent to the shared origin the caller configured, once, and nothing
    // else was.
    CHECK_EQ(http->count(), std::size_t{1});
  }
  // On the estate and over https, it is the fall back.
  auto http = std::make_shared<Voices>();
  http->discoveryHttp = kTwo;
  auto client = clientOn(http);
  const RediscoverResult result = client->rediscoverEndpoint(kApp, {kTwo});
  CHECK(result.moved);
  CHECK(result.onSharedOrigin);
  CHECK_EQ(client->graphqlClient().endpoint(), kShared + "/graphql");
}

void testARefreshAnswerIsHeldToTheRule() {
  for (const Refused& refused : refusedFromHttps()) {
    auto http = std::make_shared<Voices>();
    http->refreshHttp = refused.http;
    http->refreshWs = refused.ws;
    auto client = clientOn(http);
    std::string token;
    client->portal().refreshAsync(
        [&](graphql::GraphQLOutcome out, domains::AppTokenResponse answer) {
          CHECK(out.ok());
          token = answer.token;
        });
    client->poll();
    // The refresh itself succeeded and its token is installed; only the address is not used.
    CHECK_EQ(token, kNewToken);
    CHECK_EQ(client->getToken(), kNewToken);
    checkStayed(*client, *http, refused);
    CHECK(ask(*client).ok());
    CHECK_EQ(http->urls().back(), kOne + "/graphql");
    checkStayed(*client, *http, refused);
    // The same answer handed to the client directly.
    domains::AppTokenResponse direct;
    direct.applicationApiUrl = refused.http;
    if (!refused.ws.empty()) direct.applicationApiWsUrl = refused.ws;
    CHECK(!client->followRefreshAddress(direct));
    checkStayed(*client, *http, refused);
  }
}

void testLocalDevelopmentStillMoves() {
  // http to http is allowed: a local stack has no TLS. The same host on another port, and a
  // WebSocket address over ws.
  auto http = std::make_shared<Voices>();
  http->redirectHttp = "http://localhost:3001";
  http->redirectWs = "ws://localhost:3001";
  auto client = clientOn(http, "http://localhost:3000", "ws://localhost:3000", "http://localhost:3000");
  CHECK(ask(*client).ok());
  CHECK_EQ(client->graphqlClient().endpoint(), std::string("http://localhost:3001/graphql"));
  CHECK_EQ(client->websocketEndpoint(), std::string("ws://localhost:3001/graphql"));
  // A loopback address is followed only to itself: another IP is another machine.
  auto byIp = std::make_shared<Voices>();
  byIp->redirectHttp = "http://127.0.0.2:3000";
  auto local = clientOn(byIp, "http://127.0.0.1:3000", "ws://127.0.0.1:3000", "http://127.0.0.1:3000");
  CHECK(!ask(*local).ok());
  CHECK_EQ(local->graphqlClient().endpoint(), std::string("http://127.0.0.1:3000/graphql"));
  CHECK(!byIp->sentTo("127.0.0.2"));
  byIp->redirectHttp = "http://127.0.0.1:3001";
  CHECK(ask(*local).ok());
  CHECK_EQ(local->graphqlClient().endpoint(), std::string("http://127.0.0.1:3001/graphql"));
  // And a client on http may be moved up to https.
  auto up = std::make_shared<Voices>();
  up->redirectHttp = "https://api-2.dev.example.test";
  auto plain = clientOn(up, "http://api.dev.example.test", "ws://api.dev.example.test", "http://api.dev.example.test");
  CHECK(ask(*plain).ok());
  CHECK_EQ(plain->graphqlClient().endpoint(), std::string("https://api-2.dev.example.test/graphql"));
}

void testTheCallersOwnCallbackIsHeldToTheRule() {
  // ClientConfig::rediscover is code the caller wrote, and what it answers is most often a
  // server's word passed on (a re-mint's applicationApiUrl). CrowdyClient bounded its answer
  // to the estate before 0.96.0, and the bound stays: the answer goes through the same rule
  // as the shared origin's, for both addresses.
  for (const Refused& refused : refusedFromHttps()) {
    auto http = std::make_shared<Voices>();
    ClientConfig config;
    config.httpUrl = kOne;
    config.wsUrl = kOneWs;
    config.appId = kApp;
    config.transport = http;
    int asked = 0;
    config.rediscover = [&asked, refused](const std::string&) {
      ++asked;
      graphql::RediscoveredEndpoint next;
      next.httpUrl = refused.http;
      next.wsUrl = refused.ws;
      return next;
    };
    CrowdyClient client(std::move(config));
    client.setToken(kToken);
    CHECK(!client.rediscoverEndpoint(kApp));
    const RediscoverResult result = client.rediscoverEndpoint(kApp, {});
    CHECK(!result.moved);
    CHECK(result.nowhereElse);
    CHECK_EQ(asked, 2);
    checkStayed(client, *http, refused);
    // Nothing was sent anywhere: the callback is the caller's, and its answer was refused.
    CHECK_EQ(http->count(), std::size_t{0});
  }

  // An answer on the estate is followed, as before.
  auto http = std::make_shared<Voices>();
  ClientConfig config;
  config.httpUrl = kOne;
  config.wsUrl = kOneWs;
  config.appId = kApp;
  config.transport = http;
  config.rediscover = [](const std::string&) {
    graphql::RediscoveredEndpoint next;
    next.httpUrl = kTwo;
    next.wsUrl = kTwoWs;
    return next;
  };
  CrowdyClient client(std::move(config));
  CHECK(client.rediscoverEndpoint(kApp));
  CHECK_EQ(client.graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(client.websocketEndpoint(), kTwoWs + "/graphql");
}

}  // namespace

int main() {
  testAWrongDatacenterAnswerIsHeldToTheRule();
  testARediscoveryAnswerIsHeldToTheRule();
  testTheFallBackToTheSharedOriginIsHeldToTheRule();
  testARefreshAnswerIsHeldToTheRule();
  testLocalDevelopmentStillMoves();
  testTheCallersOwnCallbackIsHeldToTheRule();
  std::puts("server_named_address_test OK");
  return 0;
}
