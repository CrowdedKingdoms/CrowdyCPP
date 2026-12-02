#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "crowdy/client.hpp"
#include "crowdy/graphql/subscription_client.hpp"
#include "crowdy/graphql/websocket.hpp"
#include "test_util.hpp"

using namespace crowdy;
using namespace crowdy::graphql;

namespace {

class FakeConnection final : public IWebSocketConnection {
 public:
  void start(WebSocketEventCallback callback) override {
    {
      std::lock_guard lock(mutex_);
      callback_ = std::move(callback);
      started_ = true;
    }
    startedCv_.notify_all();
  }

  Status send(WebSocketFrame frame) override {
    std::lock_guard lock(mutex_);
    if (!sendStatus_.ok()) return sendStatus_;
    sent_.push_back(std::move(frame));
    return Errc::Ok;
  }

  void close(std::uint16_t code, std::string_view reason) override {
    std::lock_guard lock(mutex_);
    closes_.push_back(WebSocketCloseInfo{code, std::string(reason), true});
  }

  void emitOpen() {
    WebSocketEvent event;
    event.kind = WebSocketEventKind::Open;
    emit(std::move(event));
  }

  void emitText(std::string text) {
    WebSocketEvent event;
    event.kind = WebSocketEventKind::Frame;
    event.frame = WebSocketFrame{WebSocketFrameKind::Text, std::move(text)};
    emit(std::move(event));
  }

  void emitFrame(WebSocketFrameKind kind, std::string payload) {
    WebSocketEvent event;
    event.kind = WebSocketEventKind::Frame;
    event.frame = WebSocketFrame{kind, std::move(payload)};
    emit(std::move(event));
  }

  void emitClose(std::uint16_t code, std::string reason = {},
                 bool clean = false) {
    WebSocketEvent event;
    event.kind = WebSocketEventKind::Close;
    event.close = WebSocketCloseInfo{code, std::move(reason), clean};
    emit(std::move(event));
  }

  void emitError(WebSocketErrorKind kind, bool retryable,
                 std::string message = "transport failed") {
    WebSocketEvent event;
    event.kind = WebSocketEventKind::Error;
    event.error.kind = kind;
    event.error.status =
        kind == WebSocketErrorKind::Timeout ? Errc::Timeout : Errc::SocketError;
    event.error.message = std::move(message);
    event.error.retryable = retryable;
    emit(std::move(event));
  }

  std::vector<WebSocketFrame> sent() const {
    std::lock_guard lock(mutex_);
    return sent_;
  }

  std::vector<WebSocketCloseInfo> closes() const {
    std::lock_guard lock(mutex_);
    return closes_;
  }

  bool started() const {
    std::lock_guard lock(mutex_);
    return started_;
  }

 private:
  void emit(WebSocketEvent event) {
    // The client starts a connection on its own thread after creating it, so a
    // test that emits as soon as it sees the connection can be ahead of start().
    WebSocketEventCallback callback;
    {
      std::unique_lock lock(mutex_);
      startedCv_.wait_for(lock, std::chrono::seconds(2),
                          [&] { return static_cast<bool>(callback_); });
      callback = callback_;
    }
    CHECK(static_cast<bool>(callback));
    callback(std::move(event));
  }

  mutable std::mutex mutex_;
  std::condition_variable startedCv_;
  WebSocketEventCallback callback_;
  std::vector<WebSocketFrame> sent_;
  std::vector<WebSocketCloseInfo> closes_;
  Status sendStatus_ = Errc::Ok;
  bool started_ = false;
};

class FakeTransport final : public IWebSocketTransport {
 public:
  std::shared_ptr<IWebSocketConnection> createConnection(
      const WebSocketConnectRequest& request) override {
    auto connection = std::make_shared<FakeConnection>();
    {
      std::lock_guard lock(mutex_);
      requests_.push_back(request);
      connections_.push_back(connection);
    }
    return connection;
  }

  std::size_t connectionCount() const {
    std::lock_guard lock(mutex_);
    return connections_.size();
  }

  std::shared_ptr<FakeConnection> connection(std::size_t index) const {
    std::lock_guard lock(mutex_);
    CHECK(index < connections_.size());
    return connections_[index];
  }

  WebSocketConnectRequest request(std::size_t index) const {
    std::lock_guard lock(mutex_);
    CHECK(index < requests_.size());
    return requests_[index];
  }

 private:
  mutable std::mutex mutex_;
  std::vector<WebSocketConnectRequest> requests_;
  std::vector<std::shared_ptr<FakeConnection>> connections_;
};

class FakeHttpTransport final : public IHttpTransport {
 public:
  HttpResponse send(const HttpRequest&) override {
    return HttpResponse{200, R"({"data":{"ok":true}})"};
  }
};

template <typename Predicate>
void waitFor(Predicate predicate, long timeoutMs = 1000) {
  const auto deadline = std::chrono::steady_clock::now() +
                        std::chrono::milliseconds(timeoutMs);
  while (!predicate()) {
    if (std::chrono::steady_clock::now() >= deadline) {
      CHECK(false);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
}

// A terminal failure marks the handle inactive before its onError is posted, so
// an inactive handle is not yet a delivered error: drain until it has run.
template <typename Predicate>
void drainUntil(Dispatcher& dispatcher, Predicate delivered,
                long timeoutMs = 1000) {
  waitFor(
      [&] {
        dispatcher.drain();
        return delivered();
      },
      timeoutMs);
}

std::unique_ptr<GraphQLSubscriptionClient> makeClient(
    const std::shared_ptr<FakeTransport>& transport,
    const std::shared_ptr<AuthState>& auth,
    const std::shared_ptr<Dispatcher>& dispatcher,
    GraphQLSubscriptionOptions options = {}) {
  return std::make_unique<GraphQLSubscriptionClient>(
      GraphQLSubscriptionClientConfig{"https://api.example.test/base/graphql",
                                      options},
      transport, auth, dispatcher);
}

Json parseSentText(const std::shared_ptr<FakeConnection>& connection,
                   std::size_t index) {
  const auto sent = connection->sent();
  CHECK(index < sent.size());
  CHECK(sent[index].kind == WebSocketFrameKind::Text);
  const Json parsed = Json::parse(sent[index].payload);
  CHECK(parsed.ok());
  return parsed;
}

void acknowledge(const std::shared_ptr<FakeConnection>& connection) {
  connection->emitOpen();
  connection->emitText(R"({"type":"connection_ack"})");
}

void testEndpointNormalization() {
  auto check = [](std::string_view input,
                  GraphQLWebSocketEndpointKind kind,
                  std::string_view expected) {
    auto result = normalizeGraphQLWebSocketUrl(input, kind);
    CHECK(result.ok());
    CHECK(result.value() == expected);
  };
  check("http://example.test", GraphQLWebSocketEndpointKind::ApiBase,
        "ws://example.test/graphql");
  check("https://example.test/", GraphQLWebSocketEndpointKind::ApiBase,
        "wss://example.test/graphql");
  check("ws://example.test/api/", GraphQLWebSocketEndpointKind::ApiBase,
        "ws://example.test/api/graphql");
  check("wss://example.test/api/graphql",
        GraphQLWebSocketEndpointKind::ApiBase,
        "wss://example.test/api/graphql");
  check("https://example.test/graphql/graphql/?region=us",
        GraphQLWebSocketEndpointKind::ApiBase,
        "wss://example.test/graphql?region=us");
  check("http://example.test/subscriptions/",
        GraphQLWebSocketEndpointKind::Complete,
        "ws://example.test/subscriptions/");
  check("wss://example.test/subscriptions/",
        GraphQLWebSocketEndpointKind::Complete,
        "wss://example.test/subscriptions/");
  check("https://example.test/custom/events?region=us",
        GraphQLWebSocketEndpointKind::Complete,
        "wss://example.test/custom/events?region=us");
  check("ws://example.test/graphql/graphql/",
        GraphQLWebSocketEndpointKind::Complete,
        "ws://example.test/graphql/graphql/");
  CHECK(!normalizeGraphQLWebSocketUrl("ftp://example.test").ok());
  CHECK(!normalizeGraphQLWebSocketUrl("https://example.test/#fragment").ok());
}

void testDefaultTransportAvailability() {
#ifdef CROWDY_HAS_CURL_WEBSOCKETS
  CHECK(static_cast<bool>(makeCurlWebSocketTransport()) ==
        curlWebSocketTransportAvailable());
#else
  CHECK(!curlWebSocketTransportAvailable());
  CHECK(!makeCurlWebSocketTransport());
#endif
}

void testReuseHttpAuthAndDispatcher() {
  auto auth = std::make_shared<AuthState>();
  auth->setToken("shared-token");
  auto http = std::make_shared<FakeHttpTransport>();
  GraphQLClient httpClient(GraphQLClientConfig{"https://api.example/graphql", 1000},
                           http, auth);
  auto webSocket = std::make_shared<FakeTransport>();
  GraphQLSubscriptionClient subscriptions(
      GraphQLSubscriptionClientConfig{"https://api.example/graphql", {}},
      webSocket, httpClient);
  CHECK(static_cast<bool>(httpClient.dispatcher()));
  CHECK(httpClient.dispatcher() == subscriptions.dispatcher());

  GraphQLSubscriptionCallbacks callbacks;
  auto handle = subscriptions.subscribe(
      "subscription { watch { value } }", JVal(), {}, std::move(callbacks));
  const auto connection = webSocket->connection(0);
  connection->emitOpen();
  Json init = parseSentText(connection, 0);
  CHECK(init["payload"]["Authorization"].asString() ==
        "Bearer shared-token");
  CHECK(handle.active());
}

void testHandshakeAuthParsePingAndDispatcher() {
  auto transport = std::make_shared<FakeTransport>();
  auto auth = std::make_shared<AuthState>();
  auth->setToken("test-token");
  auto dispatcher = std::make_shared<Dispatcher>();
  auto client = makeClient(transport, auth, dispatcher);

  bool nextCalled = false;
  GraphQLSubscriptionOutcome outcome;
  const std::thread::id gameThread = std::this_thread::get_id();
  std::thread::id callbackThread;
  JVal variables;
  variables["appId"] = "42";
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onNext = [&](GraphQLSubscriptionOutcome value) {
    nextCalled = true;
    callbackThread = std::this_thread::get_id();
    outcome = std::move(value);
  };
  auto handle = client->subscribe(
      "subscription Watch($appId: BigInt!) { watch(appId: $appId) { value } }",
      variables, "Watch", std::move(callbacks));
  CHECK(handle.active());
  CHECK_EQ(transport->connectionCount(), std::size_t{1});
  const auto connection = transport->connection(0);
  CHECK(connection->started());
  CHECK(transport->request(0).url ==
        "wss://api.example.test/base/graphql");
  CHECK(transport->request(0).subprotocol == "graphql-transport-ws");

  connection->emitOpen();
  Json init = parseSentText(connection, 0);
  CHECK(init["type"].asString() == "connection_init");
  CHECK(init["payload"]["Authorization"].asString() ==
        "Bearer test-token");

  connection->emitText(R"({"type":"connection_ack"})");
  Json subscribe = parseSentText(connection, 1);
  CHECK(subscribe["type"].asString() == "subscribe");
  CHECK(subscribe["id"].asString() == "1");
  CHECK(subscribe["payload"]["operationName"].asString() == "Watch");
  CHECK(subscribe["payload"]["variables"]["appId"].asString() == "42");

  connection->emitText(R"({"type":"ping","payload":{"nonce":"abc"}})");
  Json pong = parseSentText(connection, 2);
  CHECK(pong["type"].asString() == "pong");
  CHECK(pong["payload"]["nonce"].asString() == "abc");

  connection->emitFrame(WebSocketFrameKind::Ping, "wire-ping");
  const auto sent = connection->sent();
  CHECK_EQ(sent.size(), std::size_t{4});
  CHECK(sent[3].kind == WebSocketFrameKind::Pong);
  CHECK(sent[3].payload == "wire-ping");

  std::thread engineTransportThread([connection] {
    connection->emitText(
        R"({"id":"1","type":"next","payload":{"data":{"watch":{"value":7}}}})");
  });
  engineTransportThread.join();
  CHECK(!nextCalled);
  CHECK_EQ(dispatcher->drain(), std::size_t{1});
  CHECK(nextCalled);
  CHECK(callbackThread == gameThread);
  CHECK(outcome.ok());
  CHECK_EQ(outcome.data["watch"]["value"].asInt64(), std::int64_t{7});
}

void testCancellationSuppressesQueuedDelivery() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<Dispatcher>();
  auto client =
      makeClient(transport, std::make_shared<AuthState>(), dispatcher);
  bool called = false;
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onNext =
      [&](GraphQLSubscriptionOutcome) { called = true; };
  auto handle = client->subscribe(
      "subscription { watch { value } }", JVal(), {},
      std::move(callbacks));
  const auto connection = transport->connection(0);
  acknowledge(connection);
  connection->emitText(
      R"({"id":"1","type":"next","payload":{"data":{"watch":{"value":1}}}})");
  CHECK(!called);

  handle.cancel();
  CHECK(!handle.active());
  dispatcher->drain();
  CHECK(!called);

  const auto sent = connection->sent();
  CHECK_EQ(sent.size(), std::size_t{3});
  Json complete = Json::parse(sent[2].payload);
  CHECK(complete["type"].asString() == "complete");
  CHECK(complete["id"].asString() == "1");
  CHECK(!connection->closes().empty());
}

void testCancellationSuppressesQueuedTerminalAndReconnectDelivery() {
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client =
        makeClient(transport, std::make_shared<AuthState>(), dispatcher);
    bool completed = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onComplete = [&] { completed = true; };
    {
      auto handle = client->subscribe(
          "subscription { watch { value } }", JVal(), {},
          std::move(callbacks));
      const auto connection = transport->connection(0);
      acknowledge(connection);
      connection->emitText(R"({"id":"1","type":"complete"})");
      CHECK(!handle.active());
    }
    dispatcher->drain();
    CHECK(!completed);
  }

  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client =
        makeClient(transport, std::make_shared<AuthState>(), dispatcher);
    bool errored = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError = [&](GraphQLSubscriptionError) { errored = true; };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto connection = transport->connection(0);
    acknowledge(connection);
    connection->emitText(
        R"({"id":"1","type":"error","payload":[{"message":"denied","extensions":{"code":"FORBIDDEN"}}]})");
    CHECK(!handle.active());
    handle.cancel();
    dispatcher->drain();
    CHECK(!errored);
  }

  {
    GraphQLSubscriptionOptions options;
    options.initialReconnectDelayMs = 0;
    options.maxReconnectDelayMs = 0;
    options.reconnectJitter = 0;
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client = makeClient(transport, std::make_shared<AuthState>(),
                             dispatcher, options);
    bool reconnected = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onReconnect =
        [&](GraphQLReconnectInfo) { reconnected = true; };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto first = transport->connection(0);
    acknowledge(first);
    first->emitClose(1012, "service restart");
    waitFor([&] { return transport->connectionCount() == 2; });
    acknowledge(transport->connection(1));
    handle.cancel();
    dispatcher->drain();
    CHECK(!reconnected);
  }
}

void testCancellationWaitsForInFlightDelivery() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<Dispatcher>();
  auto client =
      makeClient(transport, std::make_shared<AuthState>(), dispatcher);

  std::promise<void> callbackStarted;
  auto callbackStartedFuture = callbackStarted.get_future();
  std::promise<void> releaseCallback;
  auto releaseCallbackFuture = releaseCallback.get_future().share();
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onNext = [&](GraphQLSubscriptionOutcome) {
    callbackStarted.set_value();
    releaseCallbackFuture.wait();
  };
  auto handle = client->subscribe(
      "subscription { watch { value } }", JVal(), {},
      std::move(callbacks));
  const auto connection = transport->connection(0);
  acknowledge(connection);
  connection->emitText(
      R"({"id":"1","type":"next","payload":{"data":{"watch":{"value":1}}}})");

  auto draining = std::async(std::launch::async,
                             [&] { return dispatcher->drain(); });
  callbackStartedFuture.wait();
  std::promise<void> cancelStarted;
  auto cancelStartedFuture = cancelStarted.get_future();
  auto cancelling = std::async(std::launch::async, [&] {
    cancelStarted.set_value();
    handle.cancel();
  });
  cancelStartedFuture.wait();
  CHECK(cancelling.wait_for(std::chrono::milliseconds(25)) ==
        std::future_status::timeout);
  releaseCallback.set_value();
  cancelling.get();
  CHECK_EQ(draining.get(), std::size_t{1});
  CHECK(!handle.active());
}

void testServerCompleteAndCloseMapping() {
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client =
        makeClient(transport, std::make_shared<AuthState>(), dispatcher);
    bool completed = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onComplete = [&] { completed = true; };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto connection = transport->connection(0);
    acknowledge(connection);
    connection->emitText(R"({"id":"1","type":"complete"})");
    CHECK(!handle.active());
    CHECK(!completed);
    dispatcher->drain();
    CHECK(completed);
  }

  {
    GraphQLSubscriptionOptions options;
    options.maxReconnectAttempts = 3;
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client = makeClient(transport, std::make_shared<AuthState>(),
                             dispatcher, options);
    GraphQLSubscriptionError got;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError =
        [&](GraphQLSubscriptionError error) { got = std::move(error); };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto connection = transport->connection(0);
    acknowledge(connection);
    connection->emitClose(4403, "forbidden");
    CHECK(!handle.active());
    dispatcher->drain();
    CHECK(got.kind == GraphQLSubscriptionErrorKind::Authorization);
    CHECK_EQ(got.closeCode, std::uint16_t{4403});
    CHECK(got.terminal);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    CHECK_EQ(transport->connectionCount(), std::size_t{1});
  }
}

void testReconnectReplayAndStaleConnectionFencing() {
  GraphQLSubscriptionOptions options;
  options.initialReconnectDelayMs = 1;
  options.maxReconnectDelayMs = 1;
  options.reconnectJitter = 0;
  options.reconnectRandomSeed = 7;
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<Dispatcher>();
  auto client = makeClient(transport, std::make_shared<AuthState>(),
                           dispatcher, options);

  std::size_t reconnects = 0;
  std::size_t nextCount = 0;
  GraphQLReconnectInfo reconnectInfo;
  GraphQLSubscriptionError terminalError;
  bool errored = false;
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onNext =
      [&](GraphQLSubscriptionOutcome) { ++nextCount; };
  callbacks.onError = [&](GraphQLSubscriptionError error) {
    terminalError = std::move(error);
    errored = true;
  };
  callbacks.onReconnect = [&](GraphQLReconnectInfo info) {
    ++reconnects;
    reconnectInfo = std::move(info);
  };
  auto handle = client->subscribe(
      "subscription { watch { value } }", JVal(), {},
      std::move(callbacks));
  const auto first = transport->connection(0);
  acknowledge(first);
  first->emitClose(1012, "service restart");

  waitFor([&] { return transport->connectionCount() == 2; });
  const auto second = transport->connection(1);
  acknowledge(second);
  CHECK_EQ(second->sent().size(), std::size_t{2});
  CHECK_EQ(reconnects, std::size_t{0});

  // A late terminal event from the replaced connection must not kill the
  // healthy replayed operation.
  first->emitClose(4401, "UNAUTHENTICATED");
  first->emitError(WebSocketErrorKind::Protocol, false, "late old error");
  CHECK(handle.active());
  CHECK(!errored);

  second->emitText(
      R"({"id":"1","type":"next","payload":{"data":{"watch":{"value":2}}}})");
  CHECK_EQ(nextCount, std::size_t{0});
  dispatcher->drain();
  CHECK_EQ(reconnects, std::size_t{1});
  CHECK_EQ(reconnectInfo.attempt, std::size_t{1});
  CHECK(reconnectInfo.operationId == "1");
  CHECK_EQ(nextCount, std::size_t{1});
  CHECK(!errored);
  (void)terminalError;
}

void testTerminalGraphqlErrors() {
  struct Case {
    const char* code;
    GraphQLSubscriptionErrorKind kind;
  };
  const Case cases[] = {
      {"AUTH_REQUIRED", GraphQLSubscriptionErrorKind::Authentication},
      {"APP_ID_REQUIRED", GraphQLSubscriptionErrorKind::AppScope},
      {"AGENT_CLIENT_EPOCH_STALE",
       GraphQLSubscriptionErrorKind::StaleClientEpoch},
  };

  for (const auto& testCase : cases) {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client =
        makeClient(transport, std::make_shared<AuthState>(), dispatcher);
    GraphQLSubscriptionError got;
    bool called = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError = [&](GraphQLSubscriptionError error) {
      got = std::move(error);
      called = true;
    };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto connection = transport->connection(0);
    acknowledge(connection);
    connection->emitText(
        std::string(
            R"({"id":"1","type":"error","payload":[{"message":"terminal","extensions":{"code":")") +
        testCase.code + R"("}}]})");
    CHECK(!handle.active());
    CHECK(!called);
    dispatcher->drain();
    CHECK(called);
    CHECK(got.kind == testCase.kind);
    CHECK(got.code == testCase.code);
    CHECK(got.terminal);
    CHECK(!got.retryable);
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    CHECK_EQ(transport->connectionCount(), std::size_t{1});
    CHECK(isTerminalSubscriptionErrorCode(testCase.code));
  }
}

// The websocket path used to run its own copy of the error parser, and the copy
// had already lost `blame`. Both carriers read the same extensions now, so the
// same refusal means the same thing however it arrived.
void testSubscriptionErrorsCarryBlameAndRetryAfterMs() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<Dispatcher>();
  auto client = makeClient(transport, std::make_shared<AuthState>(), dispatcher);
  GraphQLSubscriptionError got;
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onError = [&](GraphQLSubscriptionError error) { got = std::move(error); };
  auto handle = client->subscribe("subscription { watch { value } }", JVal(), {},
                                  std::move(callbacks));
  const auto connection = transport->connection(0);
  acknowledge(connection);
  connection->emitText(
      R"({"id":"1","type":"error","payload":[{"message":"Too many calls","extensions":)"
      R"({"code":"RATE_LIMITED","blame":"BUDGET","retryAfterMs":4200}}]})");
  dispatcher->drain();

  CHECK_EQ(got.errors.size(), std::size_t{1});
  CHECK(got.errors[0].blame == "BUDGET");
  CHECK(got.errors[0].retryAfterMs.has_value());
  CHECK_EQ(*got.errors[0].retryAfterMs, std::int64_t{4200});
}

void testFrameAndUtf8Limits() {
  GraphQLSubscriptionOptions options;
  options.maxFrameBytes = 256;
  options.maxReconnectAttempts = 0;

  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client = makeClient(transport, std::make_shared<AuthState>(),
                             dispatcher, options);
    GraphQLSubscriptionError got;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError =
        [&](GraphQLSubscriptionError error) { got = std::move(error); };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto connection = transport->connection(0);
    acknowledge(connection);
    connection->emitText(std::string(257, 'x'));
    CHECK(!handle.active());
    dispatcher->drain();
    CHECK(got.kind == GraphQLSubscriptionErrorKind::FrameTooLarge);
    CHECK_EQ(got.closeCode, std::uint16_t{1009});
  }

  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client = makeClient(transport, std::make_shared<AuthState>(),
                             dispatcher, options);
    GraphQLSubscriptionError got;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError =
        [&](GraphQLSubscriptionError error) { got = std::move(error); };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    const auto connection = transport->connection(0);
    acknowledge(connection);
    std::string invalid = R"({"type":"ping","payload":")";
    invalid.push_back(static_cast<char>(0xc3));
    invalid += R"("})";
    connection->emitText(std::move(invalid));
    CHECK(!handle.active());
    dispatcher->drain();
    CHECK(got.kind == GraphQLSubscriptionErrorKind::InvalidUtf8);
    CHECK_EQ(got.closeCode, std::uint16_t{1007});
  }
}

void testAcknowledgementTimeoutAndReconnectCap() {
  {
    GraphQLSubscriptionOptions options;
    options.acknowledgementTimeoutMs = 5;
    options.maxReconnectAttempts = 0;
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client = makeClient(transport, std::make_shared<AuthState>(),
                             dispatcher, options);
    GraphQLSubscriptionError got;
    bool errored = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError = [&](GraphQLSubscriptionError error) {
      got = std::move(error);
      errored = true;
    };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    transport->connection(0)->emitOpen();
    drainUntil(*dispatcher, [&] { return errored; });
    CHECK(!handle.active());
    CHECK(got.kind == GraphQLSubscriptionErrorKind::Timeout);
    CHECK(got.status.code == Errc::Timeout);
  }

  {
    GraphQLSubscriptionOptions options;
    options.initialReconnectDelayMs = 0;
    options.maxReconnectDelayMs = 0;
    options.reconnectJitter = 0;
    options.maxReconnectAttempts = 1;
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<Dispatcher>();
    auto client = makeClient(transport, std::make_shared<AuthState>(),
                             dispatcher, options);
    GraphQLSubscriptionError got;
    bool errored = false;
    GraphQLSubscriptionCallbacks callbacks;
    callbacks.onError = [&](GraphQLSubscriptionError error) {
      got = std::move(error);
      errored = true;
    };
    auto handle = client->subscribe(
        "subscription { watch { value } }", JVal(), {},
        std::move(callbacks));
    transport->connection(0)->emitError(WebSocketErrorKind::Connection, true);
    waitFor([&] { return transport->connectionCount() == 2; });
    transport->connection(1)->emitError(WebSocketErrorKind::Connection, true);
    drainUntil(*dispatcher, [&] { return errored; });
    CHECK(!handle.active());
    CHECK(got.kind == GraphQLSubscriptionErrorKind::ReconnectExhausted);
    CHECK(got.code == "RECONNECT_EXHAUSTED");
    std::this_thread::sleep_for(std::chrono::milliseconds(3));
    CHECK_EQ(transport->connectionCount(), std::size_t{2});
  }
}

void testCrowdyClientInjectionAndPoll() {
  auto webSocket = std::make_shared<FakeTransport>();
  ClientConfig config;
  config.httpUrl = "https://game.example.test/api";
  config.transport = std::make_shared<FakeHttpTransport>();
  config.webSocketTransport = webSocket;
  config.webSocket.initialReconnectDelayMs = 0;
  CrowdyClient client(std::move(config));
  client.setToken("game-token");

  bool called = false;
  std::thread::id callbackThread;
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onNext = [&](GraphQLSubscriptionOutcome) {
    called = true;
    callbackThread = std::this_thread::get_id();
  };
  auto handle = client.subscriptions().subscribe(
      "subscription { watch { value } }", JVal(), {},
      std::move(callbacks));
  const auto connection = webSocket->connection(0);
  acknowledge(connection);
  std::thread transportThread([connection] {
    connection->emitText(
        R"({"id":"1","type":"next","payload":{"data":{"watch":{"value":9}}}})");
  });
  transportThread.join();
  CHECK(!called);
  client.poll();
  CHECK(called);
  CHECK(callbackThread == std::this_thread::get_id());
  CHECK(client.subscriptions().endpoint() ==
        "wss://game.example.test/api/graphql");
  CHECK(handle.active());
}

// 0.96.0: a token refresh that answers another API address moves the client's requests
// and leaves a subscription socket that works where it is. The instance it is on tells the
// socket when it is draining; until then tearing it down would drop a subscription for
// nothing.
void testARefreshAddressKeepsALiveSocket() {
  const std::string one = "https://ck-va-1.game.example.test";
  const std::string two = "https://ck-va-2.game.example.test";
  domains::AppTokenResponse answer;
  answer.applicationApiUrl = two;
  answer.applicationApiWsUrl = "wss://ck-va-2.game.example.test";

  auto webSocket = std::make_shared<FakeTransport>();
  ClientConfig config;
  config.httpUrl = one;
  config.wsUrl = "wss://ck-va-1.game.example.test";
  config.transport = std::make_shared<FakeHttpTransport>();
  config.webSocketTransport = webSocket;
  config.webSocket.initialReconnectDelayMs = 0;
  CrowdyClient client(std::move(config));
  client.setToken("game-token");

  int delivered = 0;
  GraphQLSubscriptionCallbacks callbacks;
  callbacks.onNext = [&](GraphQLSubscriptionOutcome) { ++delivered; };
  auto handle = client.subscriptions().subscribe(
      "subscription { watch { value } }", JVal(), {}, std::move(callbacks));
  const auto first = webSocket->connection(0);
  acknowledge(first);
  CHECK(webSocket->request(0).url == "wss://ck-va-1.game.example.test/graphql");

  // The refresh's address: requests move, the socket does not.
  CHECK(client.followRefreshAddress(answer));
  CHECK(client.graphqlClient().endpoint() == two + "/graphql");
  CHECK_EQ(webSocket->connectionCount(), std::size_t{1});
  CHECK(first->closes().empty());
  CHECK(handle.active());
  first->emitText(R"({"id":"1","type":"next","payload":{"data":{"watch":{"value":9}}}})");
  client.poll();
  CHECK_EQ(delivered, 1);
  // What opens next dials the address the refresh answered.
  CHECK(client.subscriptions().endpoint() == "wss://ck-va-2.game.example.test/graphql");
  CHECK(client.websocketEndpoint() == "wss://ck-va-2.game.example.test/graphql");

  // The socket fails later (the instance it was on has gone): the reconnect goes to the
  // new address at its first attempt, with no re-discovery in between.
  first->emitError(WebSocketErrorKind::Connection, true, "connection reset");
  waitFor([&] { return webSocket->connectionCount() == 2; });
  CHECK(webSocket->request(1).url == "wss://ck-va-2.game.example.test/graphql");
  acknowledge(webSocket->connection(1));
  CHECK(handle.active());

  // A second client, whose socket is told the instance is draining before it fails. The
  // re-discovery names the address the requests are already on, and the move it asks for
  // brings the socket along at once: "already there" would leave it on the draining
  // instance until that stopped.
  auto drained = std::make_shared<FakeTransport>();
  ClientConfig other;
  other.httpUrl = one;
  other.wsUrl = "wss://ck-va-1.game.example.test";
  other.transport = std::make_shared<FakeHttpTransport>();
  other.webSocketTransport = drained;
  other.webSocket.initialReconnectDelayMs = 0;
  CrowdyClient moving(std::move(other));
  moving.setToken("game-token");
  auto kept = moving.subscriptions().subscribe("subscription { watch { value } }", JVal(), {}, {});
  acknowledge(drained->connection(0));
  CHECK(moving.followRefreshAddress(answer));
  CHECK_EQ(drained->connectionCount(), std::size_t{1});
  CHECK(moving.moveToDatacenter(two, "wss://ck-va-2.game.example.test"));
  CHECK_EQ(drained->connection(0)->closes().size(), std::size_t{1});
  waitFor([&] { return drained->connectionCount() == 2; });
  CHECK(drained->request(1).url == "wss://ck-va-2.game.example.test/graphql");
  acknowledge(drained->connection(1));
  // Everything is there now: the same move again is no move, and nothing reconnects.
  CHECK(!moving.moveToDatacenter(two, "wss://ck-va-2.game.example.test"));
  CHECK(drained->connection(1)->closes().empty());
  CHECK_EQ(drained->connectionCount(), std::size_t{2});
  CHECK(kept.active());

  // A client with no socket open: its first subscribe dials the address the refresh answered.
  auto later = std::make_shared<FakeTransport>();
  ClientConfig quiet;
  quiet.httpUrl = one;
  quiet.wsUrl = "wss://ck-va-1.game.example.test";
  quiet.transport = std::make_shared<FakeHttpTransport>();
  quiet.webSocketTransport = later;
  CrowdyClient idle(std::move(quiet));
  idle.setToken("game-token");
  CHECK(idle.followRefreshAddress(answer));
  CHECK_EQ(later->connectionCount(), std::size_t{0});
  auto opened = idle.subscriptions().subscribe("subscription { watch { value } }", JVal(), {}, {});
  CHECK_EQ(later->connectionCount(), std::size_t{1});
  CHECK(later->request(0).url == "wss://ck-va-2.game.example.test/graphql");

  // The subscription client's own two ways to move.
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<Dispatcher>();
  auto bare = makeClient(transport, std::make_shared<AuthState>(), dispatcher);
  auto live = bare->subscribe("subscription { watch { value } }", JVal(), {}, {});
  acknowledge(transport->connection(0));
  CHECK(bare->setNextEndpoint("https://next.example.test/base/graphql"));
  CHECK(!bare->setNextEndpoint("https://next.example.test/base/graphql"));  // already current
  CHECK(!bare->setNextEndpoint(""));
  CHECK(bare->endpoint() == "wss://next.example.test/base/graphql");
  CHECK_EQ(transport->connectionCount(), std::size_t{1});
  CHECK(transport->connection(0)->closes().empty());
  // setEndpoint to the same address moves the socket that was left behind, once.
  CHECK(bare->setEndpoint("https://next.example.test/base/graphql"));
  CHECK_EQ(transport->connection(0)->closes().size(), std::size_t{1});
  waitFor([&] { return transport->connectionCount() == 2; });
  CHECK(transport->request(1).url == "wss://next.example.test/base/graphql");
  acknowledge(transport->connection(1));
  CHECK(!bare->setEndpoint("https://next.example.test/base/graphql"));
  CHECK(live.active());
}

}  // namespace

int main() {
  testEndpointNormalization();
  testDefaultTransportAvailability();
  testReuseHttpAuthAndDispatcher();
  testHandshakeAuthParsePingAndDispatcher();
  testCancellationSuppressesQueuedDelivery();
  testCancellationSuppressesQueuedTerminalAndReconnectDelivery();
  testCancellationWaitsForInFlightDelivery();
  testServerCompleteAndCloseMapping();
  testReconnectReplayAndStaleConnectionFencing();
  testTerminalGraphqlErrors();
  testSubscriptionErrorsCarryBlameAndRetryAfterMs();
  testFrameAndUtf8Limits();
  testAcknowledgementTimeoutAndReconnectCap();
  testCrowdyClientInjectionAndPoll();
  testARefreshAddressKeepsALiveSocket();
  std::printf("graphql_subscription_test passed\n");
  return 0;
}
