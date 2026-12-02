// The player pass on the Application API's side (0.97.0, Application API v2.96.0,
// cks-minecraft-mod MC-35): portal().playerPass(), exec().callAsPolicy() and
// setCallAsPolicy(), and AppTokenResponse::playerPass.
//
// A pass is the Application API's signed statement that a player is signed in to an app. A
// game server shows it on its hub connection (ExecConnection::vouch, exec_test), and an app
// that requires a pass then accepts the hub calls the server makes for that player.
//
// Since 0.97.1 (CrowdyJS 18.43.0) every call that answers an app token selects `playerPass`,
// so those calls need Application API v2.96.0, and the three documents 0.97.0 wrote in its
// headers are generated from operations/. Each is byte for byte what 0.97.0 sent.
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <vector>

#include "crowdy/domains/exec.hpp"
#include "crowdy/domains/portal.hpp"
#include "crowdy/domains/types.hpp"
#include "crowdy/generated/operations.hpp"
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

void testTheDocumentsAreTheGeneratedOnes() {
  // Under the names 0.97.0 gave them, they are the generated constants now...
  CHECK_EQ(domains::PortalAPI::kPlayerPassDocument, gen::portal::kPlayerPassDocument);
  CHECK_EQ(domains::ExecAPI::kExecCallAsPolicyDocument, gen::exec::kExecCallAsPolicyIsolatedDocument);
  CHECK_EQ(domains::ExecAPI::kSetExecCallAsPolicyDocument, gen::exec::kSetExecCallAsPolicyIsolatedDocument);
  // ...and to the letter what 0.97.0 sent, so nothing changed on the wire when they moved.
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
  // A session token is refused APP_TOKEN_REQUIRED, read with graphql::appTokenRequiredOf
  // (0.97.1, CrowdyJS's appTokenRequiredOf). The org token's refusal is not that one.
  rig.http->replies = {
      R"({"errors":[{"message":"Send the player's app token.","extensions":{"code":"APP_TOKEN_REQUIRED"}}]})"};
  bool wrongToken = false;
  rig.portal.playerPassAsync([&](graphql::GraphQLOutcome out, domains::PlayerPass) {
    wrongToken = !out.ok() && graphql::appTokenRequiredOf(out.errors);
  });
  CHECK(wrongToken);
  CHECK_EQ(graphql::kAppTokenRequiredCode, std::string_view("APP_TOKEN_REQUIRED"));
  graphql::GraphQLErrorDetail other;
  other.code = "ORG_TOKEN_NOT_ALLOWED";
  CHECK(!graphql::appTokenRequiredOf({other}));
  CHECK(!graphql::appTokenRequiredOf({}));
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

void testEveryTokenAnswerCarriesThePass() {
  // 0.97.1, as CrowdyJS 18.43.0: every call that answers an app token selects `playerPass`,
  // between `launchUrl` and `runtimeGate`, and AppTokenResponse::playerPass is filled. So
  // those calls need Application API v2.96.0 from 0.97.1 on: an earlier one refuses the
  // selection. 0.97.0 did not select it.
  const std::string pass = "aGVhZGVy.Y2xhaW1z.c2lnbmF0dXJl";
  const std::string answer = std::string(kTokenAnswer) + R"(,"playerPass":")" + pass + "\"";
  const auto reply = [&](const char* root, const std::string& fields) {
    return std::string(R"({"data":{")") + root + R"(":{)" + fields + "}}}";
  };
  const auto selects = [](const graphql::HttpRequest& request) {
    const std::string query = bodyOf(request)["query"].asString();
    // Once, and where CrowdyJS's APP_TOKEN_FIELDS has it (the generated Minecraft
    // document writes one field to a line).
    const std::size_t at = query.find("playerPass");
    if (at == std::string::npos || query.find("playerPass", at + 1) != std::string::npos) return false;
    const std::size_t launch = query.find("launchUrl");
    const std::size_t gate = query.find("runtimeGate");
    return launch != std::string::npos && gate != std::string::npos && launch < at && at < gate;
  };

  Rig rig;
  rig.auth->setToken(kAppToken);
  rig.http->replies = {reply("mintAppToken", answer),
                       reply("exchangePortalCode", answer),
                       reply("refreshAppToken", answer),
                       reply("refreshAppToken",
                             answer + R"(,"authorizedServer":{"ip4":"127.0.0.1","clientPort":39001})"),
                       reply("exchangeManagedPlayerAssertion", answer),
                       reply("signInWithMinecraft", answer)};
  std::vector<domains::AppTokenResponse> answers;
  answers.push_back(rig.portal.mintAppToken("91497510948352"));
  answers.push_back(rig.portal.exchangeCode("the-code", "the-verifier"));
  answers.push_back(rig.portal.refresh(false));
  answers.push_back(rig.portal.refresh("127.0.0.1", 39001, false));
  answers.push_back(rig.portal.exchangeManagedPlayerAssertion("91497510948352", "an-assertion"));
  domains::MinecraftSignInParams minecraft;
  minecraft.appId = "91497510948352";
  minecraft.username = "Steve";
  minecraft.serverId = "0123456789abcdef";
  answers.push_back(rig.portal.signInWithMinecraft(minecraft));
  CHECK_EQ(rig.http->requests.size(), std::size_t{6});
  for (std::size_t i = 0; i < answers.size(); ++i) {
    if (!answers[i].playerPass.has_value() || answers[i].playerPass.valueOrEmpty() != pass ||
        !selects(rig.http->requests.at(i))) {
      std::fprintf(stderr, "token answer %zu does not carry the pass: %s\n", i,
                   bodyOf(rig.http->requests.at(i))["query"].asString().c_str());
      std::exit(1);
    }
    CHECK_EQ(answers[i].userId, std::string("42"));
  }
  CHECK(answers.at(3).hasAuthorizedServer());

  // The async twins send the same selections.
  rig.http->replies = {reply("mintAppToken", answer), reply("exchangePortalCode", answer),
                       reply("refreshAppToken", answer), reply("exchangeManagedPlayerAssertion", answer),
                       reply("signInWithMinecraft", answer)};
  const std::size_t before = rig.http->requests.size();
  int filled = 0;
  const auto count = [&](graphql::GraphQLOutcome out, domains::AppTokenResponse token) {
    if (out.ok() && token.playerPass.valueOrEmpty() == pass) ++filled;
  };
  rig.portal.mintAppTokenAsync("91497510948352", count);
  rig.portal.exchangeCodeAsync("the-code", "the-verifier", count);
  rig.portal.refreshAsync(count, false);
  rig.portal.exchangeManagedPlayerAssertionAsync("91497510948352", "an-assertion", count);
  rig.portal.signInWithMinecraftAsync(minecraft, count);
  CHECK_EQ(filled, 5);
  CHECK_EQ(rig.http->requests.size(), before + 5);
  for (std::size_t i = before; i < rig.http->requests.size(); ++i) CHECK(selects(rig.http->requests.at(i)));
  CHECK(std::string(domains::kRefreshWithoutServer).find("launchUrl playerPass runtimeGate") != std::string::npos);
  CHECK(std::string(domains::kRefreshWithServer).find("launchUrl playerPass runtimeGate") != std::string::npos);
  CHECK(domains::PortalAPI::kAppTokenFields.find("launchUrl playerPass runtimeGate") != std::string_view::npos);

  // Null is null (a tier where hubs are not set up), and so is an answer without the field.
  const domains::AppTokenResponse none = domains::AppTokenResponse::fromJson(
      graphql::Json::parse(std::string("{") + kTokenAnswer + R"(,"playerPass":null})"));
  CHECK(!none.playerPass.has_value());
  const domains::AppTokenResponse absent =
      domains::AppTokenResponse::fromJson(graphql::Json::parse(std::string("{") + kTokenAnswer + "}"));
  CHECK(!absent.playerPass.has_value());
  // A pass is a string a hub server can read. Anything else is no pass, so has_value()
  // never says there is one that cannot be shown.
  for (const char* notAPass : {"1", "{}", "[]", "true", R"("")"}) {
    const domains::AppTokenResponse odd = domains::AppTokenResponse::fromJson(
        graphql::Json::parse(std::string("{") + kTokenAnswer + R"(,"playerPass":)" + notAPass + "}"));
    CHECK(!odd.playerPass.has_value());
  }
  const std::string longest(domains::kExecPlayerPassMaxBytes, 'p');
  CHECK(domains::AppTokenResponse::fromJson(
            graphql::Json::parse(std::string("{") + kTokenAnswer + R"(,"playerPass":")" + longest + R"("})"))
            .playerPass.has_value());
  CHECK(!domains::AppTokenResponse::fromJson(
             graphql::Json::parse(std::string("{") + kTokenAnswer + R"(,"playerPass":")" + longest + R"(p"})"))
             .playerPass.has_value());
  CHECK(domains::PlayerPass::fromJson(graphql::Json::parse(R"({"pass":7,"expiresAt":7})")).pass.empty());
  CHECK(domains::PlayerPass::fromJson(graphql::Json::parse(R"({"pass":7,"expiresAt":7})")).expiresAt.empty());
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
  testTheDocumentsAreTheGeneratedOnes();
  testPlayerPassAsksWithThePlayersToken();
  testEveryTokenAnswerCarriesThePass();
  testTheCallAsPolicy();
  std::puts("player_pass_test OK");
  return 0;
}
