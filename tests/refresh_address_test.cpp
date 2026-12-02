// A client uses the address its token refresh answers (0.96.0, Application API v2.95.1).
//
// An Application API instance answers refreshAppToken with its own address while it stays
// in service, and with another instance's when it is about to be removed: it keeps
// answering for longer than a token lasts, so every client refreshes on it once more and
// is told where to go. Until 0.96.0 the SDK installed the new token and stayed where it
// was. A client with a subscription socket was moved by the socket's draining event; a
// client that only makes requests (a game server's client for one player) had nothing to
// move it, kept refreshing on the instance being removed, and found its name gone.
//
// Everything here runs on a transport that answers by URL, with no network.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "crowdy/client.hpp"
#include "crowdy/game_session.hpp"
#include "crowdy/graphql/errors.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

namespace {

const std::string kApp = "107209219611648";
const std::string kOne = "https://ck-va-1.game.invalid";
const std::string kTwo = "https://ck-va-2.game.invalid";
const std::string kShared = "https://ck.game.invalid";
const std::string kOldToken(64, 'a');
const std::string kNewToken(64, 'b');

/// Answers refreshAppToken with what the test sets, gameClientBootstrap with `names`, and
/// anything else with data. A host in `down` gives no answer.
class RefreshHttp final : public graphql::IHttpTransport {
 public:
  struct Call {
    std::string url;
    bool refresh = false;
    bool bootstrap = false;
    std::string authorization;
  };

  /// The JSON value of each address field of the refresh answer: a quoted URL, or `null`.
  std::string applicationApiUrl = "null";
  std::string applicationApiWsUrl = "null";
  /// Empty: the answer carries no gameApiUrl / gameApiWsUrl members at all.
  std::string gameApiUrl;
  std::string gameApiWsUrl;
  /// The origin gameClientBootstrap names.
  std::string names;
  std::vector<std::string> down;

  static std::string quoted(const std::string& url) { return "\"" + url + "\""; }

  /// A refresh answer that names `http` under both names, as the Application API does.
  void answer(const std::string& http, const std::string& ws = {}) {
    applicationApiUrl = gameApiUrl = http.empty() ? "null" : quoted(http);
    applicationApiWsUrl = gameApiWsUrl = ws.empty() ? "null" : quoted(ws);
  }

  std::vector<Call> calls() const {
    std::lock_guard lock(mutex_);
    return calls_;
  }
  std::string lastUrl() const {
    std::lock_guard lock(mutex_);
    return calls_.empty() ? std::string() : calls_.back().url;
  }
  int count(bool Call::*kind) const {
    std::lock_guard lock(mutex_);
    int n = 0;
    for (const Call& call : calls_) n += call.*kind ? 1 : 0;
    return n;
  }

  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    return sendOutcome(request).response;
  }

  graphql::HttpOutcome sendOutcome(const graphql::HttpRequest& request) noexcept override {
    Call call;
    call.url = request.url;
    call.refresh = request.body.find("RefreshAppToken") != std::string::npos;
    call.bootstrap = request.body.find("GameClientRediscover") != std::string::npos;
    for (const auto& [name, value] : request.headers) {
      if (name == "Authorization") call.authorization = value;
    }
    {
      std::lock_guard lock(mutex_);
      calls_.push_back(call);
    }
    for (const std::string& host : down) {
      if (request.url.find(host) != std::string::npos) {
        return {Errc::SocketError, {}, "HTTP request failed: Could not resolve hostname"};
      }
    }
    if (call.refresh) {
      std::string body = R"({"data":{"refreshAppToken":{"token":")" + kNewToken +
                         R"(","gameTokenId":"7","userId":"9","appId":")" + kApp +
                         R"(","expiresAt":"2099-01-01T00:00:00.000Z","applicationApiUrl":)" +
                         applicationApiUrl + R"(,"applicationApiWsUrl":)" + applicationApiWsUrl;
      if (!gameApiUrl.empty()) body += R"(,"gameApiUrl":)" + gameApiUrl;
      if (!gameApiWsUrl.empty()) body += R"(,"gameApiWsUrl":)" + gameApiWsUrl;
      body += R"(,"discoveryUrl":")" + kShared + R"(","launchUrl":null,"runtimeGate":null}}})";
      return {Errc::Ok, {200, body}, {}};
    }
    if (call.bootstrap) {
      const std::string url = names.empty() ? std::string("null") : quoted(names);
      return {Errc::Ok,
              {200, R"({"data":{"gameClientBootstrap":{"applicationApiUrl":)" + url +
                        R"(,"applicationApiWsUrl":null,"discoveryUrl":")" + kShared + R"("}}})"},
              {}};
    }
    return {Errc::Ok, {200, R"({"data":{"ok":true}})"}, {}};
  }

 private:
  mutable std::mutex mutex_;
  std::vector<Call> calls_;
};

/// A game server's client for one player: built from the player's app token as
/// gameClientConfig() builds it, and it only makes requests.
domains::AppTokenResponse playerToken() {
  domains::AppTokenResponse token;
  token.token = kOldToken;
  token.gameTokenId = "5";
  token.appId = kApp;
  token.expiresAt = "2030-01-01T00:00:00.000Z";
  token.applicationApiUrl = kOne;
  token.applicationApiWsUrl = "wss://ck-va-1.game.invalid";
  token.discoveryUrl = kShared;
  return token;
}

std::unique_ptr<CrowdyClient> requestOnly(const std::shared_ptr<RefreshHttp>& http) {
  ClientConfig base;
  base.transport = http;
  auto client = std::make_unique<CrowdyClient>(gameClientConfig(playerToken(), base));
  CHECK(client->portal().adoptAppToken(playerToken()).ok());
  return client;
}

bool ask(CrowdyClient& client) {
  return client.graphqlClient().requestOutcome("query Ping { ok }").ok();
}

/// One refresh: blocking where the build throws, through refreshAsync and poll() where it
/// does not (the blocking refresh() answers an empty token on a failure there).
domains::AppTokenResponse refresh(CrowdyClient& client) {
#ifndef CROWDY_NO_EXCEPTIONS
  return client.portal().refresh();
#else
  domains::AppTokenResponse answer;
  client.portal().refreshAsync(
      [&](graphql::GraphQLOutcome, domains::AppTokenResponse token) { answer = std::move(token); });
  client.poll();
  return answer;
#endif
}

void testARefreshAnswerNamingAnotherAddressMovesTheNextRequest() {
  auto http = std::make_shared<RefreshHttp>();
  http->answer(kTwo, "wss://ck-va-2.game.invalid");
  auto client = requestOnly(http);
  CHECK(ask(*client));
  CHECK_EQ(http->lastUrl(), kOne + "/graphql");

  // The refresh goes to the instance the client is on, with the token it holds.
  const domains::AppTokenResponse answer = refresh(*client);
  CHECK_EQ(answer.token, kNewToken);
  const auto calls = http->calls();
  CHECK_EQ(calls.size(), std::size_t{2});
  CHECK(calls.at(1).refresh);
  CHECK_EQ(calls.at(1).url, kOne + "/graphql");
  CHECK_EQ(calls.at(1).authorization, "Bearer " + kOldToken);

  // The answer named another instance: the client is there before its next request, with
  // the new token, and whatever socket it opens next dials there too.
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(client->config().httpUrl, kTwo);
  CHECK_EQ(client->websocketEndpoint(), std::string("wss://ck-va-2.game.invalid/graphql"));
  CHECK_EQ(client->subscriptions().endpoint(), std::string("wss://ck-va-2.game.invalid/graphql"));
  CHECK(ask(*client));
  const auto after = http->calls();
  CHECK_EQ(after.back().url, kTwo + "/graphql");
  CHECK_EQ(after.back().authorization, "Bearer " + kNewToken);
  // Nobody was asked where to go: the refresh said.
  CHECK_EQ(http->count(&RefreshHttp::Call::bootstrap), 0);

  // The next refresh is answered by the instance the client moved to, which names itself:
  // nothing more moves.
  http->answer(kTwo, "wss://ck-va-2.game.invalid");
  (void)refresh(*client);
  CHECK_EQ(http->lastUrl(), kTwo + "/graphql");
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
}

void testARefreshAnswerNamingTheAddressInUseMovesNothing() {
  // What every refresh answers from Application API v2.95.1 while the instance stays in
  // service: its own address, under any spelling of it.
  for (const std::string& same : {kOne, kOne + "/", kOne + "/graphql", std::string("https://CK-VA-1.game.invalid:443")}) {
    auto http = std::make_shared<RefreshHttp>();
    http->answer(same, "wss://ck-va-1.game.invalid");
    auto client = requestOnly(http);
    CHECK_EQ(refresh(*client).token, kNewToken);
    CHECK_EQ(client->getToken(), kNewToken);
    CHECK_EQ(client->graphqlClient().endpoint(), kOne + "/graphql");
    CHECK_EQ(client->config().httpUrl, kOne);
    CHECK_EQ(client->websocketEndpoint(), std::string("wss://ck-va-1.game.invalid/graphql"));
    CHECK(ask(*client));
    CHECK_EQ(http->lastUrl(), kOne + "/graphql");
  }
}

void testARefreshAnswerWithoutAnAddressMovesNothing() {
  // Null, an empty string, and an answer that names only a WebSocket address: the new token
  // is installed and the client stays.
  struct Shape {
    const char* http;
    const char* ws;
  };
  for (const Shape& shape : {Shape{"null", "null"}, Shape{"\"\"", "\"\""},
                             Shape{"null", "\"wss://ck-va-2.game.invalid\""}}) {
    auto http = std::make_shared<RefreshHttp>();
    http->applicationApiUrl = http->gameApiUrl = shape.http;
    http->applicationApiWsUrl = http->gameApiWsUrl = shape.ws;
    auto client = requestOnly(http);
    CHECK_EQ(refresh(*client).token, kNewToken);
    CHECK_EQ(client->getToken(), kNewToken);
    CHECK_EQ(client->graphqlClient().endpoint(), kOne + "/graphql");
    CHECK_EQ(client->websocketEndpoint(), std::string("wss://ck-va-1.game.invalid/graphql"));
    CHECK(ask(*client));
    CHECK_EQ(http->lastUrl(), kOne + "/graphql");
  }

  // A refresh that fails installs nothing and moves nothing. (It is sent again twice, since
  // no answer came; refresh_resend_test has that. The waits are skipped here.)
  auto failing = std::make_shared<RefreshHttp>();
  failing->answer(kTwo);
  failing->down = {"ck-va-1.game.invalid"};
  auto stuck = requestOnly(failing);
  stuck->portal().setResendWait([](std::int64_t) {});
  domains::AppTokenResponse none;
#ifndef CROWDY_NO_EXCEPTIONS
  try {
    none = stuck->portal().refresh();
    CHECK(false);
  } catch (const graphql::CrowdyNetworkError&) {
  }
#else
  none = stuck->portal().refresh();
#endif
  CHECK_EQ(failing->count(&RefreshHttp::Call::refresh), 3);
  CHECK(none.token.empty());
  CHECK_EQ(stuck->getToken(), kOldToken);
  CHECK_EQ(stuck->graphqlClient().endpoint(), kOne + "/graphql");
}

void testTheDeprecatedNameIsReadWhenTheNewOneIsMissing() {
  // gameApiUrl is still served beside applicationApiUrl until January 1, 2027. The new name
  // is read first; an answer or a hand-built token with only the old one still moves.
  auto http = std::make_shared<RefreshHttp>();
  http->applicationApiUrl = "null";
  http->applicationApiWsUrl = "null";
  http->gameApiUrl = RefreshHttp::quoted(kTwo);
  http->gameApiWsUrl = RefreshHttp::quoted("wss://ck-va-2.game.invalid");
  auto client = requestOnly(http);
  (void)refresh(*client);
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");

  auto direct = requestOnly(std::make_shared<RefreshHttp>());
  domains::AppTokenResponse handMade;
  handMade.gameApiUrl = kTwo;
  CHECK(direct->followRefreshAddress(handMade));
  CHECK_EQ(direct->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(direct->websocketEndpoint(), std::string("wss://ck-va-2.game.invalid/graphql"));
  // Both names set and different: the new one wins.
  domains::AppTokenResponse both;
  both.applicationApiUrl = kOne;
  both.gameApiUrl = "https://ck-va-9.game.invalid";
  CHECK(direct->followRefreshAddress(both));
  CHECK_EQ(direct->graphqlClient().endpoint(), kOne + "/graphql");
  // Called again with the address now in use, it reports no move.
  CHECK(!direct->followRefreshAddress(both));
}

void testTheAsyncPathDoesTheSame() {
  auto http = std::make_shared<RefreshHttp>();
  http->answer(kTwo, "wss://ck-va-2.game.invalid");
  auto client = requestOnly(http);

  // The move is made before the caller's callback, where the result is delivered (poll()).
  std::string endpointInCallback;
  std::string token;
  client->portal().refreshAsync(
      [&](graphql::GraphQLOutcome out, domains::AppTokenResponse answer) {
        CHECK(out.ok());
        token = answer.token;
        endpointInCallback = client->graphqlClient().endpoint();
      });
  CHECK_EQ(client->graphqlClient().endpoint(), kOne + "/graphql");  // nothing before poll()
  client->poll();
  CHECK_EQ(token, kNewToken);
  CHECK_EQ(endpointInCallback, kTwo + "/graphql");
  CHECK(ask(*client));
  CHECK_EQ(http->lastUrl(), kTwo + "/graphql");

  // The form that names the realtime server the client is on.
  auto named = std::make_shared<RefreshHttp>();
  named->answer(kTwo);
  auto withServer = requestOnly(named);
  bool delivered = false;
  withServer->portal().refreshAsync(
      "127.0.0.1", 39001,
      [&](graphql::GraphQLOutcome out, domains::AppTokenResponse) { delivered = out.ok(); });
  withServer->poll();
  CHECK(delivered);
  CHECK_EQ(withServer->graphqlClient().endpoint(), kTwo + "/graphql");
  // No WebSocket address in the answer: the one derived from the API address.
  CHECK_EQ(withServer->websocketEndpoint(), std::string("wss://ck-va-2.game.invalid/graphql"));

  // install=false installs no token, so it follows no address: whoever installs the token
  // later (refreshGameplayToken) follows it then.
  auto deferred = std::make_shared<RefreshHttp>();
  deferred->answer(kTwo);
  auto later = requestOnly(deferred);
  later->portal().refreshAsync([](graphql::GraphQLOutcome, domains::AppTokenResponse) {}, false);
  later->poll();
  CHECK_EQ(later->getToken(), kOldToken);
  CHECK_EQ(later->graphqlClient().endpoint(), kOne + "/graphql");
}

void testRefreshGameplayTokenFollowsTheAddress() {
  // The lifecycle refresh installs the token itself, and uses the address then. With no
  // realtime connection it is a refresh like any other.
  auto http = std::make_shared<RefreshHttp>();
  http->answer(kTwo, "wss://ck-va-2.game.invalid");
  auto client = requestOnly(http);
  const GameplayTokenRefreshResult result = client->refreshGameplayToken();
  CHECK(result.ok());
  CHECK_EQ(client->getToken(), kNewToken);
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK(ask(*client));
  CHECK_EQ(http->lastUrl(), kTwo + "/graphql");

  auto asyncHttp = std::make_shared<RefreshHttp>();
  asyncHttp->answer(kTwo);
  auto asyncClient = requestOnly(asyncHttp);
  bool done = false;
  asyncClient->refreshGameplayTokenAsync([&](GameplayTokenRefreshResult outcome) {
    done = outcome.ok();
    // The address is in use by the time the result is delivered.
    CHECK_EQ(asyncClient->graphqlClient().endpoint(), kTwo + "/graphql");
  });
  asyncClient->poll();
  CHECK(done);
  CHECK_EQ(asyncClient->getToken(), kNewToken);

  // And through a client that was moved: the refresh reaches the one that owns it now.
  auto movedHttp = std::make_shared<RefreshHttp>();
  movedHttp->answer(kTwo);
  auto first = requestOnly(movedHttp);
  CrowdyClient second(std::move(*first));
  bool told = false;
  second.portal().refreshAsync(
      [&](graphql::GraphQLOutcome out, domains::AppTokenResponse) { told = out.ok(); });
  second.poll();
  CHECK(told);
  CHECK_EQ(second.graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK_EQ(second.config().httpUrl, kTwo);
}

void testAnAddressTheClientCouldNotReachIsNotFollowed() {
  // The first instance stops answering, and re-discovery moves the client to the second.
  auto http = std::make_shared<RefreshHttp>();
  http->down = {"ck-va-1.game.invalid"};
  http->names = kTwo;
  auto client = requestOnly(http);
  for (int i = 0; i < 3; ++i) CHECK(!ask(*client));
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");

  // A refresh on the second names the first, which this client could not reach a moment
  // ago. The client is on an address that has just answered: it stays.
  http->answer(kOne);
  CHECK_EQ(refresh(*client).token, kNewToken);
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
  (void)refresh(*client);
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK(ask(*client));
  CHECK_EQ(http->lastUrl(), kTwo + "/graphql");

  // An address the client has not failed to reach is followed, whatever it remembers of
  // others.
  http->answer("https://ck-va-3.game.invalid");
  (void)refresh(*client);
  CHECK_EQ(client->graphqlClient().endpoint(), std::string("https://ck-va-3.game.invalid/graphql"));
}

void testAClientOnTheSharedOriginGoesBackToAnInstance() {
  // After a fall back to the shared origin (an answer named only addresses that failed),
  // the next refresh goes through the shared origin, and the instance that answers it
  // names itself: the client's requests go direct again.
  auto http = std::make_shared<RefreshHttp>();
  http->down = {"ck-va-1.game.invalid"};
  http->names = kOne;
  auto client = requestOnly(http);
  for (int i = 0; i < 3; ++i) CHECK(!ask(*client));
  CHECK_EQ(client->graphqlClient().endpoint(), kShared + "/graphql");

  http->answer(kTwo);
  (void)refresh(*client);
  CHECK_EQ(client->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK(ask(*client));
  CHECK_EQ(http->lastUrl(), kTwo + "/graphql");
}

void testTheEstateRuleHolds() {
  // A refresh answer is the API's own word, and it is still bounded like any other move.
  auto http = std::make_shared<RefreshHttp>();
  http->answer("https://ck-va-2.elsewhere.invalid");
  auto client = requestOnly(http);
  CHECK_EQ(refresh(*client).token, kNewToken);
  CHECK_EQ(client->graphqlClient().endpoint(), kOne + "/graphql");
  CHECK(ask(*client));
  CHECK_EQ(http->lastUrl(), kOne + "/graphql");
}

void testTheSwitchKeepsAClientWhereItIs() {
  // ClientConfig::followRefreshAddress false (CrowdyJS's followRefreshAddress: false): a
  // refresh installs its token and moves nothing, on every refresh path.
  auto http = std::make_shared<RefreshHttp>();
  http->answer(kTwo, "wss://ck-va-2.game.invalid");
  ClientConfig base;
  base.transport = http;
  base.followRefreshAddress = false;
  CrowdyClient client(gameClientConfig(playerToken(), base));
  CHECK(client.portal().adoptAppToken(playerToken()).ok());
  CHECK(!client.config().followRefreshAddress);

  CHECK_EQ(refresh(client).token, kNewToken);
  CHECK_EQ(client.getToken(), kNewToken);
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");
  const GameplayTokenRefreshResult rotated = client.refreshGameplayToken();
  CHECK(rotated.ok());
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");
  bool done = false;
  client.refreshGameplayTokenAsync([&](GameplayTokenRefreshResult result) { done = result.ok(); });
  client.poll();
  CHECK(done);
  CHECK_EQ(client.graphqlClient().endpoint(), kOne + "/graphql");
  CHECK_EQ(client.websocketEndpoint(), std::string("wss://ck-va-1.game.invalid/graphql"));
  CHECK(ask(client));
  CHECK_EQ(http->lastUrl(), kOne + "/graphql");

  // The switch survives a move of the client, and it does not stop a call the caller makes.
  CrowdyClient moved(std::move(client));
  (void)refresh(moved);
  CHECK_EQ(moved.graphqlClient().endpoint(), kOne + "/graphql");
  domains::AppTokenResponse answer;
  answer.applicationApiUrl = kTwo;
  CHECK(moved.followRefreshAddress(answer));
  CHECK_EQ(moved.graphqlClient().endpoint(), kTwo + "/graphql");

  // The default is to follow.
  CHECK(ClientConfig{}.followRefreshAddress);
}

void testABarePortalTellsItsOwnHandler() {
  // A PortalAPI over a bare GraphQLClient has no CrowdyClient to move: the caller sets a
  // handler and moves what it owns.
  auto http = std::make_shared<RefreshHttp>();
  http->answer(kTwo);
  auto auth = std::make_shared<graphql::AuthState>();
  auth->setToken(kOldToken);
  auto gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{kOne + "/graphql", 1000}, http, auth);
  domains::PortalAPI portal(gql, auth, core::unavailableCrypto());
  int told = 0;
  portal.setRefreshedHandler([&](const domains::AppTokenResponse& answer) {
    ++told;
    // The token is installed by the time the handler runs.
    CHECK_EQ(auth->token(), kNewToken);
    CHECK(gql->setEndpoint(answer.applicationApiUrl.valueOrEmpty() + "/graphql"));
  });
  bool ok = false;
  portal.refreshAsync([&](graphql::GraphQLOutcome out, domains::AppTokenResponse) { ok = out.ok(); });
  CHECK(ok);
  CHECK_EQ(told, 1);
  CHECK_EQ(gql->endpoint(), kTwo + "/graphql");
  // No handler: the token is installed and nothing else happens, as before 0.96.0.
  portal.setRefreshedHandler({});
  http->answer(kOne);
  portal.refreshAsync([](graphql::GraphQLOutcome, domains::AppTokenResponse) {});
  CHECK_EQ(told, 1);
  CHECK_EQ(gql->endpoint(), kTwo + "/graphql");
}

}  // namespace

int main() {
  testARefreshAnswerNamingAnotherAddressMovesTheNextRequest();
  testARefreshAnswerNamingTheAddressInUseMovesNothing();
  testARefreshAnswerWithoutAnAddressMovesNothing();
  testTheDeprecatedNameIsReadWhenTheNewOneIsMissing();
  testTheAsyncPathDoesTheSame();
  testRefreshGameplayTokenFollowsTheAddress();
  testAnAddressTheClientCouldNotReachIsNotFollowed();
  testAClientOnTheSharedOriginGoesBackToAnInstance();
  testTheEstateRuleHolds();
  testTheSwitchKeepsAClientWhereItIs();
  testABarePortalTellsItsOwnHandler();
  std::puts("refresh_address_test OK");
  return 0;
}
