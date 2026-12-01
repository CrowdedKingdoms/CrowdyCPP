#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "crowdy/graphql/dispatcher.hpp"
#include "crowdy/domains/types.hpp"
#include "crowdy/graphql/errors.hpp"
#include "crowdy/graphql/graphql_client.hpp"
#include "crowdy/graphql/http.hpp"
#include "crowdy/graphql/json.hpp"
#include "test_util.hpp"

#if !defined(_WIN32)
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace crowdy;
using namespace crowdy::graphql;

namespace {

// A synchronous transport that returns a canned response, or throws.
class FakeSyncTransport final : public IHttpTransport {
 public:
  HttpResponse response;
#ifndef CROWDY_NO_EXCEPTIONS
  bool throwTimeout = false;
  bool throwNetwork = false;
#else
  Status failure;
#endif

  HttpResponse send(const HttpRequest&) override {
#ifndef CROWDY_NO_EXCEPTIONS
    if (throwTimeout) throw CrowdyTimeoutError("timed out");
    if (throwNetwork) throw CrowdyNetworkError("connection refused");
#endif
    return response;
  }

#ifdef CROWDY_NO_EXCEPTIONS
  HttpOutcome sendOutcome(const HttpRequest&) noexcept override {
    if (!failure.ok()) return {failure, {}, "injected transport failure"};
    return {Errc::Ok, response, {}};
  }
#endif
};

class SlowSyncTransport final : public IHttpTransport {
 public:
  HttpResponse send(const HttpRequest&) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    return {200, R"({"data":{"ok":true}})"};
  }
};

// An async transport that either calls back immediately or holds the callback
// until fire() is called (to test deferred delivery through the dispatcher).
class FakeAsyncTransport final : public IAsyncHttpTransport {
 public:
  HttpOutcome outcome;
  bool defer = false;
  std::function<void(HttpOutcome)> saved;
#ifndef CROWDY_NO_EXCEPTIONS
  bool retainThenThrow = false;
#endif

  void sendAsync(const HttpRequest&, std::function<void(HttpOutcome)> cb) override {
#ifndef CROWDY_NO_EXCEPTIONS
    if (retainThenThrow) {
      saved = cb;
      throw CrowdyNetworkError("async start failed");
    }
#endif
    if (defer) {
      saved = std::move(cb);
    } else {
      cb(outcome);
    }
  }

  void fire() { saved(outcome); }
};

class UrlRecordingTransport final : public IHttpTransport {
 public:
  std::vector<std::string> urls;
  HttpResponse response{200, R"({"data":{"v":"ok"}})"};

  HttpResponse send(const HttpRequest& request) override {
    urls.push_back(request.url);
    return response;
  }

#ifdef CROWDY_NO_EXCEPTIONS
  HttpOutcome sendOutcome(const HttpRequest& request) noexcept override {
    urls.push_back(request.url);
    return {Errc::Ok, response, {}};
  }
#endif
};

std::shared_ptr<GraphQLClient> makeClient(std::shared_ptr<IHttpTransport> sync) {
  return std::make_shared<GraphQLClient>(GraphQLClientConfig{"http://test/graphql", 1000},
                                         std::move(sync), std::make_shared<AuthState>());
}

HttpOutcome httpOk(int status, std::string body) {
  HttpOutcome o;
  o.status = Errc::Ok;
  o.response = HttpResponse{status, std::move(body)};
  return o;
}

void testAsyncSuccess() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome = httpOk(200, R"({"data":{"foo":{"x":7}}})");
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  GraphQLOutcome got;
  bool called = false;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) {
    got = std::move(out);
    called = true;
  });

  CHECK(called);
  CHECK(got.ok());
  CHECK_EQ(got.data["foo"]["x"].asInt64(), 7);
}

void testAsyncGraphqlErrors() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome = httpOk(200, R"({"errors":[{"message":"nope","extensions":{"code":"FORBIDDEN"}}]})");
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });

  CHECK(!got.ok());
  CHECK(got.kind == GraphQLErrorKind::GraphQL);
  CHECK_EQ(got.errors.size(), std::size_t{1});
  CHECK(got.errors[0].code == "FORBIDDEN");
  CHECK(got.errors[0].message == "nope");
}

// The server carries the wait for a rate-limit refusal in extensions.
// A client that can classify the refusal but not time it has to guess.
void testRetryAfterMsIsReadFromExtensions() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome = httpOk(200,
                          R"({"errors":[{"message":"Too many calls","extensions":)"
                          R"({"code":"RATE_LIMITED","blame":"BUDGET","retryAfterMs":4200,"cause":"watchdog_timeout"}}]})");
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });

  CHECK_EQ(got.errors.size(), std::size_t{1});
  CHECK(got.errors[0].code == "RATE_LIMITED");
  CHECK(got.errors[0].blame == "BUDGET");
  CHECK(got.errors[0].retryAfterMs.has_value());
  CHECK_EQ(*got.errors[0].retryAfterMs, std::int64_t{4200});
  CHECK(got.errors[0].cause == "watchdog_timeout");
}

// "Retry immediately" and "the server said nothing" are different instructions,
// so a zero must not be reachable by an absent key. This is the whole reason the
// field is optional rather than an int defaulting to 0.
void testRetryAfterMsDistinguishesZeroFromAbsent() {
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  auto async = std::make_shared<FakeAsyncTransport>();
  client->setAsyncTransport(async);

  auto errorFor = [&](const char* body) {
    async->outcome = httpOk(200, body);
    GraphQLOutcome got;
    client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });
    CHECK_EQ(got.errors.size(), std::size_t{1});
    return got.errors[0];
  };

  const GraphQLErrorDetail absent =
      errorFor(R"({"errors":[{"message":"nope","extensions":{"code":"FORBIDDEN"}}]})");
  CHECK(!absent.retryAfterMs.has_value());

  const GraphQLErrorDetail zero = errorFor(
      R"({"errors":[{"message":"now","extensions":{"code":"RATE_LIMITED","retryAfterMs":0}}]})");
  CHECK(zero.retryAfterMs.has_value());
  CHECK_EQ(*zero.retryAfterMs, std::int64_t{0});

  // A non-numeric value is the server saying nothing intelligible, which is
  // nearer to absent than to zero.
  const GraphQLErrorDetail wrongType = errorFor(
      R"({"errors":[{"message":"?","extensions":{"code":"RATE_LIMITED","retryAfterMs":"soon"}}]})");
  CHECK(!wrongType.retryAfterMs.has_value());
}

// ck-api's access, actor and pause refusals carry their detail in extensions.
void testRefusalReaders() {
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  auto async = std::make_shared<FakeAsyncTransport>();
  client->setAsyncTransport(async);
  auto errorsFor = [&](const char* body) {
    async->outcome = httpOk(200, body);
    GraphQLOutcome got;
    client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });
    return got.errors;
  };

  auto taken = errorsFor(
      R"({"errors":[{"message":"taken","extensions":{"code":"ACTOR_EXISTS","ownedByCaller":true}}]})");
  CHECK(actorExistsOf(taken).has_value());
  CHECK(actorExistsOf(taken)->ownedByCaller == std::optional<bool>(true));
  CHECK(!accessRefusalOf(taken).has_value());
  auto unsaid = errorsFor(R"({"errors":[{"message":"taken","extensions":{"code":"ACTOR_EXISTS"}}]})");
  CHECK(!actorExistsOf(unsaid)->ownedByCaller.has_value());

  auto suspended = errorsFor(
      R"({"errors":[{"message":"x","extensions":{"code":"FORBIDDEN"}},)"
      R"({"message":"suspended","extensions":{"code":"ACCESS_SUSPENDED","suspendedUntil":"2026-11-01T00:00:00.000Z"}}]})");
  auto refusal = accessRefusalOf(suspended);
  CHECK(refusal.has_value());
  CHECK(refusal->code == "ACCESS_SUSPENDED");
  CHECK(refusal->suspendedUntil == "2026-11-01T00:00:00.000Z");
  for (const char* code : {"ACCESS_REVOKED", "ACCESS_NOT_GRANTED"}) {
    const std::string body = std::string(R"({"errors":[{"message":"no","extensions":{"code":")") +
                             code + R"("}}]})";
    auto r = accessRefusalOf(errorsFor(body.c_str()));
    CHECK(r.has_value() && r->code == code && r->suspendedUntil.empty());
  }

  auto paused = errorsFor(
      R"({"errors":[{"message":"paused","extensions":{"code":"APP_PAUSED","reason":"BUDGET_EXHAUSTED"}}]})");
  CHECK(appPausedOf(paused).has_value());
  CHECK(appPausedOf(paused)->reason == "BUDGET_EXHAUSTED");
  CHECK(!appPausedOf(taken).has_value());

  CHECK(!domains::isAppPaused(std::nullopt));
  domains::AppRuntimeGate gate;
  gate.status = "ACTIVE";
  CHECK(!domains::isAppPaused(gate));
  gate.status = "GRACE";
  CHECK(domains::isAppPaused(gate));
  auto token = domains::AppTokenResponse::fromJson(Json::parse(
      R"({"token":"t","gameTokenId":"1","appId":"7","runtimeGate":{"status":"SUSPENDED","reason":null}})"));
  CHECK(token.runtimeGate.has_value() && token.runtimeGate->status == "SUSPENDED");
  CHECK(token.runtimeGate->reason.isNull());
  CHECK(domains::isAppPaused(token.runtimeGate));
  CHECK(!domains::AppTokenResponse::fromJson(Json::parse(R"({"token":"t"})")).runtimeGate);
}

// The account block and the channel / team ban refusals (HTTP 403).
void testBlockAndBanReaders() {
  CHECK(kAccountBlockedCode == "ACCOUNT_BLOCKED");
  CHECK(kGroupMemberBannedCode == "GROUP_MEMBER_BANNED");
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  auto async = std::make_shared<FakeAsyncTransport>();
  client->setAsyncTransport(async);
  auto errorsFor = [&](const char* body) {
    async->outcome = httpOk(403, body);
    GraphQLOutcome got;
    client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });
    return got.errors;
  };

  const char* timedBlock =
      R"({"errors":[{"message":"blocked","extensions":{"code":"ACCOUNT_BLOCKED","blockedUntil":"2026-10-20T00:00:00.000Z"}}]})";
  auto timed = errorsFor(timedBlock);
  CHECK(accountBlockedOf(timed).has_value());
  CHECK(accountBlockedOf(timed)->blockedUntil == "2026-10-20T00:00:00.000Z");
  CHECK(!accessRefusalOf(timed).has_value());
  auto lasting = errorsFor(R"({"errors":[{"message":"blocked","extensions":{"code":"ACCOUNT_BLOCKED"}}]})");
  CHECK(accountBlockedOf(lasting).has_value() && accountBlockedOf(lasting)->blockedUntil.empty());
  CHECK(!accountBlockedOf(errorsFor(R"({"errors":[{"message":"no","extensions":{"code":"FORBIDDEN"}}]})")));

  auto banned = errorsFor(R"({"errors":[{"message":"banned","extensions":{"code":"GROUP_MEMBER_BANNED"}}]})");
  CHECK(groupMemberBannedOf(banned));
  CHECK(!accountBlockedOf(banned).has_value());
  CHECK(!groupMemberBannedOf(errorsFor(R"({"errors":[{"message":"s","extensions":{"code":"ACCESS_SUSPENDED"}}]})")));

  auto full = errorsFor(
      R"({"errors":[{"message":"full","extensions":{"code":"GROUP_LIMIT_REACHED","limit":"maxMembers","max":50}}]})");
  CHECK(groupLimitReachedOf(full).has_value());
  CHECK(groupLimitReachedOf(full)->limit == "maxMembers");
  CHECK(groupLimitReachedOf(full)->cap == std::optional<std::int64_t>(50));
  auto unsaid = errorsFor(R"({"errors":[{"message":"full","extensions":{"code":"GROUP_LIMIT_REACHED"}}]})");
  CHECK(groupLimitReachedOf(unsaid).has_value() && groupLimitReachedOf(unsaid)->limit.empty() &&
        !groupLimitReachedOf(unsaid)->cap.has_value());
  CHECK(!groupLimitReachedOf(banned).has_value());

  auto apps = errorsFor(
      R"({"errors":[{"message":"cap","extensions":{"code":"APP_LIMIT_REACHED","limit":"apps","max":10}}]})");
  CHECK(appLimitReachedOf(apps).has_value());
  CHECK(appLimitReachedOf(apps)->limit == "apps");
  CHECK(appLimitReachedOf(apps)->cap == std::optional<std::int64_t>(10));
  CHECK(!groupLimitReachedOf(apps).has_value());
  CHECK(!appLimitReachedOf(full).has_value());

#ifndef CROWDY_NO_EXCEPTIONS
  // A blocking call's error carries the same errors.
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->response = HttpResponse{403, timedBlock};
  bool threw = false;
  try {
    makeClient(sync)->request("query");
  } catch (const CrowdyGraphQLError& e) {
    threw = true;
    CHECK(e.code() == "ACCOUNT_BLOCKED");
    auto blocked = accountBlockedOf(e.errors());
    CHECK(blocked.has_value() && blocked->blockedUntil == "2026-10-20T00:00:00.000Z");
  }
  CHECK(threw);
#endif
}

void testManagedPlayerReaders() {
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  auto async = std::make_shared<FakeAsyncTransport>();
  client->setAsyncTransport(async);
  auto errorsFor = [&](const char* body) {
    async->outcome = httpOk(200, body);
    GraphQLOutcome got;
    client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });
    return got.errors;
  };
  auto replayed = errorsFor(
      R"({"errors":[{"message":"rejected","extensions":{"code":"ASSERTION_REJECTED","reason":"replayed"}}]})");
  CHECK(assertionRejectedOf(replayed).has_value());
  CHECK(assertionRejectedOf(replayed)->reason == "replayed");
  CHECK(!managedPlayerNotAllowedOf(replayed));
  auto noWallet = errorsFor(
      R"({"errors":[{"message":"no wallet","extensions":{"code":"MANAGED_PLAYER_NOT_ALLOWED"}}]})");
  CHECK(managedPlayerNotAllowedOf(noWallet));
  CHECK(!assertionRejectedOf(noWallet).has_value());
  CHECK(!orgLegalAcceptanceRequiredOf(noWallet));
  auto notAccepted = errorsFor(
      R"({"errors":[{"message":"Organization 7 has not accepted the current Org-Managed Players Addendum","extensions":{"code":"ORG_LEGAL_ACCEPTANCE_REQUIRED"}}]})");
  CHECK(orgLegalAcceptanceRequiredOf(notAccepted));
  CHECK(!managedPlayerNotAllowedOf(notAccepted));
  auto playerTerms = errorsFor(
      R"({"errors":[{"message":"accept the terms","extensions":{"code":"LEGAL_ACCEPTANCE_REQUIRED"}}]})");
  CHECK(!orgLegalAcceptanceRequiredOf(playerTerms));
}

void testAsyncHttpError() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome = httpOk(500, "internal error, not json");
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });

  CHECK(!got.ok());
  CHECK(got.kind == GraphQLErrorKind::Http);
  CHECK_EQ(got.httpStatus, 500);
}

void testAsyncProtocolError() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome = httpOk(200, "this is not json");
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });

  CHECK(!got.ok());
  CHECK(got.kind == GraphQLErrorKind::Protocol);
}

void testAsyncTransportFailure() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome.status = Errc::Timeout;
  async->outcome.errorMessage = "timed out";
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });

  CHECK(!got.ok());
  CHECK(got.kind == GraphQLErrorKind::Timeout);
  CHECK(got.errorMessage == "timed out");
}

// The pump: a completion is not delivered until drain() runs on the poll thread.
void testDispatcherDefersDelivery() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->defer = true;
  async->outcome = httpOk(200, R"({"data":{"ok":true}})");
  auto dispatcher = std::make_shared<Dispatcher>();
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);
  client->setDispatcher(dispatcher);

  bool called = false;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome) { called = true; });
  CHECK(!called);  // request started, transport has not completed

  async->fire();
  CHECK(!called);  // transport completed, but delivery is queued on the dispatcher

  const std::size_t ran = dispatcher->drain();
  CHECK(called);
  CHECK_EQ(ran, std::size_t{1});
}

// With no async transport, requestAsync falls back to the sync transport inline.
void testInlineFallback() {
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->response = HttpResponse{200, R"({"data":{"n":42}})"};
  auto client = makeClient(sync);

  GraphQLOutcome got;
  bool called = false;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) {
    got = std::move(out);
    called = true;
  });

  CHECK(called);
  CHECK(got.ok());
  CHECK_EQ(got.data["n"].asInt64(), 42);
}

void testThreadedAdapterStartsWithoutBlockingCaller() {
  auto threaded =
      makeThreadedAsyncTransport(std::make_shared<SlowSyncTransport>());
  std::atomic<bool> called{false};
  HttpOutcome outcome;
  const auto started = std::chrono::steady_clock::now();
  threaded->sendAsync({}, [&](HttpOutcome value) {
    outcome = std::move(value);
    called.store(true, std::memory_order_release);
  });
  const auto elapsed = std::chrono::steady_clock::now() - started;
  CHECK(elapsed < std::chrono::milliseconds(50));
  for (int attempt = 0;
       attempt < 200 &&
       !called.load(std::memory_order_acquire);
       ++attempt) {
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  CHECK(called.load(std::memory_order_acquire));
  CHECK(outcome.status.ok());
  CHECK_EQ(outcome.response.status, 200);
}

#ifndef CROWDY_NO_EXCEPTIONS
void testInlineFallbackTransportThrow() {
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->throwTimeout = true;
  auto client = makeClient(sync);

  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { got = std::move(out); });

  CHECK(!got.ok());
  CHECK(got.kind == GraphQLErrorKind::Timeout);
}

void testAsyncStartThrowDeliversOnce() {
  auto async = std::make_shared<FakeAsyncTransport>();
  async->retainThenThrow = true;
  auto client = makeClient(std::make_shared<FakeSyncTransport>());
  client->setAsyncTransport(async);

  int calls = 0;
  GraphQLOutcome got;
  client->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) {
    ++calls;
    got = std::move(out);
  });
  CHECK_EQ(calls, 1);
  CHECK(!got.ok());
  CHECK(got.kind == GraphQLErrorKind::Network);

  async->outcome = httpOk(200, R"({"data":{"late":true}})");
  async->fire();
  CHECK_EQ(calls, 1);
}
#endif

// The blocking request() still works and still throws, derived from the same
// logic as the async path.
// setEndpoint's RETURN VALUE is load-bearing, not a convenience: the
// datacenter-redirect retry only retries when the endpoint actually moved.
// If a no-op move reported success, a server that redirects to the URL the
// client is already on would produce an endless retry against itself.
void testSetEndpointReportsWhetherItMoved() {
  auto transport = std::make_shared<UrlRecordingTransport>();
  auto client = makeClient(transport);
  CHECK_EQ(client->endpoint(), "http://test/graphql");

  CHECK(!client->setEndpoint(""));
  CHECK(!client->setEndpoint("http://test/graphql"));
  CHECK_EQ(client->endpoint(), "http://test/graphql");

  CHECK(client->setEndpoint("http://moved/graphql"));
  CHECK_EQ(client->endpoint(), "http://moved/graphql");

  (void)client->request("query");
  CHECK_EQ(transport->urls.size(), std::size_t{1});
  CHECK_EQ(transport->urls[0], "http://moved/graphql");
}

void testSyncRequestReturnsData() {
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->response = HttpResponse{200, R"({"data":{"v":"hello"}})"};
  auto client = makeClient(sync);

  Json data = client->request("query");
  CHECK(data["v"].asString() == "hello");
}

#ifndef CROWDY_NO_EXCEPTIONS
void testSyncRequestThrowsGraphql() {
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->response = HttpResponse{200, R"({"errors":[{"message":"denied","extensions":{"code":"UNAUTHENTICATED"}}]})"};
  auto client = makeClient(sync);

  bool threw = false;
  try {
    client->request("query");
  } catch (const CrowdyGraphQLError& e) {
    threw = true;
    CHECK(e.code() == "UNAUTHENTICATED");
  }
  CHECK(threw);
}
#else
void testSyncRequestReturnsInvalidOnFailure() {
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->response = HttpResponse{
      200,
      R"({"errors":[{"message":"denied","extensions":{"code":"UNAUTHENTICATED"}}]})"};
  auto client = makeClient(sync);
  CHECK(!client->request("query").ok());
  sync->response = HttpResponse{503, "unavailable"};
  CHECK(!client->request("query").ok());
  sync->failure = Errc::Timeout;
  CHECK(!client->request("query").ok());
}
#endif

#if defined(CROWDY_NO_EXCEPTIONS) && defined(CROWDY_TEST_WITH_CURL)
void testDefaultCurlFailureReturnsInvalidJson() {
  auto client = std::make_shared<GraphQLClient>(
      GraphQLClientConfig{"http://127.0.0.1:1/graphql", 250},
      makeCurlTransport(), std::make_shared<AuthState>());
  CHECK(!client->request("query Unreachable { unreachable }").ok());

  GraphQLOutcome asyncOutcome;
  client->requestAsync(
      "query Unreachable { unreachable }", JVal(), {},
      [&](GraphQLOutcome outcome) { asyncOutcome = std::move(outcome); });
  CHECK(!asyncOutcome.ok());
  CHECK(asyncOutcome.kind == GraphQLErrorKind::Network ||
        asyncOutcome.kind == GraphQLErrorKind::Timeout);
}
#endif

#ifndef CROWDY_NO_EXCEPTIONS
void testSyncRequestThrowsHttp() {
  auto sync = std::make_shared<FakeSyncTransport>();
  sync->response = HttpResponse{503, "unavailable"};
  auto client = makeClient(sync);

  bool threw = false;
  try {
    client->request("query");
  } catch (const CrowdyHttpError& e) {
    threw = true;
    CHECK_EQ(e.status(), 503);
  }
  CHECK(threw);
}
#endif

// 0.85.0: a response past the client's maxResponseBytes is refused before it is parsed, whether
// the transport honors HttpRequest::maxResponseBytes (and reports ResponseTooLarge) or not.
class CapturingTransport final : public IHttpTransport {
 public:
  std::size_t seenMax = 0;
  HttpResponse response{200, R"({"data":{"v":"ok"}})"};
  HttpResponse send(const HttpRequest& request) override {
    seenMax = request.maxResponseBytes;
    return response;
  }
#ifdef CROWDY_NO_EXCEPTIONS
  HttpOutcome sendOutcome(const HttpRequest& request) noexcept override {
    seenMax = request.maxResponseBytes;
    return {Errc::Ok, response, {}};
  }
#endif
};

void testAnOversizedResponseIsRefusedUnparsed() {
  const std::string body = R"({"data":{"v":")" + std::string(100, 'x') + R"("}})";
  GraphQLOutcome direct = interpretResponse(200, body, 64);
  CHECK(!direct.ok());
  CHECK(direct.status.code == Errc::ResponseTooLarge);
  CHECK(direct.kind == GraphQLErrorKind::Protocol);
  CHECK(interpretResponse(200, body).ok());  // the default cap is 128 MiB

  auto http = std::make_shared<CapturingTransport>();
  http->response = HttpResponse{200, body};
  GraphQLClientConfig config{"http://test/graphql", 1000};
  config.maxResponseBytes = 64;
  GraphQLClient client(config, http, std::make_shared<AuthState>());
  GraphQLOutcome got = client.requestOutcome("query", JVal());
  CHECK_EQ(http->seenMax, std::size_t{64});
  CHECK(got.status.code == Errc::ResponseTooLarge);
  CHECK(got.kind == GraphQLErrorKind::Protocol);

  // A transport that stops reading reports it the same way, not as a network failure.
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome.status = Errc::ResponseTooLarge;
  auto asyncClient = makeClient(std::make_shared<FakeSyncTransport>());
  asyncClient->setAsyncTransport(async);
  GraphQLOutcome asyncGot;
  asyncClient->requestAsync("query", JVal(), {}, [&](GraphQLOutcome out) { asyncGot = std::move(out); });
  CHECK(asyncGot.status.code == Errc::ResponseTooLarge);
  CHECK(asyncGot.kind == GraphQLErrorKind::Protocol);

  auto defaults = std::make_shared<CapturingTransport>();
  makeClient(defaults)->requestOutcome("query", JVal());
  CHECK_EQ(defaults->seenMax, kDefaultMaxResponseBytes);
  CHECK_EQ(std::string(errcName(Errc::ResponseTooLarge)), std::string("ResponseTooLarge"));
}

// 0.96.0 (cks-minecraft-mod MC-42): the request path counts requests that did not reach the
// endpoint. A transport whose answer the test sets per call, in both builds.
class ScriptedTransport final : public IHttpTransport {
 public:
  /// What the next calls answer; the last entry repeats.
  std::function<HttpOutcome(const HttpRequest&)> answer;
  std::vector<std::string> urls;

  HttpResponse send(const HttpRequest& request) override { return sendOutcome(request).response; }
  HttpOutcome sendOutcome(const HttpRequest& request) noexcept override {
    {
      std::lock_guard lock(mutex_);
      urls.push_back(request.url);
    }
    return answer(request);
  }

 private:
  std::mutex mutex_;
};

HttpOutcome unresolved() { return {Errc::SocketError, {}, "HTTP request failed: Could not resolve hostname"}; }
HttpOutcome timedOut() { return {Errc::Timeout, {}, "HTTP request timed out"}; }

void testUnreachableRequestsAreCounted() {
  auto http = std::make_shared<ScriptedTransport>();
  http->answer = [](const HttpRequest&) { return unresolved(); };
  auto client = makeClient(http);
  std::vector<UnreachableEndpoint> reports;
  client->setUnreachableHandler(3, [&](const UnreachableEndpoint& gone) { reports.push_back(gone); });

  // Two are not three.
  CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Network);
  CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Network);
  CHECK(reports.empty());
  // The third calls the handler once, with the endpoint and the transport's account.
  CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Network);
  CHECK_EQ(reports.size(), std::size_t{1});
  CHECK_EQ(reports.at(0).endpoint, std::string("http://test/graphql"));
  CHECK_EQ(reports.at(0).failures, 3);
  CHECK_EQ(reports.at(0).lastError, std::string("HTTP request failed: Could not resolve hostname"));
  // And the count starts again: three more for the next call. A timeout counts as well.
  http->answer = [](const HttpRequest&) { return timedOut(); };
  CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Timeout);
  CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Timeout);
  CHECK_EQ(reports.size(), std::size_t{1});
  CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Timeout);
  CHECK_EQ(reports.size(), std::size_t{2});

  // The REST route on the endpoint's origin counts with the GraphQL requests.
  http->answer = [](const HttpRequest&) { return unresolved(); };
  CHECK(!client->getOutcome("/v1/model/models").status.ok());
  CHECK(!client->requestOutcome("query", JVal()).ok());
  CHECK(!client->getOutcome("/v1/model/models").status.ok());
  CHECK_EQ(reports.size(), std::size_t{3});

  // Zero, or no handler, switches it off.
  client->setUnreachableHandler(0, [&](const UnreachableEndpoint& gone) { reports.push_back(gone); });
  for (int i = 0; i < 7; ++i) (void)client->requestOutcome("query", JVal());
  client->setUnreachableHandler(3, {});
  for (int i = 0; i < 7; ++i) (void)client->requestOutcome("query", JVal());
  CHECK_EQ(reports.size(), std::size_t{3});
}

void testAnAnswerStartsTheCountAgain() {
  // Every kind of answer the Application API gives: data, a refusal (with a 5xx status too:
  // the API's busy answer is a 503 that carries GraphQL errors), an HTTP status that is not
  // a gateway's, and a body over the response limit.
  const std::vector<HttpOutcome> answers = {
      httpOk(200, R"({"data":{"ok":true}})"),
      httpOk(503, R"({"errors":[{"message":"busy","extensions":{"code":"PLATFORM_BUSY","retryAfterMs":1300}}]})"),
      httpOk(502, R"({"errors":[{"message":"upstream","extensions":{"code":"INTERNAL_SERVER_ERROR"}}]})"),
      httpOk(200, R"({"errors":[{"message":"no","extensions":{"code":"FORBIDDEN"}}]})"),
      httpOk(500, "<html>Internal Server Error</html>"),
      httpOk(401, "Unauthorized"),
      httpOk(404, "Not Found"),
      httpOk(429, "Too Many Requests"),
      HttpOutcome{Errc::ResponseTooLarge, {}, "HTTP response larger than 64 bytes"},
  };
  for (const HttpOutcome& answered : answers) {
    auto http = std::make_shared<ScriptedTransport>();
    auto client = makeClient(http);
    int calls = 0;
    client->setUnreachableHandler(3, [&](const UnreachableEndpoint&) { ++calls; });
    http->answer = [](const HttpRequest&) { return unresolved(); };
    (void)client->requestOutcome("query", JVal());
    (void)client->requestOutcome("query", JVal());
    http->answer = [&](const HttpRequest&) { return answered; };
    (void)client->requestOutcome("query", JVal());
    http->answer = [](const HttpRequest&) { return unresolved(); };
    (void)client->requestOutcome("query", JVal());
    (void)client->requestOutcome("query", JVal());
    CHECK_EQ(calls, 0);  // two, an answer, two: never three in a row
    (void)client->requestOutcome("query", JVal());
    CHECK_EQ(calls, 1);
  }

  // A cancelled request says nothing either way: it neither counts nor starts the count again.
  auto http = std::make_shared<ScriptedTransport>();
  auto client = makeClient(http);
  int calls = 0;
  client->setUnreachableHandler(3, [&](const UnreachableEndpoint&) { ++calls; });
  http->answer = [](const HttpRequest&) { return unresolved(); };
  (void)client->requestOutcome("query", JVal());
  (void)client->requestOutcome("query", JVal());
  http->answer = [](const HttpRequest&) { return HttpOutcome{Errc::Cancelled, {}, "cancelled"}; };
  for (int i = 0; i < 5; ++i) {
    CHECK(client->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Cancelled);
  }
  CancelToken cancel;
  cancel.cancel();
  RequestOptions cancelled;
  cancelled.cancel = cancel;
  CHECK(client->requestOutcome("query", JVal(), {}, cancelled).kind == GraphQLErrorKind::Cancelled);
  CHECK_EQ(calls, 0);
  http->answer = [](const HttpRequest&) { return unresolved(); };
  (void)client->requestOutcome("query", JVal());
  CHECK_EQ(calls, 1);  // the two before the cancellations, and this one
}

// A gateway in front of the API answers 502, 503 or 504 with no GraphQL errors when the API
// behind it is not there: the request did not reach the Application API, and it counts as a
// network failure does (gotNoAnswer, as CrowdyJS and CrowdyPy count it). So does a body
// that is not GraphQL at all.
void testAGatewaysAnswerIsNoAnswer() {
  const std::vector<HttpOutcome> none = {
      httpOk(502, "<html>502 Bad Gateway</html>"),
      httpOk(503, "Service Unavailable"),
      httpOk(504, ""),
      httpOk(503, R"({"message":"no healthy upstream"})"),  // JSON, and no GraphQL errors in it
      httpOk(200, "<html>captive portal</html>"),
      httpOk(200, R"({"hello":"world"})"),
  };
  for (const HttpOutcome& gateway : none) {
    auto http = std::make_shared<ScriptedTransport>();
    http->answer = [&](const HttpRequest&) { return gateway; };
    auto client = makeClient(http);
    int calls = 0;
    client->setUnreachableHandler(3, [&](const UnreachableEndpoint&) { ++calls; });
    const GraphQLOutcome first = client->requestOutcome("query", JVal());
    CHECK(!first.ok());
    CHECK(gotNoAnswer(first));
    (void)client->requestOutcome("query", JVal());
    CHECK_EQ(calls, 0);
    (void)client->requestOutcome("query", JVal());
    CHECK_EQ(calls, 1);
  }

  // The rule itself, kind by kind.
  const auto outcomeOf = [](HttpOutcome http) {
    auto transport = std::make_shared<ScriptedTransport>();
    transport->answer = [http](const HttpRequest&) { return http; };
    return makeClient(transport)->requestOutcome("query", JVal());
  };
  CHECK(gotNoAnswer(outcomeOf(unresolved())));
  CHECK(gotNoAnswer(outcomeOf(timedOut())));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(200, R"({"data":{"ok":true}})"))));
  CHECK(!gotNoAnswer(outcomeOf(
      httpOk(503, R"({"errors":[{"message":"busy","extensions":{"code":"PLATFORM_BUSY","retryAfterMs":1300}}]})"))));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(504, R"({"errors":[{"message":"slow"}]})"))));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(500, "oops"))));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(501, "oops"))));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(505, "oops"))));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(429, "slow down"))));
  CHECK(!gotNoAnswer(outcomeOf(httpOk(403, "no"))));
  CHECK(!gotNoAnswer(outcomeOf(HttpOutcome{Errc::ResponseTooLarge, {}, "too large"})));
  CHECK(!gotNoAnswer(outcomeOf(HttpOutcome{Errc::Cancelled, {}, "cancelled"})));
}

// RequestOptions::endpoint: a request that names its own endpoint goes there whatever the
// client's is, and says nothing about the client's endpoint unless it is the same one.
void testARequestCanNameItsEndpoint() {
  auto http = std::make_shared<ScriptedTransport>();
  http->answer = [](const HttpRequest& request) {
    return request.url == "http://first/graphql" ? unresolved() : httpOk(200, R"({"data":{"ok":true}})");
  };
  auto client = makeClient(http);
  CHECK(client->setEndpoint("http://moved/graphql"));
  int calls = 0;
  client->setUnreachableHandler(1, [&](const UnreachableEndpoint&) { ++calls; });
  RequestOptions first;
  first.endpoint = "http://first/graphql";
  CHECK(client->requestOutcome("query", JVal(), {}, first).kind == GraphQLErrorKind::Network);
  CHECK_EQ(http->urls.back(), std::string("http://first/graphql"));
  CHECK_EQ(calls, 0);  // not the client's endpoint: not counted against it
  CHECK(client->requestOutcome("query", JVal()).ok());
  CHECK_EQ(http->urls.back(), std::string("http://moved/graphql"));
  // Async, the same.
  GraphQLOutcome asyncOut;
  client->requestAsync("query", JVal(), {}, first, [&](GraphQLOutcome out) { asyncOut = std::move(out); });
  CHECK(asyncOut.kind == GraphQLErrorKind::Network);
  CHECK_EQ(http->urls.back(), std::string("http://first/graphql"));
  CHECK_EQ(calls, 0);
  // Named and the same as the client's: counted.
  RequestOptions same;
  same.endpoint = "http://moved/graphql";
  http->answer = [](const HttpRequest&) { return unresolved(); };
  (void)client->requestOutcome("query", JVal(), {}, same);
  CHECK_EQ(calls, 1);
}

void testAMoveStartsTheCountAgainAndLateOutcomesAreIgnored() {
  auto http = std::make_shared<ScriptedTransport>();
  http->answer = [](const HttpRequest&) { return unresolved(); };
  auto client = makeClient(http);
  int calls = 0;
  client->setUnreachableHandler(3, [&](const UnreachableEndpoint&) { ++calls; });
  (void)client->requestOutcome("query", JVal());
  (void)client->requestOutcome("query", JVal());
  CHECK(client->setEndpoint("http://moved/graphql"));
  (void)client->requestOutcome("query", JVal());
  (void)client->requestOutcome("query", JVal());
  CHECK_EQ(calls, 0);  // two against each endpoint
  (void)client->requestOutcome("query", JVal());
  CHECK_EQ(calls, 1);

  // Requests in flight across a move report on the endpoint the client left: three of them
  // failing afterwards are not news about the one it is on. An async transport holds them.
  auto held = std::make_shared<FakeAsyncTransport>();
  held->defer = true;
  held->outcome = unresolved();
  auto late = makeClient(std::make_shared<FakeSyncTransport>());
  late->setAsyncTransport(held);
  int lateCalls = 0;
  late->setUnreachableHandler(3, [&](const UnreachableEndpoint&) { ++lateCalls; });
  std::vector<std::function<void(HttpOutcome)>> inFlight;
  int delivered = 0;
  for (int i = 0; i < 3; ++i) {
    late->requestAsync("query", JVal(), {}, [&](GraphQLOutcome) { ++delivered; });
    inFlight.push_back(std::move(held->saved));
  }
  CHECK(late->setEndpoint("http://moved/graphql"));
  for (auto& complete : inFlight) complete(unresolved());
  CHECK_EQ(delivered, 3);
  CHECK_EQ(lateCalls, 0);
}

void testTheHandlerRunsOnceForFailuresThatArriveTogether() {
  // Sixteen blocking requests fail at once. The third to report calls the handler; while it
  // runs the others are the same news and are not counted, so they cannot call it again the
  // moment it returns. The handler waits for every other request to have reported.
  constexpr int kRequests = 16;
  auto http = std::make_shared<ScriptedTransport>();
  http->answer = [](const HttpRequest&) { return unresolved(); };
  auto client = makeClient(http);
  std::atomic<int> calls{0};
  std::atomic<int> returned{0};
  client->setUnreachableHandler(3, [&](const UnreachableEndpoint& gone) {
    ++calls;
    CHECK_EQ(gone.failures, 3);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    // Everyone but the caller of this handler, whose request returns after it.
    while (returned.load() < kRequests - 1 && std::chrono::steady_clock::now() < deadline) {
      std::this_thread::yield();
    }
  });
  std::vector<std::thread> threads;
  for (int i = 0; i < kRequests; ++i) {
    threads.emplace_back([&] {
      (void)client->requestOutcome("query", JVal());
      ++returned;
    });
  }
  for (std::thread& thread : threads) thread.join();
  CHECK_EQ(returned.load(), kRequests);
  CHECK_EQ(calls.load(), 1);
  // Afterwards the count starts again from nothing.
  (void)client->requestOutcome("query", JVal());
  (void)client->requestOutcome("query", JVal());
  CHECK_EQ(calls.load(), 1);
  (void)client->requestOutcome("query", JVal());
  CHECK_EQ(calls.load(), 2);
}

void testTheHandlerMovesTheClientBeforeTheNextRequest() {
  auto http = std::make_shared<ScriptedTransport>();
  http->answer = [](const HttpRequest& request) {
    return request.url == "http://test/graphql" ? unresolved() : httpOk(200, R"({"data":{"ok":true}})");
  };
  auto client = makeClient(http);
  client->setUnreachableHandler(3, [&](const UnreachableEndpoint& gone) {
    CHECK_EQ(gone.endpoint, std::string("http://test/graphql"));
    CHECK(client->setEndpoint("http://elsewhere/graphql"));
  });
  for (int i = 0; i < 3; ++i) CHECK(!client->requestOutcome("query", JVal()).ok());
  // The failed request is not sent again (a timed-out mutation may have been applied); the
  // caller's next one goes to the new endpoint.
  CHECK_EQ(http->urls.size(), std::size_t{3});
  CHECK(client->requestOutcome("query", JVal()).ok());
  CHECK_EQ(http->urls.back(), std::string("http://elsewhere/graphql"));

  // Async: the handler runs before the failing request's callback, so the client has moved
  // by the time the caller reacts.
  auto async = std::make_shared<FakeAsyncTransport>();
  async->outcome = unresolved();
  auto asyncClient = makeClient(std::make_shared<FakeSyncTransport>());
  asyncClient->setAsyncTransport(async);
  std::vector<std::string> order;
  asyncClient->setUnreachableHandler(3, [&](const UnreachableEndpoint&) {
    order.push_back("handler");
    CHECK(asyncClient->setEndpoint("http://elsewhere/graphql"));
  });
  for (int i = 0; i < 3; ++i) {
    asyncClient->requestAsync("query", JVal(), {}, [&, i](GraphQLOutcome out) {
      CHECK(out.kind == GraphQLErrorKind::Network);
      order.push_back("callback " + std::to_string(i) + " at " + asyncClient->endpoint());
    });
  }
  CHECK_EQ(order.size(), std::size_t{4});
  CHECK_EQ(order.at(2), std::string("handler"));
  CHECK_EQ(order.at(3), std::string("callback 2 at http://elsewhere/graphql"));

#ifndef CROWDY_NO_EXCEPTIONS
  // A handler that throws does not turn a failed request into a crash, and is asked again.
  auto throwing = makeClient(http);
  int thrown = 0;
  throwing->setUnreachableHandler(1, [&](const UnreachableEndpoint&) {
    ++thrown;
    throw std::runtime_error("the shared origin is down too");
  });
  CHECK(throwing->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Network);
  CHECK(throwing->requestOutcome("query", JVal()).kind == GraphQLErrorKind::Network);
  CHECK_EQ(thrown, 2);
#endif
}

#if !defined(_WIN32)
// The client hangs up mid-body by design: a write to it must not raise SIGPIPE.
#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

// A loopback server that answers `replies` connections, one canned response each.
class LoopbackHttp {
 public:
  explicit LoopbackHttp(std::vector<std::string> replies) : replies_(std::move(replies)) {
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
    CHECK(::listen(fd_, 4) == 0);
    socklen_t len = sizeof addr;
    ::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    thread_ = std::thread([this] {
      for (const std::string& reply : replies_) {
        const int c = ::accept(fd_, nullptr, nullptr);
        if (c < 0) return;
#ifdef SO_NOSIGPIPE
        int one = 1;
        ::setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        char buf[4096];
        std::string request;
        while (request.find("\r\n\r\n") == std::string::npos) {
          const auto n = ::recv(c, buf, sizeof buf, 0);
          if (n <= 0) break;
          request.append(buf, static_cast<std::size_t>(n));
        }
        std::size_t sent = 0;
        while (sent < reply.size()) {
          const auto n = ::send(c, reply.data() + sent, reply.size() - sent, kSendFlags);
          if (n <= 0) break;
          sent += static_cast<std::size_t>(n);
        }
        ::close(c);
      }
    });
  }
  ~LoopbackHttp() {
    ::shutdown(fd_, SHUT_RDWR);
    ::close(fd_);
    if (thread_.joinable()) thread_.join();
  }
  std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/graphql"; }

 private:
  std::vector<std::string> replies_;
  int fd_ = -1;
  int port_ = 0;
  std::thread thread_;
};

// 0.85.0: the curl transport stops reading a body past maxResponseBytes (counted as it arrives,
// so a compressed body is counted expanded), refuses one whose declared length passes it, and
// takes only http and https.
void testTheCurlTransportHoldsTheResponseCap() {
  auto curl = makeCurlTransport();
  if (!curl) return;  // built without libcurl
  const std::string big(200 * 1024, 'x');
  const std::string undeclared =
      "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nConnection: close\r\n\r\n" + big;
  const std::string declared = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                               std::to_string(big.size()) + "\r\nConnection: close\r\n\r\n" + big;
  LoopbackHttp server({undeclared, declared});
  HttpRequest request;
  request.url = server.url();
  request.body = "{}";
  request.timeoutMs = 5000;
  request.maxResponseBytes = 64 * 1024;
  const HttpOutcome streamed = curl->sendOutcome(request);
  CHECK(streamed.status.code == Errc::ResponseTooLarge);
  const HttpOutcome refused = curl->sendOutcome(request);
  CHECK(refused.status.code == Errc::ResponseTooLarge);

  HttpRequest file;
  file.url = "file:///etc/hosts";
  file.method = "GET";
  file.timeoutMs = 2000;
  const HttpOutcome local = curl->sendOutcome(file);
  CHECK(!local.status.ok());
}
#endif

}  // namespace

int main() {
  testAsyncSuccess();
  testAnOversizedResponseIsRefusedUnparsed();
#if !defined(_WIN32)
  testTheCurlTransportHoldsTheResponseCap();
#endif
  testAsyncGraphqlErrors();
  testRetryAfterMsIsReadFromExtensions();
  testRetryAfterMsDistinguishesZeroFromAbsent();
  testRefusalReaders();
  testBlockAndBanReaders();
  testManagedPlayerReaders();
  testAsyncHttpError();
  testAsyncProtocolError();
  testAsyncTransportFailure();
  testDispatcherDefersDelivery();
  testInlineFallback();
  testThreadedAdapterStartsWithoutBlockingCaller();
#ifndef CROWDY_NO_EXCEPTIONS
  testInlineFallbackTransportThrow();
  testAsyncStartThrowDeliversOnce();
#endif
  testSetEndpointReportsWhetherItMoved();
  testUnreachableRequestsAreCounted();
  testAnAnswerStartsTheCountAgain();
  testAGatewaysAnswerIsNoAnswer();
  testARequestCanNameItsEndpoint();
  testAMoveStartsTheCountAgainAndLateOutcomesAreIgnored();
  testTheHandlerRunsOnceForFailuresThatArriveTogether();
  testTheHandlerMovesTheClientBeforeTheNextRequest();
  testSyncRequestReturnsData();
#ifndef CROWDY_NO_EXCEPTIONS
  testSyncRequestThrowsGraphql();
  testSyncRequestThrowsHttp();
#else
  testSyncRequestReturnsInvalidOnFailure();
#endif
#if defined(CROWDY_NO_EXCEPTIONS) && defined(CROWDY_TEST_WITH_CURL)
  testDefaultCurlFailureReturnsInvalidJson();
#endif
  std::printf("graphql_client_test passed\n");
  return 0;
}
