// The curl transport keeps its connections between calls (0.96.0, cks-minecraft-mod MC-44).
//
// Until 0.96.0 every call made a libcurl handle and freed it, so every call looked the name
// up, opened a TCP connection and made a TLS handshake: one DNS query per HTTP call was
// measured, and a game server's 30 calls a minute each paid a handshake to an API instance
// that had just served it. The transport now keeps a bounded pool of handles, each with the
// connections it made.
//
// The proof is the server's own count: a loopback HTTP/1.1 server that keeps connections
// open and counts the ones it accepts. POSIX sockets, so it is not built on Windows.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "crowdy/graphql/cancel.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;
using namespace crowdy::graphql;

namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

std::string lowered(std::string text) {
  for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

/// A loopback HTTP/1.1 server that keeps every connection open, one thread each, and
/// records what it accepted and what it was sent.
class KeepAliveHttp {
 public:
  struct Request {
    int connection = 0;  ///< which accepted connection it arrived on, from 1
    std::string method;
    std::string authorization;
    std::string cookie;
    std::string body;
  };

  /// The reply body, and a Set-Cookie value to send with it (none when empty).
  std::string body = R"({"data":{"ok":true}})";
  std::string setCookie;
  /// Answer with this status and a Location header instead of 200 (0: answer 200).
  int redirectStatus = 0;
  std::string location;
  /// Wait this long before answering.
  std::atomic<int> delayMs{0};
  /// Close each connection after its reply, without a `Connection: close` to say so.
  std::atomic<bool> closeAfterReply{false};
  /// Close without answering this many requests, after reading them.
  std::atomic<int> dropRequests{0};

  KeepAliveHttp() {
    fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    CHECK(::bind(fd_, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
    CHECK(::listen(fd_, 64) == 0);
    socklen_t len = sizeof addr;
    ::getsockname(fd_, reinterpret_cast<sockaddr*>(&addr), &len);
    port_ = ntohs(addr.sin_port);
    acceptor_ = std::thread([this] {
      for (;;) {
        const int c = ::accept(fd_, nullptr, nullptr);
        if (c < 0) return;
#ifdef SO_NOSIGPIPE
        int one = 1;
        ::setsockopt(c, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof one);
#endif
        std::lock_guard lock(mutex_);
        if (stopping_) {
          ::close(c);
          return;
        }
        clients_.push_back(c);
        const int index = ++accepted_;
        servers_.emplace_back([this, c, index] { serve(c, index); });
      }
    });
  }

  ~KeepAliveHttp() {
    {
      std::lock_guard lock(mutex_);
      stopping_ = true;
      ++barrierPass_;
      for (const int c : clients_) ::shutdown(c, SHUT_RDWR);
    }
    barrierCv_.notify_all();
    ::shutdown(fd_, SHUT_RDWR);
    ::close(fd_);
    if (acceptor_.joinable()) acceptor_.join();
    for (std::thread& server : servers_) {
      if (server.joinable()) server.join();
    }
    for (const int c : clients_) ::close(c);
  }

  std::string url() const { return "http://127.0.0.1:" + std::to_string(port_) + "/graphql"; }

  /// Connections accepted so far.
  int accepted() const {
    std::lock_guard lock(mutex_);
    return accepted_;
  }
  std::vector<Request> requests() const {
    std::lock_guard lock(mutex_);
    return requests_;
  }

  /// Answer nothing until `count` requests are waiting at once, then answer them together:
  /// that many calls are in flight, each on a connection of its own. 0 answers at once.
  void holdUntilTogether(int count) {
    std::lock_guard lock(mutex_);
    barrier_ = count;
    waiting_ = 0;
  }

 private:
  void serve(int c, int index) {
    std::string pending;
    for (;;) {
      Request request;
      request.connection = index;
      if (!readRequest(c, pending, request)) return;
      {
        std::lock_guard lock(mutex_);
        requests_.push_back(request);
      }
      waitTogether();
      const int delay = delayMs.load();
      if (delay > 0) {
        // Until the delay has passed or the server is going away, whichever is first.
        std::unique_lock lock(mutex_);
        barrierCv_.wait_for(lock, std::chrono::milliseconds(delay), [&] { return stopping_; });
        if (stopping_) return;
      }
      int toDrop = dropRequests.load();
      while (toDrop > 0 && !dropRequests.compare_exchange_weak(toDrop, toDrop - 1)) {
      }
      if (toDrop > 0) {
        ::shutdown(c, SHUT_RDWR);
        return;
      }
      std::string reply = redirectStatus == 0
                              ? std::string("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n")
                              : "HTTP/1.1 " + std::to_string(redirectStatus) +
                                    " Redirect\r\nLocation: " + location +
                                    "\r\nContent-Type: application/json\r\n";
      if (!setCookie.empty()) reply += "Set-Cookie: " + setCookie + "\r\n";
      reply += "Content-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
      std::size_t sent = 0;
      while (sent < reply.size()) {
        const auto n = ::send(c, reply.data() + sent, reply.size() - sent, kSendFlags);
        if (n <= 0) return;
        sent += static_cast<std::size_t>(n);
      }
      if (closeAfterReply.load()) {
        ::shutdown(c, SHUT_RDWR);
        return;
      }
    }
  }

  /// One request off the connection: its head, and as much body as Content-Length says.
  static bool readRequest(int c, std::string& pending, Request& request) {
    char buf[4096];
    std::size_t headEnd;
    while ((headEnd = pending.find("\r\n\r\n")) == std::string::npos) {
      const auto n = ::recv(c, buf, sizeof buf, 0);
      if (n <= 0) return false;
      pending.append(buf, static_cast<std::size_t>(n));
    }
    const std::string head = pending.substr(0, headEnd);
    pending.erase(0, headEnd + 4);
    request.method = head.substr(0, head.find(' '));
    std::size_t contentLength = 0;
    std::size_t at = head.find("\r\n");
    while (at != std::string::npos) {
      const std::size_t next = head.find("\r\n", at + 2);
      const std::string line = head.substr(at + 2, next == std::string::npos ? next : next - at - 2);
      const std::size_t colon = line.find(':');
      if (colon != std::string::npos) {
        const std::string name = lowered(line.substr(0, colon));
        std::string value = line.substr(colon + 1);
        while (!value.empty() && value.front() == ' ') value.erase(0, 1);
        if (name == "content-length") contentLength = static_cast<std::size_t>(std::stoul(value));
        if (name == "authorization") request.authorization = value;
        if (name == "cookie") request.cookie = value;
      }
      at = next;
    }
    while (pending.size() < contentLength) {
      const auto n = ::recv(c, buf, sizeof buf, 0);
      if (n <= 0) return false;
      pending.append(buf, static_cast<std::size_t>(n));
    }
    request.body = pending.substr(0, contentLength);
    pending.erase(0, contentLength);
    return true;
  }

  void waitTogether() {
    std::unique_lock lock(mutex_);
    if (barrier_ <= 0 || stopping_) return;
    if (++waiting_ >= barrier_) {
      waiting_ = 0;
      ++barrierPass_;
      barrierCv_.notify_all();
      return;
    }
    const int pass = barrierPass_;
    // Bounded, so a transport that never brings that many together fails a count below
    // instead of hanging the test.
    barrierCv_.wait_for(lock, std::chrono::seconds(10), [&] { return barrierPass_ != pass; });
  }

  int fd_ = -1;
  int port_ = 0;
  std::thread acceptor_;
  mutable std::mutex mutex_;
  std::condition_variable barrierCv_;
  bool stopping_ = false;
  int accepted_ = 0;
  int barrier_ = 0;
  int waiting_ = 0;
  int barrierPass_ = 0;
  std::vector<int> clients_;
  std::vector<std::thread> servers_;
  std::vector<Request> requests_;
};

HttpRequest post(const std::string& url) {
  HttpRequest request;
  request.url = url;
  request.body = "{}";
  request.timeoutMs = 5000;
  request.headers.emplace_back("Content-Type", "application/json");
  return request;
}

/// A loopback URL nothing listens on: a port that was bound a moment ago and closed.
std::string refusedUrl() {
  const int fd = ::socket(AF_INET, SOCK_STREAM, 0);
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = 0;
  CHECK(::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof addr) == 0);
  socklen_t len = sizeof addr;
  ::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len);
  ::close(fd);
  return "http://127.0.0.1:" + std::to_string(ntohs(addr.sin_port)) + "/graphql";
}

/// `count` calls in flight at once, each answered only when all of them have arrived.
void together(IHttpTransport& curl, KeepAliveHttp& server, int count) {
  server.holdUntilTogether(count);
  std::atomic<int> ok{0};
  std::vector<std::thread> threads;
  for (int i = 0; i < count; ++i) {
    threads.emplace_back([&] {
      if (curl.sendOutcome(post(server.url())).status.ok()) ++ok;
    });
  }
  for (std::thread& thread : threads) thread.join();
  server.holdUntilTogether(0);
  CHECK_EQ(ok.load(), count);
}

void testCallsReuseOneConnection() {
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  for (int i = 0; i < 5; ++i) {
    const HttpOutcome out = curl->sendOutcome(post(server.url()));
    CHECK(out.status.ok());
    CHECK_EQ(out.response.status, 200);
    CHECK_EQ(out.response.body, server.body);
  }
  // Five calls, and the server accepted one connection. Before 0.96.0 it accepted five.
  CHECK_EQ(server.accepted(), 1);
  CHECK_EQ(server.requests().size(), std::size_t{5});
  for (const auto& request : server.requests()) CHECK_EQ(request.connection, 1);

  // Another transport is another pool: its first call connects for itself.
  auto other = makeCurlTransport();
  CHECK(other->sendOutcome(post(server.url())).status.ok());
  CHECK_EQ(server.accepted(), 2);
}

void testAHandleCarriesNothingToTheNextCall() {
  auto curl = makeCurlTransport();
  KeepAliveHttp server;

  // A GET with a bearer and a cancel token, then the token is cancelled.
  HttpRequest first;
  first.url = server.url();
  first.method = "GET";
  first.timeoutMs = 5000;
  first.headers.emplace_back("Authorization", "Bearer first-callers-token");
  CancelToken token;
  first.cancel = token;
  CHECK(curl->sendOutcome(first).status.ok());
  token.cancel();

  // The next call on the same handle is a POST of its own: no method, header, body or
  // token of the call before it. (A token left on the handle would cancel this one.)
  HttpRequest second = post(server.url());
  second.body = R"({"query":"second"})";
  CHECK(curl->sendOutcome(second).status.ok());
  HttpRequest third;
  third.url = server.url();
  third.method = "GET";
  third.timeoutMs = 5000;
  CHECK(curl->sendOutcome(third).status.ok());

  const auto requests = server.requests();
  CHECK_EQ(requests.size(), std::size_t{3});
  CHECK_EQ(requests.at(0).method, std::string("GET"));
  CHECK_EQ(requests.at(0).authorization, std::string("Bearer first-callers-token"));
  CHECK(requests.at(0).body.empty());
  CHECK_EQ(requests.at(1).method, std::string("POST"));
  CHECK(requests.at(1).authorization.empty());
  CHECK_EQ(requests.at(1).body, std::string(R"({"query":"second"})"));
  CHECK_EQ(requests.at(2).method, std::string("GET"));
  CHECK(requests.at(2).authorization.empty());
  CHECK(requests.at(2).body.empty());
  CHECK_EQ(server.accepted(), 1);
}

void testCookiesStayInTheSharedJar() {
  // The balancer's affinity cookie: set on one call, sent on the next, on a kept handle and
  // on one made for a call in flight beside it.
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  server.setCookie = "cks_ga=0123456789abcdef; Path=/";
  CHECK(curl->sendOutcome(post(server.url())).status.ok());
  CHECK(curl->sendOutcome(post(server.url())).status.ok());
  together(*curl, server, 2);
  const auto requests = server.requests();
  CHECK_EQ(requests.size(), std::size_t{4});
  CHECK(requests.at(0).cookie.empty());
  for (std::size_t i = 1; i < requests.size(); ++i) {
    CHECK_EQ(requests.at(i).cookie, std::string("cks_ga=0123456789abcdef"));
  }
  CHECK_EQ(server.accepted(), 2);  // the kept one, and one more for the second call in flight
}

void testAConnectionTheServerClosedIsReplaced() {
  // The server closes each connection after its reply (an idle timeout does the same later).
  // The next call finds the kept connection dead and opens another, and the caller sees
  // nothing of it.
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  server.closeAfterReply.store(true);
  for (int i = 0; i < 3; ++i) CHECK(curl->sendOutcome(post(server.url())).status.ok());
  CHECK_EQ(server.accepted(), 3);

  // The server reads a request on a kept connection and closes without a byte of an answer.
  // libcurl sends it once more on a new connection, so the server has read it twice: what
  // keeping connections costs when a server dies between reading a request and answering.
  KeepAliveHttp dropping;
  CHECK(curl->sendOutcome(post(dropping.url())).status.ok());
  dropping.dropRequests.store(1);
  CHECK(curl->sendOutcome(post(dropping.url())).status.ok());
  CHECK_EQ(dropping.accepted(), 2);
  CHECK_EQ(dropping.requests().size(), std::size_t{3});
}

void testTheLimitsHoldOnAKeptHandle() {
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  CHECK(curl->sendOutcome(post(server.url())).status.ok());

  // The response limit, on the handle and the connection the call before used.
  HttpRequest capped = post(server.url());
  capped.maxResponseBytes = 8;
  CHECK(curl->sendOutcome(capped).status.code == Errc::ResponseTooLarge);
  CHECK(curl->sendOutcome(post(server.url())).status.ok());  // and the limit went with that call

  // The timeout. The call after it gets its answer.
  server.delayMs.store(600);
  HttpRequest impatient = post(server.url());
  impatient.timeoutMs = 100;
  CHECK(curl->sendOutcome(impatient).status.code == Errc::Timeout);
  server.delayMs.store(0);
  CHECK(curl->sendOutcome(post(server.url())).status.ok());

  // Cancellation, from another thread, while the server sits on the request.
  server.delayMs.store(4000);
  HttpRequest cancellable = post(server.url());
  cancellable.timeoutMs = 10000;
  CancelToken token;
  cancellable.cancel = token;
  std::thread canceller([token] {
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    token.cancel();
  });
  const auto began = std::chrono::steady_clock::now();
  const HttpOutcome cancelled = curl->sendOutcome(cancellable);
  const auto took = std::chrono::duration_cast<std::chrono::milliseconds>(
      std::chrono::steady_clock::now() - began);
  canceller.join();
  CHECK(cancelled.status.code == Errc::Cancelled);
  CHECK(took.count() < 3500);
  server.delayMs.store(0);
  CHECK(curl->sendOutcome(post(server.url())).status.ok());

  // http and https only, as before.
  HttpRequest file;
  file.url = "file:///etc/hosts";
  file.method = "GET";
  file.timeoutMs = 2000;
  CHECK(!curl->sendOutcome(file).status.ok());
  CHECK(curl->sendOutcome(post(server.url())).status.ok());
}

void testACallThatDoesNotReachDropsWhatWasKept() {
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  for (int i = 0; i < 3; ++i) CHECK(curl->sendOutcome(post(server.url())).status.ok());
  CHECK_EQ(server.accepted(), 1);

  // Nothing accepts at this address. The handle that failed is freed with the connection
  // it kept to the server, so the next call there connects from nothing.
  const HttpOutcome refused = curl->sendOutcome(post(refusedUrl()));
  CHECK(refused.status.code == Errc::SocketError);
  CHECK(curl->sendOutcome(post(server.url())).status.ok());
  CHECK_EQ(server.accepted(), 2);
  CHECK(curl->sendOutcome(post(server.url())).status.ok());
  CHECK_EQ(server.accepted(), 2);

  // The idle handles go too. Two calls in flight at once leave two handles, each with a
  // connection; after a call that does not reach its address neither is used again.
  KeepAliveHttp second;
  together(*curl, second, 2);
  CHECK_EQ(second.accepted(), 2);
  CHECK(curl->sendOutcome(post(second.url())).status.ok());
  CHECK_EQ(second.accepted(), 2);
  CHECK(curl->sendOutcome(post(refusedUrl())).status.code == Errc::SocketError);
  CHECK(curl->sendOutcome(post(second.url())).status.ok());
  CHECK(curl->sendOutcome(post(second.url())).status.ok());
  // One new connection for both: three, where keeping the other idle handle would say two.
  CHECK_EQ(second.accepted(), 3);

  // An answered failure is not that: a timeout after the connection was made keeps the
  // other idle handle and its connection.
  KeepAliveHttp third;
  together(*curl, third, 2);
  CHECK_EQ(third.accepted(), 2);
  third.delayMs.store(600);
  HttpRequest impatient = post(third.url());
  impatient.timeoutMs = 100;
  CHECK(curl->sendOutcome(impatient).status.code == Errc::Timeout);
  third.delayMs.store(0);
  // Two calls at once: one handle lost its connection to the timeout, the other kept its.
  together(*curl, third, 2);
  CHECK_EQ(third.accepted(), 3);
}

void testThePoolIsBounded() {
  // Twelve calls in flight at once make twelve handles. Eight are kept; the other four are
  // freed and their connections closed. Twelve at once again: eight kept connections, and
  // four new ones.
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  together(*curl, server, 12);
  CHECK_EQ(server.accepted(), 12);
  together(*curl, server, 12);
  CHECK_EQ(server.accepted(), 16);
  // And calls one after another need one.
  for (int i = 0; i < 20; ++i) CHECK(curl->sendOutcome(post(server.url())).status.ok());
  CHECK_EQ(server.accepted(), 16);
}

// 0.96.0: no redirect is followed. A request carries the player's bearer token and, for a
// sign-in, a password in its body. Until now the transport followed up to five redirects to
// any http or https host: a 307 or 308 sent the body there on every libcurl, and the
// Authorization header before libcurl 7.58.0 (another host) and 7.83.0 (another port or
// scheme of the same host). The re-discovery probe is such a request. The proof is the
// second server's own record: it was sent nothing.
void testNoRedirectIsFollowed() {
  auto curl = makeCurlTransport();
  for (const int status : {301, 302, 303, 307, 308}) {
    KeepAliveHttp elsewhere;
    KeepAliveHttp first;
    first.redirectStatus = status;
    first.location = elsewhere.url();
    HttpRequest request = post(first.url());
    request.body = R"({"query":"mutation { login(password: \"correct-horse\") }"})";
    request.headers.emplace_back("Authorization", "Bearer a-players-token");
    const HttpOutcome out = curl->sendOutcome(request);
    // The redirect is the answer: its status, to the caller, and nothing sent on.
    CHECK(out.status.ok());
    CHECK_EQ(out.response.status, status);
    CHECK_EQ(first.requests().size(), std::size_t{1});
    CHECK_EQ(elsewhere.accepted(), 0);
    CHECK(elsewhere.requests().empty());

    // A GET, as the REST route sends, the same.
    HttpRequest get;
    get.url = first.url();
    get.method = "GET";
    get.timeoutMs = 5000;
    get.headers.emplace_back("Authorization", "Bearer a-players-token");
    CHECK_EQ(curl->sendOutcome(get).response.status, status);
    CHECK_EQ(elsewhere.accepted(), 0);
  }
  // A redirect to the same server's own address is not followed either: one rule, no
  // case to get wrong.
  KeepAliveHttp self;
  self.redirectStatus = 307;
  self.location = self.url();
  CHECK_EQ(curl->sendOutcome(post(self.url())).response.status, 307);
  CHECK_EQ(self.requests().size(), std::size_t{1});
}

void testManyThreadsShareOneTransport() {
  // The transport is called from many threads: every call is answered, with its own body.
  auto curl = makeCurlTransport();
  KeepAliveHttp server;
  constexpr int kThreads = 6;
  constexpr int kCalls = 40;
  std::atomic<int> ok{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < kThreads; ++t) {
    threads.emplace_back([&, t] {
      for (int i = 0; i < kCalls; ++i) {
        HttpRequest request = post(server.url());
        request.body = "{\"thread\":" + std::to_string(t) + ",\"call\":" + std::to_string(i) + "}";
        const HttpOutcome out = curl->sendOutcome(request);
        if (out.status.ok() && out.response.status == 200 && out.response.body == server.body) ++ok;
      }
    });
  }
  for (std::thread& thread : threads) thread.join();
  CHECK_EQ(ok.load(), kThreads * kCalls);
  CHECK_EQ(server.requests().size(), static_cast<std::size_t>(kThreads * kCalls));
  // Never more connections than calls were in flight at once.
  CHECK(server.accepted() <= kThreads);
  CHECK(server.accepted() >= 1);
}

}  // namespace

int main() {
  if (!makeCurlTransport()) {
    std::puts("http_curl_reuse_test skipped: built without libcurl");
    return 0;
  }
  testCallsReuseOneConnection();
  testAHandleCarriesNothingToTheNextCall();
  testCookiesStayInTheSharedJar();
  testAConnectionTheServerClosedIsReplaced();
  testTheLimitsHoldOnAKeptHandle();
  testACallThatDoesNotReachDropsWhatWasKept();
  testThePoolIsBounded();
  testNoRedirectIsFollowed();
  testManyThreadsShareOneTransport();
  std::puts("http_curl_reuse_test OK");
  return 0;
}
