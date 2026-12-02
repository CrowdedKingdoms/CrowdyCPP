// The player pass on the Application API's side (0.97.0, Application API v2.96.0,
// cks-minecraft-mod MC-35): portal().playerPass(), exec().callAsPolicy() and
// setCallAsPolicy(), and AppTokenResponse::playerPass.
//
// A pass is the Application API's signed statement that a player is signed in to an app. A
// game server shows it on its hub connection (ExecConnection::vouch, exec_test), and an app
// that requires a pass then accepts the hub calls the server makes for that player.
//
// The three documents are written in the headers until the published schema this SDK
// generates from carries Application API v2.96.0. The calls that answer an app token do NOT
// select `playerPass` in this release: an Application API before v2.96.0 refuses a
// selection it does not know, which would fail every sign-in and refresh there.
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "crowdy/domains/exec.hpp"
#include "crowdy/domains/portal.hpp"
#include "crowdy/domains/types.hpp"
#include "crowdy/graphql/errors.hpp"
#include "crowdy/graphql/graphql_client.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

namespace {

const std::string kAppToken(64, 'a');

class RecordingHttp final : public graphql::IHttpTransport {
 public:
  std::vector<graphql::HttpRequest> requests;
  /// One reply for each request, in order; the last repeats.
  std::vector<std::string> replies = {R"({"data":{"ok":true}})"};
  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    requests.push_back(request);
    const std::size_t index = requests.size() - 1;
    return {200, replies[index < replies.size() ? index : replies.size() - 1]};
  }
};

struct Rig {
  std::shared_ptr<RecordingHttp> http = std::make_shared<RecordingHttp>();
  std::shared_ptr<graphql::AuthState> auth = std::make_shared<graphql::AuthState>();
  std::shared_ptr<graphql::GraphQLClient> gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http, auth);
  domains::PortalAPI portal{gql, auth, core::unavailableCrypto()};
  domains::ExecAPI exec{gql, nullptr};
};

graphql::Json bodyOf(const graphql::HttpRequest& request) { return graphql::Json::parse(request.body); }

std::string bearerOf(const graphql::HttpRequest& request) {
  for (const auto& [name, value] : request.headers) {
    if (name == "Authorization") return value;
  }
  return {};
}

const char* const kTokenAnswer =
    R"("token":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","gameTokenId":"7","userId":"42","appId":"91497510948352","expiresAt":"2099-01-01T00:00:00.000Z","applicationApiUrl":"https://ck-va-1.game.invalid","applicationApiWsUrl":null,"discoveryUrl":"https://ck.game.invalid","launchUrl":null,"runtimeGate":null)";

void testTheHeaderDocuments() {
  // The documents as they are sent, until operations/ carries them. A selection is what an
  // Application API refuses when it does not know a field, so each is held to the letter.
  CHECK_EQ(domains::PortalAPI::kPlayerPassDocument,
           std::string_view("query PlayerPass {\n  playerPass {\n    pass\n    expiresAt\n  }\n}"));
  CHECK_EQ(domains::ExecAPI::kExecCallAsPolicyDocument,
           std::string_view("query ExecCallAsPolicy($appId: BigInt!) {\n  execCallAsPolicy(appId: $appId) {\n"
                            "    appId\n    requiresPass\n  }\n}"));
  CHECK_EQ(domains::ExecAPI::kSetExecCallAsPolicyDocument,
           std::string_view("mutation SetExecCallAsPolicy($input: SetExecCallAsPolicyInput!) {\n"
                            "  setExecCallAsPolicy(input: $input) {\n    appId\n    requiresPass\n  }\n}"));
}

void testPlayerPassAsksWithThePlayersToken() {
  Rig rig;
  rig.auth->setToken(kAppToken);
  rig.http->replies = {
      R"({"data":{"playerPass":{"pass":"aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl","expiresAt":"2026-12-02T06:40:00.000Z"}}})"};
  const domains::PlayerPass pass = rig.portal.playerPass();
  CHECK_EQ(pass.pass, std::string("aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl"));
  CHECK_EQ(pass.expiresAt, std::string("2026-12-02T06:40:00.000Z"));
  CHECK_EQ(rig.http->requests.size(), std::size_t{1});
  const graphql::Json body = bodyOf(rig.http->requests.at(0));
  CHECK_EQ(body["query"].asString(), std::string(domains::PortalAPI::kPlayerPassDocument));
  CHECK_EQ(body["operationName"].asString(), std::string("PlayerPass"));
  // No argument: the pass is for the token the request carries, and nobody else's.
  CHECK(!body["variables"].isObject() || body["variables"].size() == 0);
  CHECK_EQ(bearerOf(rig.http->requests.at(0)), "Bearer " + kAppToken);
  // The pass is not installed anywhere: the client's token is what it was.
  CHECK_EQ(rig.auth->token(), kAppToken);

  // The async twin, and a refusal read from the outcome: an org token cannot ask for a pass.
  bool delivered = false;
  rig.portal.playerPassAsync([&](graphql::GraphQLOutcome out, domains::PlayerPass answer) {
    delivered = true;
    CHECK(out.ok());
    CHECK_EQ(answer.pass, std::string("aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl"));
  });
  CHECK(delivered);
  rig.http->replies = {
      R"({"errors":[{"message":"An org token cannot call this.","extensions":{"code":"ORG_TOKEN_NOT_ALLOWED"}}]})"};
  bool refused = false;
  rig.portal.playerPassAsync([&](graphql::GraphQLOutcome out, domains::PlayerPass answer) {
    refused = !out.ok() && out.kind == graphql::GraphQLErrorKind::GraphQL &&
              out.errors.front().code == "ORG_TOKEN_NOT_ALLOWED" && answer.pass.empty();
  });
  CHECK(refused);
#ifndef CROWDY_NO_EXCEPTIONS
  rig.http->replies = {
      R"({"errors":[{"message":"Send the player's app token.","extensions":{"code":"APP_TOKEN_REQUIRED"}}]})"};
  bool threw = false;
  try {
    (void)rig.portal.playerPass();
  } catch (const graphql::CrowdyGraphQLError& error) {
    threw = !error.errors().empty() && error.errors().front().code == "APP_TOKEN_REQUIRED";
  }
  CHECK(threw);
#endif
}

void testTheTokenAnswersDoNotSelectThePassYet() {
  // An Application API before v2.96.0 refuses a selection it does not know. Production ran
  // v2.95.1 when this was written, so selecting `playerPass` in a token answer would have
  // failed every mint and refresh there. A server gets its pass from playerPass().
  Rig rig;
  rig.auth->setToken(kAppToken);
  rig.http->replies = {std::string(R"({"data":{"mintAppToken":{)") + kTokenAnswer + "}}}",
                       std::string(R"({"data":{"refreshAppToken":{)") + kTokenAnswer + "}}}"};
  const domains::AppTokenResponse minted = rig.portal.mintAppToken("91497510948352");
  CHECK_EQ(minted.userId, std::string("42"));
  CHECK(!minted.playerPass.has_value());
  const domains::AppTokenResponse refreshed = rig.portal.refresh(false);
  CHECK(!refreshed.playerPass.has_value());
  CHECK_EQ(rig.http->requests.size(), std::size_t{2});
  for (const graphql::HttpRequest& request : rig.http->requests) {
    CHECK(bodyOf(request)["query"].asString().find("playerPass") == std::string::npos);
  }
  CHECK(std::string(domains::kRefreshWithoutServer).find("playerPass") == std::string::npos);
  CHECK(std::string(domains::kRefreshWithServer).find("playerPass") == std::string::npos);

  // The field is read when an answer carries it, and null is null (a tier with no hubs).
  const domains::AppTokenResponse with = domains::AppTokenResponse::fromJson(
      graphql::Json::parse(std::string("{") + kTokenAnswer + R"(,"playerPass":"aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl"})"));
  CHECK(with.playerPass.has_value());
  CHECK_EQ(with.playerPass.valueOrEmpty(), std::string("aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl"));
  const domains::AppTokenResponse none = domains::AppTokenResponse::fromJson(
      graphql::Json::parse(std::string("{") + kTokenAnswer + R"(,"playerPass":null})"));
  CHECK(!none.playerPass.has_value());
}

void testTheCallAsPolicy() {
  Rig rig;
  rig.auth->setToken("a-persons-session");
  rig.http->replies = {R"({"data":{"execCallAsPolicy":{"appId":"9007199254740993","requiresPass":false}}})",
                       R"({"data":{"setExecCallAsPolicy":{"appId":"9007199254740993","requiresPass":true}}})"};
  const graphql::Json policy = rig.exec.callAsPolicy("9007199254740993");
  // The app id is a BigInt: a decimal string in and out.
  CHECK_EQ(policy["appId"].asString(), std::string("9007199254740993"));
  CHECK(!policy["requiresPass"].asBool());
  graphql::Json body = bodyOf(rig.http->requests.at(0));
  CHECK_EQ(body["query"].asString(), std::string(domains::ExecAPI::kExecCallAsPolicyDocument));
  CHECK_EQ(body["operationName"].asString(), std::string("ExecCallAsPolicy"));
  CHECK_EQ(body["variables"]["appId"].asString(), std::string("9007199254740993"));

  const graphql::Json set = rig.exec.setCallAsPolicy("9007199254740993", true);
  CHECK(set["requiresPass"].asBool());
  body = bodyOf(rig.http->requests.at(1));
  CHECK_EQ(body["query"].asString(), std::string(domains::ExecAPI::kSetExecCallAsPolicyDocument));
  CHECK_EQ(body["operationName"].asString(), std::string("SetExecCallAsPolicy"));
  CHECK_EQ(body["variables"]["input"]["appId"].asString(), std::string("9007199254740993"));
  CHECK(body["variables"]["input"]["requiresPass"].isBool());
  CHECK(body["variables"]["input"]["requiresPass"].asBool());
  CHECK_EQ(body["variables"]["input"].size(), std::size_t{2});

  // Off is sent as false, never left out, and the async twins send the same.
  rig.http->replies = {R"({"data":{"setExecCallAsPolicy":{"appId":"7","requiresPass":false}}})"};
  bool off = false;
  rig.exec.setCallAsPolicyAsync("7", false, [&](graphql::GraphQLOutcome out) {
    off = out.ok() && out.data["requiresPass"].isBool() && !out.data["requiresPass"].asBool();
  });
  CHECK(off);
  body = bodyOf(rig.http->requests.back());
  CHECK(body["variables"]["input"]["requiresPass"].isBool());
  CHECK(!body["variables"]["input"]["requiresPass"].asBool());
  rig.http->replies = {R"({"data":{"execCallAsPolicy":{"appId":"7","requiresPass":true}}})"};
  bool read = false;
  rig.exec.callAsPolicyAsync("7", [&](graphql::GraphQLOutcome out) {
    read = out.ok() && out.data["requiresPass"].asBool();
  });
  CHECK(read);

  // Where the hub servers do not check passes yet, turning it on is refused and says so.
  rig.http->replies = {
      R"({"errors":[{"message":"The hub servers on this tier do not check player passes yet, so a pass cannot be required here. Nothing was changed.","extensions":{"code":"FEATURE_DISABLED"}}]})"};
  bool disabled = false;
  rig.exec.setCallAsPolicyAsync("7", true, [&](graphql::GraphQLOutcome out) {
    disabled = !out.ok() && out.errors.front().code == "FEATURE_DISABLED";
  });
  CHECK(disabled);
}

}  // namespace

int main() {
  testTheHeaderDocuments();
  testPlayerPassAsksWithThePlayersToken();
  testTheTokenAnswersDoNotSelectThePassYet();
  testTheCallAsPolicy();
  std::puts("player_pass_test OK");
  return 0;
}
