#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "crowdy/core/clock.hpp"
#include "crowdy/core/crypto.hpp"
#include "crowdy/domains/portal.hpp"
#include "crowdy/domains/sign_in_line.hpp"
#include "crowdy/graphql/auth_state.hpp"
#include "crowdy/graphql/graphql_client.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

// The sign-in line (0.99.0, Application API v2.99.0; CrowdyJS 18.45.0). A managed player's
// sign-in that the platform cannot take yet is refused PLATFORM_BUSY with a place, a wait and
// a ticket. The SDK reads that refusal (graphql::signInQueueOf), sends the ticket back
// (queueTicket), reads many places at once (PortalAPI::signInQueue) and waits for a caller
// (domains::SignInLine, domains::waitInSignInLine).

namespace {

const std::string kTicket = "ckq1.eyJ3IjoiYSJ9.c2lnbmF0dXJl";
const std::string kAssertion = "eyJhbGciOiJFZERTQSJ9.ASSERTIONPAYLOADSECRET.c2lnbmF0dXJl";
const std::string kServerId = "JOINEDSERVERIDSECRET";

/// A transport that answers each request from a script, and the last answer after it.
class ScriptedHttp final : public graphql::IHttpTransport {
 public:
  std::vector<graphql::HttpRequest> requests;
  std::deque<graphql::HttpResponse> script;
  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    requests.push_back(request);
    graphql::HttpResponse answer = script.front();
    if (script.size() > 1) script.pop_front();
    return answer;
  }
};

struct Rig {
  std::shared_ptr<ScriptedHttp> http = std::make_shared<ScriptedHttp>();
  std::shared_ptr<graphql::AuthState> auth = std::make_shared<graphql::AuthState>();
  std::shared_ptr<graphql::GraphQLClient> gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http, auth);
  domains::PortalAPI portal{gql, auth, core::unavailableCrypto()};

  graphql::Json variables(std::size_t request) const {
    return graphql::Json::parse(http->requests[request].body)["variables"];
  }
};

std::string tokenReply(const std::string& field, char fill) {
  return R"({"data":{")" + field + R"(":{"token":")" + std::string(64, fill) +
         R"(","gameTokenId":"9","userId":"11","appId":"7","expiresAt":"2026-12-22T00:00:00.000Z",)"
         R"("discoveryUrl":null,"launchUrl":null,"runtimeGate":null}}})";
}

/// The refusal as the Application API sends it; `extra` goes into `extensions` as it is.
std::string busyReply(const std::string& queue, const std::string& extra = R"("retryAfterMs":13500)") {
  return std::string(R"({"errors":[{"message":"The service is busy. Please try again in a moment.",)") +
         R"("extensions":{"code":"PLATFORM_BUSY","retryable":true)" + (extra.empty() ? "" : "," + extra) +
         (queue.empty() ? "" : R"(,"queue":)" + queue) + R"(}}],"data":null})";
}

std::string queueOf(const std::string& ticket, int place, int waitMs, const std::string& more = "") {
  return R"({"ticket":")" + ticket + R"(","place":)" + std::to_string(place) + R"(,"estimatedWaitMs":)" +
         std::to_string(waitMs) + more + "}";
}

std::string refusalReply(const std::string& code, const std::string& extra = "") {
  return R"({"errors":[{"message":")" + code + R"(","extensions":{"code":")" + code + "\"" + extra +
         R"(}}],"data":null})";
}

/// What Application API v2.96.1 answered a sign-in that carried a ticket: HTTP 400, with
/// graphql-js's text, which repeats the request's input.
std::string oldApiRefusal(const std::string& shown, const std::string& type) {
  return R"({"errors":[{"message":"Variable \"$input\" got invalid value { )" + shown +
         R"( }; Field \"queueTicket\" is not defined by type \")" + type +
         R"(\".","extensions":{"code":"BAD_USER_INPUT"}}]})";
}

std::vector<graphql::GraphQLErrorDetail> errorsOf(const std::string& reply) {
  Rig rig;
  rig.http->script.push_back({200, reply});
  return rig.gql->requestOutcome("{ x }").errors;
}

// ----- the reader -------------------------------------------------------------------------

void testTheReaderReadsThePlaceTheWaitTheTicketAndWhenToTryAgain() {
  const auto read = graphql::signInQueueOf(errorsOf(busyReply(queueOf(kTicket, 1482, 15000))));
  CHECK(read.has_value());
  CHECK_EQ(read->ticket, kTicket);
  CHECK_EQ(read->place, std::int64_t{1482});
  CHECK_EQ(read->estimatedWaitMs, std::int64_t{15000});
  CHECK(read->line.empty());
  CHECK(read->retryAfterMs == std::optional<std::int64_t>(13500));
  CHECK(!read->newChallenge.has_value());
  // platformBusyOf is unchanged and still answers.
  CHECK(graphql::platformBusyOf(errorsOf(busyReply(queueOf(kTicket, 2, 400), R"("retryAfterMs":350)")))->retryAfterMs ==
        std::optional<std::int64_t>(350));
}

void testTheLineIsAShortUpperCaseWordOrNothing() {
  for (const std::string& line : std::vector<std::string>{"TIER", "ORGANIZATION", "MOJANG", "A_FOURTH_LINE", "X"}) {
    const auto read = graphql::signInQueueOf(
        errorsOf(busyReply(queueOf(kTicket, 3, 900, R"(,"line":")" + line + "\""))));
    CHECK_EQ(read->line, line);
  }
  CHECK_EQ(graphql::signInQueueOf(errorsOf(busyReply(queueOf(kTicket, 3, 900, R"(,"line":")" + std::string(32, 'A') + "\""))))->line,
           std::string(32, 'A'));
  for (const std::string& line : std::vector<std::string>{"tier", "Tier", "TIER 2", "_TIER", "TIER-2", "T1ER", " TIER", "<b>TIER</b>"}) {
    const auto read = graphql::signInQueueOf(
        errorsOf(busyReply(queueOf(kTicket, 3, 900, R"(,"line":")" + line + "\""))));
    CHECK(read->line.empty());
  }
  CHECK(graphql::signInQueueOf(errorsOf(busyReply(queueOf(kTicket, 3, 900, R"(,"line":")" + std::string(33, 'A') + "\""))))->line.empty());
  CHECK(graphql::signInQueueOf(errorsOf(busyReply(queueOf(kTicket, 3, 900, R"(,"line":7)"))))->line.empty());
  CHECK(!graphql::isSignInLineName(""));
}

void testAMinecraftRefusalReadsTheReasonAsTheLineAndWhetherTheServerIdIsStillGood() {
  const auto held = graphql::signInQueueOf(errorsOf(
      busyReply(queueOf(kTicket, 40, 26000), R"("retryAfterMs":900,"reason":"mojang","newChallenge":false)")));
  CHECK_EQ(held->line, std::string(graphql::kSignInLineMojang));
  CHECK(held->newChallenge == std::optional<bool>(false));
  // The line the API names wins over the older reason.
  const auto named = graphql::signInQueueOf(errorsOf(busyReply(
      queueOf(kTicket, 40, 26000, R"(,"line":"TIER")"), R"("reason":"mojang","newChallenge":true)")));
  CHECK_EQ(named->line, std::string(graphql::kSignInLineTier));
  CHECK(named->newChallenge == std::optional<bool>(true));
  // Anything but a boolean is "not said".
  CHECK(!graphql::signInQueueOf(errorsOf(busyReply(queueOf(kTicket, 1, 1), R"("newChallenge":"yes")")))->newChallenge);
}

void testTheReaderAnswersNothingForABusyAnswerWithNoPlaceAndForEveryOtherError() {
  const auto full = errorsOf(busyReply("", R"("retryAfterMs":2000)"));
  CHECK(!graphql::signInQueueOf(full));
  CHECK(graphql::platformBusyOf(full)->retryAfterMs == std::optional<std::int64_t>(2000));
  for (const std::string& queue : {std::string("null"), std::string("7"), std::string("{}"),
                                  std::string(R"({"ticket":""})"), std::string(R"({"ticket":9,"place":1})"),
                                  std::string(R"({"place":4,"estimatedWaitMs":5})")}) {
    CHECK(!graphql::signInQueueOf(errorsOf(busyReply(queue))));
  }
  // The same fields under another code are not a place in the line.
  CHECK(!graphql::signInQueueOf(errorsOf(refusalReply(
      "RATE_LIMITED", R"(,"retryAfterMs":500,"queue":)" + queueOf(kTicket, 1, 1)))));
  CHECK(!graphql::signInQueueOf({}));
}

void testATicketIsOneToFiveHundredAndTwelveCharactersByOneCheck() {
  CHECK_EQ(graphql::kQueueTicketMaxChars, std::size_t{512});
  CHECK(graphql::isQueueTicket("x"));
  CHECK(graphql::isQueueTicket(std::string(512, 'k')));
  CHECK(!graphql::isQueueTicket(""));
  CHECK(!graphql::isQueueTicket(std::string(513, 'k')));
  // A refusal whose ticket could not be sent back reads as one with no place.
  CHECK(graphql::signInQueueOf(errorsOf(busyReply(queueOf(std::string(512, 'k'), 4, 500)))).has_value());
  CHECK(!graphql::signInQueueOf(errorsOf(busyReply(queueOf(std::string(513, 'k'), 4, 500)))));
  // A place or a wait that is no positive number reads as 0.
  const auto odd = graphql::signInQueueOf(errorsOf(busyReply(R"({"ticket":"t","place":-4,"estimatedWaitMs":"soon"})", "")));
  CHECK_EQ(odd->place, std::int64_t{0});
  CHECK_EQ(odd->estimatedWaitMs, std::int64_t{0});
  CHECK(!odd->retryAfterMs.has_value());
}

// ----- queueTicket on the two sign-ins ------------------------------------------------------

domains::MinecraftSignInParams minecraft() {
  domains::MinecraftSignInParams p;
  p.appId = "42";
  p.username = "Steve";
  p.serverId = kServerId;
  p.birthDate = "2001-02-03";
  p.country = "US";
  p.acceptedDocuments.push_back({"player-terms", "2026-11-10"});
  return p;
}

void testASignInWithoutATicketSendsWhatTheLastReleaseSent() {
  Rig rig;
  rig.http->script.push_back({200, tokenReply("exchangeManagedPlayerAssertion", 'c')});
  rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s");
  rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", "");
  rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", std::string(513, 'k'));
  bool called = false;
  rig.portal.exchangeManagedPlayerAssertionAsync("7", "h.p.s", [&](graphql::GraphQLOutcome out, domains::AppTokenResponse) {
    called = out.ok();
  });
  CHECK(called);
  for (std::size_t i = 0; i < 4; ++i) {
    CHECK_EQ(rig.variables(i).dump(), std::string(R"({"input":{"appId":"7","assertion":"h.p.s"}})"));
  }

  Rig mc;
  mc.http->script.push_back({200, tokenReply("signInWithMinecraft", 'm')});
  mc.portal.signInWithMinecraft(minecraft());
  auto tooLong = minecraft();
  tooLong.queueTicket = std::string(513, 'k');
  mc.portal.signInWithMinecraft(tooLong);
  CHECK_EQ(mc.variables(0).dump(), mc.variables(1).dump());
  CHECK(mc.variables(0)["input"]["queueTicket"].isNull());
  CHECK_EQ(mc.variables(0)["input"].size(), std::size_t{6});
}

void testASignInWithATicketSendsItAsQueueTicket() {
  Rig rig;
  rig.http->script.push_back({200, tokenReply("exchangeManagedPlayerAssertion", 'c')});
  const auto got = rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", kTicket);
  CHECK_EQ(got.token, std::string(64, 'c'));
  CHECK_EQ(rig.auth->token(), std::string(64, 'c'));
  CHECK_EQ(rig.variables(0).dump(),
           std::string(R"({"input":{"appId":"7","assertion":"h.p.s","queueTicket":")") + kTicket + R"("}})");
  bool called = false;
  rig.portal.exchangeManagedPlayerAssertionAsync(
      "7", "h.p.s", kTicket, [&](graphql::GraphQLOutcome out, domains::AppTokenResponse token) {
        called = out.ok() && token.token == std::string(64, 'c');
      });
  CHECK(called);
  CHECK_EQ(rig.variables(1)["input"]["queueTicket"].asString(), kTicket);

  Rig mc;
  mc.http->script.push_back({200, tokenReply("signInWithMinecraft", 'm')});
  auto params = minecraft();
  params.queueTicket = kTicket;
  CHECK_EQ(mc.portal.signInWithMinecraft(params).token, std::string(64, 'm'));
  CHECK_EQ(mc.variables(0)["input"]["queueTicket"].asString(), kTicket);
  CHECK_EQ(mc.variables(0)["input"]["serverId"].asString(), kServerId);
}

void testARefusedSignInStoresNoTokenAndItsErrorReadsAsAPlace() {
  Rig rig;
  rig.http->script.push_back({200, busyReply(queueOf(kTicket, 12, 4000, R"(,"line":"ORGANIZATION")"), R"("retryAfterMs":3600)")});
  bool threw = false;
  try {
    rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s");
  } catch (const graphql::CrowdyGraphQLError& error) {
    threw = true;
    const auto read = graphql::signInQueueOf(error.errors());
    CHECK(read.has_value());
    CHECK_EQ(read->place, std::int64_t{12});
    CHECK_EQ(read->line, std::string("ORGANIZATION"));
    CHECK(read->retryAfterMs == std::optional<std::int64_t>(3600));
  }
  CHECK(threw);
  CHECK(rig.auth->token().empty());
}

// ----- an Application API without the field -------------------------------------------------

void testAnApiWithoutQueueTicketIsAskedOnceMoreWithoutItAndItsRefusalIsDropped() {
  const std::string shown = R"(appId: \"7\", assertion: \")" + kAssertion + R"(\", queueTicket: \")" + kTicket + R"(\")";
  {
    Rig rig;
    rig.http->script.push_back({400, oldApiRefusal(shown, "ExchangeManagedPlayerAssertionInput")});
    rig.http->script.push_back({200, tokenReply("exchangeManagedPlayerAssertion", 'e')});
    const auto got = rig.portal.exchangeManagedPlayerAssertion("7", kAssertion, kTicket);
    CHECK_EQ(got.token, std::string(64, 'e'));
    CHECK_EQ(rig.http->requests.size(), std::size_t{2});
    CHECK_EQ(rig.variables(0)["input"]["queueTicket"].asString(), kTicket);
    CHECK_EQ(rig.variables(1).dump(), std::string(R"({"input":{"appId":"7","assertion":")") + kAssertion + R"("}})");
  }
  {
    // The second answer is the caller's: nothing thrown holds the assertion or the ticket.
    Rig rig;
    rig.http->script.push_back({400, oldApiRefusal(shown, "ExchangeManagedPlayerAssertionInput")});
    rig.http->script.push_back({200, refusalReply("ASSERTION_REJECTED", R"(,"reason":"expired")")});
    bool threw = false;
    try {
      rig.portal.exchangeManagedPlayerAssertion("7", kAssertion, kTicket);
    } catch (const graphql::CrowdyGraphQLError& error) {
      threw = true;
      CHECK_EQ(graphql::assertionRejectedOf(error.errors())->reason, std::string("expired"));
      CHECK(std::string(error.what()).find("ASSERTIONPAYLOADSECRET") == std::string::npos);
      CHECK(std::string(error.what()).find("ckq1.") == std::string::npos);
    }
    CHECK(threw);
    CHECK_EQ(rig.http->requests.size(), std::size_t{2});
  }
  {
    // The async twin, and the Minecraft sign-in with its server id.
    Rig rig;
    rig.http->script.push_back({400, oldApiRefusal(R"(appId: \"42\", serverId: \")" + kServerId + R"(\", queueTicket: \")" + kTicket + R"(\")", "SignInWithMinecraftInput")});
    rig.http->script.push_back({200, refusalReply("MINECRAFT_VERIFICATION_FAILED", R"(,"reason":"not_joined")")});
    auto params = minecraft();
    params.queueTicket = kTicket;
    bool called = false;
    rig.portal.signInWithMinecraftAsync(params, [&](graphql::GraphQLOutcome out, domains::AppTokenResponse) {
      called = true;
      CHECK(!out.ok());
      CHECK(out.kind == graphql::GraphQLErrorKind::GraphQL);
      CHECK_EQ(out.errors.front().code, std::string("MINECRAFT_VERIFICATION_FAILED"));
      CHECK(out.body.find(kServerId) == std::string::npos);
      CHECK(out.errors.front().message.find(kServerId) == std::string::npos);
    });
    CHECK(called);
    CHECK_EQ(rig.http->requests.size(), std::size_t{2});
    CHECK(rig.variables(1)["input"]["queueTicket"].isNull());
    CHECK_EQ(rig.variables(1)["input"]["serverId"].asString(), kServerId);
  }
}

void testOnlyThatRefusalIsSentAgain() {
  {
    // Another 400 of a request that carried a ticket: thrown as it is, one request.
    Rig rig;
    rig.http->script.push_back({400, R"({"errors":[{"message":"Variable \"$input\" got invalid value \"x\" at \"input.appId\"; BigInt cannot represent value","extensions":{"code":"BAD_USER_INPUT"}}]})"});
    bool threw = false;
    try {
      rig.portal.exchangeManagedPlayerAssertion("x", "h.p.s", kTicket);
    } catch (const graphql::CrowdyGraphQLError& error) {
      // CrowdyCPP reads the errors of an HTTP 400's body, so this is the API's refusal.
      threw = error.code() == "BAD_USER_INPUT";
    }
    CHECK(threw);
    CHECK_EQ(rig.http->requests.size(), std::size_t{1});
  }
  {
    // The same text for a request that carried no ticket is not this case.
    Rig rig;
    rig.http->script.push_back({400, oldApiRefusal(R"(appId: \"7\")", "ExchangeManagedPlayerAssertionInput")});
    bool threw = false;
    try {
      rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s");
    } catch (const graphql::CrowdyGraphQLError& error) {
      threw = error.code() == "BAD_USER_INPUT";
    }
    CHECK(threw);
    CHECK_EQ(rig.http->requests.size(), std::size_t{1});
  }
  {
    // A busy answer is the helper's to wait on, never sent again here.
    Rig rig;
    rig.http->script.push_back({200, busyReply(queueOf("ckq1.new.s", 2, 1000), R"("retryAfterMs":900)")});
    bool threw = false;
    try {
      rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", kTicket);
    } catch (const graphql::CrowdyGraphQLError& error) {
      threw = graphql::signInQueueOf(error.errors())->place == 2;
    }
    CHECK(threw);
    CHECK_EQ(rig.http->requests.size(), std::size_t{1});
  }
}

// ----- signInQueue -------------------------------------------------------------------------

std::string placesReply(const std::vector<std::string>& entries) {
  std::string out = R"({"data":{"signInQueue":[)";
  for (std::size_t i = 0; i < entries.size(); ++i) out += (i ? "," : "") + entries[i];
  return out + "]}}";
}
const std::string kPlaceA = R"({"place":3,"estimatedWaitMs":900,"ready":false,"expired":false})";
const std::string kPlaceB = R"({"place":12,"estimatedWaitMs":4000,"ready":false,"expired":false})";
const std::string kReady = R"({"place":0,"estimatedWaitMs":0,"ready":true,"expired":false})";

void testSignInQueueAsksInOrderAndAnswersOnePlaceForEachTicket() {
  Rig rig;
  rig.http->script.push_back({200, placesReply({kPlaceA, kReady, kPlaceB})});
  const auto places = rig.portal.signInQueue({"a", "b", "c"});
  CHECK_EQ(places.size(), std::size_t{3});
  CHECK_EQ(places[0].place, std::int64_t{3});
  CHECK(places[1].ready && !places[1].expired);
  CHECK_EQ(places[2].estimatedWaitMs, std::int64_t{4000});
  CHECK_EQ(rig.variables(0).dump(), std::string(R"({"tickets":["a","b","c"]})"));
  // Only what every Application API with the line answers: `line` is not selected yet.
  const std::string query = graphql::Json::parse(rig.http->requests[0].body)["query"].asString();
  CHECK(query.find("signInQueue(tickets: $tickets)") != std::string::npos);
  CHECK(query.find("line") == std::string::npos);
}

void testSignInQueueAnswersAnEntryThatIsNoTicketAsExpiredAndSendsOnlyTheRest() {
  Rig rig;
  rig.http->script.push_back({200, placesReply({kPlaceA, kPlaceB})});
  // What a server's list looks like: a player whose busy answer had no place has no ticket.
  const auto places = rig.portal.signInQueue({"", "ckq1.a.s", std::string(513, 'k'), "ckq1.b.s", ""});
  CHECK_EQ(rig.variables(0).dump(), std::string(R"({"tickets":["ckq1.a.s","ckq1.b.s"]})"));
  CHECK_EQ(places.size(), std::size_t{5});
  CHECK(places[0].expired && !places[0].ready && places[0].place == 0);
  CHECK(!places[1].expired && places[1].place == 3);
  CHECK(places[2].expired);
  CHECK(!places[3].expired && places[3].place == 12);
  CHECK(places[4].expired);
  // Nothing that could be a ticket: nothing is sent, also for an empty list.
  CHECK_EQ(rig.portal.signInQueue({"", std::string(600, 'x')}).size(), std::size_t{2});
  CHECK(rig.portal.signInQueue({}).empty());
  CHECK_EQ(rig.http->requests.size(), std::size_t{1});
  bool called = false;
  rig.portal.signInQueueAsync({"", ""}, [&](graphql::GraphQLOutcome out, std::vector<domains::SignInQueuePlace> got) {
    called = out.ok() && got.size() == 2 && got[0].expired && got[1].expired;
  });
  CHECK(called);
  CHECK_EQ(rig.http->requests.size(), std::size_t{1});
}

void testSignInQueueTakesAThousandTicketsAndRefusesOneMoreBeforeAnyRequest() {
  CHECK_EQ(domains::kSignInQueueMaxTickets, std::size_t{1000});
  Rig rig;
  std::vector<std::string> many;
  std::vector<std::string> answers;
  for (int i = 0; i < 1000; ++i) {
    many.push_back("ckq1.ticket-" + std::to_string(i) + ".sig");
    answers.push_back(kReady);
  }
  rig.http->script.push_back({200, placesReply(answers)});
  CHECK_EQ(rig.portal.signInQueue(many).size(), std::size_t{1000});
  CHECK_EQ(rig.http->requests.size(), std::size_t{1});
  many.push_back("ckq1.one-too-many.sig");
  bool threw = false;
  try {
    rig.portal.signInQueue(many);
  } catch (const graphql::CrowdyError& error) {
    threw = true;
    CHECK_EQ(error.code(), std::string("INVALID_ARGUMENT"));
    const std::string what = error.what();
    CHECK(what.find("1001") != std::string::npos && what.find("1000") != std::string::npos);
    CHECK(what.find("ckq1") == std::string::npos);
  }
  CHECK(threw);
  bool called = false;
  rig.portal.signInQueueAsync(many, [&](graphql::GraphQLOutcome out, std::vector<domains::SignInQueuePlace> got) {
    called = out.status.code == Errc::InvalidArgument && got.empty();
  });
  CHECK(called);
  CHECK_EQ(rig.http->requests.size(), std::size_t{1});
}

void testSignInQueueRefusesAnAnswerThatIsNotOnePlaceForEachTicketSent() {
  const std::string secret = "ckq1.SECRETPAYLOAD.sig";
  const std::vector<std::pair<std::string, std::string>> cases = {
      {"a short list", placesReply({kPlaceA})},
      {"a long list", placesReply({kPlaceA, kPlaceA, kPlaceA})},
      {"no list", R"({"data":{"signInQueue":null}})"},
      {"an object", R"({"data":{"signInQueue":{"0":1}}})"},
      {"an entry that is null", placesReply({kPlaceA, "null"})},
      {"ready that is no boolean", placesReply({kPlaceA, R"({"place":1,"estimatedWaitMs":1,"ready":"yes","expired":false})"})},
      {"expired that is missing", placesReply({kPlaceA, R"({"place":1,"estimatedWaitMs":1,"ready":true})"})},
      {"a negative place", placesReply({kPlaceA, R"({"place":-1,"estimatedWaitMs":1,"ready":true,"expired":false})"})},
      {"a place that is no number", placesReply({kPlaceA, R"({"place":"3","estimatedWaitMs":1,"ready":true,"expired":false})"})},
      {"a wait that is no number", placesReply({R"({"place":1,"estimatedWaitMs":null,"ready":true,"expired":false})", kPlaceA})},
  };
  for (const auto& [name, reply] : cases) {
    Rig rig;
    rig.http->script.push_back({200, reply});
    bool threw = false;
    try {
      rig.portal.signInQueue({secret, "ckq1.other.sig"});
    } catch (const graphql::CrowdyProtocolError& error) {
      threw = true;
      const std::string what = error.what();
      CHECK(what.find("SECRETPAYLOAD") == std::string::npos && what.find("ckq1") == std::string::npos);
    }
    if (!threw) std::fprintf(stderr, "not refused: %s\n", name.c_str());
    CHECK(threw);

    Rig async;
    async.http->script.push_back({200, reply});
    bool called = false;
    async.portal.signInQueueAsync({secret, "ckq1.other.sig"}, [&](graphql::GraphQLOutcome out, std::vector<domains::SignInQueuePlace> got) {
      called = !out.ok() && out.kind == graphql::GraphQLErrorKind::Protocol && got.empty() &&
               out.errorMessage.find("ckq1") == std::string::npos;
    });
    CHECK(called);
  }
  // A malformed entry is named by its position and its ticket's length.
  Rig rig;
  rig.http->script.push_back({200, placesReply({kPlaceA, R"({"place":1,"estimatedWaitMs":1,"ready":1,"expired":false})"})});
  try {
    rig.portal.signInQueue({"", secret, "ckq1.other.sig"});
    CHECK(false);
  } catch (const graphql::CrowdyProtocolError& error) {
    const std::string what = error.what();
    CHECK(what.find("answer 1 of 2") != std::string::npos);
    CHECK(what.find("index 2, 14 characters") != std::string::npos);
  }
}

// ----- SignInLine --------------------------------------------------------------------------

class FakeClock final : public core::IClock {
 public:
  std::int64_t at = 1'000'000;
  std::int64_t epochMillis() const override { return at; }
  std::int64_t monotonicMillis() const override { return at; }
};

graphql::GraphQLOutcome outcomeOf(const std::string& reply) {
  Rig rig;
  rig.http->script.push_back({200, reply});
  return rig.gql->requestOutcome("{ x }");
}

graphql::GraphQLOutcome okOutcome() {
  graphql::GraphQLOutcome out;
  out.status = Status{};
  return out;
}

/// A sign-in that answers each try from a script: a failed outcome, or the token.
struct Scripted {
  std::vector<graphql::GraphQLOutcome> script;
  std::vector<domains::SignInLineTry> tries;
  /// When set, a try is not answered at once: the test answers it with `answer()`.
  bool hold = false;
  domains::SignInLine::Done pending;

  domains::SignInLine::Try signIn() {
    return [this](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
      tries.push_back(attempt);
      if (hold) {
        pending = std::move(done);
        return;
      }
      deliver(std::move(done));
    };
  }
  void deliver(domains::SignInLine::Done done) {
    graphql::GraphQLOutcome out = script[tries.size() - 1];
    domains::AppTokenResponse token;
    if (out.ok()) token.token = std::string(64, 't');
    done(std::move(out), token);
  }
  void answer() { deliver(std::move(pending)); }
};

struct Told {
  std::optional<graphql::GraphQLOutcome> outcome;
  domains::AppTokenResponse token;
  std::vector<domains::SignInLinePlace> places;
  domains::SignInLine::Done done() {
    return [this](graphql::GraphQLOutcome out, domains::AppTokenResponse got) {
      CHECK(!outcome.has_value());  // told once
      outcome = std::move(out);
      token = std::move(got);
    };
  }
};

/// Tick the line until `done` is told, moving the clock to each next try. Answers the waits.
std::vector<std::int64_t> runToTheEnd(domains::SignInLine& line, FakeClock& clock, Told& told) {
  std::vector<std::int64_t> waits;
  line.start();
  for (int guard = 0; guard < 2000 && !told.outcome; ++guard) {
    const std::size_t placesBefore = told.places.size();
    // Nothing happens before the time has come.
    line.tick();
    if (told.outcome) break;
    CHECK(line.lastPlace().has_value());
    const std::int64_t wait = line.lastPlace()->retryAfterMs;
    waits.push_back(wait);
    clock.at += wait - 1;
    line.tick();
    CHECK_EQ(told.places.size(), placesBefore);
    clock.at += 1;
    line.tick();
  }
  return waits;
}

void testTheLineReturnsTheFirstAnswerWithoutWaitingWhenNobodyIsAhead() {
  FakeClock clock;
  Scripted run;
  run.script = {okOutcome()};
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
  domains::SignInLine line(run.signIn(), told.done(), options);
  CHECK(!line.finished());
  line.start();
  CHECK(line.finished());
  CHECK(told.outcome->ok());
  CHECK_EQ(told.token.token, std::string(64, 't'));
  CHECK_EQ(run.tries.size(), std::size_t{1});
  CHECK(run.tries[0].queueTicket.empty() && run.tries[0].newChallenge && run.tries[0].attempt == 1);
  CHECK(told.places.empty());
  line.start();  // a second start does nothing
  line.tick();
  CHECK_EQ(run.tries.size(), std::size_t{1});
}

void testTheLineWaitsWhatThePlatformAskedAndSendsEachRefusalsTicketWithTheNextTry() {
  FakeClock clock;
  Scripted run;
  run.script = {outcomeOf(busyReply(queueOf("ckq1.first.s", 1482, 15000, R"(,"line":"TIER")"), R"("retryAfterMs":13500)")),
                outcomeOf(busyReply(queueOf("ckq1.second.s", 310, 3000, R"(,"line":"TIER")"), R"("retryAfterMs":2700)")),
                okOutcome()};
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
  domains::SignInLine line(run.signIn(), told.done(), options);
  const auto waits = runToTheEnd(line, clock, told);
  CHECK(told.outcome->ok());
  CHECK(waits == (std::vector<std::int64_t>{13500, 2700}));
  CHECK_EQ(run.tries.size(), std::size_t{3});
  CHECK(run.tries[0].queueTicket.empty());
  CHECK_EQ(run.tries[1].queueTicket, std::string("ckq1.first.s"));
  CHECK_EQ(run.tries[2].queueTicket, std::string("ckq1.second.s"));
  CHECK_EQ(run.tries[2].attempt, 3);
  CHECK_EQ(told.places.size(), std::size_t{2});
  CHECK(told.places[0].place == std::optional<std::int64_t>(1482));
  CHECK(told.places[0].estimatedWaitMs == std::optional<std::int64_t>(15000));
  CHECK_EQ(told.places[0].line, std::string("TIER"));
  CHECK_EQ(told.places[0].retryAfterMs, std::int64_t{13500});
  CHECK_EQ(told.places[1].attempt, 2);
  // Each try is handed options that can end it.
  CHECK(run.tries[0].options.cancel.has_value());
}

void testNoAnswerMakesTheLineWaitUnder200MsOrOver30Seconds() {
  for (const auto& [hint, expected] : std::vector<std::pair<std::string, std::int64_t>>{
           {"1", 200}, {"50", 200}, {"199", 200}, {"200", 200}, {"201", 201}, {"86400000", 30000}}) {
    FakeClock clock;
    Scripted run;
    run.script = {outcomeOf(busyReply(queueOf(kTicket, 3, 900), R"("retryAfterMs":)" + hint)), okOutcome()};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
    domains::SignInLine line(run.signIn(), told.done(), options);
    const auto waits = runToTheEnd(line, clock, told);
    CHECK(waits == (std::vector<std::int64_t>{expected}));
    CHECK_EQ(told.places[0].retryAfterMs, expected);  // onPlace is told the wait that is made
  }
  CHECK_EQ(domains::kSignInLineMinWaitMs, std::int64_t{200});
  {
    // A hint under one millisecond reads as no hint (the wait is a whole number of
    // milliseconds): the default wait is made, which is over the floor too.
    FakeClock clock;
    Scripted run;
    run.script = {outcomeOf(busyReply(queueOf(kTicket, 3, 900), R"("retryAfterMs":0.4)")), okOutcome()};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    domains::SignInLine line(run.signIn(), told.done(), options);
    const auto waits = runToTheEnd(line, clock, told);
    CHECK(waits.size() == 1 && waits[0] >= 1000 && waits[0] <= 1100);
  }
  // A platform that keeps answering 1 ms is tried five times a second at most.
  FakeClock clock;
  Scripted run;
  run.script.assign(400, outcomeOf(busyReply(queueOf(kTicket, 1, 1), R"("retryAfterMs":1)")));
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.maxWaitMs = 60'000;
  domains::SignInLine line(run.signIn(), told.done(), options);
  runToTheEnd(line, clock, told);
  CHECK(!told.outcome->ok());
  CHECK(graphql::signInQueueOf(told.outcome->errors).has_value());
  CHECK_EQ(run.tries.size(), std::size_t{301});
}

void testTheWaitAfterAnAnswerThatNamedNoneIsSpreadOverOneSecondToElevenHundredMs() {
  for (const auto& [random, expected] : std::vector<std::pair<double, std::int64_t>>{{0.0, 1000}, {0.5, 1050}, {0.999999, 1100}}) {
    FakeClock clock;
    Scripted run;
    run.script = {outcomeOf(busyReply("", "")), okOutcome()};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
    domains::SignInLineSeams seams;
    seams.random = [r = random] { return r; };
    domains::SignInLine line(run.signIn(), told.done(), options, seams);
    const auto waits = runToTheEnd(line, clock, told);
    CHECK(waits == (std::vector<std::int64_t>{expected}));
    // A busy answer with no place: the place is absent, and the next try asks for a new server id.
    CHECK(!told.places[0].place.has_value() && !told.places[0].estimatedWaitMs.has_value());
    CHECK(run.tries[1].newChallenge && run.tries[1].queueTicket.empty());
  }
  // With the real random number the waits stay in range and are not all the same.
  std::vector<std::int64_t> seen;
  for (int i = 0; i < 100; ++i) {
    FakeClock clock;
    Scripted run;
    run.script = {outcomeOf(busyReply("", R"("retryAfterMs":0)")), okOutcome()};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    domains::SignInLine line(run.signIn(), told.done(), options);
    const auto waits = runToTheEnd(line, clock, told);
    CHECK(waits[0] >= 1000 && waits[0] <= 1100);
    seen.push_back(waits[0]);
  }
  bool differ = false;
  for (const auto wait : seen) differ = differ || wait != seen.front();
  CHECK(differ);
}

void testTheLineKeepsTheTicketThroughABusyAnswerWithNoPlaceAndPassesNewChallengeOn() {
  FakeClock clock;
  Scripted run;
  run.script = {
      outcomeOf(busyReply(queueOf(kTicket, 9, 700), R"("retryAfterMs":600,"reason":"mojang","newChallenge":false)")),
      outcomeOf(busyReply("", R"("retryAfterMs":2000)")),
      outcomeOf(busyReply(queueOf("ckq1.newer.s", 2, 500), R"("retryAfterMs":400,"newChallenge":true)")),
      outcomeOf(busyReply(queueOf("ckq1.newest.s", 1, 300), R"("retryAfterMs":300)")),
      okOutcome()};
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
  domains::SignInLine line(run.signIn(), told.done(), options);
  const auto waits = runToTheEnd(line, clock, told);
  CHECK(waits == (std::vector<std::int64_t>{600, 2000, 400, 300}));
  CHECK(run.tries[0].newChallenge);
  CHECK(!run.tries[1].newChallenge);  // the platform said the server id is still good
  CHECK_EQ(run.tries[1].queueTicket, kTicket);
  CHECK(run.tries[2].newChallenge);  // no place: a new one, which is always right
  CHECK_EQ(run.tries[2].queueTicket, kTicket);  // the ticket it holds is kept
  CHECK(run.tries[3].newChallenge);
  CHECK(run.tries[4].newChallenge);  // a refusal that does not say
  CHECK_EQ(run.tries[4].queueTicket, std::string("ckq1.newest.s"));
  CHECK_EQ(told.places[0].line, std::string("MOJANG"));
}

void testTheLineTellsAnyOtherRefusalAtOnceAsItIs() {
  for (const std::string& code : std::vector<std::string>{"RATE_LIMITED", "ASSERTION_REJECTED", "AGE_REQUIREMENT_NOT_MET", "HTTPS_REQUIRED"}) {
    FakeClock clock;
    Scripted run;
    run.script = {outcomeOf(busyReply(queueOf(kTicket, 1, 300), R"("retryAfterMs":250)")), outcomeOf(refusalReply(code))};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    domains::SignInLine line(run.signIn(), told.done(), options);
    const auto waits = runToTheEnd(line, clock, told);
    CHECK(waits == (std::vector<std::int64_t>{250}));
    CHECK(!told.outcome->ok());
    CHECK_EQ(told.outcome->errors.front().code, code);
    CHECK_EQ(run.tries.size(), std::size_t{2});
  }
  // A failure that is no refusal at all: a transport's.
  FakeClock clock;
  Scripted run;
  graphql::GraphQLOutcome network;
  network.status = Errc::SocketError;
  network.kind = graphql::GraphQLErrorKind::Network;
  network.errorMessage = "could not connect";
  run.script = {network};
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  domains::SignInLine line(run.signIn(), told.done(), options);
  line.start();
  CHECK(told.outcome->kind == graphql::GraphQLErrorKind::Network);
  CHECK_EQ(run.tries.size(), std::size_t{1});
}

void testTheLineStopsWhenTheNextWaitWouldPassMaxWaitMsWithTheLastRefusal() {
  FakeClock clock;
  Scripted run;
  run.script = {outcomeOf(busyReply(queueOf(kTicket, 900, 60000), R"("retryAfterMs":30000)")),
                outcomeOf(busyReply(queueOf(kTicket, 800, 50000), R"("retryAfterMs":30000)")),
                outcomeOf(busyReply(queueOf("ckq1.last.s", 700, 40000), R"("retryAfterMs":30000)")),
                okOutcome()};
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.maxWaitMs = 60'000;
  options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
  domains::SignInLine line(run.signIn(), told.done(), options);
  const auto waits = runToTheEnd(line, clock, told);
  CHECK(waits == (std::vector<std::int64_t>{30000, 30000}));
  CHECK_EQ(graphql::signInQueueOf(told.outcome->errors)->place, std::int64_t{700});  // the caller still reads the place
  CHECK_EQ(told.places.size(), std::size_t{2});  // no place is told for a wait that is not made
  CHECK_EQ(run.tries.size(), std::size_t{3});
  // maxWaitMs 0 makes one try.
  FakeClock zero;
  Scripted once;
  once.script = {outcomeOf(busyReply(queueOf(kTicket, 3, 500), R"("retryAfterMs":400)")), okOutcome()};
  Told only;
  domains::SignInLineOptions none;
  none.clock = &zero;
  none.maxWaitMs = 0;
  domains::SignInLine one(once.signIn(), only.done(), none);
  one.start();
  CHECK(one.finished() && !only.outcome->ok());
  CHECK_EQ(once.tries.size(), std::size_t{1});
  CHECK_EQ(domains::kSignInLineDefaultMaxWaitMs, std::int64_t{600000});
}

void testACancelEndsTheWaitAndATryInFlight() {
  {
    // During a wait: by the caller's token, at the next tick.
    FakeClock clock;
    Scripted run;
    run.script = {outcomeOf(busyReply(queueOf(kTicket, 50, 40000), R"("retryAfterMs":30000)")), okOutcome()};
    Told told;
    graphql::CancelToken cancel;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.cancel = cancel;
    options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
    domains::SignInLine line(run.signIn(), told.done(), options);
    line.start();
    CHECK(!line.finished());
    cancel.cancel();
    line.tick();
    CHECK(line.finished());
    CHECK(told.outcome->status.code == Errc::Cancelled);
    CHECK(told.outcome->kind == graphql::GraphQLErrorKind::Cancelled);
    clock.at += 60'000;
    line.tick();
    CHECK_EQ(run.tries.size(), std::size_t{1});
  }
  {
    // During a try: the try's own token is cancelled, its late answer is dropped, and
    // onPlace is not called after the cancel.
    FakeClock clock;
    Scripted run;
    run.hold = true;
    run.script = {outcomeOf(busyReply(queueOf(kTicket, 9, 900), R"("retryAfterMs":800)"))};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
    domains::SignInLine line(run.signIn(), told.done(), options);
    line.start();
    CHECK(!run.tries[0].options.cancel->cancelled());
    line.cancel();
    CHECK(line.finished());
    CHECK(run.tries[0].options.cancel->cancelled());
    CHECK(told.outcome->status.code == Errc::Cancelled);
    run.answer();
    CHECK(told.places.empty());
    line.cancel();  // a second cancel does nothing
  }
  {
    // Cancelled before it starts: no try is made.
    FakeClock clock;
    Scripted run;
    run.script = {okOutcome()};
    Told told;
    graphql::CancelToken cancel;
    cancel.cancel();
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.cancel = cancel;
    domains::SignInLine line(run.signIn(), told.done(), options);
    line.start();
    CHECK(told.outcome->status.code == Errc::Cancelled);
    CHECK(run.tries.empty());
  }
  {
    // Destroyed with a try in flight: the try is ended and `done` is never told.
    FakeClock clock;
    Scripted run;
    run.hold = true;
    run.script = {okOutcome()};
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    {
      domains::SignInLine line(run.signIn(), told.done(), options);
      line.start();
    }
    CHECK(run.tries[0].options.cancel->cancelled());
    run.answer();
    CHECK(!told.outcome.has_value());
  }
}

void testWhenMaxWaitMsPassesDuringATryTheTryIsEndedAndTheLastBusyRefusalIsTold() {
  FakeClock clock;
  Scripted run;
  run.script = {outcomeOf(busyReply(queueOf(kTicket, 40, 9000), R"("retryAfterMs":8000)"))};
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.maxWaitMs = 10'000;
  domains::SignInLine line(run.signIn(), told.done(), options);
  line.start();
  clock.at += 8'000;
  run.hold = true;  // the second try hangs
  line.tick();
  CHECK_EQ(run.tries.size(), std::size_t{2});
  clock.at += 1'999;
  line.tick();
  CHECK(!run.tries[1].options.cancel->cancelled());
  clock.at += 2;
  line.tick();
  CHECK(run.tries[1].options.cancel->cancelled());  // the request is ended
  CHECK(!line.finished());
  // Its transport answers Cancelled: the caller is given the place it had.
  graphql::GraphQLOutcome ended;
  ended.status = Errc::Cancelled;
  ended.kind = graphql::GraphQLErrorKind::Cancelled;
  run.pending(ended, {});
  CHECK(line.finished());
  CHECK_EQ(graphql::signInQueueOf(told.outcome->errors)->place, std::int64_t{40});
}

void testTheLineDrivesARealSignInTheTicketReachesTheRequest() {
  Rig rig;
  rig.http->script.push_back({200, busyReply(queueOf(kTicket, 7, 900), R"("retryAfterMs":800)")});
  rig.http->script.push_back({200, tokenReply("exchangeManagedPlayerAssertion", 'w')});
  FakeClock clock;
  Told told;
  domains::SignInLineOptions options;
  options.clock = &clock;
  options.onPlace = [&](const domains::SignInLinePlace& p) { told.places.push_back(p); };
  domains::SignInLine line(
      [&](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
        rig.portal.exchangeManagedPlayerAssertionAsync("7", "h.p.s", attempt.queueTicket, std::move(done), attempt.options);
      },
      told.done(), options);
  const auto waits = runToTheEnd(line, clock, told);
  CHECK(waits == (std::vector<std::int64_t>{800}));
  CHECK_EQ(told.token.token, std::string(64, 'w'));
  CHECK_EQ(rig.auth->token(), std::string(64, 'w'));
  CHECK_EQ(rig.variables(0).dump(), std::string(R"({"input":{"appId":"7","assertion":"h.p.s"}})"));
  CHECK_EQ(rig.variables(1)["input"]["queueTicket"].asString(), kTicket);
}

void testCancellingViaOptionsCancelOrAfterEnqueueNeverOverwritesAuthState() {
  // 1. CancelToken::linked propagates parent -> child without cancelling parent when child cancels.
  {
    graphql::CancelToken parent;
    graphql::CancelToken child = graphql::CancelToken::linked(parent);
    graphql::CancelToken grandchild = graphql::CancelToken::linked(child);
    CHECK(!parent.cancelled() && !child.cancelled() && !grandchild.cancelled());
    grandchild.cancel();
    CHECK(!parent.cancelled() && !child.cancelled() && grandchild.cancelled());
    graphql::CancelToken sibling = graphql::CancelToken::linked(parent);
    parent.cancel();
    CHECK(parent.cancelled() && child.cancelled() && sibling.cancelled());
  }

  class HoldingAsyncHttp final : public graphql::IAsyncHttpTransport {
   public:
    std::vector<graphql::HttpRequest> requests;
    std::function<void(graphql::HttpOutcome)> pending;
    void sendAsync(const graphql::HttpRequest& request,
                   std::function<void(graphql::HttpOutcome)> cb) override {
      requests.push_back(request);
      pending = std::move(cb);
    }
    void deliverOk(const std::string& body) {
      auto cb = std::move(pending);
      graphql::HttpOutcome out;
      out.response = {200, body};
      cb(std::move(out));
    }
  };

  auto makeAsyncRig = []() {
    struct AsyncRig {
      std::shared_ptr<ScriptedHttp> sync = std::make_shared<ScriptedHttp>();
      std::shared_ptr<HoldingAsyncHttp> asyncHttp = std::make_shared<HoldingAsyncHttp>();
      std::shared_ptr<graphql::Dispatcher> dispatcher = std::make_shared<graphql::Dispatcher>();
      std::shared_ptr<graphql::AuthState> auth = std::make_shared<graphql::AuthState>();
      std::shared_ptr<graphql::GraphQLClient> gql = std::make_shared<graphql::GraphQLClient>(
          graphql::GraphQLClientConfig{"http://test/graphql", 1000}, sync, auth);
      domains::PortalAPI portal{gql, auth, core::unavailableCrypto()};
      AsyncRig() {
        gql->setAsyncTransport(asyncHttp);
        gql->setDispatcher(dispatcher);
        auth->setToken("existing-session-token");
      }
    };
    return AsyncRig{};
  };

  // 2. Cancelling options.cancel while exchangeManagedPlayerAssertionAsync is in flight
  //    immediately cancels the attempt token and draining poll() BEFORE tick() never
  //    overwrites AuthState.
  {
    auto rig = makeAsyncRig();
    FakeClock clock;
    Told told;
    graphql::CancelToken cancel;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.cancel = cancel;
    domains::SignInLine line(
        [&](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
          rig.portal.exchangeManagedPlayerAssertionAsync(
              "7", "h.p.s", attempt.queueTicket, std::move(done), attempt.options);
        },
        told.done(), options);
    line.start();
    CHECK_EQ(rig.asyncHttp->requests.size(), std::size_t{1});
    CHECK(rig.asyncHttp->requests[0].cancel.has_value());
    CHECK(!rig.asyncHttp->requests[0].cancel->cancelled());
    cancel.cancel();
    // Propagated synchronously before tick().
    CHECK(rig.asyncHttp->requests[0].cancel->cancelled());
    rig.asyncHttp->deliverOk(tokenReply("exchangeManagedPlayerAssertion", 'z'));
    // Drain completions BEFORE line.tick().
    rig.dispatcher->drain();
    CHECK_EQ(rig.auth->token(), std::string("existing-session-token"));
    CHECK(line.finished());
    CHECK(told.outcome.has_value() && told.outcome->status.code == Errc::Cancelled);
  }

  // 3. Same sequence for signInWithMinecraftAsync.
  {
    auto rig = makeAsyncRig();
    FakeClock clock;
    Told told;
    graphql::CancelToken cancel;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.cancel = cancel;
    domains::SignInLine line(
        [&](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
          domains::MinecraftSignInParams params;
          params.appId = "7";
          params.username = "alex";
          params.serverId = kServerId;
          params.queueTicket = attempt.queueTicket;
          rig.portal.signInWithMinecraftAsync(params, std::move(done), attempt.options);
        },
        told.done(), options);
    line.start();
    CHECK_EQ(rig.asyncHttp->requests.size(), std::size_t{1});
    CHECK(rig.asyncHttp->requests[0].cancel.has_value());
    cancel.cancel();
    CHECK(rig.asyncHttp->requests[0].cancel->cancelled());
    rig.asyncHttp->deliverOk(tokenReply("signInWithMinecraft", 'm'));
    rig.dispatcher->drain();
    CHECK_EQ(rig.auth->token(), std::string("existing-session-token"));
    CHECK(line.finished());
    CHECK(told.outcome.has_value() && told.outcome->status.code == Errc::Cancelled);
  }

  // 4. Completion already enqueued onto Dispatcher BEFORE options.cancel.cancel() runs,
  //    then drained: PortalAPI::signInAsync re-checks cancellation before calling setToken().
  {
    auto rig = makeAsyncRig();
    FakeClock clock;
    Told told;
    graphql::CancelToken cancel;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.cancel = cancel;
    domains::SignInLine line(
        [&](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
          rig.portal.exchangeManagedPlayerAssertionAsync(
              "7", "h.p.s", attempt.queueTicket, std::move(done), attempt.options);
        },
        told.done(), options);
    line.start();
    // Transport finishes while not yet cancelled -> completion is posted to Dispatcher.
    rig.asyncHttp->deliverOk(tokenReply("exchangeManagedPlayerAssertion", 'q'));
    // Caller cancels before Dispatcher::drain() runs.
    cancel.cancel();
    rig.dispatcher->drain();
    CHECK_EQ(rig.auth->token(), std::string("existing-session-token"));
    CHECK(line.finished());
    CHECK(told.outcome.has_value() && told.outcome->status.code == Errc::Cancelled);
  }

  // 5. Same queued-completion race with line.cancel() and with ~SignInLine() destruction.
  {
    auto rig = makeAsyncRig();
    FakeClock clock;
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    domains::SignInLine line(
        [&](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
          rig.portal.exchangeManagedPlayerAssertionAsync(
              "7", "h.p.s", attempt.queueTicket, std::move(done), attempt.options);
        },
        told.done(), options);
    line.start();
    rig.asyncHttp->deliverOk(tokenReply("exchangeManagedPlayerAssertion", 'r'));
    line.cancel();
    rig.dispatcher->drain();
    CHECK_EQ(rig.auth->token(), std::string("existing-session-token"));
    CHECK(told.outcome.has_value() && told.outcome->status.code == Errc::Cancelled);
  }
  {
    auto rig = makeAsyncRig();
    FakeClock clock;
    Told told;
    domains::SignInLineOptions options;
    options.clock = &clock;
    {
      domains::SignInLine line(
          [&](const domains::SignInLineTry& attempt, domains::SignInLine::Done done) {
            rig.portal.exchangeManagedPlayerAssertionAsync(
                "7", "h.p.s", attempt.queueTicket, std::move(done), attempt.options);
          },
          told.done(), options);
      line.start();
      rig.asyncHttp->deliverOk(tokenReply("exchangeManagedPlayerAssertion", 'd'));
    }
    rig.dispatcher->drain();
    CHECK_EQ(rig.auth->token(), std::string("existing-session-token"));
    CHECK(!told.outcome.has_value());
  }
}

// ----- the blocking form -------------------------------------------------------------------

void testTheBlockingFormWaitsAndThrowsAsTheLineDoes() {
  {
    Rig rig;
    rig.http->script.push_back({200, busyReply(queueOf("ckq1.first.s", 5, 900), R"("retryAfterMs":1)")});
    rig.http->script.push_back({200, busyReply("", "")});
    rig.http->script.push_back({200, tokenReply("exchangeManagedPlayerAssertion", 'b')});
    std::vector<std::int64_t> sleeps;
    std::vector<domains::SignInLinePlace> places;
    FakeClock clock;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.onPlace = [&](const domains::SignInLinePlace& p) { places.push_back(p); };
    domains::SignInLineSeams seams;
    seams.random = [] { return 0.0; };
    seams.sleep = [&](std::int64_t ms) {
      sleeps.push_back(ms);
      clock.at += ms;
    };
    std::vector<std::string> tickets;
    const auto token = domains::waitInSignInLine(
        [&](const domains::SignInLineTry& attempt) {
          tickets.push_back(attempt.queueTicket);
          return rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", attempt.queueTicket, attempt.options);
        },
        options, seams);
    CHECK_EQ(token.token, std::string(64, 'b'));
    CHECK(sleeps == (std::vector<std::int64_t>{200, 1000}));
    CHECK(tickets == (std::vector<std::string>{"", "ckq1.first.s", "ckq1.first.s"}));
    CHECK_EQ(places.size(), std::size_t{2});
    CHECK(places[0].place == std::optional<std::int64_t>(5) && !places[1].place.has_value());
  }
  {
    // Any other refusal is thrown as it is, at once.
    Rig rig;
    rig.http->script.push_back({200, refusalReply("ASSERTION_REJECTED", R"(,"reason":"expired")")});
    int tries = 0;
    bool threw = false;
    try {
      domains::waitInSignInLine([&](const domains::SignInLineTry& attempt) {
        tries += 1;
        return rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", attempt.queueTicket, attempt.options);
      });
    } catch (const graphql::CrowdyGraphQLError& error) {
      threw = graphql::assertionRejectedOf(error.errors())->reason == "expired";
    }
    CHECK(threw);
    CHECK_EQ(tries, 1);
  }
  {
    // At maxWaitMs the last busy refusal is thrown again, with its place.
    Rig rig;
    rig.http->script.push_back({200, busyReply(queueOf(kTicket, 700, 40000), R"("retryAfterMs":30000)")});
    FakeClock clock;
    domains::SignInLineOptions options;
    options.clock = &clock;
    options.maxWaitMs = 45'000;
    domains::SignInLineSeams seams;
    std::vector<std::int64_t> sleeps;
    seams.sleep = [&](std::int64_t ms) {
      sleeps.push_back(ms);
      clock.at += ms;
    };
    bool threw = false;
    try {
      domains::waitInSignInLine([&](const domains::SignInLineTry& attempt) {
        return rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", attempt.queueTicket, attempt.options);
      }, options, seams);
    } catch (const graphql::CrowdyGraphQLError& error) {
      threw = graphql::signInQueueOf(error.errors())->place == 700;
    }
    CHECK(threw);
    CHECK(sleeps == (std::vector<std::int64_t>{30000}));
  }
  {
    // A cancel during onPlace ends it with CrowdyCancelledError and no wait.
    Rig rig;
    rig.http->script.push_back({200, busyReply(queueOf(kTicket, 3, 900), R"("retryAfterMs":800)")});
    graphql::CancelToken cancel;
    domains::SignInLineOptions options;
    options.cancel = cancel;
    options.onPlace = [&](const domains::SignInLinePlace&) { cancel.cancel(); };
    domains::SignInLineSeams seams;
    int slept = 0;
    seams.sleep = [&](std::int64_t) { slept += 1; };
    bool threw = false;
    try {
      domains::waitInSignInLine([&](const domains::SignInLineTry& attempt) {
        CHECK(attempt.options.cancel.has_value());
        return rig.portal.exchangeManagedPlayerAssertion("7", "h.p.s", attempt.queueTicket, attempt.options);
      }, options, seams);
    } catch (const graphql::CrowdyCancelledError&) {
      threw = true;
    }
    CHECK(threw);
    CHECK_EQ(slept, 0);
  }
}

}  // namespace

int main() {
  testTheReaderReadsThePlaceTheWaitTheTicketAndWhenToTryAgain();
  testTheLineIsAShortUpperCaseWordOrNothing();
  testAMinecraftRefusalReadsTheReasonAsTheLineAndWhetherTheServerIdIsStillGood();
  testTheReaderAnswersNothingForABusyAnswerWithNoPlaceAndForEveryOtherError();
  testATicketIsOneToFiveHundredAndTwelveCharactersByOneCheck();
  testASignInWithoutATicketSendsWhatTheLastReleaseSent();
  testASignInWithATicketSendsItAsQueueTicket();
  testARefusedSignInStoresNoTokenAndItsErrorReadsAsAPlace();
  testAnApiWithoutQueueTicketIsAskedOnceMoreWithoutItAndItsRefusalIsDropped();
  testOnlyThatRefusalIsSentAgain();
  testSignInQueueAsksInOrderAndAnswersOnePlaceForEachTicket();
  testSignInQueueAnswersAnEntryThatIsNoTicketAsExpiredAndSendsOnlyTheRest();
  testSignInQueueTakesAThousandTicketsAndRefusesOneMoreBeforeAnyRequest();
  testSignInQueueRefusesAnAnswerThatIsNotOnePlaceForEachTicketSent();
  testTheLineReturnsTheFirstAnswerWithoutWaitingWhenNobodyIsAhead();
  testTheLineWaitsWhatThePlatformAskedAndSendsEachRefusalsTicketWithTheNextTry();
  testNoAnswerMakesTheLineWaitUnder200MsOrOver30Seconds();
  testTheWaitAfterAnAnswerThatNamedNoneIsSpreadOverOneSecondToElevenHundredMs();
  testTheLineKeepsTheTicketThroughABusyAnswerWithNoPlaceAndPassesNewChallengeOn();
  testTheLineTellsAnyOtherRefusalAtOnceAsItIs();
  testTheLineStopsWhenTheNextWaitWouldPassMaxWaitMsWithTheLastRefusal();
  testACancelEndsTheWaitAndATryInFlight();
  testWhenMaxWaitMsPassesDuringATryTheTryIsEndedAndTheLastBusyRefusalIsTold();
  testTheLineDrivesARealSignInTheTicketReachesTheRequest();
  testCancellingViaOptionsCancelOrAfterEnqueueNeverOverwritesAuthState();
  testTheBlockingFormWaitsAndThrowsAsTheLineDoes();
  std::printf("sign_in_line_test passed\n");
  return 0;
}
