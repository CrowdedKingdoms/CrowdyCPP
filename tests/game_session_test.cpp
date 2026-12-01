#include <chrono>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "crowdy/game_session.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

// crowdy::startGameSession: a session from an app token the game already holds (signInWithMinecraft,
// an organization's mint, a portal exchange), built the way the SDK's own sign-in path builds one.

namespace {

const std::string kAppToken(64, 'a');

std::string bearer(const graphql::HttpRequest& request) {
  for (const auto& [name, value] : request.headers) {
    if (name == "Authorization") return value;
  }
  return {};
}

class AssignmentHttp final : public graphql::IHttpTransport {
 public:
  std::vector<graphql::HttpRequest> requests;
  int refuseFirst = 0;
  /// serverWithLeastClients requests sent, answered or not.
  int assignments = 0;
  /// gameClientBootstrap requests sent (the re-discovery probe).
  int bootstraps = 0;
  /// What a refused assignment answers; the default names no wait.
  std::string refusal =
      R"({"errors":[{"message":"No available servers found","extensions":{"code":"UNAVAILABLE"}}]})";
  int refusalStatus = 200;
  /// Hosts that give no answer: a request to one fails as libcurl's does for a name that does
  /// not resolve.
  std::vector<std::string> unreachable;
  /// The origin gameClientBootstrap names; empty, the probe is answered like any other call.
  std::string bootstrapNames;
  /// refreshAppToken requests sent, and the origin their answer names (empty: none).
  int refreshes = 0;
  std::string refreshNames;

  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    return sendOutcome(request).response;
  }

  graphql::HttpOutcome sendOutcome(const graphql::HttpRequest& request) noexcept override {
    requests.push_back(request);
    const bool assignment = request.body.find("ServerWithLeastClients") != std::string::npos;
    const bool bootstrap = request.body.find("GameClientRediscover") != std::string::npos;
    const bool refresh = request.body.find("RefreshAppToken") != std::string::npos;
    if (assignment) ++assignments;
    if (bootstrap) ++bootstraps;
    if (refresh) ++refreshes;
    for (const std::string& host : unreachable) {
      if (request.url.find(host) != std::string::npos) {
        return {Errc::SocketError, {}, "HTTP request failed: Could not resolve hostname"};
      }
    }
    if (assignment) {
      if (refuseFirst > 0) {
        --refuseFirst;
        return {Errc::Ok, {refusalStatus, refusal}, {}};
      }
      return {Errc::Ok,
              {200,
               R"({"data":{"serverWithLeastClients":{"serverId":"server-1","ip4":"127.0.0.1","ip6":"","clientPort":39001,"status":"READY","peers":[],"clients":"0","cpuPeakPct":0,"updatedAt":"","createdAt":""}}})"},
              {}};
    }
    if (refresh) {
      // A new token, authorized on the realtime server the client named, and the address
      // to use from now on.
      const std::string url = refreshNames.empty() ? std::string("null") : "\"" + refreshNames + "\"";
      return {Errc::Ok,
              {200, R"({"data":{"refreshAppToken":{"token":")" + std::string(64, 'b') +
                        R"(","gameTokenId":"9007199254740994","userId":"9","appId":"107209219611648","expiresAt":"2099-01-01T00:00:00.000Z","applicationApiUrl":)" +
                        url + R"(,"gameApiUrl":)" + url +
                        R"(,"applicationApiWsUrl":null,"gameApiWsUrl":null,"discoveryUrl":"https://ck.game.invalid","launchUrl":null,"runtimeGate":null,"authorizedServer":{"ip4":"127.0.0.1","clientPort":39001}}}})"},
              {}};
    }
    if (bootstrap && !bootstrapNames.empty()) {
      return {Errc::Ok,
              {200, R"({"data":{"gameClientBootstrap":{"applicationApiUrl":")" + bootstrapNames +
                        R"(","gameApiUrl":")" + bootstrapNames +
                        R"(","applicationApiWsUrl":null,"gameApiWsUrl":null,"discoveryUrl":"https://ck.game.invalid"}}})"},
              {}};
    }
    return {Errc::Ok, {200, R"({"data":{"ok":true}})"}, {}};
  }
};

domains::AppTokenResponse appToken() {
  domains::AppTokenResponse token;
  token.token = kAppToken;
  token.gameTokenId = "9007199254740993";  // past a double's integers: never narrowed
  token.appId = "107209219611648";
  token.expiresAt = "2030-01-01T00:00:00.000Z";
  token.applicationApiUrl = "https://ck-or-1.game.invalid";
  token.applicationApiWsUrl = "wss://ck-or-1.game.invalid";
  token.discoveryUrl = "https://ck.game.invalid";
  return token;
}

GameSessionOptions manualOptions(const std::shared_ptr<AssignmentHttp>& http) {
  GameSessionOptions options;
  options.client.transport = http;
  options.replication.manualPump = true;
  options.replication.sessionReadyWaitMs = 0;
  options.connectTimeoutMs = 2000;
  return options;
}

void testReplicationTokenOf() {
  const auto info = replicationTokenOf(appToken());
  CHECK_EQ(info.token, kAppToken);
  CHECK_EQ(info.gameTokenId, std::int64_t{9007199254740993});
  CHECK_EQ(info.expiresAtEpochMs, std::int64_t{1893456000000});

  auto noExpiry = appToken();
  noExpiry.expiresAt.clear();
  CHECK_EQ(replicationTokenOf(noExpiry).expiresAtEpochMs, std::int64_t{0});

  auto org = appToken();
  org.token = "cko_" + std::string(60, 'b');
  CHECK(replicationTokenOf(org).token.empty());
  auto shortToken = appToken();
  shortToken.token = "abc";
  CHECK(replicationTokenOf(shortToken).token.empty());
  auto badId = appToken();
  badId.gameTokenId = "not-a-number";
  CHECK(replicationTokenOf(badId).token.empty());
  CHECK_EQ(replicationTokenOf(badId).gameTokenId, std::int64_t{0});
}

void testGameClientConfig() {
  ClientConfig base;
  base.httpUrl = "https://identity.invalid";
  base.wsEndpoint = "/stale";
  base.timeoutMs = 1234;
  const ClientConfig game = gameClientConfig(appToken(), base, "https://fallback.invalid");
  CHECK_EQ(game.httpUrl, std::string("https://ck-or-1.game.invalid"));
  CHECK_EQ(game.wsUrl, std::string("wss://ck-or-1.game.invalid"));
  CHECK_EQ(game.discoveryUrl, std::string("https://ck.game.invalid"));
  CHECK(game.wsEndpoint.empty());
  CHECK_EQ(game.timeoutMs, 1234L);
  // The app the token is for (0.96.0): what the client asks the shared origin about.
  CHECK_EQ(game.appId, std::string("107209219611648"));
  base.appId = "5";
  CHECK_EQ(gameClientConfig(appToken(), base).appId, std::string("107209219611648"));
  domains::AppTokenResponse appless = appToken();
  appless.appId.clear();
  CHECK_EQ(gameClientConfig(appless, base).appId, std::string("5"));

  // A token without its own origins (an older API, a local stack) goes to the fallback, then
  // to what the base had.
  domains::AppTokenResponse bare = appToken();
  bare.applicationApiUrl = std::nullopt;
  bare.applicationApiWsUrl = std::nullopt;
  bare.discoveryUrl = std::nullopt;
  const ClientConfig fallback = gameClientConfig(bare, base, "https://fallback.invalid");
  CHECK_EQ(fallback.httpUrl, std::string("https://fallback.invalid"));
  CHECK_EQ(fallback.discoveryUrl, std::string("https://fallback.invalid"));
  CHECK(fallback.wsUrl.empty());
  const ClientConfig own = gameClientConfig(bare, base);
  CHECK_EQ(own.httpUrl, std::string("https://identity.invalid"));
}

// A token built by hand with only the deprecated gameApi* members still routes (until they go on
// January 1, 2027).
void testATokenWithOnlyTheGameApiNamesStillRoutes() {
  domains::AppTokenResponse token = appToken();
  token.applicationApiUrl = std::nullopt;
  token.applicationApiWsUrl = std::nullopt;
  token.gameApiUrl = "https://ck-va-1.game.invalid";
  token.gameApiWsUrl = "wss://ck-va-1.game.invalid";
  ClientConfig base;
  const ClientConfig game = gameClientConfig(token, base, "");
  CHECK_EQ(game.httpUrl, std::string("https://ck-va-1.game.invalid"));
  CHECK_EQ(game.wsUrl, std::string("wss://ck-va-1.game.invalid"));
}

void testStartsFromTheToken() {
  auto http = std::make_shared<AssignmentHttp>();
  int statusCalls = 0;
  GameSessionOptions options = manualOptions(http);
  options.handlers.status = [&](replication::ConnState) { ++statusCalls; };
  GameSession session = startGameSession(appToken(), std::move(options));
  CHECK(session.ok());
  CHECK(session.client != nullptr);
  CHECK(session.connection != nullptr);
  CHECK(session.connection->state() == replication::ConnState::Connected);
  CHECK_EQ(session.appId(), std::int64_t{107209219611648});
  CHECK(!session.paused());

  // The per-game client is on the app's datacenter and holds the app token.
  CHECK_EQ(session.client->getToken(), kAppToken);
  CHECK_EQ(session.client->graphqlClient().endpoint(),
           std::string("https://ck-or-1.game.invalid/graphql"));
  CHECK_EQ(session.client->websocketEndpoint(), std::string("wss://ck-or-1.game.invalid/graphql"));
  CHECK(session.client->canRediscover());
  CHECK_EQ(http->requests.size(), std::size_t{1});
  CHECK(http->requests.at(0).body.find("ServerWithLeastClients") != std::string::npos);
  CHECK_EQ(http->requests.at(0).url, std::string("https://ck-or-1.game.invalid/graphql"));
  CHECK_EQ(bearer(http->requests.at(0)), "Bearer " + kAppToken);

  // The replication connection is signed with the token and is the client's active one.
  CHECK(session.client->replication().activeConnection() == session.connection);
  CHECK_EQ(session.client->activeAppId(), std::string("107209219611648"));
  CHECK_EQ(session.connection->assignmentSnapshot().ip4, std::string("127.0.0.1"));
  // No handler ran inside startGameSession; the caller's poll() delivers them.
  CHECK_EQ(statusCalls, 0);
  session.connection->poll();
  CHECK(statusCalls > 0);

  auto paused = appToken();
  paused.runtimeGate = domains::AppRuntimeGate{"GRACE", "wallet"};
  GameSession pausedSession = startGameSession(paused, manualOptions(std::make_shared<AssignmentHttp>()));
  CHECK(pausedSession.ok());
  CHECK(pausedSession.paused());
}

void testRefusesWhatIsNotAnAppToken() {
  const auto refused = [](domains::AppTokenResponse token) {
    auto http = std::make_shared<AssignmentHttp>();
    GameSession session = startGameSession(token, manualOptions(http));
    CHECK(!session.ok());
    CHECK(session.status.code == Errc::InvalidArgument);
    CHECK(session.client == nullptr);
    CHECK(session.connection == nullptr);
    CHECK(http->requests.empty());
  };
  domains::AppTokenResponse empty = appToken();
  empty.token.clear();
  refused(empty);
  domains::AppTokenResponse org = appToken();
  org.token = "cko_" + std::string(60, 'c');
  refused(org);
  domains::AppTokenResponse shortToken = appToken();
  shortToken.token = std::string(63, 'a');
  refused(shortToken);
  domains::AppTokenResponse noApp = appToken();
  noApp.appId.clear();
  refused(noApp);
  domains::AppTokenResponse badTokenId = appToken();
  badTokenId.gameTokenId = "x1";
  refused(badTokenId);
}

void testAssignmentRetriesAndFailures() {
  auto http = std::make_shared<AssignmentHttp>();
  http->refuseFirst = 1;
  GameSessionOptions options = manualOptions(http);
  options.connectAttempts = 2;
  options.connectRetryDelayMs = 1;
  GameSession retried = startGameSession(appToken(), std::move(options));
  CHECK(retried.ok());
  CHECK_EQ(http->assignments, 2);

  auto refusing = std::make_shared<AssignmentHttp>();
  refusing->refuseFirst = 5;
  GameSession failed = startGameSession(appToken(), manualOptions(refusing));
  CHECK(!failed.ok());
  CHECK(failed.status.code != Errc::InvalidArgument);
  // The client and the Failed connection are kept, so the caller can retry connect().
  CHECK(failed.client != nullptr);
  CHECK(failed.connection != nullptr);
  CHECK(failed.connection->state() == replication::ConnState::Failed);
  CHECK_EQ(refusing->assignments, 1);
  // The refusal keeps its code (0.95.0); this one named no wait.
  CHECK(failed.failure.failed());
  CHECK_EQ(static_cast<int>(failed.failure.error), static_cast<int>(failed.status.code));
  CHECK_EQ(failed.failure.code, std::string("UNAVAILABLE"));
  CHECK_EQ(failed.failure.retryAfterMs, 0);
  CHECK_EQ(failed.failure.message, std::string("No available servers found"));
  CHECK(!failed.failure.platformBusy());
  CHECK(!retried.failure.failed());  // the attempt that succeeded leaves none

  // PLATFORM_BUSY with a wait: the caller is told to wait, how long, and that it may try
  // again. With attempts left, the next one waits as long as the API asked.
  auto busy = std::make_shared<AssignmentHttp>();
  busy->refuseFirst = 5;
  busy->refusal =
      R"({"errors":[{"message":"The platform is busy. Try again shortly.","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":250}}]})";
  GameSession told = startGameSession(appToken(), manualOptions(busy));
  CHECK(!told.ok());
  CHECK(told.failure.platformBusy());
  CHECK_EQ(told.failure.code, std::string("PLATFORM_BUSY"));
  CHECK_EQ(told.failure.retryAfterMs, 250);
  CHECK_EQ(told.connection->lastAssignmentFailure().retryAfterMs, 250);
  // The game server does what it was told, on the connection it was left.
  busy->refuseFirst = 0;
  CHECK(told.connection->connect().ok());
  CHECK(!told.connection->lastAssignmentFailure().failed());

  auto waited = std::make_shared<AssignmentHttp>();
  waited->refuseFirst = 1;
  waited->refusal = busy->refusal;
  GameSessionOptions patient = manualOptions(waited);
  patient.connectAttempts = 2;
  patient.connectRetryDelayMs = 1;
  const auto asked = std::chrono::steady_clock::now();
  GameSession second = startGameSession(appToken(), std::move(patient));
  const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - asked);
  CHECK(second.ok());
  CHECK_EQ(waited->assignments, 2);
  CHECK(took.count() >= 250);  // the API's wait, where the caller's own was 1 ms
  CHECK(!second.failure.failed());

  // The API's wait is a server's word, so it counts up to a ceiling (kMaxRetryAfterWaitMs,
  // 30 s) and no further. A hint of days, of nothing, and below nothing: the waits a retry
  // makes are recorded instead of slept, so the first case does not take 30 s.
  struct Hint {
    const char* retryAfterMs;  // as the answer's JSON carries it
    std::int64_t reported;     // GameSession::failure.retryAfterMs
    std::int64_t waited;       // with connectRetryDelayMs 7
  };
  for (const Hint& hint : {Hint{"86400000000", kMaxRetryAfterWaitMs, kMaxRetryAfterWaitMs},
                           Hint{"9223372036854775807", kMaxRetryAfterWaitMs, kMaxRetryAfterWaitMs},
                           Hint{"18446744073709551615", kMaxRetryAfterWaitMs, kMaxRetryAfterWaitMs},
                           Hint{"1e300", kMaxRetryAfterWaitMs, kMaxRetryAfterWaitMs},
                           Hint{"-1e300", 0, 7},
                           Hint{"250.9", 250, 250},
                           Hint{"30001", kMaxRetryAfterWaitMs, kMaxRetryAfterWaitMs},
                           Hint{"30000", 30000, 30000},
                           Hint{"10000", 10000, 10000},
                           Hint{"0", 0, 7},
                           Hint{"-1", 0, 7},
                           Hint{"-86400000000", 0, 7}}) {
    auto hinting = std::make_shared<AssignmentHttp>();
    hinting->refuseFirst = 2;
    hinting->refusal =
        std::string(R"({"errors":[{"message":"busy","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":)") +
        hint.retryAfterMs + "}}]}";
    GameSessionOptions bounded = manualOptions(hinting);
    bounded.connectAttempts = 3;
    bounded.connectRetryDelayMs = 7;
    std::vector<std::int64_t> waits;
    bounded.sleep = [&waits](std::int64_t ms) { waits.push_back(ms); };
    const auto began = std::chrono::steady_clock::now();
    GameSession session = startGameSession(appToken(), std::move(bounded));
    const auto spent =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began);
    CHECK(session.ok());
    CHECK_EQ(hinting->assignments, 3);
    CHECK_EQ(waits.size(), 2u);
    for (const std::int64_t wait : waits) CHECK_EQ(wait, hint.waited);
    CHECK(spent.count() < 20000);  // nothing slept on the hint itself

    // What the caller is handed is bounded the same way.
    hinting->assignments = 0;
    hinting->refuseFirst = 5;
    GameSession refusedOnce = startGameSession(appToken(), manualOptions(hinting));
    CHECK(!refusedOnce.ok());
    CHECK_EQ(refusedOnce.failure.retryAfterMs, hint.reported);
    CHECK_EQ(refusedOnce.connection->lastAssignmentFailure().retryAfterMs, hint.reported);
  }
  // The function the wait is made with, and the one under it.
  replication::AssignmentFailure handMade;
  handMade.retryAfterMs = 86'400'000'000LL;  // a provider of the caller's own, unbounded
  CHECK_EQ(connectRetryWaitMs(2000, handMade), kMaxRetryAfterWaitMs);
  handMade.retryAfterMs = -5;
  CHECK_EQ(connectRetryWaitMs(2000, handMade), 2000);
  CHECK_EQ(connectRetryWaitMs(-3, handMade), 0);
  handMade.retryAfterMs = 0;
  CHECK_EQ(connectRetryWaitMs(40000, handMade), 40000);  // the caller's own delay is the caller's
  CHECK_EQ(kMaxRetryAfterWaitMs, 30000);
  CHECK_EQ(retryWaitMs(0), 0);
  CHECK_EQ(retryWaitMs(-1), 0);
  CHECK_EQ(retryWaitMs(INT64_MIN), 0);
  CHECK_EQ(retryWaitMs(1), 1);
  CHECK_EQ(retryWaitMs(200), 200);
  CHECK_EQ(retryWaitMs(30000), 30000);
  CHECK_EQ(retryWaitMs(30001), 30000);
  CHECK_EQ(retryWaitMs(INT64_MAX), 30000);

  // Not ready in time: Timeout, with everything kept.
  auto slow = std::make_shared<AssignmentHttp>();
  GameSessionOptions slowOptions = manualOptions(slow);
  slowOptions.replication.sessionReadyWaitMs = 60000;
  slowOptions.connectTimeoutMs = 30;
  GameSession late = startGameSession(appToken(), std::move(slowOptions));
  CHECK(late.status.code == Errc::Timeout);
  CHECK(late.connection != nullptr);
  CHECK(late.connection->state() == replication::ConnState::Connecting);

  // connectTimeoutMs 0 returns once assigned, still Connecting.
  auto quick = std::make_shared<AssignmentHttp>();
  GameSessionOptions quickOptions = manualOptions(quick);
  quickOptions.replication.sessionReadyWaitMs = 60000;
  quickOptions.connectTimeoutMs = 0;
  GameSession assigned = startGameSession(appToken(), std::move(quickOptions));
  CHECK(assigned.ok());
  CHECK(assigned.connection->state() == replication::ConnState::Connecting);
}

// 0.96.0 (cks-minecraft-mod MC-31). An assignment the Application API answered with a refusal
// is handed to the caller as it is: no re-discovery, no second assignment. Until then every
// failed assignment asked the shared origin where to go and, when that moved the client, asked
// for a server again at once: measured against a busy answer naming 1300 ms, the bootstrap
// left 1 ms later and the second assignment 174 to 199 ms after the refusal.
void testAnAnsweredRefusalIsNotAskedAgain() {
  struct Refusal {
    const char* body;
    int status;
    const char* code;
    std::int64_t retryAfterMs;
  };
  for (const Refusal& refusal :
       {Refusal{R"({"errors":[{"message":"The platform is busy. Try again shortly.","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":1300}}]})",
                200, "PLATFORM_BUSY", 1300},
        // The API's busy answer is HTTP 503 with the same body.
        Refusal{R"({"errors":[{"message":"The platform is busy. Try again shortly.","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":1300}}]})",
                503, "PLATFORM_BUSY", 1300},
        Refusal{R"({"errors":[{"message":"No available servers found","extensions":{"code":"UNAVAILABLE"}}]})",
                200, "UNAVAILABLE", 0},
        // A refusal that arrives with a gateway's status is still the API's: it carries
        // GraphQL errors.
        Refusal{R"({"errors":[{"message":"busy","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":700}}]})",
                502, "PLATFORM_BUSY", 700},
        // An answer without a code is still an answer: a status that is not a gateway's,
        // and no server named.
        Refusal{"<html>500 Internal Server Error</html>", 500, "", 0},
        Refusal{R"({"data":{"serverWithLeastClients":null}})", 200, "", 0}}) {
    auto http = std::make_shared<AssignmentHttp>();
    http->refuseFirst = 5;
    http->refusal = refusal.body;
    http->refusalStatus = refusal.status;
    // Re-discovery would move the client: the shared origin names another instance.
    http->bootstrapNames = "https://ck-or-2.game.invalid";
    GameSession told = startGameSession(appToken(), manualOptions(http));
    CHECK(!told.ok());
    CHECK(told.client->canRediscover());
    CHECK_EQ(http->assignments, 1);
    CHECK_EQ(http->bootstraps, 0);
    CHECK_EQ(http->requests.size(), std::size_t{1});
    CHECK_EQ(told.client->graphqlClient().endpoint(), std::string("https://ck-or-1.game.invalid/graphql"));
    CHECK(told.failure.failed());
    CHECK_EQ(told.failure.code, std::string(refusal.code));
    CHECK_EQ(told.failure.retryAfterMs, refusal.retryAfterMs);
    CHECK_EQ(told.connection->lastAssignmentFailure().retryAfterMs, refusal.retryAfterMs);
  }

  // With attempts left the next one waits what the API named, on the instance that named it.
  auto waited = std::make_shared<AssignmentHttp>();
  waited->refuseFirst = 1;
  waited->refusal =
      R"({"errors":[{"message":"busy","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":1300}}]})";
  waited->bootstrapNames = "https://ck-or-2.game.invalid";
  GameSessionOptions patient = manualOptions(waited);
  patient.connectAttempts = 2;
  patient.connectRetryDelayMs = 1;
  std::vector<std::int64_t> waits;
  patient.sleep = [&waits](std::int64_t ms) { waits.push_back(ms); };
  GameSession second = startGameSession(appToken(), std::move(patient));
  CHECK(second.ok());
  CHECK_EQ(waits.size(), std::size_t{1});
  CHECK_EQ(waits.at(0), std::int64_t{1300});
  CHECK_EQ(waited->assignments, 2);
  CHECK_EQ(waited->bootstraps, 0);
  CHECK_EQ(waited->requests.at(1).url, std::string("https://ck-or-1.game.invalid/graphql"));
}

// An assignment that got no answer (the instance's name no longer resolves, as on 2026-12-01)
// still asks the shared origin where to go, and asks for a server once more when that moved
// the client.
void testAnUnansweredAssignmentRediscoversOnce() {
  // connectTimeoutMs 0 returns once a server is assigned, so the requests counted are the
  // assignment's own. (A move also asks the connection for a new assignment at its next
  // housekeeping pass, as every move does; that one is not this path's.)
  const auto assignedOnly = [](const std::shared_ptr<AssignmentHttp>& transport) {
    GameSessionOptions options = manualOptions(transport);
    options.connectTimeoutMs = 0;
    return options;
  };
  auto http = std::make_shared<AssignmentHttp>();
  http->unreachable = {"ck-or-1.game.invalid"};
  http->bootstrapNames = "https://ck-or-2.game.invalid";
  GameSession moved = startGameSession(appToken(), assignedOnly(http));
  CHECK(moved.ok());
  CHECK_EQ(http->assignments, 2);
  CHECK_EQ(http->bootstraps, 1);
  CHECK_EQ(http->requests.size(), std::size_t{3});
  CHECK_EQ(http->requests.at(0).url, std::string("https://ck-or-1.game.invalid/graphql"));
  CHECK_EQ(http->requests.at(1).url, std::string("https://ck.game.invalid/graphql"));
  CHECK(http->requests.at(1).body.find("GameClientRediscover") != std::string::npos);
  CHECK_EQ(http->requests.at(2).url, std::string("https://ck-or-2.game.invalid/graphql"));
  CHECK(http->requests.at(2).body.find("ServerWithLeastClients") != std::string::npos);
  CHECK_EQ(moved.client->graphqlClient().endpoint(), std::string("https://ck-or-2.game.invalid/graphql"));
  CHECK(!moved.failure.failed());

  // The instance it was sent to is gone too: one re-discovery and one retry, never a loop,
  // and the caller is told what the transport said.
  auto gone = std::make_shared<AssignmentHttp>();
  gone->unreachable = {"ck-or-1.game.invalid", "ck-or-2.game.invalid"};
  gone->bootstrapNames = "https://ck-or-2.game.invalid";
  GameSession failed = startGameSession(appToken(), assignedOnly(gone));
  CHECK(!failed.ok());
  CHECK_EQ(gone->assignments, 2);
  CHECK_EQ(gone->bootstraps, 1);
  CHECK_EQ(gone->requests.size(), std::size_t{3});
  CHECK(failed.failure.failed());
  CHECK(failed.failure.code.empty());
  CHECK_EQ(failed.failure.retryAfterMs, 0);
  CHECK(failed.failure.message.find("Could not resolve hostname") != std::string::npos);

  // A gateway's 502, 503 or 504 with no GraphQL errors is no answer from the Application
  // API either (graphql::gotNoAnswer): the assignment asks where to go and retries once.
  for (const int status : {502, 503, 504}) {
    auto gateway = std::make_shared<AssignmentHttp>();
    gateway->refuseFirst = 1;
    gateway->refusal = "<html>" + std::to_string(status) + "</html>";
    gateway->refusalStatus = status;
    gateway->bootstrapNames = "https://ck-or-2.game.invalid";
    GameSession through = startGameSession(appToken(), assignedOnly(gateway));
    CHECK(through.ok());
    CHECK_EQ(gateway->assignments, 2);
    CHECK_EQ(gateway->bootstraps, 1);
    CHECK_EQ(through.client->graphqlClient().endpoint(), std::string("https://ck-or-2.game.invalid/graphql"));
  }

  // A refusal after the move is an answer: it is returned, with the client where it moved.
  auto refusedThere = std::make_shared<AssignmentHttp>();
  refusedThere->unreachable = {"ck-or-1.game.invalid"};
  refusedThere->bootstrapNames = "https://ck-or-2.game.invalid";
  refusedThere->refuseFirst = 5;
  refusedThere->refusal =
      R"({"errors":[{"message":"busy","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":900}}]})";
  GameSession busyThere = startGameSession(appToken(), assignedOnly(refusedThere));
  CHECK(!busyThere.ok());
  CHECK_EQ(refusedThere->assignments, 2);
  CHECK_EQ(refusedThere->bootstraps, 1);
  CHECK(busyThere.failure.platformBusy());
  CHECK_EQ(busyThere.failure.retryAfterMs, 900);
  CHECK_EQ(busyThere.client->graphqlClient().endpoint(),
           std::string("https://ck-or-2.game.invalid/graphql"));
}

// The request path counts unanswered requests as well (0.96.0, MC-42). When the assignment
// is the one that reaches the count, the client has re-discovered and moved by the time
// its outcome comes back: the retry goes there, and the shared origin is asked once.
void testAnAssignmentThatReachesTheCountAsksOnce() {
  auto http = std::make_shared<AssignmentHttp>();
  http->unreachable = {"ck-or-1.game.invalid"};
  http->bootstrapNames = "https://ck-or-2.game.invalid";
  ClientConfig base;
  base.transport = http;
  auto client = std::make_shared<CrowdyClient>(gameClientConfig(appToken(), base));
  CHECK(client->portal().adoptAppToken(appToken()).ok());
  // No realtime connection yet, and the client knows its app from the token.
  CHECK_EQ(client->activeAppId(), std::string("107209219611648"));
  CHECK(!client->graphqlClient().requestOutcome("query Ping { ok }").ok());
  CHECK(!client->graphqlClient().requestOutcome("query Ping { ok }").ok());
  CHECK_EQ(http->bootstraps, 0);

  replication::Config config;
  config.manualPump = true;
  config.sessionReadyWaitMs = 0;
  config.appId = 107209219611648;
  config.token = replicationTokenOf(appToken());
  const auto connected = client->replication().connectWithStatus(config, {});
  CHECK(connected.status.ok());
  CHECK_EQ(http->bootstraps, 1);
  CHECK_EQ(http->assignments, 2);
  CHECK_EQ(http->requests.size(), std::size_t{5});
  CHECK_EQ(http->requests.at(2).url, std::string("https://ck-or-1.game.invalid/graphql"));
  CHECK(http->requests.at(3).body.find("GameClientRediscover") != std::string::npos);
  CHECK_EQ(http->requests.at(4).url, std::string("https://ck-or-2.game.invalid/graphql"));
  CHECK_EQ(client->graphqlClient().endpoint(), std::string("https://ck-or-2.game.invalid/graphql"));
}

// A connection kept past a move of its client re-discovers through the client that owns it
// now. Until 0.96.0 the session provider's callback held the address of the client it was
// made in, and a reassignment after a move called into the moved-from one.
void testAMovedClientsConnectionRediscoversThroughIt() {
  auto http = std::make_shared<AssignmentHttp>();
  ClientConfig base;
  base.transport = http;
  CrowdyClient first(gameClientConfig(appToken(), base));
  CHECK(first.portal().adoptAppToken(appToken()).ok());
  replication::Config config;
  config.manualPump = true;
  config.sessionReadyWaitMs = 0;
  config.appId = 107209219611648;
  config.token = replicationTokenOf(appToken());
  const auto connected = first.replication().connectWithStatus(config, {});
  CHECK(connected.status.ok());
  CHECK_EQ(http->assignments, 1);

  CrowdyClient second(std::move(first));
  http->unreachable = {"ck-or-1.game.invalid"};
  http->bootstrapNames = "https://ck-or-2.game.invalid";
  connected.connection->disconnect();
  CHECK(connected.connection->connect().ok());
  CHECK_EQ(http->bootstraps, 1);
  CHECK_EQ(http->assignments, 3);
  CHECK_EQ(second.graphqlClient().endpoint(), std::string("https://ck-or-2.game.invalid/graphql"));
  CHECK_EQ(second.config().httpUrl, std::string("https://ck-or-2.game.invalid"));
}

// 0.96.0, Application API v2.95.1: a refresh answers the address to use from then on, and
// every refresh path uses it. Here the two that belong to a realtime connection.
void testAConnectionsRefreshFollowsTheAddressAndKeepsItsServer() {
  // The connection's own refresh (the session provider): due at once, because the lead is
  // longer than the token has left.
  auto http = std::make_shared<AssignmentHttp>();
  http->refreshNames = "https://ck-or-2.game.invalid";
  GameSessionOptions options = manualOptions(http);
  options.replication.refreshLeadMs = std::int64_t{20} * 365 * 24 * 3600 * 1000;
  GameSession session = startGameSession(appToken(), std::move(options));
  CHECK(session.ok());
  for (int i = 0; i < 50 && http->refreshes == 0; ++i) session.connection->pump(10);
  CHECK_EQ(http->refreshes, 1);
  // The refresh went to the instance the client was on and named its realtime server.
  const graphql::HttpRequest& refresh = http->requests.back();
  CHECK_EQ(refresh.url, std::string("https://ck-or-1.game.invalid/graphql"));
  CHECK(refresh.body.find("\"ip4\":\"127.0.0.1\"") != std::string::npos);
  // Requests are on the address it answered, with the new token.
  CHECK_EQ(session.client->graphqlClient().endpoint(), std::string("https://ck-or-2.game.invalid/graphql"));
  CHECK_EQ(session.client->getToken(), std::string(64, 'b'));
  // The realtime session is not moved for it: the new token was authorized on the server
  // the connection is on, and an API instance's address is not the realtime server's.
  for (int i = 0; i < 5; ++i) session.connection->pump(5);
  CHECK_EQ(http->assignments, 1);
  CHECK_EQ(http->refreshes, 1);
  CHECK(session.connection->state() == replication::ConnState::Connected);
  CHECK_EQ(session.connection->assignmentSnapshot().ip4, std::string("127.0.0.1"));

  // refreshGameplayToken(): the connection is quiesced, the token installed, the address
  // used, and the reconnect's assignment is the first request at the new address.
  auto lifecycle = std::make_shared<AssignmentHttp>();
  lifecycle->refreshNames = "https://ck-or-2.game.invalid";
  GameSession second = startGameSession(appToken(), manualOptions(lifecycle));
  CHECK(second.ok());
  CHECK_EQ(lifecycle->requests.size(), std::size_t{1});
  const GameplayTokenRefreshResult rotated = second.client->refreshGameplayToken();
  CHECK(rotated.ok());
  CHECK(rotated.reconnected);
  CHECK_EQ(lifecycle->requests.size(), std::size_t{3});
  CHECK(lifecycle->requests.at(1).body.find("RefreshAppToken") != std::string::npos);
  CHECK_EQ(lifecycle->requests.at(1).url, std::string("https://ck-or-1.game.invalid/graphql"));
  CHECK(lifecycle->requests.at(2).body.find("ServerWithLeastClients") != std::string::npos);
  CHECK_EQ(lifecycle->requests.at(2).url, std::string("https://ck-or-2.game.invalid/graphql"));
  CHECK_EQ(bearer(lifecycle->requests.at(2)), "Bearer " + std::string(64, 'b'));
  CHECK_EQ(second.client->graphqlClient().endpoint(), std::string("https://ck-or-2.game.invalid/graphql"));
}

}  // namespace

int main() {
  testReplicationTokenOf();
  testGameClientConfig();
  testATokenWithOnlyTheGameApiNamesStillRoutes();
  testStartsFromTheToken();
  testRefusesWhatIsNotAnAppToken();
  testAssignmentRetriesAndFailures();
  testAnAnsweredRefusalIsNotAskedAgain();
  testAnUnansweredAssignmentRediscoversOnce();
  testAnAssignmentThatReachesTheCountAsksOnce();
  testAMovedClientsConnectionRediscoversThroughIt();
  testAConnectionsRefreshFollowsTheAddressAndKeepsItsServer();
  std::puts("game_session_test: ok");
  return 0;
}
