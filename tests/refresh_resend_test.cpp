// A token refresh whose answer never arrives is sent again (0.96.0, cks-minecraft-mod MC-38).
//
// Until Application API v2.95.0 the old token ended the moment the new one existed, so a
// refresh whose answer was lost could not be sent again, and the SDK sent every mutation
// once. From v2.95.0 the old token lives one more minute and a refresh sent with it answers
// the same new token. So PortalAPI::refresh sends a refresh again when no answer came
// (graphql::gotNoAnswer), with the token still held, to the endpoint of the first send,
// twice at most, 0.5 and then 2 seconds later. A refusal is an answer and is sent once.
// CrowdyJS's and CrowdyPy's refresh do the same, wait for wait.
//
// The blocking cases record their waits instead of sleeping. The async cases wait on the
// client's dispatcher, in real time, so the file takes about four seconds.
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "crowdy/client.hpp"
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
const std::string kOtherToken(64, 'c');

/// What one refreshAppToken request is answered with.
enum class Reply {
  Lost,        ///< a network failure: nothing came back
  TimedOut,    ///< the request timed out
  Gateway502,  ///< a gateway's page, no GraphQL errors
  Gateway503,
  Gateway504,
  NotGraphQL,  ///< a 200 whose body is not GraphQL
  Busy,        ///< the API's own PLATFORM_BUSY, a 503 that carries GraphQL errors
  Refused,     ///< UNAUTHENTICATED: the token is not valid any more
  Http500,     ///< a 500 with no GraphQL errors: an answer, and not a gateway's
  Ok,
};

class RefreshScript final : public graphql::IHttpTransport {
 public:
  struct Sent {
    std::string url;
    std::string authorization;
    bool refresh = false;
    bool bootstrap = false;
  };

  /// One entry for each refresh request, in order; past the end every refresh is Ok.
  std::vector<Reply> script;
  /// The origin gameClientBootstrap names (empty: none).
  std::string names;

  std::vector<Sent> sent() const {
    std::lock_guard lock(mutex_);
    return sent_;
  }
  std::vector<Sent> refreshes() const {
    std::vector<Sent> out;
    for (const Sent& s : sent()) {
      if (s.refresh) out.push_back(s);
    }
    return out;
  }
  int bootstraps() const {
    int n = 0;
    for (const Sent& s : sent()) n += s.bootstrap ? 1 : 0;
    return n;
  }

  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    return sendOutcome(request).response;
  }

  graphql::HttpOutcome sendOutcome(const graphql::HttpRequest& request) noexcept override {
    Sent call;
    call.url = request.url;
    call.refresh = request.body.find("RefreshAppToken") != std::string::npos;
    call.bootstrap = request.body.find("GameClientRediscover") != std::string::npos;
    for (const auto& [name, value] : request.headers) {
      if (name == "Authorization") call.authorization = value;
    }
    Reply reply = Reply::Ok;
    {
      std::lock_guard lock(mutex_);
      sent_.push_back(call);
      if (call.refresh && next_ < script.size()) reply = script[next_];
      if (call.refresh) ++next_;
    }
    if (call.bootstrap) {
      const std::string url = names.empty() ? std::string("null") : "\"" + names + "\"";
      return {Errc::Ok,
              {200, R"({"data":{"gameClientBootstrap":{"applicationApiUrl":)" + url +
                        R"(,"applicationApiWsUrl":null,"discoveryUrl":")" + kShared + R"("}}})"},
              {}};
    }
    if (!call.refresh) return {Errc::Ok, {200, R"({"data":{"ok":true}})"}, {}};
    switch (reply) {
      case Reply::Lost:
        return {Errc::SocketError, {}, "HTTP request failed: Connection reset by peer"};
      case Reply::TimedOut:
        return {Errc::Timeout, {}, "HTTP request timed out"};
      case Reply::Gateway502:
        return {Errc::Ok, {502, "<html>502 Bad Gateway</html>"}, {}};
      case Reply::Gateway503:
        return {Errc::Ok, {503, "Service Unavailable"}, {}};
      case Reply::Gateway504:
        return {Errc::Ok, {504, ""}, {}};
      case Reply::NotGraphQL:
        return {Errc::Ok, {200, "<html>sign in to the network</html>"}, {}};
      case Reply::Busy:
        return {Errc::Ok,
                {503,
                 R"({"errors":[{"message":"The platform is busy. Try again shortly.","extensions":{"code":"PLATFORM_BUSY","retryable":true,"blame":"PLATFORM","retryAfterMs":1300}}]})"},
                {}};
      case Reply::Refused:
        return {Errc::Ok,
                {200, R"({"errors":[{"message":"Invalid app token","extensions":{"code":"UNAUTHENTICATED"}}]})"},
                {}};
      case Reply::Http500:
        return {Errc::Ok, {500, "<html>500</html>"}, {}};
      case Reply::Ok:
        break;
    }
    return {Errc::Ok,
            {200, R"({"data":{"refreshAppToken":{"token":")" + kNewToken +
                      R"(","gameTokenId":"7","userId":"9","appId":")" + kApp +
                      R"(","expiresAt":"2099-01-01T00:00:00.000Z","applicationApiUrl":")" + kOne +
                      R"(","applicationApiWsUrl":null,"discoveryUrl":")" + kShared +
                      R"(","launchUrl":null,"runtimeGate":null,"authorizedServer":{"ip4":"127.0.0.1","clientPort":39001}}}})"},
            {}};
  }

 private:
  mutable std::mutex mutex_;
  std::vector<Sent> sent_;
  std::size_t next_ = 0;
};

struct Fixture {
  std::shared_ptr<RefreshScript> http = std::make_shared<RefreshScript>();
  std::unique_ptr<CrowdyClient> client;
  std::vector<std::int64_t> waits;

  explicit Fixture(std::vector<Reply> script, bool canRediscover = false) {
    http->script = std::move(script);
    ClientConfig config;
    config.httpUrl = kOne;
    config.transport = http;
    if (canRediscover) {
      config.discoveryUrl = kShared;
      config.appId = kApp;
    }
    client = std::make_unique<CrowdyClient>(std::move(config));
    client->setToken(kOldToken);
    client->portal().setResendWait([this](std::int64_t ms) { waits.push_back(ms); });
  }
};

/// The blocking refresh in either build: whether it answered a token, and which.
bool refreshed(CrowdyClient& client, std::string* token = nullptr, bool withServer = false,
               bool* networkError = nullptr) {
  domains::AppTokenResponse answer;
#ifndef CROWDY_NO_EXCEPTIONS
  try {
    answer = withServer ? client.portal().refresh("127.0.0.1", 39001) : client.portal().refresh();
  } catch (const graphql::CrowdyNetworkError&) {
    if (networkError) *networkError = true;
    return false;
  } catch (const graphql::CrowdyError&) {
    return false;
  }
#else
  (void)networkError;
  answer = withServer ? client.portal().refresh("127.0.0.1", 39001) : client.portal().refresh();
#endif
  if (token) *token = answer.token;
  return !answer.token.empty();
}

void testALostRefreshIsSentAgain() {
  // The answer to the first send is lost. Half a second later the same refresh is sent
  // again, with the token still held, and its answer is the new token.
  Fixture once({Reply::Lost, Reply::Ok});
  std::string token;
  CHECK(refreshed(*once.client, &token));
  CHECK_EQ(token, kNewToken);
  CHECK_EQ(once.client->getToken(), kNewToken);
  CHECK_EQ(once.waits.size(), std::size_t{1});
  CHECK_EQ(once.waits.at(0), std::int64_t{500});
  auto sends = once.http->refreshes();
  CHECK_EQ(sends.size(), std::size_t{2});
  for (const auto& send : sends) {
    CHECK_EQ(send.url, kOne + "/graphql");
    CHECK_EQ(send.authorization, "Bearer " + kOldToken);
  }

  // Lost twice: the second resend waits two seconds, and answers.
  Fixture twice({Reply::Lost, Reply::Lost, Reply::Ok});
  CHECK(refreshed(*twice.client, &token, /*withServer=*/true));
  CHECK_EQ(twice.client->getToken(), kNewToken);
  CHECK_EQ(twice.waits.size(), std::size_t{2});
  CHECK_EQ(twice.waits.at(0), std::int64_t{500});
  CHECK_EQ(twice.waits.at(1), std::int64_t{2000});
  CHECK_EQ(twice.http->refreshes().size(), std::size_t{3});
  CHECK_EQ(domains::kAppTokenRefreshResendWaitsMs.size(), std::size_t{2});

  // Lost three times: two resends at most, then the last failure, as the same call always
  // reported one. The token held is unchanged, so the caller may refresh again.
  Fixture never({Reply::Lost, Reply::Lost, Reply::Lost, Reply::Ok});
  bool networkError = false;
  CHECK(!refreshed(*never.client, nullptr, false, &networkError));
#ifndef CROWDY_NO_EXCEPTIONS
  CHECK(networkError);
#endif
  CHECK_EQ(never.waits.size(), std::size_t{2});
  CHECK_EQ(never.http->refreshes().size(), std::size_t{3});
  CHECK_EQ(never.client->getToken(), kOldToken);
  CHECK(refreshed(*never.client, &token));
  CHECK_EQ(never.client->getToken(), kNewToken);
}

void testEveryKindOfNoAnswerIsSentAgain() {
  for (const Reply none : {Reply::Lost, Reply::TimedOut, Reply::Gateway502, Reply::Gateway503,
                           Reply::Gateway504, Reply::NotGraphQL}) {
    Fixture f({none, Reply::Ok});
    CHECK(refreshed(*f.client));
    CHECK_EQ(f.http->refreshes().size(), std::size_t{2});
    CHECK_EQ(f.waits.size(), std::size_t{1});
    CHECK_EQ(f.client->getToken(), kNewToken);
  }
}

void testAnAnswerIsNeverSentAgain() {
  // The API's busy answer (a 503 with GraphQL errors), a refusal, and a status that is not
  // a gateway's: each is an answer. Sending again would only repeat it, and for the busy
  // answer it would come back before the wait the API named.
  for (const Reply answered : {Reply::Busy, Reply::Refused, Reply::Http500}) {
    Fixture f({answered, Reply::Ok});
    CHECK(!refreshed(*f.client));
    CHECK_EQ(f.http->refreshes().size(), std::size_t{1});
    CHECK(f.waits.empty());
    CHECK_EQ(f.client->getToken(), kOldToken);
  }
  // A lost send and then a refusal: the refusal ends it.
  Fixture f({Reply::Lost, Reply::Refused, Reply::Ok});
  CHECK(!refreshed(*f.client));
  CHECK_EQ(f.http->refreshes().size(), std::size_t{2});
  CHECK_EQ(f.waits.size(), std::size_t{1});
}

void testNothingIsSentAgainForAnotherToken() {
  // The token this client holds changes during the wait (a sign-out and another sign-in).
  // The resend would refresh a token this call was never about: it is not made.
  Fixture f({Reply::Lost, Reply::Ok});
  f.client->portal().setResendWait([&](std::int64_t) { f.client->setToken(kOtherToken); });
  CHECK(!refreshed(*f.client));
  CHECK_EQ(f.http->refreshes().size(), std::size_t{1});
  CHECK_EQ(f.client->getToken(), kOtherToken);
}

void testEverySendGoesWhereTheFirstWent() {
  // The client's endpoint moves during the wait. The resend carries the token the first
  // send carried, so it goes where the first send went.
  Fixture f({Reply::Lost, Reply::Ok});
  f.client->portal().setResendWait(
      [&](std::int64_t) { CHECK(f.client->graphqlClient().setEndpoint(kTwo + "/graphql")); });
  CHECK(refreshed(*f.client));
  const auto sends = f.http->refreshes();
  CHECK_EQ(sends.size(), std::size_t{2});
  CHECK_EQ(sends.at(0).url, kOne + "/graphql");
  CHECK_EQ(sends.at(1).url, kOne + "/graphql");
  // Its answer names the first instance, which the client is no longer on: the client
  // follows the address the refresh answered, as after any refresh.
  CHECK_EQ(f.client->graphqlClient().endpoint(), kOne + "/graphql");

  // Three lost sends are three requests in a row with no answer: the request path asks the
  // shared origin where to go, once, after the third. The refresh still reports its
  // failure, and the next one goes to the address the client moved to.
  Fixture moving({Reply::Lost, Reply::Lost, Reply::Lost, Reply::Ok}, /*canRediscover=*/true);
  moving.http->names = kTwo;
  CHECK(!refreshed(*moving.client));
  auto lost = moving.http->refreshes();
  CHECK_EQ(lost.size(), std::size_t{3});
  for (const auto& send : lost) CHECK_EQ(send.url, kOne + "/graphql");
  CHECK_EQ(moving.http->bootstraps(), 1);
  CHECK_EQ(moving.client->graphqlClient().endpoint(), kTwo + "/graphql");
  CHECK(refreshed(*moving.client));
  CHECK_EQ(moving.http->refreshes().back().url, kTwo + "/graphql");
  CHECK_EQ(moving.client->getToken(), kNewToken);
}

void testTheLifecycleRefreshIsSentAgainToo() {
  // refreshGameplayToken() refreshes with install=false and installs the token itself.
  Fixture f({Reply::Lost, Reply::Ok});
  const GameplayTokenRefreshResult result = f.client->refreshGameplayToken();
  CHECK(result.ok());
  CHECK_EQ(f.http->refreshes().size(), std::size_t{2});
  CHECK_EQ(f.client->getToken(), kNewToken);
}

/// poll() until `done`, for at most `limitMs`; the milliseconds it took.
template <typename Done>
std::int64_t pollUntil(CrowdyClient& client, Done done, std::int64_t limitMs = 6000) {
  const auto began = std::chrono::steady_clock::now();
  for (;;) {
    client.poll();
    const auto spent = std::chrono::duration_cast<std::chrono::milliseconds>(
                           std::chrono::steady_clock::now() - began)
                           .count();
    if (done() || spent >= limitMs) return spent;
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
}

void testTheAsyncRefreshWaitsOnTheDispatcher() {
  // Lost, then answered. The first poll() delivers nothing: the refresh is waiting to be
  // sent again. No thread is held for the wait; a later poll() sends it.
  Fixture f({Reply::Lost, Reply::Ok});
  bool delivered = false;
  std::string token;
  f.client->portal().refreshAsync([&](graphql::GraphQLOutcome out, domains::AppTokenResponse answer) {
    delivered = true;
    CHECK(out.ok());
    token = answer.token;
  });
  f.client->poll();
  CHECK(!delivered);
  CHECK_EQ(f.http->refreshes().size(), std::size_t{1});
  const std::int64_t took = pollUntil(*f.client, [&] { return delivered; });
  CHECK(delivered);
  CHECK(took >= 450);  // half a second, less what the first poll() took
  CHECK(took < 5000);
  CHECK_EQ(token, kNewToken);
  CHECK_EQ(f.client->getToken(), kNewToken);
  const auto sends = f.http->refreshes();
  CHECK_EQ(sends.size(), std::size_t{2});
  CHECK_EQ(sends.at(1).url, kOne + "/graphql");
  CHECK_EQ(sends.at(1).authorization, "Bearer " + kOldToken);

  // The token changes during the wait: no resend, and the caller gets the failure that
  // started it.
  Fixture changed({Reply::Lost, Reply::Ok});
  bool failed = false;
  changed.client->portal().refreshAsync(
      "127.0.0.1", 39001, [&](graphql::GraphQLOutcome out, domains::AppTokenResponse answer) {
        failed = !out.ok() && answer.token.empty() && out.kind == graphql::GraphQLErrorKind::Network;
      });
  changed.client->poll();
  changed.client->setToken(kOtherToken);
  (void)pollUntil(*changed.client, [&] { return failed; });
  CHECK(failed);
  CHECK_EQ(changed.http->refreshes().size(), std::size_t{1});
  CHECK_EQ(changed.client->getToken(), kOtherToken);

  // An answered refusal is delivered by the first poll().
  Fixture busy({Reply::Busy, Reply::Ok});
  bool refused = false;
  busy.client->portal().refreshAsync([&](graphql::GraphQLOutcome out, domains::AppTokenResponse) {
    refused = out.kind == graphql::GraphQLErrorKind::GraphQL;
  });
  busy.client->poll();
  CHECK(refused);
  CHECK_EQ(busy.http->refreshes().size(), std::size_t{1});

  // Lost three times: two resends, 0.5 and 2 seconds apart, then the failure.
  Fixture never({Reply::Lost, Reply::Lost, Reply::Lost, Reply::Ok});
  bool gaveUp = false;
  never.client->refreshGameplayTokenAsync([&](GameplayTokenRefreshResult result) {
    gaveUp = !result.ok() && result.stage == GameplayTokenRefreshStage::Refresh;
  });
  const std::int64_t waited = pollUntil(*never.client, [&] { return gaveUp; });
  CHECK(gaveUp);
  CHECK(waited >= 2400);
  CHECK_EQ(never.http->refreshes().size(), std::size_t{3});
  CHECK_EQ(never.client->getToken(), kOldToken);
}

void testWithoutADispatcherTheAsyncFormDoesNotWait() {
  // A PortalAPI over a bare GraphQLClient with no Dispatcher has nowhere to wait without
  // holding the thread that delivered the failure: the async form reports the first one.
  // The blocking form sends again as everywhere.
  auto http = std::make_shared<RefreshScript>();
  http->script = {Reply::Lost, Reply::Lost, Reply::Ok};
  auto auth = std::make_shared<graphql::AuthState>();
  auth->setToken(kOldToken);
  auto gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{kOne + "/graphql", 1000}, http, auth);
  domains::PortalAPI portal(gql, auth, core::unavailableCrypto());
  bool failed = false;
  portal.refreshAsync([&](graphql::GraphQLOutcome out, domains::AppTokenResponse) { failed = !out.ok(); });
  CHECK(failed);
  CHECK_EQ(http->refreshes().size(), std::size_t{1});
  std::vector<std::int64_t> waits;
  portal.setResendWait([&](std::int64_t ms) { waits.push_back(ms); });
  CHECK_EQ(portal.refresh().token, kNewToken);
  CHECK_EQ(waits.size(), std::size_t{1});
  CHECK_EQ(http->refreshes().size(), std::size_t{3});
}

void testAnAsyncRefreshTellsItsCallerWhileThereIsOne() {
  // The security review of 0.96.0: an async refresh that could not go on ended with no
  // callback. While the PortalAPI is alive the caller is told, once.
  //
  // The Dispatcher is taken off the client while the refresh waits to be sent again:
  // there is nowhere left to wait, and the caller gets the failure that began the wait.
  auto http = std::make_shared<RefreshScript>();
  http->script = {Reply::Lost, Reply::Ok};
  auto auth = std::make_shared<graphql::AuthState>();
  auth->setToken(kOldToken);
  auto gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{kOne + "/graphql", 1000}, http, auth);
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  gql->setDispatcher(dispatcher);
  {
    domains::PortalAPI portal(gql, auth, core::unavailableCrypto());
    int calls = 0;
    bool failed = false;
    portal.refreshAsync([&](graphql::GraphQLOutcome out, domains::AppTokenResponse answer) {
      ++calls;
      failed = !out.ok() && out.kind == graphql::GraphQLErrorKind::Network && answer.token.empty();
    });
    dispatcher->drain();  // the lost send is delivered, and the wait begins
    CHECK_EQ(calls, 0);
    CHECK_EQ(http->refreshes().size(), std::size_t{1});
    gql->setDispatcher(nullptr);
    dispatcher->drain();  // the wait finds no Dispatcher on the client
    CHECK_EQ(calls, 1);
    CHECK(failed);
    dispatcher->drain();
    CHECK_EQ(calls, 1);
    CHECK_EQ(http->refreshes().size(), std::size_t{1});
    CHECK_EQ(auth->token(), kOldToken);
    gql->setDispatcher(dispatcher);
  }

  // Once the PortalAPI is gone the callback does not run, on purpose: what it captured is
  // the caller's, and most often went with the client. Nothing is sent again either.
  http->script = {Reply::Lost, Reply::Lost, Reply::Ok};
  const std::size_t before = http->refreshes().size();
  int late = 0;
  {
    auto portal = std::make_unique<domains::PortalAPI>(gql, auth, core::unavailableCrypto());
    portal->refreshAsync([&](graphql::GraphQLOutcome, domains::AppTokenResponse) { ++late; });
    dispatcher->drain();
    CHECK_EQ(late, 0);
    portal.reset();
  }
  const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(700);
  while (std::chrono::steady_clock::now() < until) {
    dispatcher->drain();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
  }
  CHECK_EQ(late, 0);
  CHECK_EQ(http->refreshes().size(), before + 1);

  // The same with a whole client destroyed while its refresh waits: no callback, no send,
  // and nothing of the SDK's is touched afterwards (the sanitizer builds run this).
  Fixture gone({Reply::Lost, Reply::Ok});
  auto transport = gone.http;
  int told = 0;
  gone.client->portal().refreshAsync([&](graphql::GraphQLOutcome, domains::AppTokenResponse) { ++told; });
  gone.client->poll();
  CHECK_EQ(told, 0);
  gone.client.reset();
  std::this_thread::sleep_for(std::chrono::milliseconds(600));
  CHECK_EQ(told, 0);
  CHECK_EQ(transport->refreshes().size(), std::size_t{1});
}

}  // namespace

int main() {
  testALostRefreshIsSentAgain();
  testEveryKindOfNoAnswerIsSentAgain();
  testAnAnswerIsNeverSentAgain();
  testNothingIsSentAgainForAnotherToken();
  testEverySendGoesWhereTheFirstWent();
  testTheLifecycleRefreshIsSentAgainToo();
  testTheAsyncRefreshWaitsOnTheDispatcher();
  testWithoutADispatcherTheAsyncFormDoesNotWait();
  testAnAsyncRefreshTellsItsCallerWhileThereIsOne();
  std::puts("refresh_resend_test OK");
  return 0;
}
