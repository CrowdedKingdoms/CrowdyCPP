#include <string>
#include <vector>

#include <crowdy/crowdy.hpp>

// Linked against the INSTALLED package, so this is the only place that can catch
// a public header which is installed but not reachable from the umbrella.
// estate.hpp was exactly that: it shipped, it compiled standalone under CI's
// per-header sweep, and a consumer doing `#include <crowdy/crowdy.hpp>` still
// could not see isSameEstate.
int main() {
  const auto endpoint =
      crowdy::graphql::normalizeGraphQLWebSocketUrl(
          "https://api.example.test");
  if (!endpoint.ok() ||
      endpoint.value() != "wss://api.example.test/graphql") {
    return 1;
  }

  // The endpoint-mobility surface, reached through the umbrella only.
  if (!crowdy::graphql::isSameEstate("https://ck.prod.example.test",
                                     "https://ck-or.prod.example.test")) {
    return 1;
  }
  if (crowdy::graphql::isSameEstate("https://ck.prod.example.test",
                                    "https://elsewhere.invalid")) {
    return 1;
  }

  std::vector<crowdy::graphql::GraphQLErrorDetail> errors(1);
  errors[0].code = std::string(crowdy::graphql::kWrongDatacenterCode);
  errors[0].applicationApiUrl = "https://ck-or.prod.example.test";
  const auto move = crowdy::graphql::moveFromErrors(errors);
  if (!move || move->applicationApiUrl != "https://ck-or.prod.example.test") return 1;

  // A detail built with only the deprecated member still moves (until January 1, 2027).
  std::vector<crowdy::graphql::GraphQLErrorDetail> old(1);
  old[0].code = std::string(crowdy::graphql::kWrongDatacenterCode);
  old[0].gameApiUrl = "https://ck-va.prod.example.test";
  const auto oldMove = crowdy::graphql::moveFromErrors(old);
  if (!oldMove || oldMove->applicationApiUrl != "https://ck-va.prod.example.test") return 1;

  crowdy::graphql::RediscoverCoordinator coordinator;
  if (coordinator.hasCallback()) return 1;

  // 0.96.0: the addresses a client could not reach, the app of a client that only makes
  // requests, and what a re-discovery reports.
  crowdy::graphql::UnreachableAddresses unreachable;
  unreachable.remember("https://ck-va-2.prod.example.test/graphql", 0);
  if (!unreachable.contains("wss://ck-va-2.prod.example.test", 1)) return 1;
  if (crowdy::graphql::addressKey("https://CK-VA-2.prod.example.test:443/graphql") !=
      "ck-va-2.prod.example.test") {
    return 1;
  }
  // The one rule for an address a server names, and the rule for "no answer".
  if (!crowdy::graphql::mayFollow("https://ck.prod.example.test", "https://ck-va.prod.example.test")) return 1;
  if (crowdy::graphql::mayFollow("https://ck.prod.example.test", "http://ck-va.prod.example.test")) return 1;
  if (crowdy::graphql::mayFollow("https://1.2.3.4", "https://5.6.3.4")) return 1;
  if (!crowdy::graphql::whyNotFollow("https://ck.prod.example.test", "https://evil.test")) return 1;
  crowdy::graphql::GraphQLOutcome gateway;
  gateway.status = crowdy::Errc::Rejected;
  gateway.kind = crowdy::graphql::GraphQLErrorKind::Http;
  gateway.httpStatus = 503;
  if (!crowdy::graphql::gotNoAnswer(gateway)) return 1;
  crowdy::graphql::RequestOptions options;
  options.endpoint = "https://ck-va.prod.example.test/graphql";
  if (crowdy::domains::kAppTokenRefreshResendWaitsMs.size() != 2) return 1;

  // 18.42.0's additions: the switch, the open fleet sessions, and recorded voxel edits.
  if (!crowdy::ClientConfig{}.followRefreshAddress) return 1;
  if (crowdy::domains::kVoxelUpdatesDeleteMaxCalls != 40) return 1;
  const crowdy::domains::FleetSessionListing listing;
  const crowdy::domains::VoxelUpdatesDeletion deletion;
  if (listing.maxPlayers != 0 || deletion.complete || deletion.edits != "0") return 1;
  if (crowdy::graphql::kRediscoverProbeTimeoutMs != 10000) return 1;
  // 0.97.0, the player pass: the reply helpers, the pass and its bound, the token's field.
  const crowdy::domains::ExecReply wanted{crowdy::domains::ExecStatus::Denied, "PASS_REQUIRED: vouch first"};
  if (!wanted.passRequired() || wanted.passInvalid()) return 1;
  if (crowdy::domains::kExecPlayerPassMaxBytes != 2048) return 1;
  if (!crowdy::domains::PlayerPass{}.pass.empty()) return 1;
  if (crowdy::domains::AppTokenResponse{}.playerPass.has_value()) return 1;
  // 0.97.1: the token answers select the pass, and the refusal of a session token is read.
  if (crowdy::domains::PortalAPI::kAppTokenFields.find("launchUrl playerPass runtimeGate") == std::string_view::npos) return 1;
  if (crowdy::graphql::kAppTokenRequiredCode != "APP_TOKEN_REQUIRED" || crowdy::graphql::appTokenRequiredOf({})) return 1;
  if (crowdy::domains::PortalAPI::kPlayerPassDocument.find("playerPass") == std::string_view::npos) return 1;
  if (crowdy::domains::ExecAPI::kSetExecCallAsPolicyDocument.find("requiresPass") == std::string_view::npos) return 1;

  // The connection's own timeout, apart from the request's, and the one question a move asks.
  if (crowdy::ClientConfig{}.connectTimeoutMs != crowdy::graphql::kDefaultConnectTimeoutMs) return 1;
  if (crowdy::graphql::HttpRequest{}.connectTimeoutMs != 5000) return 1;
  if (crowdy::graphql::mayFollow("https://ck.example.com", "https://ck%2eexample.com")) return 1;
  if (!crowdy::graphql::whyNotMove("https://a.example.com", "https://b.example.com", "wss://c.other.tld")) return 1;

  crowdy::ClientConfig requestOnly;
  requestOnly.appId = "107209219611648";
  const crowdy::RediscoverResult none;
  if (none.moved || none.onSharedOrigin || none.nowhereElse || !none.endpoint.empty()) return 1;

  // 0.98.0, reached through the umbrella only: the version, the checked policy reader, the
  // fleet session's two requests, the player read's selection and the refusal reader.
  if (crowdy::kVersion != std::string_view(CROWDYCPP_VERSION) || crowdy::kVersionMinor != 101) return 1;
  // 0.99.0, through the umbrella: the sign-in line's reader, its bound and its polled helper.
  if (!crowdy::graphql::isQueueTicket("x") || crowdy::graphql::signInQueueOf({})) return 1;
  if (crowdy::domains::kSignInQueueMaxTickets != 1000 || crowdy::domains::kSignInLineMinWaitMs != 200) return 1;
  crowdy::domains::SignInLine line(
      [](const crowdy::domains::SignInLineTry&, crowdy::domains::SignInLine::Done done) { done({}, {}); },
      [](crowdy::graphql::GraphQLOutcome, crowdy::domains::AppTokenResponse) {});
  line.start();
  if (!line.finished()) return 1;
  if (crowdy::domains::ExecCallAsPolicy::of(crowdy::graphql::Json::parse(R"({"appId":"7"})"))) return 1;
  crowdy::replication::FleetConfig fleetConfig;
  if (!fleetConfig.namedRefusals || !fleetConfig.playerNotices) return 1;
  crowdy::replication::FleetPlayerChanged::What what;
  what.comm = true;
  const crowdy::domains::FleetPlayerReadSelection selection = what;
  if (!selection.comm || selection.groups) return 1;
  crowdy::domains::ExecReply held{crowdy::domains::ExecStatus::Unavailable, "START_FAILED: x"};
  if (!held.startFailed()) return 1;
  crowdy::graphql::GraphQLOutcome outcome;
  if (crowdy::graphql::refusedOnlyForUnknownField(outcome, "T", "f")) return 1;
  if (crowdy::graphql::kRedirectNotFollowed.empty()) return 1;
  (void)crowdy::graphql::curlWebSocketTransportBuilt();

  return 0;
}
