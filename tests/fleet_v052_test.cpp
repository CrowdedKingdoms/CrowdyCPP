// Realtime servers v0.52.0 on a fleet session (0.98.0): the refusal that names its player
// (CLIENT_CAPABILITIES bit 4, GENERIC_ERROR_MESSAGE in 3 or 11 bytes) and the notice that
// something about a carried player changed (bit 5, FLEET_PLAYER_CHANGED, 61).
//
// GOLDEN BYTES, FOR EVERY SDK. tools/parity/fixtures/fleet-v0.52-frames.json is CrowdyJS's
// test/unit/fixtures/fleet-v0.52-frames.json, byte for byte (sha256 2524bebc...6ac9): the
// bytes of the servers' wire contract for v0.52.0 and the frames a reader must drop. Every
// case in it is held here twice: against the codec (wire/codec.hpp), and through a
// FleetSession's own receive path, whose counters say what was dropped and why.
//
// The session cases run against a loopback UDP socket in manual-pump mode, on a clock the
// test moves. No step depends on how long a datagram takes to cross the loopback: each
// direction waits on a count (what the session says it received, what the socket holds).
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#include "crowdy/graphql/json.hpp"
#include "crowdy/replication/fleet_session.hpp"
#include "test_util.hpp"

using namespace crowdy;
using namespace crowdy::replication;

namespace {

const core::ICrypto& crypto() { return core::opensslCrypto(); }

std::vector<std::uint8_t> unhex(std::string_view hex) {
  std::vector<std::uint8_t> out;
  const auto nibble = [](char c) {
    return static_cast<std::uint8_t>(c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10);
  };
  for (std::size_t i = 0; i + 1 < hex.size(); i += 2)
    out.push_back(static_cast<std::uint8_t>((nibble(hex[i]) << 4) | nibble(hex[i + 1])));
  return out;
}

std::string hexOf(Bytes data) {
  static const char* digits = "0123456789abcdef";
  std::string out;
  for (std::uint8_t b : data) {
    out.push_back(digits[b >> 4]);
    out.push_back(digits[b & 0xf]);
  }
  return out;
}

graphql::Json fixture() {
  std::ifstream in(std::string(CROWDY_PARITY_FIXTURE_DIR) + "/fleet-v0.52-frames.json");
  std::stringstream text;
  text << in.rdbuf();
  graphql::Json fx = graphql::Json::parse(text.str());
  CHECK(fx.ok());
  return fx;
}

/// An id the fixture writes as a decimal string, or null: 0 for null.
std::int64_t idOf(const graphql::Json& value) {
  return value.isNull() ? 0 : std::strtoll(value.asString().c_str(), nullptr, 10);
}

core::ActorUuid uuid(char fill) {
  core::ActorUuid u;
  std::memset(u.data(), fill, 32);
  return u;
}

/// A clock that moves only when the test moves it.
struct ManualClock final : core::IClock {
  std::atomic<std::int64_t> epoch{1795000000000LL};
  std::atomic<std::int64_t> mono{50'000};
  std::int64_t epochMillis() const override { return epoch.load(); }
  std::int64_t monotonicMillis() const override { return mono.load(); }
  void advance(std::int64_t ms) {
    epoch.fetch_add(ms);
    mono.fetch_add(ms);
  }
};

/// A loopback UDP socket that stands for the realtime server.
struct Server {
  int fd = -1;
  int port = 0;
  sockaddr_in client{};
  socklen_t clientLen = 0;
  FleetSession* session = nullptr;

  Server() {
    fd = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    CHECK(fd >= 0);
    for (const int bytes : {8 << 20, 4 << 20, 2 << 20, 1 << 20}) {
      if (::setsockopt(fd, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>(&bytes), sizeof(bytes)) == 0) break;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(::bind(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0);
    socklen_t len = sizeof(addr);
    CHECK(::getsockname(fd, reinterpret_cast<sockaddr*>(&addr), &len) == 0);
    port = ntohs(addr.sin_port);
  }
  ~Server() {
    if (fd >= 0) ::close(fd);
  }
  Server(const Server&) = delete;
  Server& operator=(const Server&) = delete;

  /// The next datagram the session sent, waiting up to `timeoutMs` for it; empty when none.
  std::vector<std::uint8_t> recv(int timeoutMs = 2000) {
    pollfd p{fd, POLLIN, 0};
    if (::poll(&p, 1, timeoutMs) <= 0) return {};
    std::uint8_t buf[2048];
    clientLen = sizeof(client);
    const ssize_t n = ::recvfrom(fd, buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&client), &clientLen);
    if (n <= 0) return {};
    return std::vector<std::uint8_t>(buf, buf + n);
  }
  /// The next datagram of `type`, skipping any other.
  std::vector<std::uint8_t> recvType(std::uint8_t type) {
    for (int i = 0; i < 4096; ++i) {
      auto got = recv();
      CHECK(!got.empty());
      if (got[0] == type) return got;
    }
    CHECK(false);
    return {};
  }
  /// Take whatever the session has sent off the socket, without reading it.
  void discard() {
    std::uint8_t buf[2048];
    while (::recvfrom(fd, buf, sizeof(buf), MSG_DONTWAIT, nullptr, nullptr) > 0) {
    }
  }
  /// Nothing more arrives within `waitMs`.
  bool quiet(int waitMs = 60) { return recv(waitMs).empty(); }

  /// Send the session a datagram and return once it has received it (its own count moved).
  void send(const std::vector<std::uint8_t>& data) {
    CHECK(clientLen > 0);
    const std::uint64_t before = session->stats().datagramsReceived;
    CHECK(::sendto(fd, data.data(), data.size(), 0, reinterpret_cast<sockaddr*>(&client), clientLen) ==
          static_cast<ssize_t>(data.size()));
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (session->stats().datagramsReceived == before && std::chrono::steady_clock::now() < deadline)
      session->pump(1);
    CHECK(session->stats().datagramsReceived > before);
  }
};

/// The token and the ids of the fixture's session, or any other.
struct Identity {
  std::string token = std::string(64, 'F');
  std::int64_t gameTokenId = 7001;
  std::int64_t appId = 77;
  wire::Token64 key() const { return *wire::Token64::fromString(token); }
};

FleetConfig configFor(const Server& server, const Identity& who) {
  FleetConfig cfg;
  cfg.appId = who.appId;
  cfg.token = TokenInfo{who.token, who.gameTokenId, 0};
  cfg.server = Assignment{"127.0.0.1", "", server.port};
  cfg.transport.manualPump = true;
  cfg.transport.sessionReadyWaitMs = 0;
  // One message a datagram, and no periodic advertisement or silence timeout in the way.
  cfg.transport.bundleSends = false;
  cfg.transport.advertiseIntervalMs = 3'600'000;
  cfg.transport.watchdogSilenceMs = 0;
  return cfg;
}

/// A frame followed by its own HMAC, as the realtime servers sign a fleet frame.
std::vector<std::uint8_t> own(std::vector<std::uint8_t> frame, const wire::Token64& key) {
  const std::size_t body = frame.size();
  frame.resize(body + wire::kHmacTagSize);
  CHECK(wire::spatialHmac(crypto(), Bytes(frame.data(), body), key, frame.data() + body));
  return frame;
}

/// MESSAGE_BUNDLE_SIGNED (30) over `members`.
std::vector<std::uint8_t> signedBundle(const std::vector<std::vector<std::uint8_t>>& members,
                                       const wire::Token64& key) {
  std::vector<std::uint8_t> dg = {30};
  for (const auto& m : members) {
    dg.push_back(static_cast<std::uint8_t>(m.size() & 0xff));
    dg.push_back(static_cast<std::uint8_t>(m.size() >> 8));
    dg.insert(dg.end(), m.begin(), m.end());
  }
  return own(std::move(dg), key);
}

std::vector<std::uint8_t> carryResult(std::int64_t player, std::int64_t user, std::uint8_t status) {
  std::vector<std::uint8_t> frame(wire::fleet::kCarryResultSize);
  frame[0] = 51;
  le::writeI64(frame.data() + 1, player);
  le::writeI64(frame.data() + 9, user);
  frame[17] = status;
  return frame;
}

/// A refusal in its named form: [3][sequence][code][8B player].
std::vector<std::uint8_t> namedRefusal(std::uint8_t sequence, std::uint8_t code, std::int64_t player) {
  std::vector<std::uint8_t> frame(wire::kNamedGenericErrorSize);
  frame[0] = 3;
  frame[1] = sequence;
  frame[2] = code;
  le::writeI64(frame.data() + 3, player);
  return frame;
}

std::vector<std::uint8_t> playerChanged(std::int64_t player, std::uint8_t what) {
  std::vector<std::uint8_t> frame(wire::fleet::kPlayerChangedSize);
  frame[0] = 61;
  le::writeI64(frame.data() + 1, player);
  frame[9] = what;
  return frame;
}

template <class Done>
void pumpUntil(FleetSession& fleet, Done done) {
  for (int i = 0; i < 100 && !done(); ++i) {
    fleet.pump(20);
    fleet.poll();
  }
}

void settle(FleetSession& fleet) {
  for (int i = 0; i < 3; ++i) {
    fleet.pump(0);
    fleet.poll();
  }
}

/// The flags of the session's next CLIENT_CAPABILITIES.
std::uint32_t capabilitiesOf(Server& server) {
  const auto got = server.recvType(29);
  const auto view = wire::parseLongSpatial(Bytes(got.data(), got.size()));
  CHECK(view.ok());
  return le::readU32(view->payload.data());
}

/// Open the session and read its first capabilities, which also tell the server its address.
std::uint32_t openConnected(FleetSession& fleet, Server& server) {
  server.session = &fleet;
  CHECK(fleet.open().ok());
  fleet.pump(0);
  CHECK_EQ(static_cast<int>(fleet.state()), static_cast<int>(ConnState::Connected));
  return capabilitiesOf(server);
}

/// Carry `id` and answer it carried as `user`.
void carryAs(FleetSession& fleet, Server& server, const Identity& who, std::int64_t id, std::int64_t user) {
  std::string token(64, 'p');
  token[63] = static_cast<char>('0' + id % 10);
  CHECK(fleet.carry({token, id}).ok());
  (void)server.recvType(49);
  server.send(own(carryResult(id, user, 0), who.key()));
  pumpUntil(fleet, [&] { return fleet.carries(id); });
  CHECK(fleet.carries(id));
}

/// What the handlers heard.
struct Heard {
  std::vector<GenericError> errors;
  std::vector<FleetSendRefused> refused;
  std::vector<ActorNotPresent> notPresent;
  std::vector<FleetPlayerChanged> changed;
  std::vector<FleetReleased> released;
};

FleetHandlers recording(Heard& heard) {
  FleetHandlers h;
  h.genericError = [&heard](const GenericError& e) { heard.errors.push_back(e); };
  h.sendRefused = [&heard](const FleetSendRefused& r) { heard.refused.push_back(r); };
  h.notPresent = [&heard](const ActorNotPresent& r) { heard.notPresent.push_back(r); };
  h.playerChanged = [&heard](const FleetPlayerChanged& c) { heard.changed.push_back(c); };
  h.released = [&heard](const FleetReleased& r) { heard.released.push_back(r); };
  return h;
}

// ---------------------------------------------------------------------------
// The fixture against the codec.
// ---------------------------------------------------------------------------

void testTheNumbers() {
  CHECK_EQ(wire::ClientCapability::kFleetNamedRefusal, 16u);
  CHECK_EQ(wire::ClientCapability::kFleetPlayerNotices, 32u);
  CHECK_EQ(static_cast<int>(wire::MessageType::FleetPlayerChanged), 61);
  CHECK_EQ(wire::kGenericErrorSize, std::size_t{3});
  CHECK_EQ(wire::kNamedGenericErrorSize, std::size_t{11});
  CHECK_EQ(wire::fleet::kPlayerChangedSize, std::size_t{10});
  CHECK_EQ(wire::fleet::kPlayerChangedSignedSize, std::size_t{42});
  CHECK_EQ(static_cast<int>(wire::FleetPlayerChange::kGroups), 1);
  CHECK_EQ(static_cast<int>(wire::FleetPlayerChange::kContacts), 2);
  CHECK_EQ(static_cast<int>(wire::FleetPlayerChange::kComm), 4);
  CHECK_EQ(static_cast<int>(wire::FleetPlayerChange::kAppState), 8);
  // Neither is something this build must be able to read to be served: they are requests.
  CHECK_EQ(wire::ClientCapability::kAll & (wire::ClientCapability::kFleetNamedRefusal |
                                           wire::ClientCapability::kFleetPlayerNotices),
           0u);
}

void testTheFixtureAgainstTheCodec() {
  const graphql::Json fx = fixture();
  const Identity who;
  CHECK_EQ(fx["inputs"]["fleetToken"].asString(), who.token);
  CHECK_EQ(idOf(fx["inputs"]["fleetGameTokenId"]), who.gameTokenId);
  CHECK_EQ(idOf(fx["inputs"]["appId"]), who.appId);
  const std::int64_t player = idOf(fx["inputs"]["playerGameTokenId"]);
  CHECK_EQ(player, 0x0102030405060708LL);

  // capabilities: the session's CLIENT_CAPABILITIES with the new bits, byte for byte.
  CHECK_EQ(fx["capabilities"].size(), std::size_t{2});
  fx["capabilities"].forEach([&](graphql::Json c) {
    const std::uint32_t flags = static_cast<std::uint32_t>(c["flags"].asInt64());
    std::uint8_t payload[4];
    le::writeU32(payload, flags);
    wire::LongSpatialParams params;
    params.type = wire::MessageType::ClientCapabilities;
    params.appId = who.appId;
    const auto uuidBytes = unhex(c["uuidHex"].asStringView());
    CHECK_EQ(uuidBytes.size(), std::size_t{32});
    std::memcpy(params.uuid.data(), uuidBytes.data(), 32);
    params.payload = Bytes(payload, sizeof(payload));
    params.gameTokenId = who.gameTokenId;
    params.sequence = static_cast<std::uint8_t>(c["sequence"].asInt64());
    std::uint8_t buf[wire::kMaxDatagramSize];
    const auto n = wire::encodeLongSpatial(crypto(), params, who.key(), MutableBytes(buf, sizeof(buf)));
    CHECK(n.ok());
    CHECK_EQ(n.value(), static_cast<std::size_t>(c["bytes"].asInt64()));
    CHECK_EQ(hexOf(Bytes(buf, n.value())), c["hex"].asString());
  });
  CHECK_EQ(static_cast<std::uint32_t>(fx["capabilities"].at(0)["flags"].asInt64()),
           wire::ClientCapability::kFleetNamedRefusal | wire::ClientCapability::kFleetPlayerNotices);
  CHECK_EQ(static_cast<std::uint32_t>(fx["capabilities"].at(1)["flags"].asInt64()),
           wire::ClientCapability::kBundleSigned | wire::ClientCapability::kFleetOwnState |
               wire::ClientCapability::kFleetNamedRefusal | wire::ClientCapability::kFleetPlayerNotices);

  // refusals: 3 or 11 bytes, alone (nothing verifies it) and as a signed bundle's member.
  CHECK_EQ(fx["refusals"].size(), std::size_t{6});
  fx["refusals"].forEach([&](graphql::Json c) {
    const auto bytes = unhex(c["hex"].asStringView());
    CHECK_EQ(bytes.size(), static_cast<std::size_t>(c["bytes"].asInt64()));
    const graphql::Json expect = c["expect"];
    const bool inBundle = c["envelope"].asString() == "signedBundle";
    std::vector<std::uint8_t> member = bytes;
    if (inBundle) {
      CHECK(wire::verifySignedBundle(crypto(), Bytes(bytes.data(), bytes.size()), who.key()).ok());
      int members = 0;
      CHECK(wire::forEachMessage(Bytes(bytes.data(), bytes.size()), [&](Bytes m) {
                  ++members;
                  member.assign(m.begin(), m.end());
                }).ok());
      CHECK_EQ(members, 1);
    } else {
      CHECK_EQ(c["envelope"].asString(), std::string("alone"));
    }
    CHECK_EQ(expect["verified"].asBool(), inBundle);
    const auto refusal = wire::parseFleetRefusal(Bytes(member.data(), member.size()));
    CHECK(refusal.ok());
    CHECK_EQ(refusal->sequence, static_cast<std::uint8_t>(expect["sequence"].asInt64()));
    CHECK_EQ(static_cast<int>(refusal->code), static_cast<int>(expect["errorCode"].asInt64()));
    CHECK_EQ(refusal->named, expect["named"].asBool());
    CHECK_EQ(refusal->playerGameTokenId, idOf(expect["playerGameTokenId"]));
    CHECK_EQ(refusal->code == wire::ErrorCode::Unauthorized, expect["errorName"].asString() == "UNAUTHORIZED");
  });

  // playerChanged: the frame, with its own HMAC, and as a signed bundle's member.
  CHECK_EQ(fx["playerChanged"].size(), std::size_t{3});
  fx["playerChanged"].forEach([&](graphql::Json c) {
    const auto bytes = unhex(c["hex"].asStringView());
    const std::string envelope = c["envelope"].asString();
    std::vector<std::uint8_t> frame = bytes;
    if (envelope == "ownHmac") {
      const auto verified = wire::verifyFleetFrame(crypto(), Bytes(bytes.data(), bytes.size()), who.key());
      CHECK(verified.ok());
      frame.assign(verified->begin(), verified->end());
    } else if (envelope == "signedBundle") {
      CHECK(wire::verifySignedBundle(crypto(), Bytes(bytes.data(), bytes.size()), who.key()).ok());
      CHECK(wire::forEachMessage(Bytes(bytes.data(), bytes.size()), [&](Bytes m) {
                  frame.assign(m.begin(), m.end());
                }).ok());
    } else {
      CHECK_EQ(envelope, std::string("frame"));
    }
    const auto changed = wire::parseFleetPlayerChanged(Bytes(frame.data(), frame.size()));
    CHECK(changed.ok());
    const graphql::Json expect = c["expect"];
    CHECK_EQ(changed->playerGameTokenId, idOf(expect["playerGameTokenId"]));
    CHECK_EQ(static_cast<int>(changed->what), static_cast<int>(expect["what"].asInt64()));
    CHECK_EQ((changed->what & wire::FleetPlayerChange::kGroups) != 0, expect["groups"].asBool());
    CHECK_EQ((changed->what & wire::FleetPlayerChange::kContacts) != 0, expect["contacts"].asBool());
    CHECK_EQ((changed->what & wire::FleetPlayerChange::kComm) != 0, expect["comm"].asBool());
    CHECK_EQ((changed->what & wire::FleetPlayerChange::kAppState) != 0, expect["appState"].asBool());
  });

  // The parsers refuse every length but theirs, whatever the fixture holds.
  for (std::size_t length = 0; length <= 16; ++length) {
    std::vector<std::uint8_t> refusal(length, 7);
    if (length > 0) refusal[0] = 3;
    CHECK_EQ(wire::parseFleetRefusal(Bytes(refusal.data(), refusal.size())).ok(), length == 3 || length == 11);
    std::vector<std::uint8_t> notice(length, 7);
    if (length > 0) notice[0] = 61;
    CHECK_EQ(wire::parseFleetPlayerChanged(Bytes(notice.data(), notice.size())).ok(), length == 10);
  }
  // A reader keeps the bits of `what` it does not know.
  const auto unknown = playerChanged(42, 0xF0);
  CHECK_EQ(static_cast<int>(wire::parseFleetPlayerChanged(Bytes(unknown.data(), unknown.size()))->what), 0xF0);
}

// ---------------------------------------------------------------------------
// The fixture through a session: what it hears, and what it counts and drops.
// ---------------------------------------------------------------------------

void testTheFixtureThroughASession() {
  const graphql::Json fx = fixture();
  const Identity who;
  const std::int64_t player = idOf(fx["inputs"]["playerGameTokenId"]);
  Server server;
  ManualClock clock;
  FleetSession fleet(configFor(server, who), crypto(), clock);
  Heard heard;
  fleet.setHandlers(recording(heard));
  (void)openConnected(fleet, server);
  carryAs(fleet, server, who, player, 4242);

  // Every refusal reaches genericError with its sequence number and its code. The id is
  // read only from one that verified: a refusal alone in its datagram has no HMAC, so it
  // names nobody whichever form it has.
  std::size_t named = 0;
  fx["refusals"].forEach([&](graphql::Json c) {
    const graphql::Json expect = c["expect"];
    const std::size_t before = heard.errors.size();
    server.send(unhex(c["hex"].asStringView()));
    pumpUntil(fleet, [&] { return heard.errors.size() > before; });
    CHECK_EQ(heard.errors.size(), before + 1);
    const GenericError& e = heard.errors.back();
    CHECK_EQ(e.sequence, static_cast<std::uint8_t>(expect["sequence"].asInt64()));
    CHECK_EQ(static_cast<int>(e.code), static_cast<int>(expect["errorCode"].asInt64()));
    CHECK_EQ(e.verified, expect["verified"].asBool());
    const bool namedAndVerified = expect["named"].asBool() && expect["verified"].asBool();
    CHECK_EQ(e.named, namedAndVerified);
    CHECK_EQ(e.playerGameTokenId, namedAndVerified ? idOf(expect["playerGameTokenId"]) : 0);
    CHECK_EQ(e.namesPlayer(), namedAndVerified && !expect["playerGameTokenId"].isNull());
    CHECK_EQ(e.sessionsOwn(), namedAndVerified && expect["playerGameTokenId"].isNull());
    if (expect["named"].asBool()) ++named;
  });
  CHECK_EQ(fleet.stats().namedRefusalsReceived, named);
  CHECK_EQ(named, std::size_t{4});
  // The one verified refusal that named the carried player reached sendRefused, the one
  // that named the session's own message was counted, and no other did either.
  CHECK_EQ(heard.refused.size(), std::size_t{1});
  CHECK_EQ(heard.refused[0].playerGameTokenId, player);
  CHECK_EQ(heard.refused[0].userId, 4242);
  CHECK(heard.refused[0].named && heard.refused[0].carried);
  CHECK_EQ(fleet.stats().ownSendsRefused, std::uint64_t{1});
  CHECK(fleet.carries(player));

  // The notice, in each envelope. Alone and without an HMAC nothing shows who sent it: it
  // is dropped and counted with the HMAC failures (the fixture's note says so).
  fx["playerChanged"].forEach([&](graphql::Json c) {
    const graphql::Json expect = c["expect"];
    const std::size_t before = heard.changed.size();
    const std::uint64_t failures = fleet.stats().hmacFailures;
    server.send(unhex(c["hex"].asStringView()));
    if (c["envelope"].asString() == "frame") {
      settle(fleet);
      CHECK_EQ(heard.changed.size(), before);
      CHECK_EQ(fleet.stats().hmacFailures, failures + 1);
      return;
    }
    pumpUntil(fleet, [&] { return heard.changed.size() > before; });
    CHECK_EQ(heard.changed.size(), before + 1);
    const FleetPlayerChanged& change = heard.changed.back();
    CHECK_EQ(change.playerGameTokenId, idOf(expect["playerGameTokenId"]));
    CHECK_EQ(change.userId, 4242);
    CHECK_EQ(static_cast<int>(change.what.raw), static_cast<int>(expect["what"].asInt64()));
    CHECK_EQ(change.what.groups, expect["groups"].asBool());
    CHECK_EQ(change.what.contacts, expect["contacts"].asBool());
    CHECK_EQ(change.what.comm, expect["comm"].asBool());
    CHECK_EQ(change.what.appState, expect["appState"].asBool());
  });
  CHECK_EQ(heard.changed.size(), std::size_t{2});
  CHECK_EQ(fleet.stats().playerNoticesReceived, std::uint64_t{2});
  CHECK_EQ(fleet.stats().playerNoticesIgnored, std::uint64_t{0});

  // rejected: each is counted as the fixture says and dispatches nothing.
  CHECK_EQ(fx["rejected"].size(), std::size_t{16});
  fx["rejected"].forEach([&](graphql::Json c) {
    const graphql::Json expect = c["expect"];
    const auto before = fleet.stats();
    const std::size_t errors = heard.errors.size();
    const std::size_t changes = heard.changed.size();
    const std::size_t refusals = heard.refused.size();
    const auto bytes = unhex(c["hex"].asStringView());
    CHECK_EQ(bytes.size(), static_cast<std::size_t>(c["bytes"].asInt64()));
    server.send(bytes);
    settle(fleet);
    const auto after = fleet.stats();
    const bool held = after.messagesReceived - before.messagesReceived ==
                          static_cast<std::uint64_t>(expect["messages"].asInt64()) &&
                      after.hmacFailures - before.hmacFailures ==
                          static_cast<std::uint64_t>(expect["hmacFailures"].asInt64()) &&
                      after.malformed - before.malformed ==
                          static_cast<std::uint64_t>(expect["malformed"].asInt64());
    if (!held) {
      std::fprintf(stderr, "%s: messages %llu, hmacFailures %llu, malformed %llu\n", c["name"].asString().c_str(),
                   static_cast<unsigned long long>(after.messagesReceived - before.messagesReceived),
                   static_cast<unsigned long long>(after.hmacFailures - before.hmacFailures),
                   static_cast<unsigned long long>(after.malformed - before.malformed));
    }
    CHECK(held);
    CHECK_EQ(heard.errors.size(), errors);
    CHECK_EQ(heard.changed.size(), changes);
    CHECK_EQ(heard.refused.size(), refusals);
  });
  // Nothing of it changed the session: the player is carried, and no release was told.
  CHECK(fleet.carries(player));
  CHECK(heard.released.empty());
  CHECK(!fleet.moveOrdered() && !fleet.refreshDue());
}

// ---------------------------------------------------------------------------
// The two requests: on by default, a config switch and a runtime setter each.
// ---------------------------------------------------------------------------

void testTheSessionAsksForBothByDefault() {
  const Identity who;
  {
    Server server;
    ManualClock clock;
    FleetConfig cfg = configFor(server, who);
    CHECK(cfg.namedRefusals && cfg.playerNotices);
    FleetSession fleet(cfg, crypto(), clock);
    CHECK(fleet.namedRefusals() && fleet.playerNotices());
    // Signed bundles and bound control, as before, and the two new requests.
    CHECK_EQ(openConnected(fleet, server), 0x33u);

    // Each change is advertised at once; the same value sends nothing.
    fleet.setNamedRefusals(false);
    CHECK(!fleet.namedRefusals());
    CHECK_EQ(capabilitiesOf(server), 0x23u);
    fleet.setNamedRefusals(false);
    CHECK(server.quiet());
    fleet.setPlayerNotices(false);
    CHECK(!fleet.playerNotices());
    CHECK_EQ(capabilitiesOf(server), 0x03u);  // what 0.97.1 sent
    fleet.setPlayerNotices(false);
    CHECK(server.quiet());
    fleet.setNamedRefusals(true);
    CHECK_EQ(capabilitiesOf(server), 0x13u);
    fleet.setPlayerNotices(true);
    CHECK_EQ(capabilitiesOf(server), 0x33u);
    // Beside the request for the session's own state: bits 3, 4 and 5 together.
    fleet.setFleetOwnState(true);
    CHECK_EQ(capabilitiesOf(server), 0x3Bu);
  }
  {
    // Switched off from the start: the capabilities 0.97.1 sent.
    Server server;
    ManualClock clock;
    FleetConfig cfg = configFor(server, who);
    cfg.namedRefusals = false;
    cfg.playerNotices = false;
    FleetSession fleet(cfg, crypto(), clock);
    CHECK(!fleet.namedRefusals() && !fleet.playerNotices());
    CHECK_EQ(openConnected(fleet, server), 0x03u);
    // It still reads both forms of a refusal, whatever it asked for.
    Heard heard;
    fleet.setHandlers(recording(heard));
    server.send(signedBundle({namedRefusal(9, 7, 0)}, who.key()));
    pumpUntil(fleet, [&] { return !heard.errors.empty(); });
    CHECK_EQ(heard.errors.size(), std::size_t{1});
    CHECK(heard.errors[0].sessionsOwn());
  }
}

// ---------------------------------------------------------------------------
// A refusal names its player, whatever the session's send rate.
// ---------------------------------------------------------------------------

struct Busy {
  const Identity who{std::string("fleet-token-0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOP"), 9001, 7};
  Server server;
  ManualClock clock;
  FleetSession fleet;
  Heard heard;
  std::uint8_t last = 0;
  static constexpr std::int64_t a = 901, b = 902;
  const std::uint8_t pose[3] = {1, 2, 3};
  SpatialSend update{{1, 2, 3}, uuid('a'), Bytes(pose, sizeof(pose))};

  explicit Busy(int maxPlayers = 0) : fleet(config(maxPlayers), crypto(), clock) {
    fleet.setHandlers(recording(heard));
    CHECK_EQ(openConnected(fleet, server), 0x33u);
    carryAs(fleet, server, who, a, 9011);
    carryAs(fleet, server, who, b, 9012);
    last = fleet.sendActorUpdate(a, update).value();
  }
  FleetConfig config(int maxPlayers) {
    FleetConfig cfg = configFor(server, who);
    cfg.maxPlayers = maxPlayers;
    return cfg;
  }
  /// Send actor updates for `filler` until the next number is `sequence`.
  void fillTo(std::uint8_t sequence, std::int64_t filler) {
    while (static_cast<std::uint8_t>(last + 1) != sequence) {
      const auto sent = fleet.sendActorUpdate(filler, update);
      CHECK(sent.ok());
      last = sent.value();
    }
    server.discard();
  }
  void sent(const Result<std::uint8_t>& result, std::uint8_t sequence) {
    CHECK(result.ok());
    CHECK_EQ(result.value(), sequence);
    last = result.value();
    server.discard();
  }
  /// A verified refusal, and everything it dispatches.
  void refuse(std::vector<std::uint8_t> frame) {
    const std::size_t before = heard.errors.size();
    server.send(signedBundle({std::move(frame)}, who.key()));
    pumpUntil(fleet, [&] { return heard.errors.size() > before; });
    CHECK_EQ(heard.errors.size(), before + 1);
  }
};

void testARefusalNamesItsPlayer() {
  Busy t;
  // b's update under number 50, then the same number used again by a, 256 sends later and
  // within the time a refusal can take: a session past about 85 messages a second.
  t.fillTo(50, Busy::a);
  t.sent(t.fleet.sendActorUpdate(Busy::b, t.update), 50);
  t.fillTo(50, Busy::a);
  t.sent(t.fleet.sendActorUpdate(Busy::a, t.update), 50);

  // Three bytes cannot say whose send was refused: nobody is named, as through 0.97.1.
  t.refuse({3, 50, 7});
  CHECK(t.heard.errors.back().verified && !t.heard.errors.back().named);
  CHECK(t.heard.refused.empty());

  // The named form says it was b's, and sendRefused reports it with what the session knows.
  t.refuse(namedRefusal(50, 7, Busy::b));
  CHECK(t.heard.errors.back().named && t.heard.errors.back().namesPlayer());
  CHECK_EQ(t.heard.errors.back().playerGameTokenId, Busy::b);
  CHECK(!t.heard.errors.back().keepalive);
  CHECK_EQ(t.heard.refused.size(), std::size_t{1});
  {
    const FleetSendRefused& r = t.heard.refused[0];
    CHECK_EQ(r.playerGameTokenId, Busy::b);
    CHECK_EQ(r.userId, 9012);
    CHECK_EQ(r.sequence, 50u);
    CHECK(r.unauthorized() && !r.playerTokenExpired());
    CHECK(r.named && r.carried && !r.heartbeat);
    CHECK(r.messageType.has_value() && r.actorUpdate());
  }
  // And a's, under the same number, in the same second.
  t.refuse(namedRefusal(50, 32, Busy::a));
  CHECK_EQ(t.heard.refused.size(), std::size_t{2});
  CHECK_EQ(t.heard.refused[1].playerGameTokenId, Busy::a);
  CHECK_EQ(t.heard.refused[1].userId, 9011);
  CHECK(t.heard.refused[1].playerTokenExpired());
  CHECK_EQ(t.fleet.stats().sendRefusalsNamed, std::uint64_t{2});
  CHECK_EQ(t.fleet.stats().sendRefusalsNotCarried, std::uint64_t{0});
  CHECK_EQ(t.fleet.stats().namedRefusalsReceived, std::uint64_t{2});

  // No refusal changes a carry or anything else of the session.
  CHECK(t.fleet.carries(Busy::a) && t.fleet.carries(Busy::b));
  CHECK(!t.fleet.moveOrdered() && !t.fleet.refreshDue());
  CHECK(t.heard.released.empty());

  // A player the table no longer holds is still reported: the game server released them
  // here after the send left. `carried` is false and there is no user id.
  t.fillTo(60, Busy::a);
  t.sent(t.fleet.sendActorUpdate(Busy::b, t.update), 60);
  CHECK(t.fleet.release(Busy::b).ok());
  t.last = static_cast<std::uint8_t>(t.last + 1);  // the release took a number
  t.server.discard();
  t.refuse(namedRefusal(60, 7, Busy::b));
  CHECK_EQ(t.heard.refused.size(), std::size_t{3});
  CHECK_EQ(t.heard.refused[2].playerGameTokenId, Busy::b);
  CHECK_EQ(t.heard.refused[2].userId, 0);
  CHECK(t.heard.refused[2].named && !t.heard.refused[2].carried);
  CHECK(t.heard.refused[2].actorUpdate());
  CHECK_EQ(t.fleet.stats().sendRefusalsNotCarried, std::uint64_t{1});

  // An id the session never sent under: reported by name all the same, with nothing known
  // of the send (the realtime server signed the frame, so the id is what a message of this
  // session carried; here the record of it is simply not held).
  t.refuse(namedRefusal(61, 7, 777));
  CHECK_EQ(t.heard.refused.size(), std::size_t{4});
  CHECK_EQ(t.heard.refused[3].playerGameTokenId, 777);
  CHECK(!t.heard.refused[3].carried && !t.heard.refused[3].heartbeat);
  CHECK(!t.heard.refused[3].messageType.has_value());

  // The session's own message, refused: genericError says so, and no player is reported.
  const std::size_t refusedBefore = t.heard.refused.size();
  t.refuse(namedRefusal(62, 15, 0));
  CHECK(t.heard.errors.back().sessionsOwn() && !t.heard.errors.back().namesPlayer());
  CHECK_EQ(t.heard.refused.size(), refusedBefore);
  CHECK_EQ(t.fleet.stats().ownSendsRefused, std::uint64_t{1});
}

void testAnUnverifiedRefusalNamesNobody() {
  // Anyone who can send a datagram to the session's socket can write any id into 11 bytes.
  // The same unverified traffic in three bytes and in eleven, with misleading ids, must
  // leave every handler call and every counter equal, but the count of the form itself.
  const auto run = [](bool eleven) {
    Busy t;
    t.fillTo(70, Busy::a);
    t.sent(t.fleet.sendActorUpdate(Busy::b, t.update), 70);
    t.sent(t.fleet.sendHeartbeat(Busy::a, t.update.chunk, t.update.uuid), 71);
    const auto frame = [&](std::uint8_t sequence, std::uint8_t code, std::int64_t id) {
      return eleven ? namedRefusal(sequence, code, id) : std::vector<std::uint8_t>{3, sequence, code};
    };
    // Alone in its datagram: no HMAC. A carried player's id, another's, nobody's, the
    // session's own, and a heartbeat's number.
    for (const auto& datagram : {frame(70, 7, Busy::b), frame(70, 7, Busy::a), frame(70, 32, 123456),
                                 frame(70, 7, 0), frame(71, 7, Busy::a), frame(71, 7, Busy::b)}) {
      const std::size_t before = t.heard.errors.size();
      t.server.send(datagram);
      pumpUntil(t.fleet, [&] { return t.heard.errors.size() > before; });
    }
    struct Out {
      std::vector<GenericError> errors;
      std::size_t refused, notPresent;
      FleetSession::Stats stats;
      bool carriesA, carriesB;
    };
    return Out{t.heard.errors, t.heard.refused.size(), t.heard.notPresent.size(), t.fleet.stats(),
               t.fleet.carries(Busy::a), t.fleet.carries(Busy::b)};
  };
  const auto three = run(false);
  const auto eleven = run(true);
  CHECK_EQ(three.errors.size(), std::size_t{6});
  CHECK_EQ(eleven.errors.size(), three.errors.size());
  for (std::size_t i = 0; i < three.errors.size(); ++i) {
    const GenericError& x = three.errors[i];
    const GenericError& y = eleven.errors[i];
    CHECK(!x.verified && !y.verified);
    CHECK(!y.named && y.playerGameTokenId == 0 && !y.namesPlayer() && !y.sessionsOwn());
    CHECK_EQ(x.sequence, y.sequence);
    CHECK_EQ(static_cast<int>(x.code), static_cast<int>(y.code));
    CHECK_EQ(x.keepalive, y.keepalive);
  }
  // Nothing was named on an unverified word, in either form.
  CHECK_EQ(three.refused, std::size_t{0});
  CHECK_EQ(eleven.refused, std::size_t{0});
  CHECK_EQ(three.notPresent, eleven.notPresent);
  CHECK_EQ(eleven.notPresent, std::size_t{0});
  CHECK_EQ(three.stats.sendRefusalsNamed, eleven.stats.sendRefusalsNamed);
  CHECK_EQ(three.stats.sendRefusalsNotCarried, eleven.stats.sendRefusalsNotCarried);
  CHECK_EQ(three.stats.ownSendsRefused, eleven.stats.ownSendsRefused);
  CHECK_EQ(eleven.stats.ownSendsRefused, std::uint64_t{0});
  CHECK_EQ(three.stats.keepalivesRefused, eleven.stats.keepalivesRefused);
  CHECK_EQ(three.stats.notPresentReports, eleven.stats.notPresentReports);
  CHECK_EQ(three.stats.malformed, eleven.stats.malformed);
  CHECK(three.carriesA && three.carriesB && eleven.carriesA && eleven.carriesB);
  // Only the count of the form differs.
  CHECK_EQ(three.stats.namedRefusalsReceived, std::uint64_t{0});
  CHECK_EQ(eleven.stats.namedRefusalsReceived, std::uint64_t{6});
}

// ---------------------------------------------------------------------------
// A refused heartbeat, by name.
// ---------------------------------------------------------------------------

void testARefusedHeartbeatIsReportedByName() {
  Busy t;
  const wire::ChunkCoord place{4, 5, 6};
  // a's heartbeat under number 80, then the same number used by b's update 256 sends
  // later: the sequence-number rule of a three-byte refusal could not tell whose it was.
  t.fillTo(80, Busy::b);
  t.sent(t.fleet.sendHeartbeat(Busy::a, place, uuid('h')), 80);
  t.fillTo(80, Busy::b);
  t.sent(t.fleet.sendActorUpdate(Busy::b, t.update), 80);
  const std::uint64_t refusedBefore = t.fleet.stats().keepalivesRefused;

  t.refuse(namedRefusal(80, 7, Busy::a));
  // genericError marks it a heartbeat's from the named player's own messages.
  CHECK(t.heard.errors.back().keepalive && t.heard.errors.back().namesPlayer());
  // One report for the player, the actor and the place, and nothing to sendRefused.
  CHECK_EQ(t.heard.notPresent.size(), std::size_t{1});
  CHECK_EQ(t.heard.notPresent[0].playerGameTokenId, Busy::a);
  CHECK(t.heard.notPresent[0].uuid == uuid('h'));
  CHECK(t.heard.notPresent[0].chunk == place);
  CHECK(t.heard.notPresent[0].verified);
  CHECK(t.heard.refused.empty());
  CHECK_EQ(t.fleet.stats().keepalivesRefused, refusedBefore + 1);
  CHECK(t.fleet.notPresent(Busy::a, uuid('h')).has_value());
  CHECK(t.fleet.carries(Busy::a));

  // Refused there again: the report stands, and is told once.
  t.fillTo(81, Busy::b);
  t.sent(t.fleet.sendHeartbeat(Busy::a, place, uuid('h')), 81);
  t.refuse(namedRefusal(81, 7, Busy::a));
  CHECK_EQ(t.heard.notPresent.size(), std::size_t{1});
  CHECK(t.heard.refused.empty());
  CHECK_EQ(t.fleet.stats().keepalivesRefused, refusedBefore + 2);

  // b's update under number 80 is not a heartbeat: its refusal goes to sendRefused.
  t.refuse(namedRefusal(80, 7, Busy::b));
  CHECK(!t.heard.errors.back().keepalive);
  CHECK_EQ(t.heard.refused.size(), std::size_t{1});
  CHECK(!t.heard.refused[0].heartbeat && t.heard.refused[0].actorUpdate());

  // A heartbeat refused with another code is the player's send like any other.
  t.fillTo(82, Busy::b);
  t.sent(t.fleet.sendHeartbeat(Busy::a, place, uuid('h')), 82);
  t.refuse(namedRefusal(82, 32, Busy::a));
  CHECK(t.heard.errors.back().keepalive);
  CHECK_EQ(t.heard.refused.size(), std::size_t{2});
  CHECK(t.heard.refused[1].heartbeat && t.heard.refused[1].playerTokenExpired());
  CHECK_EQ(static_cast<int>(*t.heard.refused[1].messageType),
           static_cast<int>(wire::MessageType::ClientActorHeartbeat));

  // Heartbeats for two actors of one player under one number, within the time a refusal
  // can take: nothing says which was refused, so no report is made for either. The
  // refusal reaches sendRefused, marked a heartbeat's.
  t.fillTo(90, Busy::b);
  t.sent(t.fleet.sendHeartbeat(Busy::a, place, uuid('x')), 90);
  t.fillTo(90, Busy::b);
  t.sent(t.fleet.sendHeartbeat(Busy::a, place, uuid('y')), 90);
  const std::size_t reports = t.heard.notPresent.size();
  t.refuse(namedRefusal(90, 7, Busy::a));
  CHECK_EQ(t.heard.notPresent.size(), reports);
  CHECK_EQ(t.heard.refused.size(), std::size_t{3});
  CHECK(t.heard.refused[2].heartbeat && t.heard.refused[2].unauthorized());
  CHECK(!t.fleet.notPresent(Busy::a, uuid('x')).has_value());

  // A heartbeat and an update of one player under one number: not known to be a heartbeat.
  t.fillTo(100, Busy::b);
  t.sent(t.fleet.sendHeartbeat(Busy::a, place, uuid('z')), 100);
  t.fillTo(100, Busy::b);
  t.sent(t.fleet.sendActorUpdate(Busy::a, t.update), 100);
  t.refuse(namedRefusal(100, 7, Busy::a));
  CHECK(!t.heard.errors.back().keepalive);
  CHECK_EQ(t.heard.refused.size(), std::size_t{4});
  CHECK(!t.heard.refused[3].heartbeat && !t.heard.refused[3].messageType.has_value());

  // The session's own heartbeat registers no actor: refused, it is the session's own.
  for (int i = 0; i < 300; ++i) {
    const auto own = t.fleet.sendHeartbeat();
    CHECK(own.ok());
    t.last = own.value();
    if (own.value() == 110) break;
  }
  t.server.discard();
  const std::size_t refusedBefore2 = t.heard.refused.size();
  t.refuse(namedRefusal(110, 7, 0));
  CHECK(t.heard.errors.back().sessionsOwn());
  CHECK_EQ(t.heard.refused.size(), refusedBefore2);
  CHECK_EQ(t.heard.notPresent.size(), reports);
}

// ---------------------------------------------------------------------------
// The notice.
// ---------------------------------------------------------------------------

void testANoticeTellsWhatChanged() {
  Busy t;
  // In a signed bundle and with its own HMAC, with a bit this build does not know.
  t.server.send(signedBundle({playerChanged(Busy::a, 0x89)}, t.who.key()));
  pumpUntil(t.fleet, [&] { return t.heard.changed.size() == 1; });
  t.server.send(own(playerChanged(Busy::b, 0x06), t.who.key()));
  pumpUntil(t.fleet, [&] { return t.heard.changed.size() == 2; });
  CHECK_EQ(t.heard.changed.size(), std::size_t{2});
  CHECK_EQ(t.heard.changed[0].playerGameTokenId, Busy::a);
  CHECK_EQ(t.heard.changed[0].userId, 9011);
  CHECK(t.heard.changed[0].what.groups && t.heard.changed[0].what.appState);
  CHECK(!t.heard.changed[0].what.contacts && !t.heard.changed[0].what.comm);
  CHECK_EQ(static_cast<int>(t.heard.changed[0].what.raw), 0x89);
  CHECK_EQ(t.heard.changed[1].playerGameTokenId, Busy::b);
  CHECK(t.heard.changed[1].what.contacts && t.heard.changed[1].what.comm);
  CHECK(!t.heard.changed[1].what.groups && !t.heard.changed[1].what.appState);

  // A player the table does not hold: counted, and not delivered.
  t.server.send(signedBundle({playerChanged(555, 1)}, t.who.key()));
  settle(t.fleet);
  CHECK_EQ(t.heard.changed.size(), std::size_t{2});
  CHECK_EQ(t.fleet.stats().playerNoticesReceived, std::uint64_t{3});
  CHECK_EQ(t.fleet.stats().playerNoticesIgnored, std::uint64_t{1});

  // After a refreshed token's carry the notice reports the id the session holds the
  // player under now, whichever of the two ids the frame names.
  std::string newer(64, 'n');
  CHECK(t.fleet.carry({newer, 911, Busy::a}).ok());
  (void)t.server.recvType(49);
  t.server.send(signedBundle({playerChanged(Busy::a, 2)}, t.who.key()));
  pumpUntil(t.fleet, [&] { return t.heard.changed.size() == 3; });
  CHECK_EQ(t.heard.changed.size(), std::size_t{3});
  CHECK_EQ(t.heard.changed[2].playerGameTokenId, 911);
  CHECK_EQ(t.heard.changed[2].userId, 9011);

  // A notice changes nothing: no carry, no release, no read of anything, no send.
  t.server.discard();
  CHECK(t.fleet.carries(Busy::b));
  CHECK(t.heard.released.empty());
  CHECK(t.heard.refused.empty() && t.heard.errors.empty());
  CHECK(!t.fleet.moveOrdered() && !t.fleet.refreshDue());
  CHECK(t.server.quiet());

  // A session with no handler for it receives notices and hears nothing: they are counted.
  FleetHandlers none;
  t.fleet.setHandlers(std::move(none));
  t.server.send(signedBundle({playerChanged(Busy::b, 8)}, t.who.key()));
  settle(t.fleet);
  CHECK_EQ(t.fleet.stats().playerNoticesReceived, std::uint64_t{5});
}

// ---------------------------------------------------------------------------
// The records a named refusal is matched against are bounded.
// ---------------------------------------------------------------------------

void testTheSendRecordsAreBounded() {
  // A session for one player: each sequence number holds what one player at the platform's
  // message budget can send under it in the time a refusal can take, and 4 for the
  // session's own messages.
  Busy t(/*maxPlayers=*/1);
  const std::size_t most = (1 * 2500 + 255) / 256 + 4;  // 14
  CHECK_EQ(most, std::size_t{14});

  // Within the budget nothing is dropped: 2,500 sends in the window.
  for (int i = 0; i < 2500; ++i) {
    const auto sent = t.fleet.sendActorUpdate(Busy::a, t.update);
    CHECK(sent.ok());
    t.last = sent.value();
    if (i % 200 == 0) t.server.discard();
  }
  t.server.discard();
  CHECK_EQ(t.fleet.stats().sendRecordsDropped, std::uint64_t{0});

  // A flood past it fills every number to the bound and no further; the oldest go, counted.
  const std::uint64_t before = t.fleet.stats().sendRecordsDropped;
  const int flood = 256 * 20;
  for (int i = 0; i < flood; ++i) {
    const auto sent = t.fleet.sendActorUpdate(Busy::a, t.update);
    CHECK(sent.ok());
    t.last = sent.value();
    if (i % 200 == 0) t.server.discard();
  }
  t.server.discard();
  const std::uint64_t dropped = t.fleet.stats().sendRecordsDropped - before;
  CHECK(dropped > 0);
  // Every send was recorded or dropped: what is held is at most the bound for each number.
  // 2,500 + 5,120 sends and the few before them, less 256 numbers of `most` records.
  CHECK(dropped >= static_cast<std::uint64_t>(2500 + flood) - 256 * most);
  CHECK(dropped <= static_cast<std::uint64_t>(2500 + flood + 16));

  // A record among the newest is still matched: the refusal knows its message.
  t.fillTo(120, Busy::a);
  t.sent(t.fleet.sendHeartbeat(Busy::a, {7, 7, 7}, uuid('q')), 120);
  t.fillTo(121, Busy::a);
  t.sent(t.fleet.sendActorUpdate(Busy::a, t.update), 121);
  t.refuse(namedRefusal(121, 32, Busy::a));
  CHECK_EQ(t.heard.refused.size(), std::size_t{1});
  CHECK(t.heard.refused[0].named);
  // Under 121 the player's records are all actor updates, the newest among them.
  CHECK(t.heard.refused[0].actorUpdate());

  // Records older than the time a refusal can take are not matched at all: the refusal
  // still names its player, and nothing more is known of the send.
  t.clock.advance(kFleetRefusalWindowMs + 1);
  t.refuse(namedRefusal(121, 7, Busy::a));
  CHECK_EQ(t.heard.refused.size(), std::size_t{2});
  CHECK(t.heard.refused[1].named && !t.heard.refused[1].heartbeat);
  CHECK(!t.heard.refused[1].messageType.has_value());
  CHECK_EQ(t.heard.refused[1].userId, 9011);
}

}  // namespace

int main() {
  testTheNumbers();
  testTheFixtureAgainstTheCodec();
  testTheFixtureThroughASession();
  testTheSessionAsksForBothByDefault();
  testARefusalNamesItsPlayer();
  testAnUnverifiedRefusalNamesNobody();
  testARefusedHeartbeatIsReportedByName();
  testANoticeTellsWhatChanged();
  testTheSendRecordsAreBounded();
  std::puts("fleet_v052_test OK");
  return 0;
}
