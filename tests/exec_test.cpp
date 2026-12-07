#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "crowdy/core/base64.hpp"
#include "crowdy/domains/exec.hpp"
#include "crowdy/graphql/auth_state.hpp"
#include "crowdy/graphql/dropped_read.hpp"
#include "crowdy/graphql/errors.hpp"
#include "crowdy/graphql/estate.hpp"
#include "crowdy/graphql/graphql_client.hpp"
#include "crowdy/graphql/http.hpp"
#include "crowdy/graphql/dispatcher.hpp"
#include "crowdy/graphql/json.hpp"
#ifndef CROWDY_NO_EXCEPTIONS
#include "crowdy/studio/runtime.hpp"
#endif
#include "test_util.hpp"

using namespace crowdy;
using namespace crowdy::domains;
using graphql::WebSocketEvent;
using graphql::WebSocketEventKind;

namespace {

std::string hex(std::string_view b) {
  static const char* digits = "0123456789abcdef";
  std::string out;
  for (unsigned char c : b) {
    out.push_back(digits[c >> 4]);
    out.push_back(digits[c & 0xf]);
  }
  return out;
}

std::string unhex(std::string_view h) {
  std::string out;
  auto nib = [](char c) { return c <= '9' ? c - '0' : c - 'a' + 10; };
  for (std::size_t i = 0; i + 1 < h.size(); i += 2) out.push_back(static_cast<char>((nib(h[i]) << 4) | nib(h[i + 1])));
  return out;
}

// ---- the golden frames (ck-exec crates/ckx-proto/tests/client-frames.json, byte for byte:
// ck-exec 0.27.0 since CrowdyCPP 0.97.0, with the vouch frame and its replies) ----

void testGoldenFrames() {
  std::ifstream in(std::string(CROWDY_PARITY_FIXTURE_DIR) + "/exec-client-frames.json");
  std::stringstream text;
  text << in.rdbuf();
  graphql::Json fx = graphql::Json::parse(text.str());
  CHECK(fx.ok());
  CHECK(fx["client"].size() > 0);
  fx["client"].forEach([](graphql::Json e) {
    graphql::Json f = e["frame"];
    const std::string kind = f["kind"].asString();
    exec_wire::ClientFrame c;
    if (kind == "ping") {
      c.kind = exec_wire::ClientFrame::Kind::Ping;
      c.rid = static_cast<std::uint32_t>(f["nonce"].asInt64());
    } else if (kind == "vouch") {
      // vouch (0x06): rid:u32 player:u64 pass:str16, and nothing after the pass.
      c.kind = exec_wire::ClientFrame::Kind::Vouch;
      c.rid = static_cast<std::uint32_t>(f["rid"].asInt64());
      c.player = std::strtoull(f["player"].asString().c_str(), nullptr, 10);
      c.payload = f["pass"].asString();
    } else {
      const bool call = kind == "call" || kind == "callAs";
      c.kind = kind == "call" ? exec_wire::ClientFrame::Kind::Call
               : kind == "callAs" ? exec_wire::ClientFrame::Kind::CallAs
               : kind == "subscribe" ? exec_wire::ClientFrame::Kind::Subscribe
                                     : exec_wire::ClientFrame::Kind::Unsubscribe;
      c.rid = static_cast<std::uint32_t>(f["rid"].asInt64());
      // A u64, so the fixture writes it as a decimal string.
      if (kind == "callAs") c.player = std::strtoull(f["player"].asString().c_str(), nullptr, 10);
      c.nodeType = f["nodeType"].asString();
      c.key = f["key"].asString();
      c.method = call ? f["method"].asString() : f["topic"].asString();
      c.payload = unhex(f["payloadHex"].asString());
    }
    Result<std::string> bytes = exec_wire::encode(c);
    CHECK(bytes.ok());
    CHECK_EQ(hex(bytes.value()), e["hex"].asString());
  });
  CHECK(fx["server"].size() > 0);
  fx["server"].forEach([](graphql::Json e) {
    graphql::Json f = e["frame"];
    Result<exec_wire::ServerFrame> got = exec_wire::decode(unhex(e["hex"].asString()));
    CHECK(got.ok());
    const std::string kind = f["kind"].asString();
    if (kind == "reply") {
      CHECK(got->kind == exec_wire::ServerFrame::Kind::Reply);
      CHECK_EQ(got->rid, static_cast<std::uint32_t>(f["rid"].asInt64()));
      CHECK_EQ(got->status, static_cast<std::uint8_t>(f["status"].asInt64()));
      CHECK_EQ(hex(got->payload), f["payloadHex"].asString());
    } else if (kind == "push") {
      CHECK(got->kind == exec_wire::ServerFrame::Kind::Push);
      CHECK_EQ(got->nodeType, f["nodeType"].asString());
      CHECK_EQ(got->key, f["key"].asString());
      CHECK_EQ(got->topic, f["topic"].asString());
      CHECK_EQ(hex(got->payload), f["payloadHex"].asString());
    } else {
      CHECK(got->kind == exec_wire::ServerFrame::Kind::Pong);
      CHECK_EQ(got->rid, static_cast<std::uint32_t>(f["nonce"].asInt64()));
    }
  });
  CHECK(!exec_wire::decode(unhex("8101")).ok());
  CHECK(!exec_wire::decode(unhex("99")).ok());
  exec_wire::ClientFrame tooLong{exec_wire::ClientFrame::Kind::Call, 1, std::string(256, 'x'), "", "m", ""};
  CHECK(!exec_wire::encode(tooLong).ok());

  // call-as (0x05): rid:u32 player:u64 type:str8 key:str16 method:str8 payload:rest, every
  // integer little endian as in a call. The fixture must carry it.
  int callAsCases = 0;
  bool playerZero = false;
  fx["client"].forEach([&](graphql::Json e) {
    if (e["frame"]["kind"].asString() != "callAs") return;
    ++callAsCases;
    if (e["frame"]["player"].asString() == "0") playerZero = true;  // the server's own call
  });
  CHECK_EQ(callAsCases, 3);
  CHECK(playerZero);

  // vouch (0x06, ck-exec 0.27.0): the fixture must carry it, with a player id past 2^53,
  // and the three replies a server reads: ok to a vouch, PASS_INVALID to a vouch, and
  // PASS_REQUIRED to a call-as. An unknown kind above would have encoded as an
  // unsubscribe and failed its hex, so a new frame in ck-exec's file cannot pass unseen.
  int vouchCases = 0;
  bool vouchPast53 = false;
  fx["client"].forEach([&](graphql::Json e) {
    if (e["frame"]["kind"].asString() != "vouch") return;
    ++vouchCases;
    if (e["frame"]["player"].asString() == "18446744073709551614") vouchPast53 = true;
    CHECK_EQ(e["hex"].asString().substr(0, 2), std::string("06"));
  });
  CHECK_EQ(vouchCases, 2);
  CHECK(vouchPast53);
  int passRequired = 0;
  int passInvalid = 0;
  int vouchOk = 0;
  fx["server"].forEach([&](graphql::Json e) {
    if (e["frame"]["kind"].asString() != "reply") return;
    Result<exec_wire::ServerFrame> got = exec_wire::decode(unhex(e["hex"].asString()));
    CHECK(got.ok());
    const ExecReply r{execStatusFromWire(got->status), got->payload};
    const std::string name = e["name"].asString();
    if (name == "reply denied: a call-as that needs a pass") {
      ++passRequired;
      CHECK(r.passRequired());
      CHECK(!r.passInvalid());
      CHECK(!r.ok());
      CHECK(r.status == ExecStatus::Denied);
    } else if (name == "reply denied: a vouch whose pass was not taken") {
      ++passInvalid;
      CHECK(r.passInvalid());
      CHECK(!r.passRequired());
      CHECK_EQ(r.message(), std::string("PASS_INVALID: the pass has expired"));
    } else if (name == "reply ok to a vouch, empty payload") {
      ++vouchOk;
      CHECK(r.ok());
      CHECK(r.payload.empty());
      CHECK(!r.passRequired() && !r.passInvalid());
    } else {
      // No other reply of the fixture reads as either.
      CHECK(!r.passRequired() && !r.passInvalid());
    }
  });
  CHECK_EQ(passRequired, 1);
  CHECK_EQ(passInvalid, 1);
  CHECK_EQ(vouchOk, 1);

  // The layout, case by case, beyond ck-exec's file: the longest pass a gateway decodes
  // (2,048 bytes, length 0x0800 little endian), and one byte more, which is not encoded
  // because a host ends the session that sends it.
  {
    exec_wire::ClientFrame longest{exec_wire::ClientFrame::Kind::Vouch, 3, {}, {}, {},
                                   std::string(kExecPlayerPassMaxBytes, 'p')};
    longest.player = 0x0102030405060708ULL;
    Result<std::string> bytes = exec_wire::encode(longest);
    CHECK(bytes.ok());
    CHECK_EQ(bytes.value().size(), 1u + 4u + 8u + 2u + kExecPlayerPassMaxBytes);
    CHECK_EQ(hex(bytes.value().substr(0, 15)), "06" "03000000" "0807060504030201" "0008");
    CHECK_EQ(bytes.value().substr(15), std::string(kExecPlayerPassMaxBytes, 'p'));
    exec_wire::ClientFrame over = longest;
    over.payload.push_back('p');
    CHECK(!exec_wire::encode(over).ok());
    // The names are not part of a vouch: whatever a frame holds there is not sent.
    exec_wire::ClientFrame named = longest;
    named.nodeType = "arena";
    named.key = "k";
    named.method = "m";
    CHECK_EQ(exec_wire::encode(named).value(), bytes.value());
  }

  // Cases ck-exec's file does not hold, computed from the frame's layout by a script (Python
  // struct.pack) when this SDK's encoder was written: the largest player id, a player id
  // just past 2^53 with a multi-byte key, and an empty key with an empty payload.
  struct Extra {
    std::uint32_t rid;
    std::uint64_t player;
    const char* nodeType;
    const char* key;
    const char* method;
    const char* payloadHex;
    const char* hex;
  };
  const Extra extras[] = {
      {7, 4242ULL, "player", "p-4242", "report", "81a27870cd0100",
       "0507000000921000000000000006706c617965720600702d34323432067265706f727481a27870cd0100"},
      {4294967295u, 18446744073709551615ULL, "arena", "", "state", "",
       "05ffffffffffffffffffffffff056172656e610000057374617465"},
      {300, 9007199254740993ULL, "mobs", "zone-\xc3\xa9\xc3\xa8\xe2\x98\x83", "state", "c0",
       "052c0100000100000000002000046d6f62730c007a6f6e652dc3a9c3a8e29883057374617465c0"},
  };
  for (const Extra& x : extras) {
    exec_wire::ClientFrame f{exec_wire::ClientFrame::Kind::CallAs, x.rid, x.nodeType, x.key, x.method,
                             unhex(x.payloadHex)};
    f.player = x.player;
    Result<std::string> encoded = exec_wire::encode(f);
    CHECK(encoded.ok());
    CHECK_EQ(hex(encoded.value()), std::string(x.hex));
  }
  exec_wire::ClientFrame as{exec_wire::ClientFrame::Kind::CallAs, 0x01020304, "t", "k", "m", "\xc0"};
  as.player = 0x1112131415161718ULL;
  Result<std::string> asBytes = exec_wire::encode(as);
  CHECK(asBytes.ok());
  CHECK_EQ(hex(asBytes.value()), "05" "04030201" "1817161514131211" "0174" "01006b" "016d" "c0");
  // The same call as the server's own (0x01) is those bytes without the player.
  as.kind = exec_wire::ClientFrame::Kind::Call;
  CHECK_EQ(hex(exec_wire::encode(as).value()), "01" "04030201" "0174" "01006b" "016d" "c0");
  as.kind = exec_wire::ClientFrame::Kind::CallAs;
  as.method = std::string(256, 'x');
  CHECK(!exec_wire::encode(as).ok());
}

void testStatusesAndDigests() {
  CHECK_EQ(execStatusName(execStatusFromWire(3)), "Moved");
  CHECK_EQ(execStatusName(execStatusFromWire(12)), "AppPaused");
  CHECK_EQ(execStatusName(execStatusFromWire(13)), "AppDisabled");
  CHECK_EQ(execStatusName(execStatusFromWire(14)), "TypeDisabled");
  CHECK(!execStatusRetryable(ExecStatus::AppPaused));
  CHECK(execStatusFromWire(200) == ExecStatus::Unknown);
  CHECK(execStatusRetryable(ExecStatus::Busy));
  CHECK(!execStatusRetryable(ExecStatus::AppError));

  const std::string refusal =
      "rate limited: a player may make 120 calls per 10000 ms to an app on one host; retry in 250 ms";
  ExecReply limited{ExecStatus::Busy, refusal};
  CHECK(limited.retryable());
  CHECK(limited.rateLimited());
  CHECK(limited.retryAfterMs() == std::optional<long>(250));
  ExecReply full{ExecStatus::Busy, "mailbox full"};
  CHECK(full.retryable());
  CHECK(!full.rateLimited());
  CHECK(!full.retryAfterMs().has_value());
  CHECK((ExecReply{ExecStatus::RateLimited, "slow down"}.rateLimited()));
  CHECK(!(ExecReply{ExecStatus::Busy, "rate limited: retry in soon"}.retryAfterMs().has_value()));
  // A gateway's wait is a server's word: it counts up to kMaxRetryAfterWaitMs (30 s), which
  // is what the kit's runtime then holds its calls for at most.
  CHECK((ExecReply{ExecStatus::Busy, "rate limited: retry in 30000 ms"}.retryAfterMs()) == std::optional<long>(30000));
  CHECK((ExecReply{ExecStatus::Busy, "rate limited: retry in 30001 ms"}.retryAfterMs()) == std::optional<long>(30000));
  CHECK((ExecReply{ExecStatus::Busy, "rate limited: retry in 86400000000 ms"}.retryAfterMs()) ==
        std::optional<long>(30000));
  CHECK((ExecReply{ExecStatus::Busy, "rate limited: retry in 99999999999999999999999999999999999 ms"}
             .retryAfterMs()) == std::optional<long>(30000));
  CHECK((ExecReply{ExecStatus::Busy, "rate limited: retry in 0 ms"}.retryAfterMs()) == std::optional<long>(0));
  CHECK(!(ExecReply{ExecStatus::Busy, "rate limited: retry in -5 ms"}.retryAfterMs().has_value()));
  CHECK((ExecReply{ExecStatus::Unavailable, "no host for this app: PLATFORM_BUSY, retry in 86400000000 ms: busy"}
             .retryAfterMs()) == std::optional<long>(30000));
  {
    // The waits the Studio runner, the Studio runtime and waitForModBuild read a dropped
    // build-status read again after come from these two, bounded the same way.
    const auto busyFor = [](std::int64_t ms) {
      graphql::GraphQLOutcome out;
      out.kind = graphql::GraphQLErrorKind::GraphQL;
      graphql::GraphQLErrorDetail busy;
      busy.code = "PLATFORM_BUSY";
      busy.blame = "PLATFORM";
      busy.retryAfterMs = ms;
      out.errors.push_back(busy);
      return out;
    };
    CHECK_EQ(graphql::detail::retryAfterMsOf(busyFor(750)), 750);
    CHECK_EQ(graphql::detail::retryAfterMsOf(busyFor(86'400'000'000LL)), kMaxRetryAfterWaitMs);
    CHECK_EQ(graphql::detail::retryAfterMsOf(busyFor(INT64_MAX)), kMaxRetryAfterWaitMs);
    CHECK_EQ(graphql::detail::retryAfterMsOf(busyFor(0)), 0);
    CHECK_EQ(graphql::detail::retryAfterMsOf(busyFor(-1)), 0);
    CHECK_EQ(graphql::detail::retryAfterMsOf(busyFor(INT64_MIN)), 0);
#ifndef CROWDY_NO_EXCEPTIONS
    const std::pair<std::int64_t, std::int64_t> hints[] = {
        {750, 750}, {86'400'000'000LL, kMaxRetryAfterWaitMs}, {0, 0}, {-1, 0}};
    for (const auto& [asked, waited] : hints) {
      std::int64_t wait = -7;
      bool dropped = false;
      try {
        throw graphql::CrowdyGraphQLError(busyFor(asked).errors);
      } catch (...) {
        dropped = graphql::detail::isDroppedReadException(&wait);
      }
      CHECK(dropped);
      CHECK_EQ(wait, waited);
    }
#endif
  }
  CHECK(!(ExecReply{ExecStatus::Denied, refusal}.rateLimited()));
  CHECK_EQ(execSha256Hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK_EQ(execSha256Hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK_EQ(execSha256Hex(unhex("0061736d01000000")), "93a44bbb96c751218e4c00d479e4c14358122a389acca16205b1e4d0dc5f9476");
  CHECK_EQ(execSha256Hex(std::string(1000, 'a')), "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
}

// ---- the connection, on a fake transport ----

struct FakeConn : graphql::IWebSocketConnection {
  std::string url;
  std::string subprotocol;
  std::mutex mu;
  graphql::WebSocketEventCallback cb;
  std::vector<std::string> sent;
  bool closed = false;

  void start(graphql::WebSocketEventCallback c) override {
    std::lock_guard lock(mu);
    cb = std::move(c);
  }
  Status send(graphql::WebSocketFrame f) override {
    std::lock_guard lock(mu);
    sent.push_back(std::move(f.payload));
    return Errc::Ok;
  }
  void close(std::uint16_t, std::string_view) override {
    std::lock_guard lock(mu);
    closed = true;
  }
  void emit(WebSocketEvent ev) {
    graphql::WebSocketEventCallback c;
    {
      std::lock_guard lock(mu);
      c = cb;
    }
    if (c) c(std::move(ev));
  }
  void open() {
    WebSocketEvent ev;
    ev.kind = WebSocketEventKind::Open;
    emit(ev);
  }
  void deliver(std::string bytes) {
    WebSocketEvent ev;
    ev.kind = WebSocketEventKind::Frame;
    ev.frame = {graphql::WebSocketFrameKind::Binary, std::move(bytes)};
    emit(ev);
  }
  void drop() {
    WebSocketEvent ev;
    ev.kind = WebSocketEventKind::Close;
    ev.close.code = 1006;
    emit(ev);
  }
  std::vector<std::string> frames() {
    std::lock_guard lock(mu);
    return sent;
  }
};

struct FakeTransport : graphql::IWebSocketTransport {
  std::mutex mu;
  std::vector<std::shared_ptr<FakeConn>> conns;

  std::shared_ptr<graphql::IWebSocketConnection> createConnection(const graphql::WebSocketConnectRequest& r) override {
    auto c = std::make_shared<FakeConn>();
    c->url = r.url;
    c->subprotocol = r.subprotocol;
    std::lock_guard lock(mu);
    conns.push_back(c);
    return c;
  }
  std::shared_ptr<FakeConn> at(std::size_t i) {
    std::lock_guard lock(mu);
    return i < conns.size() ? conns[i] : nullptr;
  }
  std::size_t count() {
    std::lock_guard lock(mu);
    return conns.size();
  }
};

/// A sent client frame, parsed back.
struct Sent {
  std::uint8_t tag = 0;
  std::uint32_t rid = 0;
  std::string nodeType, key, name, payload;
};

Sent parse(const std::string& b) {
  Sent s;
  std::size_t at = 0;
  s.tag = static_cast<std::uint8_t>(b[at++]);
  for (int i = 0; i < 4; ++i) s.rid |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(b[at++])) << (8 * i);
  if (s.tag == 0x04) return s;
  const std::size_t tl = static_cast<std::uint8_t>(b[at++]);
  s.nodeType = b.substr(at, tl);
  at += tl;
  const std::size_t kl = static_cast<std::uint8_t>(b[at]) | (static_cast<std::size_t>(static_cast<std::uint8_t>(b[at + 1])) << 8);
  at += 2;
  s.key = b.substr(at, kl);
  at += kl;
  const std::size_t nl = static_cast<std::uint8_t>(b[at++]);
  s.name = b.substr(at, nl);
  at += nl;
  s.payload = b.substr(at);
  return s;
}

std::string reply(std::uint32_t rid, std::uint8_t status, std::string payload) {
  std::string out(1, static_cast<char>(0x81));
  for (int i = 0; i < 4; ++i) out.push_back(static_cast<char>((rid >> (8 * i)) & 0xff));
  out.push_back(static_cast<char>(status));
  return out + payload;
}

std::string push(std::string_view t, std::string_view k, std::string_view topic, std::string payload) {
  std::string out(1, static_cast<char>(0x82));
  out.push_back(static_cast<char>(t.size()));
  out.append(t);
  out.push_back(static_cast<char>(k.size() & 0xff));
  out.push_back(static_cast<char>(k.size() >> 8));
  out.append(k);
  out.push_back(static_cast<char>(topic.size()));
  out.append(topic);
  return out + payload;
}

template <typename Fn>
bool until(graphql::Dispatcher& d, Fn&& done, int ms = 3000) {
  const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
  while (std::chrono::steady_clock::now() < end) {
    d.drain();
    if (done()) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  d.drain();
  return done();
}

/// The newest frame on `c` whose tag is `tag`.
std::optional<Sent> last(const std::shared_ptr<FakeConn>& c, std::uint8_t tag) {
  std::optional<Sent> found;
  for (const auto& b : c->frames()) {
    Sent s = parse(b);
    if (s.tag == tag) found = s;
  }
  return found;
}

void testConnection() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  std::atomic<int> dials{0};
  ExecDial dial = [&dials](std::function<void(Result<ExecEndpoint>)> found) {
    const int n = ++dials;
    // The second token carries characters a query string must escape.
    found(ExecEndpoint{"wss://gw" + std::to_string(n) + ".example/", "tok" + std::to_string(n) + (n == 2 ? "+/=&" : ""),
                       "host-" + std::to_string(n)});
  };
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  opts.initialReconnectDelayMs = 10;
  auto conn = std::make_shared<ExecConnection>(transport, dispatcher, dial, opts);
  std::vector<std::string> reconnected;
  conn->onReconnect([&](std::string h) { reconnected.push_back(std::move(h)); });

  // A call made before the socket opens waits for it.
  std::optional<ExecReply> r1;
  conn->call("arena", "m1", "hit", graphql::JVal::object({{"weapon", graphql::JVal(2)}}), [&](ExecReply r) { r1 = r; });
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  auto c1 = transport->at(0);
  CHECK_EQ(c1->url, "wss://gw1.example/v1/connect?token=tok1");
  CHECK_EQ(c1->subprotocol, "");
  CHECK(c1->frames().empty());
  c1->open();
  auto call = last(c1, 0x01);
  CHECK(call.has_value());
  CHECK_EQ(call->name, "hit");
  CHECK_EQ(graphql::Json::fromMsgpack(call->payload)["weapon"].asInt64(), 2);
  c1->deliver(reply(call->rid, 0, graphql::Json::parse(R"({"hp":9})").toMsgpack()));
  CHECK(until(*dispatcher, [&] { return r1.has_value(); }));
  CHECK(r1->ok());
  CHECK_EQ(r1->value()["hp"].asInt64(), 9);
  CHECK_EQ(conn->host(), "host-1");

  // A refusal carries the platform status and the handler's message.
  std::optional<ExecReply> r2;
  conn->callRaw("arena", "m1", "fail", "", [&](ExecReply r) { r2 = r; });
  call = last(c1, 0x01);
  c1->deliver(reply(call->rid, 1, "asked to fail"));
  CHECK(until(*dispatcher, [&] { return r2.has_value(); }));
  CHECK(r2->status == ExecStatus::AppError);
  CHECK_EQ(r2->message(), "asked to fail");

  // A call over the player's call limit is Busy with its retry hint, and is not sent again.
  std::optional<ExecReply> limited;
  const auto sentBefore = c1->frames().size();
  conn->callRaw("arena", "m1", "spam", "", [&](ExecReply r) { limited = r; });
  call = last(c1, 0x01);
  c1->deliver(reply(call->rid, 2,
                    "rate limited: a player may make 120 calls per 10000 ms to an app on one host; retry in 250 ms"));
  CHECK(until(*dispatcher, [&] { return limited.has_value(); }));
  CHECK(limited->status == ExecStatus::Busy);
  CHECK(limited->rateLimited());
  CHECK(limited->retryAfterMs() == std::optional<long>(250));
  dispatcher->drain();
  CHECK_EQ(c1->frames().size(), sentBefore + 1);

  // Pushes reach the handler decoded.
  std::vector<std::int64_t> hps;
  std::optional<ExecReply> subbed;
  const auto handle = conn->subscribe("arena", "m1", "hp", [&](const ExecPush& p) { hps.push_back(p.value()["hp"].asInt64()); },
                                      [&](ExecReply r) { subbed = r; });
  auto sub = last(c1, 0x02);
  CHECK(sub.has_value());
  CHECK_EQ(sub->name, "hp");
  c1->deliver(reply(sub->rid, 0, ""));
  c1->deliver(push("arena", "m1", "hp", graphql::Json::parse(R"({"hp":7})").toMsgpack()));
  CHECK(until(*dispatcher, [&] { return subbed.has_value() && hps.size() == 1; }));
  CHECK(subbed->ok());
  CHECK_EQ(hps[0], 7);

  // The host goes away with a call in flight: a new host, the call sent again there,
  // the subscription renewed.
  std::optional<ExecReply> r3;
  conn->call("arena", "m1", "state", graphql::JVal(), [&](ExecReply r) { r3 = r; });
  CHECK(last(c1, 0x01)->name == "state");
  c1->drop();
  CHECK(until(*dispatcher, [&] { return transport->count() == 2; }));
  auto c2 = transport->at(1);
  CHECK_EQ(c2->url, "wss://gw2.example/v1/connect?token=tok2%2B%2F%3D%26");
  c2->open();
  CHECK(until(*dispatcher, [&] { return reconnected.size() == 1; }));
  CHECK_EQ(reconnected[0], "host-2");
  auto renewed = last(c2, 0x02);
  CHECK(renewed.has_value());
  CHECK_EQ(renewed->name, "hp");
  auto again = last(c2, 0x01);
  CHECK(again.has_value());
  CHECK_EQ(again->name, "state");
  c2->deliver(reply(again->rid, 0, graphql::Json::parse("5").toMsgpack()));
  CHECK(until(*dispatcher, [&] { return r3.has_value(); }));
  CHECK(r3->ok());
  CHECK_EQ(r3->value().asInt64(), 5);

  // Moved: once, on the host the Game API picks now.
  std::optional<ExecReply> r4;
  conn->call("arena", "m1", "state", graphql::JVal(), [&](ExecReply r) { r4 = r; });
  auto moved = last(c2, 0x01);
  c2->deliver(reply(moved->rid, 3, "moved"));
  CHECK(until(*dispatcher, [&] { return transport->count() == 3; }));
  auto c3 = transport->at(2);
  c3->open();
  CHECK(until(*dispatcher, [&] { return last(c3, 0x01).has_value(); }));
  auto retried = last(c3, 0x01);
  c3->deliver(reply(retried->rid, 0, graphql::Json::parse("6").toMsgpack()));
  CHECK(until(*dispatcher, [&] { return r4.has_value(); }));
  CHECK(r4->ok());
  CHECK_EQ(r4->value().asInt64(), 6);
  CHECK_EQ(conn->host(), "host-3");

  // The last handler gone, the gateway is told.
  conn->unsubscribe(handle);
  CHECK(until(*dispatcher, [&] { return last(c3, 0x03).has_value(); }));

  // Closed: calls in flight fail, nothing reconnects.
  std::optional<ExecReply> r5;
  conn->call("arena", "m1", "state", graphql::JVal(), [&](ExecReply r) { r5 = r; });
  conn->close();
  CHECK(until(*dispatcher, [&] { return r5.has_value(); }));
  CHECK(r5->status == ExecStatus::Unavailable);
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  CHECK_EQ(transport->count(), 3u);
}

// ---- a server connection (ck-exec 0.25.0): the organization's own calls, and call-as ----

void testServerConnection() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  opts.initialReconnectDelayMs = 10;

  // From an execConnectAsServer result: the gateway, the connect token and the host.
  auto server = ExecConnection::openAsServer(
      transport, dispatcher, ExecEndpoint{"wss://gw.example", "server-token", "host-s"}, opts);
  CHECK(server->isServer());
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  auto c1 = transport->at(0);
  CHECK_EQ(c1->url, "wss://gw.example/v1/connect?token=server-token");
  c1->open();
  CHECK(until(*dispatcher, [&] { return server->connected(); }));
  CHECK_EQ(server->host(), "host-s");

  // callAsRaw: client frame 0x05, the player between the request id and the names.
  std::optional<ExecReply> asReply;
  const std::string payload = unhex("81a27870cd0100");
  server->callAsRaw(4242, "player", "p-4242", "report", payload, [&](ExecReply r) { asReply = r; });
  CHECK(until(*dispatcher, [&] { return !c1->frames().empty(); }));
  CHECK_EQ(c1->frames().size(), 1u);
  const std::string sent = c1->frames()[0];
  // rid 1 (the connection's first request), player 4242, "player", "p-4242", "report".
  CHECK_EQ(hex(sent), "05" "01000000" "9210000000000000" "06706c61796572" "0600702d34323432" "067265706f7274"
                      "81a27870cd0100");
  // Answered like any call, by its request id.
  c1->deliver(reply(1, 0, graphql::Json::parse(R"({"ok":true})").toMsgpack()));
  CHECK(until(*dispatcher, [&] { return asReply.has_value(); }));
  CHECK(asReply->ok());
  CHECK(asReply->value()["ok"].asBool());

  // callAs: the arguments as MessagePack, and a refusal with the hub's message.
  std::optional<ExecReply> denied;
  server->callAs(18446744073709551615ULL, "arena", "", "state",
                 graphql::JVal::object({{"weapon", graphql::JVal(2)}}), [&](ExecReply r) { denied = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 2; }));
  const std::string second = c1->frames()[1];
  CHECK_EQ(hex(second.substr(0, 13)), "05" "02000000" "ffffffffffffffff");
  CHECK_EQ(hex(second.substr(13, 14)), "056172656e61" "0000" "057374617465");
  CHECK_EQ(graphql::Json::fromMsgpack(second.substr(27))["weapon"].asInt64(), 2);
  c1->deliver(reply(2, 6, "built for an earlier ABI"));
  CHECK(until(*dispatcher, [&] { return denied.has_value(); }));
  CHECK(denied->status == ExecStatus::Denied);
  CHECK_EQ(denied->message(), "built for an earlier ABI");

  // A plain call on the same connection is the server's own: frame 0x01, no player.
  std::optional<ExecReply> own;
  server->callRaw("arena", "m1", "state", "", [&](ExecReply r) { own = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 3; }));
  CHECK_EQ(hex(c1->frames()[2]), "01" "03000000" "056172656e61" "02006d31" "057374617465");
  c1->deliver(reply(3, 0, ""));
  CHECK(until(*dispatcher, [&] { return own.has_value(); }));
  CHECK(own->ok());

  // A name longer than its length prefix is refused before anything is sent.
  std::optional<ExecReply> tooLong;
  server->callAsRaw(1, std::string(256, 'x'), "", "m", "", [&](ExecReply r) { tooLong = r; });
  CHECK(until(*dispatcher, [&] { return tooLong.has_value(); }));
  CHECK(tooLong->status == ExecStatus::BadRequest);
  CHECK_EQ(c1->frames().size(), 3u);
  server->close();

  // On a player's connection callAs is refused here: nothing is sent, and the reply says why.
  auto player = ExecConnection::open(transport, dispatcher, ExecEndpoint{"wss://gw.example", "player-token", "host-p"},
                                     opts);
  CHECK(!player->isServer());
  CHECK(until(*dispatcher, [&] { return transport->count() == 2; }));
  auto c2 = transport->at(1);
  c2->open();
  CHECK(until(*dispatcher, [&] { return player->connected(); }));
  std::optional<ExecReply> refused;
  player->callAsRaw(4242, "player", "p-4242", "report", payload, [&](ExecReply r) { refused = r; });
  CHECK(until(*dispatcher, [&] { return refused.has_value(); }));
  CHECK(refused->status == ExecStatus::Denied);
  CHECK(refused->message().find("server connection") != std::string::npos);
  std::optional<ExecReply> refusedJson;
  player->callAs(4242, "player", "p-4242", "report", graphql::JVal::object({}), [&](ExecReply r) { refusedJson = r; });
  CHECK(until(*dispatcher, [&] { return refusedJson.has_value(); }));
  CHECK(refusedJson->status == ExecStatus::Denied);
  CHECK(c2->frames().empty());
  // Its plain calls still go.
  player->callRaw("arena", "m1", "state", "", {});
  CHECK(until(*dispatcher, [&] { return c2->frames().size() == 1; }));
  CHECK_EQ(static_cast<int>(static_cast<std::uint8_t>(c2->frames()[0][0])), 0x01);
  player->close();

  // Over a dialer the server connection reconnects with a fresh connect token, and a call-as
  // caught by the lost connection goes again once, as a call does.
  std::atomic<int> dials{0};
  ExecDial dial = [&dials](std::function<void(Result<ExecEndpoint>)> found) {
    const int n = ++dials;
    found(ExecEndpoint{"wss://gw.example", "server-token-" + std::to_string(n), "host-" + std::to_string(n)});
  };
  auto redialing = ExecConnection::connectAsServer(transport, dispatcher, dial, opts);
  CHECK(redialing->isServer());
  CHECK(until(*dispatcher, [&] { return transport->count() == 3; }));
  auto c3 = transport->at(2);
  CHECK_EQ(c3->url, "wss://gw.example/v1/connect?token=server-token-1");
  c3->open();
  std::optional<ExecReply> again;
  redialing->callAsRaw(77, "player", "p-77", "report", "", [&](ExecReply r) { again = r; });
  CHECK(until(*dispatcher, [&] { return c3->frames().size() == 1; }));
  CHECK_EQ(hex(c3->frames()[0].substr(0, 13)), "05" "01000000" "4d00000000000000");
  c3->drop();
  CHECK(until(*dispatcher, [&] { return transport->count() == 4; }));
  auto c4 = transport->at(3);
  CHECK_EQ(c4->url, "wss://gw.example/v1/connect?token=server-token-2");
  c4->open();
  CHECK(until(*dispatcher, [&] { return c4->frames().size() == 1; }));
  CHECK_EQ(hex(c4->frames()[0]), hex(c3->frames()[0]));
  c4->deliver(reply(1, 0, ""));
  CHECK(until(*dispatcher, [&] { return again.has_value(); }));
  CHECK(again->ok());
  redialing->close();

  // openAsServer never reconnects, whatever ExecConnectOptions::reconnect says (as open
  // does not): the one connect token it holds lasts a minute. A call caught by the lost
  // socket fails; nothing is dialed until the game server asks for something again.
  {
    ExecConnectOptions wantsReconnect = opts;
    wantsReconnect.reconnect = true;
    const std::size_t before = transport->count();
    auto fixed = ExecConnection::openAsServer(
        transport, dispatcher, ExecEndpoint{"wss://gw.example", "server-token-fixed", "host-f"}, wantsReconnect);
    CHECK(until(*dispatcher, [&] { return transport->count() == before + 1; }));
    auto socket = transport->at(before);
    socket->open();
    CHECK(until(*dispatcher, [&] { return fixed->connected(); }));
    std::optional<ExecReply> caught;
    fixed->callAsRaw(4242, "player", "p-4242", "report", "", [&](ExecReply r) { caught = r; });
    CHECK(until(*dispatcher, [&] { return socket->frames().size() == 1; }));
    socket->drop();
    CHECK(until(*dispatcher, [&] { return caught.has_value(); }));
    CHECK(caught->status == ExecStatus::Unavailable);  // failed: it is not sent again
    CHECK(!fixed->connected());
    // Well past the reconnect delay (10 ms here), nothing was dialed.
    const auto wait = std::chrono::steady_clock::now() + std::chrono::milliseconds(150);
    while (std::chrono::steady_clock::now() < wait) {
      dispatcher->drain();
      std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    CHECK_EQ(transport->count(), before + 1);
    CHECK(!fixed->connected());
    fixed->close();
  }
}

// ---- the player pass on a server connection (0.97.0, ck-exec 0.27.0, cks-minecraft-mod MC-35) ----

void testVouch() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  opts.initialReconnectDelayMs = 10;
  const std::string pass = "aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl";

  std::atomic<int> dials{0};
  ExecDial dial = [&dials](std::function<void(Result<ExecEndpoint>)> found) {
    const int n = ++dials;
    found(ExecEndpoint{"wss://gw.example", "server-token-" + std::to_string(n), "host-" + std::to_string(n)});
  };
  auto server = ExecConnection::connectAsServer(transport, dispatcher, dial, opts);
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  auto c1 = transport->at(0);
  c1->open();
  CHECK(until(*dispatcher, [&] { return server->connected(); }));

  // THE SDK NEVER VOUCHES BY ITSELF: connecting, a call and a call-as send no frame 0x06.
  // A host before ck-exec 0.27.0 ends the session that sends one.
  server->callRaw("arena", "m1", "state", "", {});
  server->callAsRaw(42, "player", "p-42", "report", "", {});
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 2; }));
  for (const std::string& frame : c1->frames()) CHECK(static_cast<std::uint8_t>(frame[0]) != 0x06);
  c1->deliver(reply(1, 0, ""));
  c1->deliver(reply(2, 0, ""));

  // vouch: client frame 0x06, the bytes of ck-exec's first case but for the request id.
  std::optional<ExecReply> vouched;
  server->vouch(42, pass, [&](ExecReply r) { vouched = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 3; }));
  CHECK_EQ(hex(c1->frames()[2]),
           "06" "03000000" "2a00000000000000" "1e00"
           "614756685a4756792e593278686157317a2e63326c6e626d463064584a6c");
  c1->deliver(reply(3, 0, ""));
  CHECK(until(*dispatcher, [&] { return vouched.has_value(); }));
  CHECK(vouched->ok());
  CHECK(!vouched->passInvalid() && !vouched->passRequired());

  // A refusal the caller can read: the gateway did not take the pass.
  std::optional<ExecReply> expired;
  server->vouch(42, pass, [&](ExecReply r) { expired = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 4; }));
  c1->deliver(reply(4, 6, "PASS_INVALID: the pass has expired"));
  CHECK(until(*dispatcher, [&] { return expired.has_value(); }));
  CHECK(expired->status == ExecStatus::Denied);
  CHECK(expired->passInvalid());
  CHECK(!expired->passRequired());
  CHECK_EQ(expired->message(), std::string("PASS_INVALID: the pass has expired"));

  // A call-as an app refuses for want of a pass: no handler ran, and the reply says which.
  std::optional<ExecReply> wanted;
  server->callAs(43, "player", "p-43", "report", graphql::JVal::object({}), [&](ExecReply r) { wanted = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 5; }));
  c1->deliver(reply(5, 6, "PASS_REQUIRED: this app takes a call for a player only with the player's pass"));
  CHECK(until(*dispatcher, [&] { return wanted.has_value(); }));
  CHECK(wanted->passRequired());
  CHECK(!wanted->passInvalid());
  CHECK(!wanted->retryable());

  // A vouch counts toward the connection's call limit, and says when to come back.
  std::optional<ExecReply> limited;
  server->vouch(44, pass, [&](ExecReply r) { limited = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 6; }));
  c1->deliver(reply(6, 2, "rate limited: retry in 800 ms"));
  CHECK(until(*dispatcher, [&] { return limited.has_value(); }));
  CHECK(limited->rateLimited());
  CHECK_EQ(limited->retryAfterMs().value_or(0), 800L);

  // A pass that is empty or too long is not sent: a host ends the session of a vouch it
  // cannot decode. The caller reads the same thing as for a pass the gateway refused.
  std::optional<ExecReply> none;
  server->vouch(42, "", [&](ExecReply r) { none = r; });
  CHECK(until(*dispatcher, [&] { return none.has_value(); }));
  CHECK(none->passInvalid());
  std::optional<ExecReply> tooLong;
  server->vouch(42, std::string(kExecPlayerPassMaxBytes + 1, 'p'), [&](ExecReply r) { tooLong = r; });
  CHECK(until(*dispatcher, [&] { return tooLong.has_value(); }));
  CHECK(tooLong->passInvalid());
  CHECK(tooLong->message().find("2048") != std::string::npos);
  CHECK_EQ(c1->frames().size(), 6u);

  // A vouch caught by a lost connection is NOT sent again, unlike a call beside it. This is
  // what a host before ck-exec 0.27.0 looks like: it ends the session over the frame, and
  // a second send would end the next session too.
  std::optional<ExecReply> lost;
  std::optional<ExecReply> carried;
  server->vouch(45, pass, [&](ExecReply r) { lost = r; });
  server->callAsRaw(45, "player", "p-45", "report", "", [&](ExecReply r) { carried = r; });
  CHECK(until(*dispatcher, [&] { return c1->frames().size() == 8; }));
  c1->drop();
  CHECK(until(*dispatcher, [&] { return lost.has_value(); }));
  CHECK(lost->status == ExecStatus::Unavailable);
  CHECK(!lost->passInvalid());
  CHECK(until(*dispatcher, [&] { return transport->count() == 2; }));
  auto c2 = transport->at(1);
  c2->open();
  // The call-as went again once, as before; the new connection was shown no pass.
  CHECK(until(*dispatcher, [&] { return c2->frames().size() == 1; }));
  CHECK_EQ(static_cast<int>(static_cast<std::uint8_t>(c2->frames()[0][0])), 0x05);
  c2->deliver(reply(8, 0, ""));
  CHECK(until(*dispatcher, [&] { return carried.has_value(); }));
  const auto settle = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
  while (std::chrono::steady_clock::now() < settle) {
    dispatcher->drain();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  for (const std::string& frame : c2->frames()) CHECK(static_cast<std::uint8_t>(frame[0]) != 0x06);
  // The game server vouches again after the reconnect, and that one is sent.
  std::optional<ExecReply> again;
  server->vouch(45, pass, [&](ExecReply r) { again = r; });
  CHECK(until(*dispatcher, [&] { return c2->frames().size() == 2; }));
  CHECK_EQ(static_cast<int>(static_cast<std::uint8_t>(c2->frames()[1][0])), 0x06);
  const std::string second = c2->frames()[1];
  std::uint32_t rid = 0;
  for (int i = 0; i < 4; ++i) rid |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(second[1 + i])) << (8 * i);
  c2->deliver(reply(rid, 0, ""));
  CHECK(until(*dispatcher, [&] { return again.has_value(); }));
  CHECK(again->ok());
  server->close();

  // On a player's connection a vouch is refused here: nothing is sent.
  auto player = ExecConnection::open(transport, dispatcher, ExecEndpoint{"wss://gw.example", "player-token", "host-p"},
                                     opts);
  CHECK(until(*dispatcher, [&] { return transport->count() == 3; }));
  auto c3 = transport->at(2);
  c3->open();
  CHECK(until(*dispatcher, [&] { return player->connected(); }));
  std::optional<ExecReply> refused;
  player->vouch(42, pass, [&](ExecReply r) { refused = r; });
  CHECK(until(*dispatcher, [&] { return refused.has_value(); }));
  CHECK(refused->status == ExecStatus::Denied);
  CHECK(refused->message().find("server connection") != std::string::npos);
  CHECK(!refused->passInvalid());
  CHECK(c3->frames().empty());
  player->close();

  // The reply helpers read the code before the colon, on a Denied reply, and nothing else.
  CHECK((ExecReply{ExecStatus::Denied, "PASS_REQUIRED: another sentence"}).passRequired());
  CHECK((ExecReply{ExecStatus::Denied, "PASS_REQUIRED:"}).passRequired());
  CHECK(!(ExecReply{ExecStatus::Denied, "PASS_REQUIRED"}).passRequired());
  CHECK(!(ExecReply{ExecStatus::Denied, "PASS_REQUIREDX: x"}).passRequired());
  CHECK(!(ExecReply{ExecStatus::Denied, "a PASS_REQUIRED: x"}).passRequired());
  CHECK(!(ExecReply{ExecStatus::AppError, "PASS_REQUIRED: a hub's own message"}).passRequired());
  CHECK(!(ExecReply{ExecStatus::Ok, "PASS_INVALID: x"}).passInvalid());
  CHECK(!(ExecReply{ExecStatus::Denied, "built for an earlier ABI"}).passInvalid());
  CHECK_EQ(kExecPassRequiredCode, std::string_view("PASS_REQUIRED"));
  CHECK_EQ(kExecPassInvalidCode, std::string_view("PASS_INVALID"));
  CHECK_EQ(kExecPlayerPassMaxBytes, std::size_t{2048});
}

void testCallTimesOut() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  ExecConnectOptions opts;
  opts.callTimeoutMs = 60;
  auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://gw", "t", "h"}, opts);
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  transport->at(0)->open();
  std::optional<ExecReply> r;
  conn->callRaw("probe", "", "spin", "", [&](ExecReply x) { r = x; });
  CHECK(until(*dispatcher, [&] { return r.has_value(); }));
  CHECK(r->status == ExecStatus::DeadlineExceeded);
  conn->close();
}

}  // namespace

// ---- operations, on a fake GraphQL endpoint ----

// Answers each operation by name and keeps every request body.
class RecordingHttp final : public graphql::IHttpTransport {
 public:
  std::vector<graphql::Json> requests;

  graphql::HttpResponse send(const graphql::HttpRequest& r) override {
    auto body = graphql::Json::parse(r.body);
    requests.push_back(body);
    const auto op = body["operationName"].asString();
    const auto dropped = drops.find(op);
    if (dropped != drops.end() && !dropped->second.empty()) {
      auto next = std::move(dropped->second.front());
      dropped->second.erase(dropped->second.begin());
      return next();
    }
    const std::string status = R"({"activeVersion":2,"disabled":false,"disabledTypes":["bare"],"budgetPaused":false})";
    if (op == "ExecLogs")
      return {200, R"({"data":{"execLogs":[{"id":"9","nodeType":"arena","key":"m1","level":2,"host":"h","at":"2026-09-25T00:00:00.000Z","text":"hi","flow":"0123456789abcdef0123456789abcdef"}]}})"};
    if (op == "ExecVersions")
      return {200, R"({"data":{"execVersions":[{"version":2,"createdBy":"user:1","createdAt":"t","types":1,"active":true,"manifestJson":"{\"root\":\"lobby\",\"types\":{\"lobby\":{\"kind\":\"hub\",\"seed_bytes\":4}}}"},{"version":1,"createdBy":"user:1","createdAt":"t","types":1,"active":false,"manifestJson":null}]}})"};
    if (op == "ExecEndpointStats")
      return {200, R"({"data":{"execEndpointStats":[{"nodeType":"arena","method":"hit","calls":40,"appErrors":1,"busy":3,"denied":0,"deadlineExceeded":0,"otherErrors":0,"timedCalls":37,"latencyMsAvg":1.5,"latencyMsMax":9,"firstMinute":"t0","lastMinute":"t1"}]}})"};
    if (op == "OrgComputeCeiling")
      return {200, R"({"data":{"orgComputeCeiling":{"orgId":"9007199254740993","maxInstances":4096,"maxReservedMb":262144,"operatorSet":true,"funded":true,"defaultMaxInstances":1024,"defaultMaxReservedMb":65536,"reason":"load test","updatedAt":"2026-11-25T17:44:00.000Z"}}})"};
    if (op == "ExecSetEnabled") return {200, R"({"data":{"execSetEnabled":)" + status + "}}"};
    if (op == "ExecActivateVersion") return {200, R"({"data":{"execActivateVersion":)" + status + "}}"};
    if (op == "ExecConnectAsDeveloper")
      return {200, R"({"data":{"execConnectAsDeveloper":{"gatewayUrl":")" + gatewayUrl +
                       R"(","token":"dev-1","host":"h2","expiresAt":"2026-09-25T00:01:00.000Z"}}})"};
    if (op == "ExecConnectAsServer")
      return {200, R"({"data":{"execConnectAsServer":{"gatewayUrl":")" + gatewayUrl +
                       R"(","token":"server-1","host":"h3","expiresAt":"2026-11-26T00:01:00.000Z"}}})"};
    if (op == "ExecStarters")
      return {200, R"({"data":{"execStarters":{"manifestJson":"{\"root\":\"world\"}","starters":[{"crate":"world-tick","nodeType":"world","description":"d","files":[{"path":"Cargo.toml","content":"c"}]}]}}})"};
    const std::string build = R"({"buildId":"b1","log":null,"sdkVersion":null,"createdAt":"t","startedAt":null,"finishedAt":null,"artifacts":[)";
    const std::string started = R"({"buildId":"b1","log":null,"sdkVersion":"0.9.0","createdAt":"t","startedAt":"t","finishedAt":null,"artifacts":[)";
    if (op == "ExecBuild") return {200, R"({"data":{"execBuild":)" + build + R"(],"status":"queued"}}})"};
    if (op == "ExecBuildStatus") {
      const bool done = ++statusCalls >= 2;
      return {200, R"({"data":{"execBuildStatus":)" + started +
                       (done ? R"({"crate":"world-tick","digest":"ab","sizeBytes":9}],"status":"succeeded"}}})"
                             : R"(],"status":"building"}}})")};
    }
    if (op == "ExecDeploy") return {200, R"({"data":{"execDeploy":{"version":5}}})"};
    if (op == "ExecModBuild") return {200, R"({"data":{"execModBuild":)" + build + R"(],"status":"queued"}}})"};
    if (op == "ExecModBuildStatus") {
      const bool done = ++modStatusCalls >= 2;
      return {200, R"({"data":{"execModBuildStatus":)" + build +
                       (done ? R"({"crate":"grid-mod","digest":"cd","sizeBytes":7}],"status":"succeeded"}}})"
                             : R"(],"status":"building"}}})")};
    }
    const std::string mod =
        R"({"modId":"900","gridId":"5","name":"turret","ownerId":"42","version":1,"digest":"ab","enabled":false,"listingId":null,"blocked":null,"running":false,"updatedAt":"t"})";
    if (op == "ExecModDeploy") return {200, R"({"data":{"execModDeploy":)" + mod + "}}"};
    if (op == "ExecModSetEnabled") return {200, R"({"data":{"execModSetEnabled":)" + mod + "}}"};
    if (op == "ExecConnect")
      return {200, R"({"data":{"execConnect":{"gatewayUrl":")" + gatewayUrl +
                       R"(","token":"t1","host":"h1","expiresAt":"2026-09-26T00:01:00.000Z"}}})"};
    if (op == "ExecModLogs")
      return {200, R"({"data":{"execModLogs":[{"id":"2","nodeType":"mod:3d-server","key":"5","level":0,"host":"h","at":"2026-09-26T00:00:02.000Z","text":"boom"},{"id":"1","nodeType":"mod:3d-server","key":"5","level":2,"host":"h","at":"2026-09-26T00:00:01.000Z","text":"visited"}]}})"};
    if (op == "ExecMyMods") return {200, R"({"data":{"execMyMods":[]}})"};
    if (op == "ExecModStarter")
      return {200, R"({"data":{"execModStarter":{"crate":"grid-mod","nodeType":"mod","description":"d","files":[{"path":"Cargo.toml","content":"c"},{"path":"src/lib.rs","content":"l"}]}}})"};
    if (op == "ExecModSetSwitch")
      return {200, R"({"data":{"execModSetSwitch":[{"scope":"GRID","target":"5","reason":"r","createdBy":"user:1","createdAt":"t"}]}})"};
    if (op == "ExecModClientBuild")
      return {200, R"({"data":{"execModClientBuild":{"buildId":"cb1","status":"queued","kind":"client","log":null,"createdAt":"t","startedAt":null,"finishedAt":null,"artifacts":[]}}})"};
    if (op == "ExecModClientDeploy")
      return {200, R"({"data":{"execModClientDeploy":{"modId":"900","gridId":"5","name":"turret","ownerId":"42","clientVersion":2,"digest":")" + clientDigest + R"(","sizeBytes":8,"capabilitySummaryJson":"{\"hostFunctions\":[\"hud_set\"]}","capabilityHash":"h1","tickIntervalMs":250,"updatedAt":"t"}}})"};
    if (op == "ExecModClientDelete") return {200, R"({"data":{"execModClientDelete":true}})"};
    if (op == "ExecGridClientMods")
      return {200, R"({"data":{"execGridClientMods":[{"modId":"900","name":"turret","gridId":"5","authorId":"42","listingId":null,"clientVersion":2,"digest":"ab","capabilitySummaryJson":"{\"version\":1,\"target\":\"client\",\"hostFunctions\":[\"hud_set\"]}","capabilityHash":"h1","tickIntervalMs":250,"callerConsented":false,"authorCapabilitySummaryJson":"{\"version\":1,\"target\":\"client\",\"hostFunctions\":[\"hud_set\",\"overlay_draw\"]}","authorCapabilityHash":"a1","callerTrustsAuthor":false,"updatedAt":"t"}]}})"};
    if (op == "ExecConsentClientMod") return {200, R"({"data":{"execConsentClientMod":true}})"};
    if (op == "ExecTrustAuthor") return {200, R"({"data":{"execTrustAuthor":true}})"};
    if (op == "ExecRevokeClientModConsent") return {200, R"({"data":{"execRevokeClientModConsent":true}})"};
    if (op == "ExecRevokeAuthorTrust") return {200, R"({"data":{"execRevokeAuthorTrust":false}})"};
    if (op == "ExecModClientArtifact") {
      if (artifactNotFound)
        return {200, R"({"errors":[{"message":"no such CLIENT half","extensions":{"code":"NOT_FOUND"}}],"data":null})"};
      return {200, R"({"data":{"execModClientArtifact":)" + clientArtifact + "}}"};
    }
    return {200, R"({"data":{}})"};
  }

  int statusCalls = 0;
  int modStatusCalls = 0;
  /// What an operation answers first, in turn, before answering normally: each throws (no
  /// answer comes back) or returns a response.
  std::map<std::string, std::vector<std::function<graphql::HttpResponse()>>> drops;
  /// The gateway `execConnect` names: on the test Game API's own host by default.
  std::string gatewayUrl = "wss://test";
  /// What `execModClientArtifact` answers, as JSON.
  std::string clientArtifact = "null";
  /// The digest `execModClientDeploy` reports for the CLIENT half it attached.
  std::string clientDigest = "ab";
  bool artifactNotFound = false;

#ifdef CROWDY_NO_EXCEPTIONS
  graphql::HttpOutcome sendOutcome(const graphql::HttpRequest& r) noexcept override {
    return {Errc::Ok, send(r), {}};
  }
#endif
};

void testOperations() {
  auto http = std::make_shared<RecordingHttp>();
  auto gql = std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http,
                                                      std::make_shared<graphql::AuthState>());
  ExecAPI exec(gql, std::make_shared<FakeTransport>());

  ExecLogsQuery q;
  q.nodeType = "arena";
  q.maxLevel = 1;
  q.limit = 10;
  auto lines = exec.logs("77", q);
  CHECK_EQ(lines.size(), 1u);
  CHECK_EQ(lines.at(0)["text"].asString(), std::string("hi"));
  auto vars = http->requests.back()["variables"];
  CHECK_EQ(vars["appId"].asString(), std::string("77"));
  CHECK_EQ(vars["nodeType"].asString(), std::string("arena"));
  CHECK_EQ(vars["maxLevel"].asInt64(), 1);
  CHECK_EQ(vars["limit"].asInt64(), 10);
  CHECK(vars["key"].isNull());
  CHECK(vars["before"].isNull());
  CHECK(vars["flow"].isNull());
  CHECK(lines.at(0)["flow"].isString());

  q.flow = "0123456789abcdef0123456789abcdef";
  exec.logs("77", q);
  CHECK_EQ(http->requests.back()["variables"]["flow"].asString(), q.flow);

  auto versions = exec.versions("77");
  CHECK_EQ(versions.size(), 2u);
  auto manifest = graphql::Json::parse(versions.at(0)["manifestJson"].asString());
  CHECK_EQ(manifest["root"].asString(), std::string("lobby"));
  CHECK_EQ(manifest["types"]["lobby"]["seed_bytes"].asInt64(), 4);
  CHECK(versions.at(1)["manifestJson"].isNull());

  auto stats = exec.endpointStats("77", "arena", 30);
  CHECK_EQ(stats.at(0)["busy"].asInt64(), 3);
  CHECK_EQ(stats.at(0)["latencyMsAvg"].asDouble(), 1.5);
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecEndpointStats"));
  CHECK_EQ(vars["nodeType"].asString(), std::string("arena"));
  CHECK_EQ(vars["sinceMinutes"].asInt64(), 30);
  exec.endpointStats("77");
  vars = http->requests.back()["variables"];
  CHECK(vars["nodeType"].isNull());
  CHECK(vars["sinceMinutes"].isNull());

  // 0.95.0 (Application API v2.88.0): the organization's compute ceiling, beside the
  // diagnostics that say what an app has now.
  const auto ceiling = exec.orgComputeCeiling("9007199254740993");
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("OrgComputeCeiling"));
  CHECK_EQ(http->requests.back()["variables"].dump(), std::string(R"({"orgId":"9007199254740993"})"));
  const std::string ceilingQuery = http->requests.back()["query"].asString();
  CHECK(ceilingQuery.find("orgComputeCeiling(orgId: $orgId)") != std::string::npos);
  for (const char* field : {"maxInstances", "maxReservedMb", "operatorSet", "funded", "defaultMaxInstances",
                            "defaultMaxReservedMb", "reason", "updatedAt"}) {
    CHECK(ceilingQuery.find(field) != std::string::npos);
  }
  CHECK_EQ(ceiling["orgId"].asBigIntString(), std::string("9007199254740993"));
  CHECK_EQ(ceiling["maxInstances"].asInt64(), 4096);
  CHECK_EQ(ceiling["maxReservedMb"].asInt64(), 262144);
  CHECK(ceiling["operatorSet"].asBool());
  CHECK(ceiling["funded"].asBool());
  CHECK_EQ(ceiling["reason"].asString(), std::string("load test"));
  bool ceilingAnswered = false;
  exec.orgComputeCeilingAsync("3", [&](graphql::GraphQLOutcome out) {
    ceilingAnswered = out.ok() && out.data["defaultMaxInstances"].asInt64() == 1024;
  });
  CHECK(ceilingAnswered);

  auto s = exec.setEnabled("77", false, "bare");
  CHECK_EQ(s["disabledTypes"].at(0).asString(), std::string("bare"));
  vars = http->requests.back()["variables"];
  CHECK(vars["enabled"].isBool() && !vars["enabled"].asBool());
  CHECK_EQ(vars["nodeType"].asString(), std::string("bare"));

  auto a = exec.activateVersion("77", 2);
  CHECK_EQ(a["activeVersion"].asInt64(), 2);
  CHECK_EQ(http->requests.back()["variables"]["version"].asInt64(), 2);

  auto dev = exec.developerEndpoint("77", "bare", "k");
  CHECK(dev.ok());
  CHECK_EQ(dev.value().token, std::string("dev-1"));
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecConnectAsDeveloper"));
  CHECK_EQ(http->requests.back()["variables"]["key"].asString(), std::string("k"));
}

// execConnectAsServer: the organization's game server asks for its own hub connection with
// its org token. The request, the answer, the refusals, and the connection made from it.
void testServerEndpoint() {
  auto http = std::make_shared<RecordingHttp>();
  auto auth = std::make_shared<graphql::AuthState>();
  auth->setToken("cko_" + std::string(48, 'o'));
  auto gql = std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http,
                                                      auth);
  auto transport = std::make_shared<FakeTransport>();
  ExecAPI exec(gql, transport);

  auto server = exec.serverEndpoint("77", "world", "k");
  CHECK(server.ok());
  CHECK_EQ(server.value().token, std::string("server-1"));
  CHECK_EQ(server.value().host, std::string("h3"));
  CHECK_EQ(server.value().gatewayUrl, http->gatewayUrl);
  auto sent = http->requests.back();
  CHECK_EQ(sent["operationName"].asString(), std::string("ExecConnectAsServer"));
  const std::string query = sent["query"].asString();
  CHECK(query.find("mutation ExecConnectAsServer($appId: BigInt!, $nodeType: String, $key: String)") !=
        std::string::npos);
  CHECK(query.find("execConnectAsServer(appId: $appId, nodeType: $nodeType, key: $key)") != std::string::npos);
  for (const char* field : {"gatewayUrl", "token", "host", "expiresAt"}) CHECK(query.find(field) != std::string::npos);
  CHECK_EQ(sent["variables"].dump(), std::string(R"({"appId":"77","key":"k","nodeType":"world"})"));
  // No node type: the app alone, as execConnect sends it.
  CHECK(exec.serverEndpoint("77").ok());
  CHECK_EQ(http->requests.back()["variables"].dump(), std::string(R"({"appId":"77"})"));

  // The async twins: the endpoint, and the whole outcome.
  std::optional<Result<ExecEndpoint>> got;
  exec.serverEndpointAsync("77", "", "", [&](Result<ExecEndpoint> r) { got = std::move(r); });
  CHECK(got.has_value() && got->ok());
  CHECK_EQ(got->value().token, std::string("server-1"));
  bool called = false;
  exec.serverEndpointAsync("77", "world", "k", [&](graphql::GraphQLOutcome out, ExecEndpoint endpoint) {
    called = true;
    CHECK(out.ok());
    CHECK_EQ(endpoint.token, std::string("server-1"));
    CHECK_EQ(endpoint.host, std::string("h3"));
  });
  CHECK(called);

  // Refusals: the code and the wait are in the outcome; the endpoint form reports Rejected.
  const auto refuse = [&](const std::string& code, const std::string& extra = {}) {
    http->drops["ExecConnectAsServer"].push_back([code, extra]() -> graphql::HttpResponse {
      return {200, R"({"errors":[{"message":"refused","extensions":{"code":")" + code + R"(")" + extra +
                       R"(}}],"data":null})"};
    });
  };
  refuse("ORG_TOKEN_REQUIRED");
  called = false;
  exec.serverEndpointAsync("77", "", "", [&](graphql::GraphQLOutcome out, ExecEndpoint endpoint) {
    called = true;
    CHECK(!out.ok());
    CHECK(graphql::orgTokenRequiredOf(out.errors));
    CHECK(endpoint.token.empty());
  });
  CHECK(called);
  refuse("PLATFORM_BUSY", R"(,"blame":"PLATFORM","retryable":true,"retryAfterMs":750)");
  called = false;
  exec.serverEndpointAsync("77", "", "", [&](graphql::GraphQLOutcome out, ExecEndpoint) {
    called = true;
    const auto busy = graphql::platformBusyOf(out.errors);
    CHECK(busy.has_value());
    CHECK(busy->retryAfterMs == std::optional<std::int64_t>(750));
  });
  CHECK(called);
  refuse("FORBIDDEN");
  got.reset();
  exec.serverEndpointAsync("77", "", "", [&](Result<ExecEndpoint> r) { got = std::move(r); });
  CHECK(got.has_value() && !got->ok());
  CHECK(got->error() == Errc::Rejected);
#ifndef CROWDY_NO_EXCEPTIONS
  refuse("ORG_LEGAL_ACCEPTANCE_REQUIRED");
  bool threw = false;
  try {
    exec.serverEndpoint("77");
  } catch (const graphql::CrowdyGraphQLError& e) {
    threw = true;
    CHECK(graphql::orgLegalAcceptanceRequiredOf(e.errors()));
  }
  CHECK(threw);
#endif

  // connectAsServer: a server connection over that answer. callAs is its to send, and a
  // reconnect asks for a fresh server connect token.
  http->gatewayUrl = "ws://test/gw";
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  opts.initialReconnectDelayMs = 10;
  const std::size_t asked = http->requests.size();
  auto conn = exec.connectAsServer("77", opts);
  CHECK(conn->isServer());
  CHECK_EQ(transport->count(), 1u);
  CHECK_EQ(http->requests.size(), asked + 1);
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecConnectAsServer"));
  auto c1 = transport->at(0);
  CHECK_EQ(c1->url, std::string("ws://test/gw/v1/connect?token=server-1"));
  c1->open();
  std::optional<ExecReply> reply1;
  conn->callAsRaw(4242, "player", "p-4242", "report", "", [&](ExecReply r) { reply1 = r; });
  CHECK_EQ(c1->frames().size(), 1u);
  CHECK_EQ(static_cast<int>(static_cast<std::uint8_t>(c1->frames()[0][0])), 0x05);
  c1->deliver(reply(1, 0, ""));
  CHECK(reply1.has_value() && reply1->ok());
  c1->drop();
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
  while (transport->count() < 2 && std::chrono::steady_clock::now() < deadline)
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  CHECK_EQ(transport->count(), 2u);
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecConnectAsServer"));
  conn->close();

  bool connected = false;
  exec.connectAsServerAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r) {
    connected = r.ok() && r.value()->isServer();
    if (r.ok()) r.value()->close();
  });
  CHECK_EQ(transport->count(), 3u);
  transport->at(2)->open();
  CHECK(connected);

  // A player's connection from the same client is not a server's.
  auto player = exec.connect("77", opts);
  CHECK(!player->isServer());
  player->close();
}

// 0.95.0: a refused connect call keeps the Application API's code and its retryAfterMs. A
// game server used to see "Unavailable: no host for this app" for PLATFORM_BUSY (wait and
// call again) and for a refusal alike.
void testARefusedConnectKeepsItsCodeAndItsWait() {
  auto http = std::make_shared<RecordingHttp>();
  http->gatewayUrl = "ws://test/gw";
  auto auth = std::make_shared<graphql::AuthState>();
  auth->setToken("cko_" + std::string(48, 'o'));
  auto gql = std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http,
                                                      auth);
  auto transport = std::make_shared<FakeTransport>();
  ExecAPI exec(gql, transport);
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  const auto refuse = [&](const std::string& op, const std::string& code, const std::string& extra = {}) {
    http->drops[op].push_back([code, extra]() -> graphql::HttpResponse {
      return {200, R"({"errors":[{"message":"refused","extensions":{"code":")" + code + R"(")" + extra +
                       R"(}}],"data":null})"};
    });
  };
  const std::string busyFor750 = R"(,"blame":"PLATFORM","retryable":true,"retryAfterMs":750)";

  // The async form that says why: PLATFORM_BUSY, and how long to wait.
  refuse("ExecConnectAsServer", "PLATFORM_BUSY", busyFor750);
  int answers = 0;
  exec.connectAsServerAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r, ExecConnectFailure why) {
    ++answers;
    CHECK(!r.ok());
    CHECK(r.error() == Errc::Rejected);  // as the form without `why` answers
    CHECK(why.failed());
    CHECK(why.error == Errc::Rejected);
    CHECK(why.platformBusy());
    CHECK_EQ(why.code, std::string("PLATFORM_BUSY"));
    CHECK_EQ(why.retryAfterMs, 750);
    CHECK_EQ(why.message, std::string("refused"));
  });
  CHECK_EQ(answers, 1);
  CHECK_EQ(transport->count(), 0u);  // no gateway was dialed

  // A refusal: its code, and no wait.
  refuse("ExecConnectAsServer", "FORBIDDEN");
  exec.connectAsServerAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r, ExecConnectFailure why) {
    ++answers;
    CHECK(!r.ok());
    CHECK_EQ(why.code, std::string("FORBIDDEN"));
    CHECK_EQ(why.retryAfterMs, 0);
    CHECK(!why.platformBusy());
  });
  CHECK_EQ(answers, 2);

  // The form that answers an Errc alone is as it was.
  refuse("ExecConnectAsServer", "PLATFORM_BUSY", busyFor750);
  exec.connectAsServerAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r) {
    ++answers;
    CHECK(!r.ok() && r.error() == Errc::Rejected);
  });
  CHECK_EQ(answers, 3);

  // connectAsServer returns the connection at once: it knows why its dial failed, and a
  // call that waited on it says so in the words a reply has for it.
  refuse("ExecConnectAsServer", "PLATFORM_BUSY", busyFor750);
  auto conn = exec.connectAsServer("77", opts);
  ExecConnectFailure why = conn->lastConnectFailure();
  CHECK(why.platformBusy());
  CHECK_EQ(why.retryAfterMs, 750);
  auto last = conn->lastFailure();
  CHECK(last.has_value());
  CHECK(last->status == ExecStatus::Unavailable);  // as before
  CHECK_EQ(last->message(), std::string("no host for this app: PLATFORM_BUSY, retry in 750 ms: refused"));
  CHECK(last->platformBusy());
  CHECK(last->retryable());
  CHECK(last->retryAfterMs() == std::optional<long>(750));
  CHECK(!last->rateLimited());
  // A call made now dials again. Refused once more, it fails with the refusal's words.
  refuse("ExecConnectAsServer", "PLATFORM_BUSY", R"(,"retryAfterMs":40)");
  std::optional<ExecReply> waited;
  conn->callRaw("world", "", "tick", "", [&](ExecReply r) { waited = r; });
  CHECK(waited.has_value());
  CHECK(waited->status == ExecStatus::Unavailable);
  CHECK(waited->platformBusy());
  CHECK(waited->retryAfterMs() == std::optional<long>(40));
  CHECK_EQ(conn->lastConnectFailure().retryAfterMs, 40);
  // The dial that finds a host leaves no failure behind.
  waited.reset();
  conn->callRaw("world", "", "tick", "", [&](ExecReply r) { waited = r; });
  CHECK_EQ(transport->count(), 1u);
  CHECK(!conn->lastConnectFailure().failed());
  transport->at(0)->open();
  transport->at(0)->deliver(reply(2, 0, ""));  // the connection's second call: the first never left
  CHECK(waited.has_value() && waited->ok());
  conn->close();

  // A refusal that is not "busy": no wait to read, and platformBusy() is false.
  refuse("ExecConnectAsServer", "ORG_TOKEN_REQUIRED");
  auto refused = exec.connectAsServer("77", opts);
  CHECK_EQ(refused->lastConnectFailure().code, std::string("ORG_TOKEN_REQUIRED"));
  last = refused->lastFailure();
  CHECK(last.has_value());
  CHECK_EQ(last->message(), std::string("no host for this app: ORG_TOKEN_REQUIRED: refused"));
  CHECK(!last->platformBusy());
  CHECK(!last->retryAfterMs().has_value());
  refused->close();

  // A player's connection and a developer's carry it the same way.
  refuse("ExecConnect", "PLATFORM_BUSY", R"(,"retryAfterMs":300)");
  exec.connectAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r, ExecConnectFailure because) {
    ++answers;
    CHECK(!r.ok());
    CHECK(because.platformBusy());
    CHECK_EQ(because.retryAfterMs, 300);
  });
  refuse("ExecConnectAsDeveloper", "FORBIDDEN");
  exec.connectAsDeveloperAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r, ExecConnectFailure because) {
    ++answers;
    CHECK(!r.ok());
    CHECK_EQ(because.code, std::string("FORBIDDEN"));
  });
  CHECK_EQ(answers, 5);

  // No answer of the API's: no code, and the transport's account in the message.
  http->drops["ExecConnect"].push_back([]() -> graphql::HttpResponse { return {503, "upstream unavailable"}; });
  auto unanswered = exec.connect("77", opts);
  why = unanswered->lastConnectFailure();
  CHECK(why.failed());
  CHECK(why.code.empty());
  CHECK_EQ(why.retryAfterMs, 0);
  CHECK(!why.message.empty());
  last = unanswered->lastFailure();
  CHECK(last.has_value());
  CHECK(last->message().rfind("no host for this app", 0) == 0);
  CHECK(!last->platformBusy());
  unanswered->close();

  // The connection that opens answers a failure that has not failed.
  std::size_t before = transport->count();
  bool opened = false;
  exec.connectAsync("77", opts, [&](Result<std::shared_ptr<ExecConnection>> r, ExecConnectFailure because) {
    opened = r.ok() && !because.failed();
    if (r.ok()) r.value()->close();
  });
  CHECK_EQ(transport->count(), before + 1);
  transport->at(before)->open();
  CHECK(opened);

  // A connection over a dial of your own explains its failures through explainDialFailures.
  ExecDial dial = [](std::function<void(Result<ExecEndpoint>)> found) { found(Errc::Rejected); };
  auto own = std::make_shared<ExecConnection>(transport, nullptr, dial, opts);
  own->explainDialFailures([] { return ExecConnectFailure{Errc::Rejected, "PLATFORM_BUSY", 120, "busy"}; });
  {
    // What an explanation hands over is bounded before it is kept or put in a message: a
    // wait of days is 30 s, and the text is short and on one line.
    auto hostile = std::make_shared<ExecConnection>(transport, nullptr, dial, opts);
    hostile->explainDialFailures([] {
      return ExecConnectFailure{Errc::Rejected, "PLATFORM_BUSY", 86'400'000'000LL,
                                "busy\n\x1b[2Jforged " + std::string(5000, 'm')};
    });
    hostile->connect();
    const ExecConnectFailure kept = hostile->lastConnectFailure();
    CHECK_EQ(kept.retryAfterMs, kMaxRetryAfterWaitMs);
    CHECK_EQ(kept.message.size(), kServerTextMaxChars);
    const auto said = hostile->lastFailure();
    CHECK(said.has_value());
    CHECK(said->message().rfind("no host for this app: PLATFORM_BUSY, retry in 30000 ms: busy [2Jforged mmm", 0) == 0);
    CHECK(said->message().size() < 600);
    CHECK(said->retryAfterMs() == std::optional<long>(30000));
    for (const char c : said->message()) CHECK(static_cast<unsigned char>(c) >= 0x20);
  }
  std::optional<Status> done;
  own->connect([&](Status s) { done = s; });
  CHECK(done.has_value() && done->code == Errc::Rejected);
  CHECK(own->lastConnectFailure().platformBusy());
  CHECK_EQ(own->lastConnectFailure().retryAfterMs, 120);
  // Without it the failure is the dial's Errc alone.
  auto bare = std::make_shared<ExecConnection>(transport, nullptr, dial, opts);
  bare->connect();
  CHECK(bare->lastConnectFailure().error == Errc::Rejected);
  CHECK(bare->lastConnectFailure().code.empty());
  CHECK_EQ(bare->lastFailure()->message(), std::string("no host for this app"));
}

void testBuilds() {
  auto http = std::make_shared<RecordingHttp>();
  auto gql = std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http,
                                                      std::make_shared<graphql::AuthState>());
  ExecAPI exec(gql, std::make_shared<FakeTransport>());

  auto pack = exec.starters("77");
  CHECK_EQ(pack["starters"].at(0)["crate"].asString(), std::string("world-tick"));
  CHECK_EQ(pack["manifestJson"].asString(), std::string("{\"root\":\"world\"}"));

  auto queued = exec.build("77", {ExecCrate{"world-tick", {{"Cargo.toml", "c"}, {"src/lib.rs", "l"}}}});
  CHECK_EQ(queued["status"].asString(), std::string("queued"));
  auto input = http->requests.back()["variables"]["input"];
  CHECK_EQ(input["appId"].asString(), std::string("77"));
  CHECK_EQ(input["crates"].at(0)["name"].asString(), std::string("world-tick"));
  CHECK_EQ(input["crates"].at(0)["files"].at(1)["path"].asString(), std::string("src/lib.rs"));

  auto done = exec.waitForBuild("77", "b1", 1, 10000);
  CHECK_EQ(done["status"].asString(), std::string("succeeded"));
  CHECK_EQ(done["artifacts"].at(0)["crate"].asString(), std::string("world-tick"));
  CHECK_EQ(http->statusCalls, 2);
  CHECK_EQ(http->requests.back()["variables"]["buildId"].asString(), std::string("b1"));
  // The SDK the platform compiled against, whatever the crate names (ck-api v2.40.2).
  CHECK_EQ(done["sdkVersion"].asString(), std::string("0.9.0"));
  CHECK(http->requests.back()["query"].asString().find("sdkVersion") != std::string::npos);

  // A deploy of the build: the crate-named type uploads nothing, the one with bytes does.
  ExecNodeType world;
  world.name = "world";
  world.kind = "hub";
  world.crate = "world-tick";
  world.client = true;
  ExecNodeType extra;
  extra.name = "extra";
  extra.kind = "spoke";
  extra.parent = "world";
  extra.wasm = std::string("\0asm\1\0\0\0", 8);
  auto v = exec.deploy("77", "world", {world, extra}, "b1");
  CHECK_EQ(v["version"].asInt64(), 5);
  input = http->requests.back()["variables"]["input"];
  CHECK_EQ(input["buildId"].asString(), std::string("b1"));
  auto manifest = graphql::Json::parse(input["manifestJson"].asString());
  CHECK_EQ(manifest["types"]["world"]["crate"].asString(), std::string("world-tick"));
  CHECK(manifest["types"]["world"]["digest"].isNull());
  CHECK_EQ(manifest["types"]["extra"]["digest"].asString().size(), 64u);
  CHECK_EQ(input["artifacts"].size(), 1u);
}

void testMods() {
  auto http = std::make_shared<RecordingHttp>();
  auto gql = std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http,
                                                      std::make_shared<graphql::AuthState>());
  ExecAPI exec(gql, std::make_shared<FakeTransport>());

  auto queued = exec.modBuild("77", ExecCrate{"grid-mod", {{"Cargo.toml", "c"}, {"src/lib.rs", "l"}}});
  CHECK_EQ(queued["status"].asString(), std::string("queued"));
  auto vars = http->requests.back()["variables"];
  CHECK_EQ(vars["appId"].asString(), std::string("77"));
  CHECK_EQ(vars["crate"]["name"].asString(), std::string("grid-mod"));
  CHECK_EQ(vars["crate"]["files"].at(1)["path"].asString(), std::string("src/lib.rs"));
  auto done = exec.waitForModBuild("77", "b1", 1, 10000);
  CHECK_EQ(done["status"].asString(), std::string("succeeded"));
  CHECK_EQ(http->modStatusCalls, 2);

  auto m = exec.modDeploy("77", "5", "turret", "b1");
  CHECK_EQ(m["ownerId"].asString(), std::string("42"));
  vars = http->requests.back()["variables"];
  CHECK_EQ(vars["gridId"].asString(), std::string("5"));
  CHECK_EQ(vars["name"].asString(), std::string("turret"));
  CHECK_EQ(vars["buildId"].asString(), std::string("b1"));
  exec.modSetEnabled("77", "5", "turret", true);
  CHECK(http->requests.back()["variables"]["enabled"].asBool());

  auto off = exec.modSetSwitch("77", gen::ExecModScope::GRID, true, "5", "r");
  CHECK_EQ(off.at(0)["scope"].asString(), std::string("GRID"));
  vars = http->requests.back()["variables"];
  CHECK_EQ(vars["scope"].asString(), std::string("GRID"));
  CHECK_EQ(vars["target"].asString(), std::string("5"));
  CHECK(vars["off"].asBool());
  exec.modSetSwitch("77", gen::ExecModScope::ALL, false);
  CHECK(http->requests.back()["variables"]["target"].isNull());

  CHECK_EQ(execModType("turret"), std::string("mod:turret"));
}

// ---- CLIENT halves ----

std::shared_ptr<graphql::GraphQLClient> clientOver(std::shared_ptr<RecordingHttp> http) {
  return std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000},
                                                  std::move(http), std::make_shared<graphql::AuthState>());
}

void testClientHalves() {
  auto http = std::make_shared<RecordingHttp>();
  ExecAPI exec(clientOver(http), std::make_shared<FakeTransport>());
  constexpr auto npos = std::string::npos;

  auto queued = exec.modClientBuild("77", ExecCrate{"hud", {{"Cargo.toml", "c"}, {"src/lib.rs", "l"}}});
  CHECK_EQ(queued["kind"].asString(), std::string("client"));
  auto body = http->requests.back();
  CHECK_EQ(body["operationName"].asString(), std::string("ExecModClientBuild"));
  auto vars = body["variables"];
  CHECK_EQ(vars["appId"].asString(), std::string("77"));
  CHECK_EQ(vars["crate"]["name"].asString(), std::string("hud"));
  CHECK_EQ(vars["crate"]["files"].at(1)["path"].asString(), std::string("src/lib.rs"));
  // Every build selects what a CLIENT build adds: its kind and each module's capability fields.
  for (const std::string_view field : {"kind", "capabilitySummaryJson", "capabilityHash", "tickIntervalMs"}) {
    CHECK(body["query"].asString().find(field) != npos);
  }
  exec.modBuild("77", ExecCrate{"grid-mod", {{"Cargo.toml", "c"}}});
  CHECK(http->requests.back()["query"].asString().find("capabilityHash") != npos);

  auto attached = exec.modClientDeploy("77", "5", "turret", "cb1");
  CHECK_EQ(attached["clientVersion"].asInt64(), 2);
  CHECK_EQ(attached["capabilityHash"].asString(), std::string("h1"));
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecModClientDeploy"));
  CHECK_EQ(vars["gridId"].asString(), std::string("5"));
  CHECK_EQ(vars["name"].asString(), std::string("turret"));
  CHECK_EQ(vars["buildId"].asString(), std::string("cb1"));

  CHECK(exec.modClientDelete("77", "5", "turret").asBool());
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecModClientDelete"));
  CHECK_EQ(vars["name"].asString(), std::string("turret"));
  CHECK(vars["buildId"].isNull());

  auto served = exec.gridClientMods("77", "5");
  CHECK_EQ(served.size(), 1u);
  CHECK_EQ(http->requests.back()["variables"]["gridId"].asString(), std::string("5"));
  CHECK(!served.at(0)["callerConsented"].asBool());
  CHECK(!served.at(0)["callerTrustsAuthor"].asBool());
  auto own = parseExecClientCapabilitySummary(served.at(0)["capabilitySummaryJson"].asStringView());
  auto author = parseExecClientCapabilitySummary(served.at(0)["authorCapabilitySummaryJson"].asStringView());
  CHECK(own.has_value() && author.has_value());
  CHECK_EQ(own->hostFunctions, std::vector<std::string>{"hud_set"});
  CHECK_EQ(author->hostFunctions.size(), 2u);

  CHECK(exec.consentClientMod("77", "900", "h1").asBool());
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecConsentClientMod"));
  CHECK_EQ(vars["modId"].asString(), std::string("900"));
  CHECK_EQ(vars["capabilityHash"].asString(), std::string("h1"));

  CHECK(exec.trustAuthor("77", "5", "42", "a1").asBool());
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecTrustAuthor"));
  CHECK_EQ(vars["gridId"].asString(), std::string("5"));
  CHECK_EQ(vars["authorId"].asString(), std::string("42"));
  CHECK_EQ(vars["capabilityHash"].asString(), std::string("a1"));

  // Taking them back (0.52.0): the consent to one CLIENT half, and the trust in its author.
  CHECK(exec.revokeClientModConsent("77", "900").asBool());
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecRevokeClientModConsent"));
  CHECK_EQ(vars["appId"].asString(), std::string("77"));
  CHECK_EQ(vars["modId"].asString(), std::string("900"));
  CHECK(vars["capabilityHash"].isNull());
  CHECK(!exec.revokeAuthorTrust("77", "5", "42").asBool());
  vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecRevokeAuthorTrust"));
  CHECK_EQ(vars["gridId"].asString(), std::string("5"));
  CHECK_EQ(vars["authorId"].asString(), std::string("42"));
  CHECK(vars["capabilityHash"].isNull());

  // A listing carries the CLIENT half it was published with.
  exec.modListings("77");
  for (const std::string_view field :
       {"clientDigest", "clientCapabilitySummaryJson", "clientCapabilityHash", "clientTickIntervalMs"}) {
    CHECK(http->requests.back()["query"].asString().find(field) != npos);
  }

  // The async twins send the same operations and hand back the root field.
  std::vector<std::string> sent;
  std::vector<graphql::Json> answers;
  auto record = [&](graphql::GraphQLOutcome out) {
    CHECK(out.ok());
    sent.push_back(http->requests.back()["operationName"].asString());
    answers.push_back(out.data);
  };
  http->clientArtifact = R"({"modId":"900"})";
  exec.modClientBuildAsync("77", ExecCrate{"hud", {{"Cargo.toml", "c"}}}, record);
  exec.modClientDeployAsync("77", "5", "turret", "cb1", record);
  exec.modClientDeleteAsync("77", "5", "turret", record);
  exec.gridClientModsAsync("77", "5", record);
  exec.consentClientModAsync("77", "900", "h1", record);
  exec.trustAuthorAsync("77", "5", "42", "a1", record);
  exec.modClientArtifactAsync("77", "900", record);
  exec.revokeClientModConsentAsync("77", "900", record);
  exec.revokeAuthorTrustAsync("77", "5", "42", record);
  const std::vector<std::string> expected = {"ExecModClientBuild",         "ExecModClientDeploy", "ExecModClientDelete",
                                             "ExecGridClientMods",         "ExecConsentClientMod", "ExecTrustAuthor",
                                             "ExecModClientArtifact",      "ExecRevokeClientModConsent",
                                             "ExecRevokeAuthorTrust"};
  CHECK_EQ(sent, expected);
  CHECK_EQ(answers.at(0)["kind"].asString(), std::string("client"));
  CHECK(answers.at(2).asBool());
  CHECK_EQ(answers.at(3).size(), 1u);
  CHECK_EQ(answers.at(6)["modId"].asString(), std::string("900"));
  CHECK(answers.at(7).asBool());
  CHECK(!answers.at(8).asBool());
}

void testCapabilitySummary() {
  CHECK_EQ(kExecClientAbiVersion, 0);
  auto full = parseExecClientCapabilitySummary(
      R"({"version":1,"target":"client","imports":["ck.log","ck.host_call"],"hostFunctions":["hud_set"],)"
      R"("capabilityGroups":["present"],"presentationHooks":["hud_set"],"exportedFunctions":["ck_init","ck_tick"],"extra":{}})");
  CHECK(full.has_value());
  CHECK_EQ(full->version, 1);
  CHECK_EQ(full->target, std::string("client"));
  CHECK_EQ(full->imports, (std::vector<std::string>{"ck.log", "ck.host_call"}));
  CHECK_EQ(full->capabilityGroups, std::vector<std::string>{"present"});
  CHECK_EQ(full->presentationHooks, std::vector<std::string>{"hud_set"});
  CHECK_EQ(full->exportedFunctions, (std::vector<std::string>{"ck_init", "ck_tick"}));
  // A module that reaches no host call still has a bound: the empty one.
  auto none = parseExecClientCapabilitySummary(R"({"hostFunctions":[],"imports":"ck.log"})");
  CHECK(none.has_value() && none->hostFunctions.empty() && none->imports.empty());
  // Anything without a list of host call names bounds nothing.
  for (const std::string_view bad : {"", "not json", "[\"hud_set\"]", "{}", R"({"hostFunctions":"hud_set"})",
                                     R"({"hostFunctions":["hud_set",7]})", "null"}) {
    CHECK(!parseExecClientCapabilitySummary(bad).has_value());
  }
}

std::string upperHex(std::string hex) {
  for (char& c : hex) {
    if (c >= 'a' && c <= 'f') c = static_cast<char>(c - 'a' + 'A');
  }
  return hex;
}

const char* const kSummary =
    R"({"version":1,"target":"client","imports":["ck.host_call"],"hostFunctions":["hud_set"],)"
    R"("capabilityGroups":["present"],"presentationHooks":["hud_set"],"exportedFunctions":["ck_init","ck_tick"]})";

/// An `execModClientArtifact` answer serving `wasm` under `digest`.
std::string servedArtifact(std::string_view wasm, const std::string& digest, const std::string& summary = kSummary,
                           std::int64_t abi = 0, const std::string& fuel = "100000000") {
  graphql::JVal a;
  a["modId"] = graphql::JVal(std::string("900"));
  a["name"] = graphql::JVal(std::string("turret"));
  a["gridId"] = graphql::JVal(std::string("5"));
  a["clientVersion"] = graphql::JVal(std::int64_t{2});
  a["digest"] = graphql::JVal(digest);
  a["wasmBase64"] = graphql::JVal(
      core::base64Encode(Bytes(reinterpret_cast<const std::uint8_t*>(wasm.data()), wasm.size())));
  a["sizeBytes"] = graphql::JVal(static_cast<std::int64_t>(wasm.size()));
  a["capabilitySummaryJson"] = graphql::JVal(summary);
  a["capabilityHash"] = graphql::JVal(std::string("h1"));
  a["tickIntervalMs"] = graphql::JVal(std::int64_t{250});
  a["fuelPerDispatch"] = graphql::JVal(fuel);
  a["abiVersion"] = graphql::JVal(abi);
  return a.dump();
}

void testClientArtifactBytes() {
  auto http = std::make_shared<RecordingHttp>();
  ExecAPI exec(clientOver(http), std::make_shared<FakeTransport>());
  const std::string wasm("\0asm\1\0\0\0", 8);
  const std::string digest = execSha256Hex(wasm);

  // The digest is hex either way round; the result carries it lowercase.
  http->clientArtifact = servedArtifact(wasm, upperHex(digest));
  const ExecModClientArtifactBytes a = exec.modClientArtifactBytes("77", "900");
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecModClientArtifact"));
  CHECK_EQ(http->requests.back()["variables"]["modId"].asString(), std::string("900"));
  CHECK_EQ(std::string(a.bytes.begin(), a.bytes.end()), wasm);
  CHECK_EQ(a.digest, digest);
  CHECK_EQ(a.modId, std::string("900"));
  CHECK_EQ(a.name, std::string("turret"));
  CHECK_EQ(a.gridId, std::string("5"));
  CHECK_EQ(a.clientVersion, 2);
  CHECK_EQ(a.sizeBytes, 8);
  CHECK_EQ(a.fuelPerDispatch, std::string("100000000"));
  CHECK_EQ(a.tickIntervalMs, 250);
  CHECK_EQ(a.capabilityHash, std::string("h1"));
  CHECK_EQ(a.abiVersion, kExecClientAbiVersion);
  CHECK_EQ(a.capabilitySummaryJson, std::string(kSummary));
  CHECK_EQ(a.capabilitySummary.hostFunctions, std::vector<std::string>{"hud_set"});

  std::optional<graphql::GraphQLOutcome> outcome;
  ExecModClientArtifactBytes decoded;
  auto fetch = [&] {
    outcome.reset();
    decoded = {};
    decoded.modId = "untouched";
    exec.modClientArtifactBytesAsync("77", "900", [&](graphql::GraphQLOutcome o, ExecModClientArtifactBytes d) {
      outcome = std::move(o);
      decoded = std::move(d);
    });
    CHECK(outcome.has_value());
  };
  fetch();
  CHECK(outcome->ok());
  CHECK_EQ(decoded.digest, digest);
  CHECK_EQ(decoded.bytes.size(), 8u);

  // Each refusal reaches the async twin as a Protocol outcome with nothing decoded, and the
  // blocking call as a CrowdyProtocolError (an empty result without exceptions).
  auto refused = [&](std::string artifact, const std::string& why) {
    http->clientArtifact = std::move(artifact);
    fetch();
    CHECK(outcome->kind == graphql::GraphQLErrorKind::Protocol);
    CHECK(outcome->status.code == Errc::Malformed);
    if (outcome->errorMessage.find(why) == std::string::npos) {
      std::fprintf(stderr, "refusal \"%s\" does not say \"%s\"\n", outcome->errorMessage.c_str(), why.c_str());
      CHECK(false);
    }
    CHECK(decoded.bytes.empty() && decoded.modId.empty() && decoded.digest.empty());
#ifndef CROWDY_NO_EXCEPTIONS
    bool threw = false;
    try {
      exec.modClientArtifactBytes("77", "900");
    } catch (const graphql::CrowdyProtocolError& e) {
      threw = true;
      CHECK(std::string(e.what()) == outcome->errorMessage);
    }
    CHECK(threw);
#else
    CHECK(exec.modClientArtifactBytes("77", "900").bytes.empty());
#endif
  };
  // Bytes other than the ones the digest names are never handed to a runtime.
  refused(servedArtifact(wasm + "x", digest),
          "CLIENT half of mod 900: the module's SHA-256 is " + execSha256Hex(wasm + "x") + ", not the digest " +
              digest + " it was served with");
  refused(servedArtifact(wasm, digest, kSummary, 1), "CLIENT half of mod 900 is built for CLIENT ABI 1; this SDK runs ABI 0");
  // The ABI is checked first, as CrowdyJS checks it.
  refused(servedArtifact(wasm + "x", digest, "not json", 7), "built for CLIENT ABI 7");
  const std::string noBound = "CLIENT half of mod 900: its capability summary does not parse, so nothing bounds its host calls";
  refused(servedArtifact(wasm, digest, "not json"), noBound);
  refused(servedArtifact(wasm, digest, R"({"version":1,"target":"client"})"), noBound);
  refused(servedArtifact(wasm, digest, R"({"hostFunctions":["hud_set",1]})"), noBound);
  refused(servedArtifact(wasm, digest, kSummary, 0, "lots"), "its fuel per dispatch is not an integer");
  refused(R"({"modId":"900","digest":"ab","wasmBase64":"@@@@","abiVersion":0,"capabilitySummaryJson":"{\"hostFunctions\":[]}"})",
          "CLIENT half of mod 900: its module is not base64");
  refused(R"({"modId":"900","digest":"ab","abiVersion":0})", "execModClientArtifact returned no CLIENT module");
  refused("null", "execModClientArtifact returned no CLIENT module");

  // The API's refusals pass through untouched: every refusal to serve is NOT_FOUND.
  http->artifactNotFound = true;
  fetch();
  CHECK(outcome->kind == graphql::GraphQLErrorKind::GraphQL);
  CHECK_EQ(outcome->errors.at(0).code, std::string("NOT_FOUND"));
  CHECK(decoded.bytes.empty() && decoded.modId.empty());
#ifndef CROWDY_NO_EXCEPTIONS
  bool threw = false;
  try {
    exec.modClientArtifactBytes("77", "900");
  } catch (const graphql::CrowdyGraphQLError& e) {
    threw = true;
    CHECK_EQ(e.code(), std::string("NOT_FOUND"));
  }
  CHECK(threw);
#else
  CHECK(exec.modClientArtifactBytes("77", "900").bytes.empty());
#endif
}

#ifndef CROWDY_NO_EXCEPTIONS
struct RecordingClientRuntime final : studio::ICrowdyStudioClientRuntime {
  std::vector<studio::CrowdyStudioClientArtifact> started;
  int stopped = 0;
  void start(const studio::CrowdyStudioClientArtifact& artifact) override { started.push_back(artifact); }
  void stop() override { ++stopped; }
};

std::size_t countOp(const RecordingHttp& http, std::string_view op) {
  std::size_t n = 0;
  for (const auto& r : http.requests) n += r["operationName"].asString() == op ? 1 : 0;
  return n;
}

// Crowdy Studio's production runtime: the SERVER target as the grid's mod, the CLIENT target as its
// CLIENT half.
void testStudioModRuntime() {
  auto http = std::make_shared<RecordingHttp>();
  auto gql = std::make_shared<graphql::GraphQLClient>(graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http,
                                                      std::make_shared<graphql::AuthState>());
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  gql->setDispatcher(dispatcher);
  auto transport = std::make_shared<FakeTransport>();
  ExecAPI exec(gql, transport);
  RecordingClientRuntime engine;
  studio::CrowdyStudioModRuntime runtime(exec, &engine, [dispatcher] { dispatcher->drain(); });
  const studio::CrowdyStudioProjectScope scope{"77", "5"};

  // The mod build takes only the crate's files, under a crate name a build accepts.
  studio::CrowdyStudioDeployTargetInput server;
  server.scope = scope;
  server.target = studio::CrowdyStudioTarget::Server;
  server.moduleName = "3d-server";
  server.projectId = "p1";
  for (const char* path : {"Cargo.toml", "README.md", "programs/sky.js", "src/lib.rs", "src/sky.rs"}) {
    studio::CrowdyStudioProjectFile file;
    file.target = studio::CrowdyStudioTarget::Server;
    file.path = path;
    file.content = "x";
    server.files.push_back(std::move(file));
  }
  CHECK_EQ(runtime.deploy(server).versionId, std::string("b1"));
  auto crate = http->requests.back()["variables"]["crate"];
  CHECK_EQ(crate["name"].asString(), std::string("mod-3d-server"));
  CHECK_EQ(crate["files"].size(), 4u);
  for (std::size_t i = 0; i < crate["files"].size(); ++i) {
    CHECK(crate["files"].at(i)["path"].asString() != "programs/sky.js");
  }

  // Building, then succeeded: the mod is deployed once, when the build first succeeds.
  CHECK_EQ(runtime.versions(scope, "3d-server").at(0).compileStatus, std::string("building"));
  CHECK_EQ(countOp(*http, "ExecModDeploy"), 0u);
  CHECK_EQ(runtime.versions(scope, "3d-server").at(0).compileStatus, std::string("succeeded"));
  CHECK_EQ(runtime.versions(scope, "3d-server").at(0).versionId, std::string("b1"));
  CHECK_EQ(countOp(*http, "ExecModDeploy"), 1u);
  runtime.setEnabled(scope, "3d-server", true);
  auto vars = http->requests.back()["variables"];
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecModSetEnabled"));
  CHECK_EQ(vars["name"].asString(), std::string("3d-server"));
  CHECK(vars["enabled"].asBool());

  const auto lines = runtime.logs(scope, "3d-server");
  CHECK_EQ(lines.size(), 2u);
  CHECK_EQ(lines.at(0).level, std::string("error"));
  CHECK_EQ(lines.at(0).text, std::string("boom"));
  CHECK_EQ(lines.at(1).level, std::string("info"));
  CHECK_EQ(http->requests.back()["variables"]["limit"].asInt64(), 50);

  // A name that is not a mod's is refused before anything is sent.
  const std::size_t sent = http->requests.size();
  server.moduleName = "Weather Server";
  bool refused = false;
  try {
    (void)runtime.deploy(server);
  } catch (const std::invalid_argument&) {
    refused = true;
  }
  CHECK(refused);
  CHECK_EQ(http->requests.size(), sent);

  // The CLIENT target is the mod's CLIENT half: a crowdy-client-sdk crate built with modClientBuild.
  studio::CrowdyStudioDeployTargetInput client;
  client.scope = scope;
  client.target = studio::CrowdyStudioTarget::Client;
  client.moduleName = "3d-client";
  client.modName = "3d-server";
  client.projectId = "p1";
  for (const char* path : {"Cargo.toml", "src/lib.rs", "notes.txt"}) {
    studio::CrowdyStudioProjectFile file;
    file.target = studio::CrowdyStudioTarget::Client;
    file.path = path;
    file.content = std::string(path) == "Cargo.toml" ? "[dependencies]\ncrowdy-client-sdk = \"0.1.0\"\n" : "x";
    client.files.push_back(std::move(file));
  }
  CHECK_EQ(runtime.deploy(client).versionId, std::string("cb1"));
  CHECK_EQ(http->requests.back()["operationName"].asString(), std::string("ExecModClientBuild"));
  crate = http->requests.back()["variables"]["crate"];
  CHECK_EQ(crate["name"].asString(), std::string("mod-3d-client"));
  CHECK_EQ(crate["files"].size(), 2u);
  const auto clientVersions = runtime.versions(scope, "3d-client");
  CHECK_EQ(clientVersions.size(), 1u);
  CHECK_EQ(clientVersions.at(0).versionId, std::string("cb1"));

  // Running it attaches it to the project's mod, consents as its author, and starts the module
  // the API served, checked against its digest.
  const std::string wasm("\0asm\1\0\0\0", 8);
  http->clientDigest = execSha256Hex(wasm);
  http->clientArtifact = servedArtifact(wasm, http->clientDigest);
  runtime.startClient(scope, "3d-client", "cb1");
  const std::size_t attach = http->requests.size() - 3;
  CHECK_EQ(http->requests.at(attach)["operationName"].asString(), std::string("ExecModClientDeploy"));
  CHECK_EQ(http->requests.at(attach)["variables"]["name"].asString(), std::string("3d-server"));
  CHECK_EQ(http->requests.at(attach)["variables"]["buildId"].asString(), std::string("cb1"));
  CHECK_EQ(http->requests.at(attach + 1)["operationName"].asString(), std::string("ExecConsentClientMod"));
  CHECK_EQ(http->requests.at(attach + 1)["variables"]["capabilityHash"].asString(), std::string("h1"));
  CHECK_EQ(http->requests.at(attach + 2)["operationName"].asString(), std::string("ExecModClientArtifact"));
  CHECK_EQ(engine.started.size(), 1u);
  CHECK_EQ(engine.started.at(0).modName, std::string("3d-server"));
  CHECK_EQ(engine.started.at(0).versionId, std::string("cb1"));
  CHECK_EQ(std::string(engine.started.at(0).module.bytes.begin(), engine.started.at(0).module.bytes.end()), wasm);
  CHECK_EQ(engine.started.at(0).module.capabilitySummary.hostFunctions, std::vector<std::string>{"hud_set"});

  // A module other than the one just attached is not started.
  http->clientDigest = std::string(64, 'f');
  bool mismatch = false;
  try {
    runtime.startClient(scope, "3d-client", "cb1");
  } catch (const std::runtime_error& error) {
    mismatch = std::string(error.what()) == "The served CLIENT half is not the one just attached; deploy again";
  }
  CHECK(mismatch);
  CHECK_EQ(engine.started.size(), 1u);

  // A preview the API does not serve says why.
  http->artifactNotFound = true;
  bool unserved = false;
  try {
    runtime.startClient(scope, "3d-client", "cb1");
  } catch (const std::runtime_error& error) {
    unserved = std::string(error.what()).find("3d-client is attached to mod '3d-server', but its preview did not load") == 0;
  }
  CHECK(unserved);
  http->artifactNotFound = false;
  runtime.stopClient();
  CHECK_EQ(engine.stopped, 1);

  // A crate on legacy player compute is refused with CrowdyJS 18's words, before anything is sent.
  studio::CrowdyStudioDeployTargetInput legacy = client;
  legacy.files.at(0).content = "[dependencies]\n  crowdy-compute-sdk = \"0.2\"\n";
  const std::size_t beforeLegacy = http->requests.size();
  bool refusedLegacy = false;
  try {
    (void)runtime.deploy(legacy);
  } catch (const std::invalid_argument& error) {
    refusedLegacy = std::string_view(error.what()) == studio::kCrowdyStudioLegacyClientCrate;
  }
  CHECK(refusedLegacy);
  CHECK_EQ(http->requests.size(), beforeLegacy);
  CHECK(!studio::crowdyStudioIsLegacyClientCrate("crowdy-client-sdk = \"0.1.0\"\n# crowdy-compute-sdk = \"0.2\""));

  // A CLIENT-only project's CLIENT half rides the mod named for its CLIENT module: with none of
  // the player's on the grid, the mod starter is deployed under it and switched on first.
  studio::CrowdyStudioDeployTargetInput hud = client;
  hud.moduleName = "hud";
  hud.modName = "hud";
  hud.clientOnly = true;
  CHECK_EQ(runtime.deploy(hud).versionId, std::string("cb1"));
  http->clientDigest = execSha256Hex(wasm);
  const std::size_t beforeHud = http->requests.size();
  runtime.startClient(scope, "hud", "cb1");
  std::vector<std::string> hudOps;
  for (std::size_t i = beforeHud; i < http->requests.size(); ++i) {
    hudOps.push_back(http->requests.at(i)["operationName"].asString());
  }
  const std::vector<std::string> expectedHud = {"ExecMyMods",          "ExecModStarter",      "ExecModBuild",
                                                "ExecModBuildStatus",  "ExecModDeploy",       "ExecModSetEnabled",
                                                "ExecModClientDeploy", "ExecConsentClientMod", "ExecModClientArtifact"};
  CHECK_EQ(hudOps, expectedHud);
  CHECK_EQ(http->requests.at(beforeHud + 2)["variables"]["crate"]["files"].size(), 2u);
  CHECK_EQ(http->requests.at(beforeHud + 4)["variables"]["name"].asString(), std::string("hud"));
  CHECK_EQ(engine.started.back().modName, std::string("hud"));

  // A CLIENT-only project's CLIENT module name must be a mod's.
  hud.moduleName = hud.modName = "Hud Client";
  bool badName = false;
  try {
    (void)runtime.deploy(hud);
  } catch (const std::invalid_argument& error) {
    badName = std::string(error.what()).find("names the mod its CLIENT half rides") != std::string::npos;
  }
  CHECK(badName);

  // Invoke: one exec connection to mod:<name> on the grid; the reply decoded as JSON.
  std::thread gateway([&] {
    if (!until(*dispatcher, [&] { return transport->count() == 1; })) return;
    auto conn = transport->at(0);
    conn->open();
    for (const auto* status : {"ok", "refused"}) {
      std::optional<Sent> call;
      const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(3);
      while (std::chrono::steady_clock::now() < end) {
        for (const auto& frame : conn->frames()) {
          Sent parsed = parse(frame);
          if (parsed.tag == 0x01 && (!call || parsed.rid > call->rid)) call = parsed;
        }
        if (call && (std::string_view(status) == "ok" || call->name == "state")) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      if (!call) return;
      if (std::string_view(status) == "ok") {
        CHECK_EQ(call->nodeType, std::string("mod:3d-server"));
        CHECK_EQ(call->key, std::string("5"));
        CHECK_EQ(call->name, std::string("visit"));
        CHECK_EQ(graphql::Json::fromMsgpack(call->payload)["x"].asInt64(), 1);
        conn->deliver(reply(call->rid, 0, graphql::Json::parse(R"({"visits":2})").toMsgpack()));
      } else {
        conn->deliver(reply(call->rid, 1, "nope"));
      }
    }
  });
  const auto invoked = runtime.invoke(scope, "3d-server", "visit", std::string(R"({"x":1})"));
  CHECK_EQ(invoked.resultJson, std::string(R"({"visits":2})"));
  bool appError = false;
  try {
    (void)runtime.invoke(scope, "3d-server", "state", std::nullopt);
  } catch (const std::runtime_error& error) {
    appError = std::string(error.what()) == "AppError: nope";
  }
  gateway.join();
  CHECK(appError);
  CHECK_EQ(transport->count(), 1u);
}

std::function<graphql::HttpResponse()> networkDrop() {
  return []() -> graphql::HttpResponse { throw graphql::CrowdyNetworkError("connection reset by peer"); };
}
std::function<graphql::HttpResponse()> answerDrop(graphql::HttpResponse response) {
  return [response] { return response; };
}
const graphql::HttpResponse kBusy{
    200, R"({"errors":[{"message":"the platform is busy; retry shortly","extensions":{"code":"PLATFORM_BUSY","blame":"PLATFORM","retryable":true}}],"data":null})"};

// A dropped status read (no answer, a gateway's 5xx, PLATFORM_BUSY) is read again: by
// waitForModBuild until its deadline, by the Studio runtime as a missed poll; a refusal is not.
void testModBuildDroppedReads() {
  auto http = std::make_shared<RecordingHttp>();
  ExecAPI exec(clientOver(http), std::make_shared<FakeTransport>());
  http->drops["ExecModBuildStatus"] = {networkDrop(), answerDrop({502, "<html>Bad Gateway</html>"}), answerDrop(kBusy)};
  auto done = exec.waitForModBuild("77", "b1", 1, 10000);
  CHECK_EQ(done["status"].asString(), std::string("succeeded"));
  CHECK_EQ(countOp(*http, "ExecModBuildStatus"), 5u);

  http->drops["ExecModBuildStatus"] = {
      answerDrop({200, R"({"errors":[{"message":"no build b9 of yours","extensions":{"code":"NOT_FOUND"}}],"data":null})"})};
  bool refused = false;
  try {
    (void)exec.waitForModBuild("77", "b9", 1, 10000);
  } catch (const graphql::CrowdyGraphQLError& error) {
    refused = error.code() == "NOT_FOUND";
  }
  CHECK(refused);

  // Past the deadline the last dropped read is thrown.
  for (int i = 0; i < 100; ++i) http->drops["ExecModBuildStatus"].push_back(networkDrop());
  bool gaveUp = false;
  try {
    (void)exec.waitForModBuild("77", "b1", 5, 20);
  } catch (const graphql::CrowdyNetworkError&) {
    gaveUp = true;
  }
  CHECK(gaveUp);
  http->drops.clear();

  // The Studio runtime: a dropped poll is a readFailure, with no status and no deploy.
  auto statusHttp = std::make_shared<RecordingHttp>();
  ExecAPI statusExec(clientOver(statusHttp), std::make_shared<FakeTransport>());
  studio::CrowdyStudioModRuntime runtime(statusExec);
  const studio::CrowdyStudioProjectScope scope{"77", "5"};
  studio::CrowdyStudioDeployTargetInput server;
  server.scope = scope;
  server.target = studio::CrowdyStudioTarget::Server;
  server.moduleName = "turret";
  studio::CrowdyStudioProjectFile cargo;
  cargo.target = studio::CrowdyStudioTarget::Server;
  cargo.path = "Cargo.toml";
  cargo.content = "x";
  server.files.push_back(cargo);
  CHECK_EQ(runtime.deploy(server).versionId, std::string("b1"));
  statusHttp->drops["ExecModBuildStatus"] = {answerDrop({503, "Service Unavailable"})};
  const auto missed = runtime.versions(scope, "turret").at(0);
  CHECK(missed.readFailure == std::optional<std::string>("GraphQL endpoint returned HTTP 503"));
  CHECK(missed.compileStatus.empty());
  CHECK_EQ(runtime.versions(scope, "turret").at(0).compileStatus, std::string("building"));
  CHECK_EQ(runtime.versions(scope, "turret").at(0).compileStatus, std::string("succeeded"));
  CHECK_EQ(countOp(*statusHttp, "ExecModDeploy"), 1u);
  // A refused status read is the caller's to see.
  statusHttp->drops["ExecModBuildStatus"] = {
      answerDrop({200, R"({"errors":[{"message":"no","extensions":{"code":"FORBIDDEN"}}],"data":null})"})};
  bool forbidden = false;
  try {
    (void)runtime.versions(scope, "turret");
  } catch (const graphql::CrowdyGraphQLError&) {
    forbidden = true;
  }
  CHECK(forbidden);

  // A CLIENT-only project's mod listing and mod starter are read once more after a drop.
  studio::CrowdyStudioDeployTargetInput hud;
  hud.scope = scope;
  hud.target = studio::CrowdyStudioTarget::Client;
  hud.moduleName = "hud";
  hud.modName = "hud";
  hud.clientOnly = true;
  studio::CrowdyStudioProjectFile clientCargo;
  clientCargo.target = studio::CrowdyStudioTarget::Client;
  clientCargo.path = "Cargo.toml";
  clientCargo.content = "[dependencies]\ncrowdy-client-sdk = \"0.1.0\"\n";
  hud.files.push_back(clientCargo);
  RecordingClientRuntime engine;
  studio::CrowdyStudioModRuntime clientRuntime(statusExec, &engine);
  CHECK_EQ(clientRuntime.deploy(hud).versionId, std::string("cb1"));
  statusHttp->drops["ExecMyMods"] = {networkDrop()};
  statusHttp->drops["ExecModStarter"] = {answerDrop(kBusy)};
  const std::string wasm("\0asm\1\0\0\0", 8);
  statusHttp->clientDigest = execSha256Hex(wasm);
  statusHttp->clientArtifact = servedArtifact(wasm, statusHttp->clientDigest);
  clientRuntime.startClient(scope, "hud", "cb1");
  CHECK_EQ(countOp(*statusHttp, "ExecMyMods"), 2u);
  CHECK_EQ(countOp(*statusHttp, "ExecModStarter"), 2u);
  CHECK_EQ(engine.started.size(), 1u);
}
#endif

// ---- where a connect token may go, and what a gateway's refusal says ----

void testGatewayRefusal() {
  // The cases are CrowdyJS's (test/unit/fixtures/exec-gateway-cases.json): both SDKs answer alike.
  std::ifstream in(std::string(CROWDY_PARITY_FIXTURE_DIR) + "/exec-gateway-cases.json");
  std::stringstream text;
  text << in.rdbuf();
  graphql::Json fx = graphql::Json::parse(text.str());
  CHECK(fx["cases"].size() >= 15);
  fx["cases"].forEach([](graphql::Json c) {
    const auto why = execGatewayRefusal(c["gameApi"].asString(), c["gateway"].asString());
    if (why.has_value() == c["dials"].asBool()) {
      std::fprintf(stderr, "%s: %s -> %s (%s)\n", c["note"].asString().c_str(), c["gameApi"].asString().c_str(),
                   c["gateway"].asString().c_str(), why.value_or("dials").c_str());
    }
    CHECK(why.has_value() != c["dials"].asBool());
  });
  CHECK_EQ(execGatewayRefusal("https://ck.dev.crowdedkingdoms.com/graphql", "ws://ckx-or-1.exec.dev.crowdedkingdoms.com")
               .value_or(""),
           std::string("a game API on https: hands out wss: gateways only"));
  CHECK(execGatewayRefusal("https://ck.dev.crowdedkingdoms.com/graphql", "wss://gw.example.org")
            .value_or("")
            .rfind("gw.example.org is outside the estate of ck.dev.crowdedkingdoms.com", 0) == 0);
  // A gateway's host is compared as it is written and never decoded (0.96.1): one with a
  // percent sign or a byte outside ASCII is refused, on the estate or off it, with the phrase
  // graphql::whyNotFollow gives for the same host. Before 0.96.1 the first of these dialed.
  {
    const char* const api = "https://ck.dev.crowdedkingdoms.com/graphql";
    const std::string host = "its host has a percent sign or a character outside ASCII";
    const char* const refused[] = {
        "wss://ckx-or-1%2eexec.dev.crowdedkingdoms.com",        // an encoded dot inside the estate
        "wss://ckx-or-%31.exec.dev.crowdedkingdoms.com/connect", // an encoded label
        "wss://ckx-\xC3\xB3r-1.exec.dev.crowdedkingdoms.com",     // a name outside ASCII
        "wss://evil.example%2fx.exec.dev.crowdedkingdoms.com",  // reads as the estate, decodes otherwise
        "wss://ckx%2eevil.example",                             // off the estate too: the host is said first
        "wss://[fe80::1%25eth0]:8443",                          // an IPv6 zone id
        "wss://ckx-or-1.exec.dev.crowdedkingdoms.com:%34%34%33", // the port is part of what is dialed
    };
    for (const char* gateway : refused) {
      const std::string why = execGatewayRefusal(api, gateway).value_or("dials");
      if (why != host) std::fprintf(stderr, "%s -> %s\n", gateway, why.c_str());
      CHECK_EQ(why, host);
      CHECK_EQ(graphql::whyNotFollow(api, gateway).value_or(""), host);
    }
    // To itself as well, and for a loopback pair.
    CHECK_EQ(execGatewayRefusal("https://ck%2edev.crowdedkingdoms.com", "wss://ck%2edev.crowdedkingdoms.com")
                 .value_or(""),
             host);
    CHECK_EQ(execGatewayRefusal("http://127.0.0.1:3000", "ws://127.0.0.1%2e:9443").value_or(""), host);
    // A percent sign after the host is the path's or the query's: the gateway still dials.
    CHECK(!execGatewayRefusal(api, "wss://ckx-or-1.exec.dev.crowdedkingdoms.com/connect?next=%2Fx"));
    CHECK(!execGatewayRefusal(api, "wss://ckx-or-1.exec.dev.crowdedkingdoms.com/a%20b"));
    // The earlier refusals keep their words: credentials are said before the host.
    CHECK_EQ(execGatewayRefusal(api, "wss://user%40x:pw@ckx-or-1.exec.dev.crowdedkingdoms.com").value_or(""),
             std::string("it carries credentials"));
  }
  // An Application API URL that is not absolute is described, never shown: it can carry credentials.
  {
    const std::string why =
        execGatewayRefusal("owner:hunter2@ck.dev.crowdedkingdoms.com/graphql", "wss://gw.example.org").value_or("");
    CHECK_EQ(why, std::string("the Application API URL is not absolute (48 characters)"));
    CHECK(why.find("hunter2") == std::string::npos);
  }

  // Through the Game API: a gateway the check refuses is never dialed, and the attempt says why.
  auto http = std::make_shared<RecordingHttp>();
  http->gatewayUrl = "ws://ckx-or-1.exec.dev.crowdedkingdoms.com";
  auto gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{"https://ck.dev.crowdedkingdoms.com/graphql", 1000}, http,
      std::make_shared<graphql::AuthState>());
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  gql->setDispatcher(dispatcher);
  auto transport = std::make_shared<FakeTransport>();
  ExecAPI exec(gql, transport);
  std::optional<Errc> failed;
  exec.connectAsync("77", {}, [&](Result<std::shared_ptr<ExecConnection>> r) { failed = r.error(); });
  CHECK(until(*dispatcher, [&] { return failed.has_value(); }));
  CHECK(*failed == Errc::NotConnected);
  const std::string why =
      "refusing the gateway ws://ckx-or-1.exec.dev.crowdedkingdoms.com: a game API on https: hands out wss: gateways only";
  for (const bool developer : {false, true}) {
    auto conn = developer ? exec.connectAsDeveloper("77") : exec.connect("77");
    std::optional<ExecReply> refused;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply r) { refused = r; });
    CHECK(until(*dispatcher, [&] { return refused.has_value(); }));
    CHECK(refused->status == ExecStatus::Unavailable);
    CHECK_EQ(refused->message(), why);
    CHECK(conn->lastFailure().has_value());
    CHECK_EQ(conn->lastFailure()->message(), why);
    conn->close();
  }

  // 0.95.0: the refusal names the gateway by its scheme, host and port. Credentials in the
  // authority, and a path or a query (where a connect token can sit), reach no message.
  for (const char* leaky :
       {"wss://user:hunter2@gw.example.org:8443/v1/connect?token=SECRETTOKEN#frag",
        "ws://ckx-or-1.exec.dev.crowdedkingdoms.com/v1/connect?token=SECRETTOKEN"}) {
    http->gatewayUrl = leaky;
    auto conn = exec.connect("77");
    std::optional<ExecReply> refused;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply r) { refused = r; });
    CHECK(until(*dispatcher, [&] { return refused.has_value(); }));
    const std::string said = refused->message();
    CHECK(said.rfind("refusing the gateway ws", 0) == 0);
    CHECK(said.find("SECRETTOKEN") == std::string::npos);
    CHECK(said.find("hunter2") == std::string::npos);
    CHECK(said.find("/v1/connect") == std::string::npos);
    CHECK(conn->lastConnectFailure().message.find("SECRETTOKEN") == std::string::npos);
    conn->close();
  }
  http->gatewayUrl = "ws://ckx-or-1.exec.dev.crowdedkingdoms.com";
  CHECK_EQ(transport->count(), 0u);

  // A gateway on the Game API's estate is dialed.
  http->gatewayUrl = "wss://ckx-or-1.exec.dev.crowdedkingdoms.com";
  auto conn = exec.connect("77");
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  CHECK_EQ(transport->at(0)->url, std::string("wss://ckx-or-1.exec.dev.crowdedkingdoms.com/v1/connect?token=t1"));
  conn->close();
}

WebSocketEvent refusedUpgrade(int status, std::string body) {
  WebSocketEvent ev;
  ev.kind = WebSocketEventKind::Error;
  ev.error.message = "WebSocket handshake failed: Refused WebSockets upgrade: " + std::to_string(status);
  ev.error.httpStatus = status;
  ev.error.httpBody = std::move(body);
  return ev;
}

void testRefusedUpgrade() {
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  struct Case {
    int status;
    std::string body;
    ExecStatus expected;
    Errc waiter;
    std::string message;
  };
  const std::vector<Case> cases = {
      // ck-exec 0.10.0+: a refused connect token, with the reason as the body.
      {401, "token expired\n", ExecStatus::Denied, Errc::Rejected,
       "the gateway refused the connection (HTTP 401: token expired)"},
      // libcurl reports the status alone.
      {401, "", ExecStatus::Denied, Errc::Rejected, "the gateway refused the connection (HTTP 401)"},
      // A player past their session cap: retryable, so Unavailable, with the reason.
      {429, "a player may hold 16 sessions to an app", ExecStatus::Unavailable, Errc::NotConnected,
       "the gateway refused the connection (HTTP 429: a player may hold 16 sessions to an app)"},
  };
  for (const auto& c : cases) {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", "stale", "h"}, opts);
    std::optional<Status> opened;
    conn->connect([&](Status s) { opened = s; });
    std::optional<ExecReply> r;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    transport->at(0)->emit(refusedUpgrade(c.status, c.body));
    CHECK(until(*dispatcher, [&] { return r.has_value() && opened.has_value(); }));
    CHECK(r->status == c.expected);
    CHECK_EQ(r->message(), c.message);
    CHECK(opened->code == c.waiter);
    CHECK(conn->lastFailure().has_value() && conn->lastFailure()->status == c.expected);
    CHECK_EQ(conn->lastFailure()->message(), c.message);
    conn->close();
  }

  // A gateway before 0.10.0 upgraded, then closed 4401: a call in flight is Denied too.
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", "stale", "h"}, opts);
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  transport->at(0)->open();
  std::optional<ExecReply> r;
  conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
  CHECK(until(*dispatcher, [&] { return last(transport->at(0), 0x01).has_value(); }));
  CHECK(!conn->lastFailure().has_value());
  WebSocketEvent closed;
  closed.kind = WebSocketEventKind::Close;
  closed.close.code = 4401;
  closed.close.reason = "token expired";
  transport->at(0)->emit(closed);
  CHECK(until(*dispatcher, [&] { return r.has_value(); }));
  CHECK(r->status == ExecStatus::Denied);
  CHECK_EQ(r->message(), std::string("token expired"));
  CHECK(conn->lastFailure().has_value() && conn->lastFailure()->status == ExecStatus::Denied);
  conn->close();
}

// 0.98.0: what a game logs of a hub connection never shows its connect token. The URL the
// transport is handed ends in the token, and a transport's error, a gateway's refusal or a
// close reason may quote it back.
void testNothingPrintedShowsTheConnectToken() {
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  const std::string token = "tok/secret+value=";
  const std::string inUrl = "tok%2Fsecret%2Bvalue%3D";
  const auto shows = [&](const std::string& text) {
    return text.find(token) != std::string::npos || text.find(inUrl) != std::string::npos ||
           text.find("secret") != std::string::npos;
  };

  // A transport's error that quotes the URL it was given, raw and as it was sent.
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", token, "h1"}, opts);
    std::optional<ExecReply> r;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    // The URL does carry the token: that is what there is to keep out of text.
    CHECK(transport->at(0)->url.find(inUrl) != std::string::npos);
    WebSocketEvent failed;
    failed.kind = WebSocketEventKind::Error;
    failed.error.message = "could not connect to " + transport->at(0)->url + " (token " + token + ")";
    transport->at(0)->emit(failed);
    CHECK(until(*dispatcher, [&] { return r.has_value(); }));
    CHECK(!shows(r->message()));
    CHECK(r->message().find("[connect token]") != std::string::npos);
    CHECK(r->message().find("could not connect to ws://127.0.0.1:7721/v1/connect?token=") != std::string::npos);
    CHECK(conn->lastFailure().has_value());
    CHECK(!shows(conn->lastFailure()->message()));
    // The one line for a log: the host and the state, and no token.
    const std::string line = conn->describe();
    CHECK(!shows(line));
    CHECK(line.find("host=h1") != std::string::npos);
    CHECK(line.find("server=false") != std::string::npos);
    CHECK(line.find("open=false") != std::string::npos);
    CHECK(line.find("subscriptions=0") != std::string::npos);
    CHECK(line.find("127.0.0.1") == std::string::npos);  // nor the gateway URL
    conn->close();
    CHECK(conn->describe().find("closed=true") != std::string::npos);
  }

  // A gateway's refusal and a close reason that quote it.
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", token, "h1"}, opts);
    std::optional<ExecReply> r;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    transport->at(0)->emit(refusedUpgrade(401, "token " + token + " expired"));
    CHECK(until(*dispatcher, [&] { return r.has_value(); }));
    CHECK(!shows(r->message()));
    CHECK_EQ(r->message(), std::string("the gateway refused the connection (HTTP 401: token [connect token] expired)"));
    conn->close();
  }
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", token, "h1"}, opts);
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    transport->at(0)->open();
    CHECK(until(*dispatcher, [&] { return conn->connected(); }));
    CHECK(conn->describe().find("open=true") != std::string::npos);
    std::optional<std::string> ended;
    conn->onAccessEnded([&](std::string reason) { ended = std::move(reason); });
    std::optional<ExecReply> r;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
    CHECK(until(*dispatcher, [&] { return last(transport->at(0), 0x01).has_value(); }));
    WebSocketEvent closed;
    closed.kind = WebSocketEventKind::Close;
    closed.close.code = kExecCloseAccessEnded;
    closed.close.reason = "access ended for " + inUrl;
    transport->at(0)->emit(closed);
    CHECK(until(*dispatcher, [&] { return r.has_value() && ended.has_value(); }));
    CHECK(!shows(r->message()));
    CHECK(conn->lastFailure().has_value() && !shows(conn->lastFailure()->message()));
    // The listener is where an application logs why a session ended: it is told the same
    // text, and never the token (the security review of 0.98.0, low).
    CHECK(!shows(*ended));
    CHECK_EQ(*ended, std::string("access ended for [connect token]"));
  }

  // A gateway that gives no reason: the listener is told an empty one, as before.
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", token, "h1"}, opts);
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    transport->at(0)->open();
    CHECK(until(*dispatcher, [&] { return conn->connected(); }));
    std::optional<std::string> ended;
    conn->onAccessEnded([&](std::string reason) { ended = std::move(reason); });
    WebSocketEvent closed;
    closed.kind = WebSocketEventKind::Close;
    closed.close.code = kExecCloseAccessEnded;
    transport->at(0)->emit(closed);
    CHECK(until(*dispatcher, [&] { return ended.has_value(); }));
    CHECK(ended->empty());
    CHECK_EQ(conn->lastFailure()->message(), std::string("the host ended the session: access ended"));
  }

  // Every form a URL can carry the token in: this SDK's upper-case percent-encoding, a
  // proxy's lower-case one, a mix of the two, a byte encoded that this SDK left alone, and
  // the whole token encoded. Each reaches the listener, the reply and lastFailure() scrubbed.
  {
    const std::vector<std::string> forms = {
        token,                                                    // tok/secret+value=
        "tok%2Fsecret%2Bvalue%3D",                                // as this SDK sends it
        "tok%2fsecret%2bvalue%3d",                                // lower-case digits
        "tok%2fsecret%2Bvalue%3d",                                // mixed
        "tok/secret%2bvalue=",                                    // partly encoded
        "%74ok%2Fs%65cret%2Bvalu%65%3D",                          // an unreserved byte encoded
        "%74%6f%6b%2f%73%65%63%72%65%74%2b%76%61%6c%75%65%3d",    // every byte, lower case
        "%74%6F%6B%2F%73%65%63%72%65%74%2B%76%61%6C%75%65%3D",    // every byte, upper case
    };
    for (const std::string& form : forms) {
      auto transport = std::make_shared<FakeTransport>();
      auto dispatcher = std::make_shared<graphql::Dispatcher>();
      auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", token, "h1"}, opts);
      CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
      transport->at(0)->open();
      CHECK(until(*dispatcher, [&] { return conn->connected(); }));
      std::optional<std::string> ended;
      conn->onAccessEnded([&](std::string reason) { ended = std::move(reason); });
      std::optional<ExecReply> r;
      conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
      CHECK(until(*dispatcher, [&] { return last(transport->at(0), 0x01).has_value(); }));
      WebSocketEvent closed;
      closed.kind = WebSocketEventKind::Close;
      closed.close.code = kExecCloseAccessEnded;
      closed.close.reason = "closed ?token=" + form + "&x=1 twice " + form;
      transport->at(0)->emit(closed);
      CHECK(until(*dispatcher, [&] { return r.has_value() && ended.has_value(); }));
      const std::string expected = "closed ?token=[connect token]&x=1 twice [connect token]";
      CHECK_EQ(*ended, expected);
      CHECK_EQ(r->message(), expected);
      CHECK_EQ(conn->lastFailure()->message(), expected);
    }
    // What is not the token stays: a shorter prefix, a percent sign that encodes another
    // byte, and a percent sign with no digits after it at the end of the text.
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", token, "h1"}, opts);
    std::optional<ExecReply> r;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    WebSocketEvent failed;
    failed.kind = WebSocketEventKind::Error;
    failed.error.message = "tok/secre tok%2Gsecret%2Bvalue%3D tok%2Fsecret%2Bvalue%3E 100% tok%2";
    transport->at(0)->emit(failed);
    CHECK(until(*dispatcher, [&] { return r.has_value(); }));
    CHECK_EQ(r->message(), std::string("tok/secre tok%2Gsecret%2Bvalue%3D tok%2Fsecret%2Bvalue%3E 100% tok%2"));
    conn->close();
  }

  // A token that is part of the placeholder itself does not loop.
  {
    auto transport = std::make_shared<FakeTransport>();
    auto dispatcher = std::make_shared<graphql::Dispatcher>();
    auto conn = ExecConnection::open(transport, dispatcher, ExecEndpoint{"ws://127.0.0.1:7721", "t", "h1"}, opts);
    std::optional<ExecReply> r;
    conn->callRaw("arena", "m1", "state", "", [&](ExecReply x) { r = x; });
    CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
    WebSocketEvent failed;
    failed.kind = WebSocketEventKind::Error;
    failed.error.message = "tt";
    transport->at(0)->emit(failed);
    CHECK(until(*dispatcher, [&] { return r.has_value(); }));
    CHECK_EQ(r->message(), std::string("[connect token][connect token]"));
    conn->close();
  }
}

// ck-exec 0.16 closes a session with 4403 when the player's access ends: final, unlike any other close.
void testAccessEnded() {
  CHECK_EQ(kExecCloseAccessEnded, 4403);
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  std::atomic<int> dials{0};
  ExecDial dial = [&dials](std::function<void(Result<ExecEndpoint>)> found) {
    ++dials;
    found(ExecEndpoint{"wss://gw.example", "tok", "host-1"});
  };
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  opts.initialReconnectDelayMs = 10;
  auto conn = std::make_shared<ExecConnection>(transport, dispatcher, dial, opts);
  std::vector<std::string> reasons;
  conn->onAccessEnded([&](std::string why) { reasons.push_back(std::move(why)); });
  std::vector<std::string> reconnected;
  conn->onReconnect([&](std::string h) { reconnected.push_back(std::move(h)); });
  std::optional<Status> opened;
  conn->connect([&](Status s) { opened = s; });
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  auto c1 = transport->at(0);
  c1->open();
  CHECK(until(*dispatcher, [&] { return opened.has_value(); }));
  CHECK(opened->ok());

  // A call in flight fails Denied with the host's reason and is not tried again elsewhere.
  std::optional<ExecReply> inFlight;
  conn->call("arena", "m1", "state", graphql::JVal(), [&](ExecReply r) { inFlight = r; });
  CHECK(until(*dispatcher, [&] { return last(c1, 0x01).has_value(); }));
  const std::string reason = "access ended: app access suspended for user 42";
  WebSocketEvent ended;
  ended.kind = WebSocketEventKind::Close;
  ended.close.code = kExecCloseAccessEnded;
  ended.close.reason = reason;
  c1->emit(ended);
  CHECK(until(*dispatcher, [&] { return reasons.size() == 1 && inFlight.has_value(); }));
  CHECK_EQ(reasons[0], reason);
  CHECK(inFlight->status == ExecStatus::Denied);
  CHECK_EQ(inFlight->message(), reason);
  CHECK(!conn->connected());
  CHECK(conn->lastFailure().has_value() && conn->lastFailure()->status == ExecStatus::Denied);

  // It neither asks the Game API for a host again nor reconnects, and later calls fail at once.
  std::this_thread::sleep_for(std::chrono::milliseconds(150));
  dispatcher->drain();
  CHECK_EQ(dials.load(), 1);
  CHECK_EQ(transport->count(), 1u);
  CHECK(reconnected.empty());
  std::optional<ExecReply> later;
  conn->call("arena", "m1", "state", graphql::JVal(), [&](ExecReply r) { later = r; });
  CHECK(until(*dispatcher, [&] { return later.has_value(); }));
  CHECK(later->status == ExecStatus::Unavailable);
  std::optional<Status> again;
  conn->connect([&](Status s) { again = s; });
  CHECK(until(*dispatcher, [&] { return again.has_value(); }));
  CHECK(again->code == Errc::Closed);

  // The listener hears it once.
  c1->emit(ended);
  dispatcher->drain();
  CHECK_EQ(reasons.size(), 1u);
  conn->close();
}

void testRemoveListener() {
  auto transport = std::make_shared<FakeTransport>();
  auto dispatcher = std::make_shared<graphql::Dispatcher>();
  std::atomic<int> dials{0};
  ExecDial dial = [&](std::function<void(Result<ExecEndpoint>)> found) {
    const int n = ++dials;
    found(ExecEndpoint{"wss://gw.example", "tok" + std::to_string(n), "host-" + std::to_string(n)});
  };
  ExecConnectOptions opts;
  opts.callTimeoutMs = 2000;
  opts.initialReconnectDelayMs = 10;
  auto conn = std::make_shared<ExecConnection>(transport, dispatcher, dial, opts);
  int keptRe = 0, droppedRe = 0, keptEnd = 0, droppedEnd = 0;
  const auto keepRe = conn->onReconnect([&](std::string) { ++keptRe; });
  const auto dropRe = conn->onReconnect([&](std::string) { ++droppedRe; });
  const auto keepEnd = conn->onAccessEnded([&](std::string) { ++keptEnd; });
  const auto dropEnd = conn->onAccessEnded([&](std::string) { ++droppedEnd; });
  CHECK(keepRe != 0);
  CHECK(dropRe != keepRe);
  CHECK(keepEnd != dropEnd);
  conn->removeListener(dropRe);
  conn->removeListener(dropEnd);
  conn->removeListener(0);
  std::optional<Status> opened;
  conn->connect([&](Status s) { opened = s; });
  CHECK(until(*dispatcher, [&] { return transport->count() == 1; }));
  transport->at(0)->open();
  CHECK(until(*dispatcher, [&] { return opened.has_value() && opened->ok(); }));
  transport->at(0)->drop();
  CHECK(until(*dispatcher, [&] { return transport->count() == 2; }));
  transport->at(1)->open();
  CHECK(until(*dispatcher, [&] { return keptRe == 1; }));
  CHECK_EQ(droppedRe, 0);
  WebSocketEvent ended;
  ended.kind = WebSocketEventKind::Close;
  ended.close.code = kExecCloseAccessEnded;
  ended.close.reason = "revoked";
  transport->at(1)->emit(ended);
  CHECK(until(*dispatcher, [&] { return keptEnd == 1; }));
  CHECK_EQ(droppedEnd, 0);
  conn->close();
}

int main() {
  testGoldenFrames();
  testStatusesAndDigests();
  testConnection();
  testServerConnection();
  testVouch();
  testCallTimesOut();
  testGatewayRefusal();
  testRefusedUpgrade();
  testNothingPrintedShowsTheConnectToken();
  testAccessEnded();
  testRemoveListener();
  testOperations();
  testServerEndpoint();
  testARefusedConnectKeepsItsCodeAndItsWait();
  testBuilds();
  testMods();
#ifndef CROWDY_NO_EXCEPTIONS
  testStudioModRuntime();
  testModBuildDroppedReads();
#endif
  testClientHalves();
  testCapabilitySummary();
  testClientArtifactBytes();
  std::puts("exec_test OK");
  return 0;
}
