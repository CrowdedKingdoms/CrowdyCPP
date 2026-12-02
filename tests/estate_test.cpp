// Replays CrowdyJS's test/unit/reconnect-directive.test.mjs vector for vector.
// Both SDKs bound endpoint moves the same way or one of them can be walked
// somewhere the other cannot, and that difference would only ever show up in
// production, on whichever SDK is more permissive.
#include <string>

#include "crowdy/graphql/auth_state.hpp"
#include "crowdy/graphql/estate.hpp"
#include "test_util.hpp"

using crowdy::graphql::estateHostname;
using crowdy::graphql::isSameEstate;
using crowdy::graphql::mayFollow;
using crowdy::graphql::whyNotFollow;
using crowdy::graphql::whyNotMove;

namespace {

void testAcceptsSiblingInstanceInSameEstate() {
  CHECK(isSameEstate("wss://ck-api-or-1.prod.crowdedkingdoms.com/realtime",
                     "wss://ck-api-or-4.prod.crowdedkingdoms.com"));
}

void testAcceptsSharedLoadBalancer() {
  CHECK(isSameEstate("wss://ck-api-or-1.prod.crowdedkingdoms.com/realtime",
                     "wss://ck.prod.crowdedkingdoms.com"));
}

void testAcceptsIdenticalOrigin() {
  CHECK(isSameEstate("wss://ck.example.com/realtime", "wss://ck.example.com"));
}

void testRefusesOriginOutsideEstate() {
  CHECK(!isSameEstate("wss://ck-api-or-1.prod.crowdedkingdoms.com/realtime",
                      "wss://evil.example.com"));
}

void testRefusesLookalikeSharingOnlyAPrefix() {
  // crowdedkingdoms.com.evil.com must not pass as crowdedkingdoms.com.
  CHECK(!isSameEstate("wss://ck.prod.crowdedkingdoms.com/realtime",
                      "wss://ck.prod.crowdedkingdoms.com.evil.com"));
}

void testRefusesUnparseableRatherThanGuessing() {
  CHECK(!isSameEstate("wss://ck.example.com", "not a url"));
  CHECK(!isSameEstate("not a url", "wss://ck.example.com"));
  CHECK(!isSameEstate("", ""));
}

void testBareHostnameMatchesOnlyItself() {
  CHECK(isSameEstate("wss://localhost/realtime", "wss://localhost"));
  CHECK(!isSameEstate("wss://localhost/realtime", "wss://otherhost"));
}

void testHostnameParsing() {
  CHECK_EQ(estateHostname("https://CK.Example.COM/graphql").value_or(""),
           "ck.example.com");
  CHECK_EQ(estateHostname("wss://ck.example.com:8443/graphql").value_or(""),
           "ck.example.com");
  CHECK_EQ(estateHostname("https://ck.example.com?a=b").value_or(""),
           "ck.example.com");
  CHECK_EQ(estateHostname("https://[2001:db8::1]:443/graphql").value_or(""),
           "[2001:db8::1]");
  CHECK(!estateHostname("https://").has_value());
  CHECK(!estateHostname("ck.example.com").has_value());

  // Userinfo must not be mistaken for the host, in either direction. The
  // userinfo below must stay the ESTATE ROOT of the first argument: that is the
  // only reason a parser that read it as the host would answer true, and a
  // rename that left some other domain there would turn this into an assertion
  // that passes no matter how estateHostname behaves.
  CHECK_EQ(estateHostname("wss://evil.com@ck.example.com/x").value_or(""),
           "ck.example.com");
  CHECK(!isSameEstate("wss://ck.prod.crowdedkingdoms.com",
                      "wss://crowdedkingdoms.com@evil.example.com"));
}

// A localhost pair is the shape local development is in, and a two-instance
// estate is the shape a fresh deployment is in. Both are worth stating as
// deliberate outcomes rather than leaving as whatever the rule happens to do.
void testDevelopmentAndSingleInstanceShapes() {
  CHECK(isSameEstate("http://localhost:3000/graphql",
                     "ws://localhost:3000/graphql"));
  CHECK(!isSameEstate("http://localhost:3000", "http://127.0.0.1:3000"));
  CHECK(isSameEstate("https://ck-or.prod.crowdedkingdoms.com",
                     "https://ck-va.prod.crowdedkingdoms.com"));
}

// The token-store naming split lives here because it enforces the same kind of
// bound: which credential may be seen from where.
void testTokenPathsKeepTheTwoCredentialsApart() {
  using crowdy::graphql::FileTokenStore;

  // One session per ORIGIN. Two games on the same origin must resolve the same
  // path, or a player who signed in for one is anonymous to the next.
  const std::string a =
      FileTokenStore::sessionPath("/var/lib/crowdy", "https://ck.example.com");
  const std::string b =
      FileTokenStore::sessionPath("/var/lib/crowdy/", "ck.example.com");
  CHECK_EQ(a, b);
  CHECK_EQ(a, "/var/lib/crowdy/crowdy-session-ck.example.com");

  // Different origins do NOT share a session.
  CHECK(a != FileTokenStore::sessionPath("/var/lib/crowdy",
                                         "https://ck.other.com"));

  // App tokens are per app, because each authorises exactly one.
  CHECK_EQ(FileTokenStore::appPath("/var/lib/crowdy", "77330192913920"),
           "/var/lib/crowdy/crowdy-app-77330192913920");
  CHECK(FileTokenStore::appPath("/var/lib/crowdy", "1") !=
        FileTokenStore::appPath("/var/lib/crowdy", "2"));

  // A session path is never an app path, whatever the inputs.
  CHECK(FileTokenStore::sessionPath("/d", "42") !=
        FileTokenStore::appPath("/d", "42"));

  // A hostile origin must not escape the directory. What makes traversal
  // possible is the SEPARATOR, not the dots: `..` with no `/` after it is just
  // an odd filename, so separators are what must not survive.
  const std::string escaped =
      FileTokenStore::sessionPath("/d", "https://evil/../../etc/passwd");
  CHECK_EQ(escaped, "/d/crowdy-session-evil_.._.._etc_passwd");
  CHECK_EQ(escaped.find('/', 3), std::string::npos);
  CHECK_EQ(escaped.find('\\'), std::string::npos);
}

// 0.96.0: the one rule for an address a server names (whyNotFollow). The security reviews of
// CrowdyJS and CrowdyPy found two gaps in the same-estate rule once a client began to send a
// player's bearer token to an address a server answer names: a move from https to http, and
// two IP literals counted as one estate. Each case below is a move the rule refuses or
// allows on purpose.
const char* const kOn = "https://ck-va-1.prod.crowdedkingdoms.com/graphql";

std::string why(const char* current, const char* candidate) {
  return whyNotFollow(current, candidate).value_or("");
}

void testNoSchemeDowngrade() {
  // On https or wss, an http or ws address is not followed: the token would go in the clear.
  CHECK_EQ(why(kOn, "http://ck-va-2.prod.crowdedkingdoms.com"),
           std::string("it is not https or wss, and the endpoint in use is"));
  CHECK(!mayFollow(kOn, "ws://ck-va-2.prod.crowdedkingdoms.com"));
  CHECK(!mayFollow("wss://ck-va-1.prod.crowdedkingdoms.com/graphql", "http://ck-va-2.prod.crowdedkingdoms.com"));
  CHECK(!mayFollow("wss://ck-va-1.prod.crowdedkingdoms.com/graphql", "ws://ck-va-2.prod.crowdedkingdoms.com"));
  // The same host is no exception.
  CHECK(!mayFollow(kOn, "http://ck-va-1.prod.crowdedkingdoms.com"));
  CHECK(!mayFollow("HTTPS://ck-va-1.prod.crowdedkingdoms.com", "HTTP://ck-va-2.prod.crowdedkingdoms.com"));
  // Secure to secure, and up from plain, are followed.
  CHECK(mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com"));
  CHECK(mayFollow(kOn, "wss://ck-va-2.prod.crowdedkingdoms.com/graphql"));
  CHECK(mayFollow("http://ck-va-1.prod.crowdedkingdoms.com", "https://ck-va-2.prod.crowdedkingdoms.com"));
  // http to http stays allowed: local development.
  CHECK(mayFollow("http://localhost:3000/graphql", "http://localhost:3001"));
  CHECK(mayFollow("http://localhost:3000/graphql", "ws://localhost:3000/graphql"));
  CHECK(mayFollow("http://api.dev.example.test", "http://api-2.dev.example.test"));
  // Only http, https, ws and wss are addresses at all.
  CHECK_EQ(why(kOn, "ftp://ck-va-2.prod.crowdedkingdoms.com"),
           std::string("it is not an http or WebSocket address"));
  CHECK(!mayFollow(kOn, "file:///etc/passwd"));
  CHECK(!mayFollow(kOn, "javascript://ck-va-2.prod.crowdedkingdoms.com/%0aalert(1)"));
}

void testAnIpLiteralIsFollowedOnlyToItself() {
  // "The last two labels" of these are both `3.4`: two machines, never one estate.
  CHECK(!isSameEstate("https://1.2.3.4", "https://5.6.3.4"));
  CHECK_EQ(why("https://1.2.3.4/graphql", "https://5.6.3.4"),
           std::string("it is another host, and an IP address is followed only to itself"));
  CHECK(!mayFollow("https://203.0.113.1", "https://192.168.113.1"));
  CHECK(!mayFollow("http://127.0.0.1:3000", "http://10.0.0.1:3000"));
  // The same address is the same host, on any port.
  CHECK(mayFollow("https://1.2.3.4/graphql", "https://1.2.3.4"));
  CHECK(mayFollow("http://127.0.0.1:3000/graphql", "http://127.0.0.1:3001"));
  // A name and an address are never one estate, whichever the client is on.
  CHECK(!mayFollow(kOn, "https://203.0.113.7"));
  CHECK(!mayFollow("https://203.0.113.7", "https://ck-va-2.prod.crowdedkingdoms.com"));
  CHECK(!mayFollow("https://a.3.4", "https://5.6.3.4"));
  // Bracketed IPv6.
  CHECK(!mayFollow("https://[2001:db8::1]/graphql", "https://[2001:db8::2]"));
  CHECK(mayFollow("https://[2001:db8::1]/graphql", "https://[2001:db8::1]:8443"));
  CHECK(!mayFollow(kOn, "https://[2001:db8::1]"));
  // The other spellings a resolver reads as an IPv4 address: each has a numeric last label.
  CHECK(!mayFollow("https://1.2.3.4", "https://0x5.0x6.3.4"));
  CHECK(!mayFollow("https://10.1", "https://172.16.10.1"));
  CHECK(!mayFollow("https://16909060", "https://84281096"));
  CHECK(!mayFollow("https://1.2.3.0x4", "https://5.6.3.0x4"));
  // A name that merely contains digits is still a name.
  CHECK(mayFollow("https://ck-va-1.prod.crowdedkingdoms.com", "https://10.prod.crowdedkingdoms.com"));
  CHECK(mayFollow("https://ck1.example4.com", "https://ck2.example4.com"));
}

void testLookAlikesStayRefused() {
  const std::string outside = "it is outside this client's estate";
  // A name that ends with the estate's letters is another registration.
  CHECK_EQ(why(kOn, "https://evil-crowdedkingdoms.com"), outside);
  CHECK_EQ(why(kOn, "https://ck.evil-crowdedkingdoms.com/graphql"), outside);
  CHECK_EQ(why(kOn, "https://crowdedkingdoms.com.evil.tld"), outside);
  CHECK_EQ(why(kOn, "https://ck.prod.crowdedkingdoms.com.evil.tld/graphql"), outside);
  CHECK_EQ(why(kOn, "https://crowdedkingdoms.co"), outside);
  CHECK_EQ(why(kOn, "https://xcrowdedkingdoms.com"), outside);
  // Userinfo that spells the estate: the host is what follows the last '@'. A server-named
  // address with userinfo is refused whatever its host, since HTTP stacks read such URLs
  // differently.
  CHECK(!mayFollow(kOn, "https://ck.crowdedkingdoms.com@evil.tld"));
  CHECK(!mayFollow(kOn, "https://ck.crowdedkingdoms.com:443@evil.tld/graphql"));
  CHECK(!mayFollow(kOn, "https://evil.tld@ck.crowdedkingdoms.com@evil.tld"));
  CHECK(!isSameEstate(kOn, "https://ck.crowdedkingdoms.com@evil.tld"));
  CHECK(!isSameEstate(kOn, "https://a@ck.crowdedkingdoms.com@evil.tld"));
  CHECK_EQ(why(kOn, "https://user:secret@ck-va-2.prod.crowdedkingdoms.com"),
           std::string("it carries credentials"));
  CHECK_EQ(estateHostname("https://a@b@ck.example.com/x").value_or(""), std::string("ck.example.com"));
  // A backslash, which some stacks read as a slash, and anything that is not printable.
  CHECK_EQ(why(kOn, "https://evil.tld\\@ck.crowdedkingdoms.com"), std::string("it carries credentials"));
  CHECK_EQ(why(kOn, "https://evil.tld\\.ck.crowdedkingdoms.com"),
           std::string("it has a character no address has"));
  CHECK(!mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com/ graphql"));
  CHECK(!mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com\r\nHost: evil.tld"));
  CHECK(!mayFollow(kOn, "https://evil.tld\t.crowdedkingdoms.com"));
  // A trailing dot. `ck.crowdedkingdoms.com.` is refused from the name without it, and two
  // names with trailing dots (whose "last two labels" are both `com.`) are not one estate.
  CHECK(!mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com."));
  CHECK(!mayFollow(kOn, "https://evil.com."));
  CHECK(!isSameEstate("https://ck.crowdedkingdoms.com.", "https://evil.com."));
  CHECK(!isSameEstate("https://ck.crowdedkingdoms.com.", "https://ck-2.crowdedkingdoms.com."));
  CHECK(isSameEstate("https://ck.crowdedkingdoms.com.", "https://ck.crowdedkingdoms.com./graphql"));
  CHECK(!mayFollow(kOn, "https://ck..crowdedkingdoms.com"));
  CHECK(!mayFollow(kOn, "https://.crowdedkingdoms.com"));
  // Upper case changes nothing either way: the look-alike is refused, the estate is followed.
  CHECK_EQ(why(kOn, "HTTPS://EVIL-CROWDEDKINGDOMS.COM"), outside);
  CHECK_EQ(why(kOn, "https://CROWDEDKINGDOMS.COM.EVIL.TLD"), outside);
  CHECK(mayFollow(kOn, "HTTPS://CK-VA-2.PROD.CROWDEDKINGDOMS.COM/graphql"));
  CHECK(mayFollow("HTTPS://CK-VA-1.PROD.CROWDEDKINGDOMS.COM", "wss://ck-va-2.prod.CrowdedKingdoms.com"));
  // What will not parse is refused, and said apart for each side.
  CHECK_EQ(why(kOn, "ck-va-2.prod.crowdedkingdoms.com"), std::string("it is not an absolute URL"));
  CHECK_EQ(why(kOn, ""), std::string("it is not an absolute URL"));
  CHECK_EQ(why(kOn, "https://"), std::string("it is not an absolute URL"));
  CHECK_EQ(why("ck-va-1.prod.crowdedkingdoms.com", "https://ck-va-2.prod.crowdedkingdoms.com"),
           std::string("the endpoint in use is not an absolute URL"));
  // And the moves the platform makes are all followed.
  CHECK(mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com"));
  CHECK(mayFollow(kOn, "https://ck.prod.crowdedkingdoms.com"));
  CHECK(mayFollow(kOn, "wss://ck-va-2.prod.crowdedkingdoms.com/graphql"));
  CHECK(mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com:8443/graphql?x=1"));
}

void testAHostIsNeverDecoded() {
  // The security review of 0.96.0: this file compares host strings, and an HTTP stack may
  // decode a percent-encoded host or convert a name outside ASCII before it connects. The
  // rule does not decode to find out. It refuses.
  const std::string host = "its host has a percent sign or a character outside ASCII";
  // An encoded dot: one label here, `ck.evil.com` once decoded.
  CHECK_EQ(why(kOn, "https://ck%2eevil.com"), host);
  CHECK_EQ(why(kOn, "https://ck%2Eevil.com/graphql"), host);
  // One that reads as the estate here and is another name once decoded, and the reverse.
  CHECK_EQ(why(kOn, "https://evil.com%2fx.prod.crowdedkingdoms.com"), host);
  CHECK_EQ(why(kOn, "https://evil%2ecom.crowdedkingdoms.com"), host);
  CHECK_EQ(why(kOn, "https://ck-va-2%2eprod.crowdedkingdoms.com"), host);
  // An encoded label inside the estate: `ck-va-%32` is not the name that was compared.
  CHECK_EQ(why(kOn, "https://ck-va-%32.prod.crowdedkingdoms.com"), host);
  CHECK_EQ(why(kOn, "https://%63k-va-2.prod.crowdedkingdoms.com/graphql"), host);
  CHECK_EQ(why(kOn, "wss://ck-va-2.prod.crowdedkingdoms%2ecom"), host);
  // A name outside ASCII, as UTF-8 bytes: the estate's letters with one of them accented,
  // and a label of its own on the estate.
  CHECK_EQ(why(kOn, "https://ck-va-2.prod.crowdedk\xC3\xADngdoms.com"), host);
  CHECK_EQ(why(kOn, "https://ck-v\xC3\xA1-2.prod.crowdedkingdoms.com"), host);
  CHECK_EQ(why(kOn, "https://\xE2\x93\x94vil.prod.crowdedkingdoms.com"), host);
  // An IPv6 literal with a zone id, encoded as a URL writes it or bare, and to itself.
  CHECK_EQ(why(kOn, "https://[fe80::1%25eth0]"), host);
  CHECK_EQ(why("https://[fe80::1%25eth0]", "https://[fe80::1%25eth0]"), host);
  CHECK_EQ(why("https://[fe80::1%eth0]:8443", "https://[fe80::1%eth0]:8443/graphql"), host);
  CHECK(mayFollow("https://[fe80::1]", "https://[fe80::1]/graphql"));
  // The port is part of what is dialed.
  CHECK_EQ(why(kOn, "https://ck-va-2.prod.crowdedkingdoms.com:%34%34%33"), host);
  // To itself as well: nothing the platform names is written this way.
  CHECK_EQ(why("https://ck%2eprod.crowdedkingdoms.com", "https://ck%2eprod.crowdedkingdoms.com"), host);
  // whyHostNotPlain is that check by itself (0.96.1), which execGatewayRefusal asks too.
  CHECK_EQ(crowdy::graphql::whyHostNotPlain("wss://ck%2eevil.com").value_or(""), host);
  CHECK_EQ(crowdy::graphql::whyHostNotPlain("https://ck-v\xC3\xA1-2.prod.crowdedkingdoms.com").value_or(""), host);
  CHECK(!crowdy::graphql::whyHostNotPlain("https://ck-va-2.prod.crowdedkingdoms.com/a%20b?x=%2F"));
  CHECK(!crowdy::graphql::whyHostNotPlain("not a url"));
  // A percent sign after the host is a path's or a query's, and is nobody's business here.
  CHECK(mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com/graphql?next=%2Fx"));
  CHECK(mayFollow(kOn, "https://ck-va-2.prod.crowdedkingdoms.com/a%20b"));
}

void testAMoveIsAskedAboutBothAddresses() {
  const char* const two = "https://ck-va-2.prod.crowdedkingdoms.com";
  // Nothing wrong with either, or no WebSocket address named: the move may be made.
  CHECK(!whyNotMove(kOn, two, "wss://ck-va-2.prod.crowdedkingdoms.com"));
  CHECK(!whyNotMove(kOn, two, ""));
  // The requests' address is asked about first, and says which was refused.
  const auto http = whyNotMove(kOn, "https://ck.evil.tld", "wss://ck.evil.tld");
  CHECK(http.has_value());
  CHECK(!http->webSocket);
  CHECK_EQ(http->why, std::string("it is outside this client's estate"));
  // A good address for requests does not carry a bad one for the socket.
  const auto ws = whyNotMove(kOn, two, "wss://ck.evil.tld");
  CHECK(ws.has_value());
  CHECK(ws->webSocket);
  CHECK_EQ(ws->why, std::string("it is outside this client's estate"));
  CHECK(whyNotMove(kOn, two, "ws://ck-va-2.prod.crowdedkingdoms.com")->webSocket);
  CHECK_EQ(whyNotMove(kOn, two, "wss://ck%2eevil.com")->why,
           std::string("its host has a percent sign or a character outside ASCII"));
}

}  // namespace

int main() {
  testAHostIsNeverDecoded();
  testAMoveIsAskedAboutBothAddresses();
  testNoSchemeDowngrade();
  testAnIpLiteralIsFollowedOnlyToItself();
  testLookAlikesStayRefused();
  testTokenPathsKeepTheTwoCredentialsApart();
  testAcceptsSiblingInstanceInSameEstate();
  testAcceptsSharedLoadBalancer();
  testAcceptsIdenticalOrigin();
  testRefusesOriginOutsideEstate();
  testRefusesLookalikeSharingOnlyAPrefix();
  testRefusesUnparseableRatherThanGuessing();
  testBareHostnameMatchesOnlyItself();
  testHostnameParsing();
  testDevelopmentAndSingleInstanceShapes();
  std::puts("estate_test OK");
  return 0;
}
