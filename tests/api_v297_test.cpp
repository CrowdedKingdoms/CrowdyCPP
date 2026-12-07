// What 0.98.0 carries of Application API v2.97.0 and ck-exec 0.28.0 (CrowdyJS 18.45.0):
// fleetSessions().playerChanges and readPlayer, RequestOptions::bearer, `completeThrough` on
// the stored-edits reads with its fallback, `newestCreatedAt`, the usage calls, the
// `execInstances` filter and fields, `execAppStatus.heldBack`, ExecReply::startFailed, and a
// voxel write refused PLATFORM_BUSY.
//
// The documents that select what v2.97.0 added are written in the headers while the
// published schema does not carry it (tests/parity/header-documents.test.mjs holds the list).
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "crowdy/domains/admin.hpp"
#include "crowdy/domains/exec.hpp"
#include "crowdy/domains/fleet_sessions.hpp"
#include "crowdy/domains/world_data.hpp"
#include "crowdy/graphql/errors.hpp"
#include "crowdy/graphql/graphql_client.hpp"
#include "crowdy/graphql/http.hpp"
#include "crowdy/graphql/schema_floor.hpp"
#include "crowdy/kit/protocol.hpp"
#include "crowdy/version.hpp"
#include "test_util.hpp"

using namespace crowdy;

namespace {

class RecordingHttp final : public graphql::IHttpTransport {
 public:
  std::vector<graphql::HttpRequest> requests;
  /// One reply for each request, in order; the last repeats.
  std::vector<std::pair<int, std::string>> replies = {{200, R"({"data":{"ok":true}})"}};
  graphql::HttpResponse send(const graphql::HttpRequest& request) override {
    requests.push_back(request);
    const std::size_t index = requests.size() - 1;
    const auto& reply = replies[index < replies.size() ? index : replies.size() - 1];
    return {reply.first, reply.second};
  }
};

struct Rig {
  std::shared_ptr<RecordingHttp> http = std::make_shared<RecordingHttp>();
  std::shared_ptr<graphql::AuthState> auth = std::make_shared<graphql::AuthState>();
  std::shared_ptr<graphql::GraphQLClient> gql = std::make_shared<graphql::GraphQLClient>(
      graphql::GraphQLClientConfig{"http://test/graphql", 1000}, http, auth);
  domains::VoxelsAPI voxels{gql};
  domains::ChunksAPI chunks{gql};
  domains::UsageAPI usage{gql};
  domains::FleetSessionsAPI fleet{gql};
  domains::ExecAPI exec{gql, nullptr};
};

graphql::Json bodyOf(const graphql::HttpRequest& request) { return graphql::Json::parse(request.body); }

std::string authorizationOf(const graphql::HttpRequest& request) {
  for (const auto& header : request.headers) {
    if (header.first == "Authorization") return header.second;
  }
  return {};
}

bool has(const std::string& text, std::string_view part) { return text.find(part) != std::string::npos; }
bool has(std::string_view text, std::string_view part) { return text.find(part) != std::string_view::npos; }

/// The refusal an Application API before v2.97.0 answers a document that selects
/// `completeThrough`.
std::string unknownField(std::string_view field, std::string_view type, std::string_view after = {}) {
  return std::string(R"({"errors":[{"message":"Cannot query field \")") + std::string(field) +
         R"(\" on type \")" + std::string(type) + R"(\".)" + std::string(after) +
         R"(","extensions":{"code":"GRAPHQL_VALIDATION_FAILED"}}]})";
}
const std::string kNoCompleteThrough = unknownField("completeThrough", "VoxelUpdatesByDistanceResponse");

graphql::JVal region() {
  graphql::JVal input;
  input["appId"] = "7";
  input["centerCoordinate"]["x"] = 0;
  input["centerCoordinate"]["y"] = 0;
  input["centerCoordinate"]["z"] = 0;
  input["maxDistance"] = 2;
  return input;
}

// ---- voxels: completeThrough and its fallback ----------------------------------------------

void testStoredEditsAskForCompleteThrough() {
  Rig rig;
  rig.http->replies = {{200, R"({"data":{"listVoxelUpdatesByDistance":{"chunks":[],"limit":100,"skip":0,)"
                             R"("completeThrough":"2026-12-02T10:00:00.000Z"}}})"},
                       {200, R"({"data":{"listVoxelUpdatesByDistance":{"chunks":[],"limit":100,"skip":0,)"
                             R"("completeThrough":null}}})"}};
  const graphql::Json page = rig.voxels.listByDistance(region());
  CHECK_EQ(rig.http->requests.size(), 1u);
  const graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK(has(body["query"].asString(), "completeThrough"));
  CHECK_EQ(body["query"].asString(), std::string(domains::VoxelsAPI::kListVoxelUpdatesByDistanceDocument));
  CHECK_EQ(body["variables"]["input"]["appId"].asString(), std::string("7"));
  CHECK(domains::VoxelsAPI::completeThroughOf(page).has_value());
  CHECK_EQ(*domains::VoxelsAPI::completeThroughOf(page), std::string("2026-12-02T10:00:00.000Z"));
  CHECK(rig.voxels.completeThroughServed());

  // A null answer (a read through the cell paging) is "no time", and so is an absent one.
  const graphql::Json none = rig.voxels.listByDistance(region());
  CHECK(!domains::VoxelsAPI::completeThroughOf(none).has_value());
  CHECK(none["completeThrough"].isNull());
  CHECK(!domains::VoxelsAPI::completeThroughOf(graphql::Json::parse(R"({"chunks":[]})")).has_value());
}

void testEachHeaderDocumentIsTheGeneratedOnePlusTheField() {
  // The fallback sends the same operation less the field: the two must differ by that one
  // field. Since 0.98.1 the document with the field is the generated one, and the fallback
  // is written in the header.
  const std::pair<std::string_view, std::string_view> pairs[] = {
      {domains::VoxelsAPI::kListVoxelUpdatesByDistanceDocument,
       domains::VoxelsAPI::kListVoxelUpdatesByDistanceFallbackDocument},
      {domains::VoxelsAPI::kListVoxelUpdatesByDistanceCellsDocument,
       domains::VoxelsAPI::kListVoxelUpdatesByDistanceCellsFallbackDocument},
      {domains::VoxelsAPI::kListVoxelUpdatesByDistanceCellsTimedDocument,
       domains::VoxelsAPI::kListVoxelUpdatesByDistanceCellsTimedFallbackDocument},
  };
  for (const auto& [with, without] : pairs) {
    std::string stripped(with);
    const std::size_t at = stripped.find("completeThrough");
    CHECK(at != std::string::npos);
    if (at == std::string::npos) continue;
    // The field's own line: back to the newline before it, forward over the name.
    const std::size_t line = stripped.rfind('\n', at);
    stripped.erase(line, at + std::string_view("completeThrough").size() - line);
    CHECK_EQ(stripped, std::string(without));
    CHECK(!has(without, "completeThrough"));
  }
}

void testFallsBackOnlyOnTheExactRefusal(int status) {
  Rig rig;
  rig.http->replies = {{status, kNoCompleteThrough},
                       {200, R"({"data":{"listVoxelUpdatesByDistance":{"chunks":[{"a":1}],"limit":100,"skip":0}}})"},
                       {200, R"({"data":{"listVoxelUpdatesByDistance":{"chunks":[],"limit":100,"skip":0}}})"}};
  const graphql::Json page = rig.voxels.listByDistance(region());
  // Asked once with the field, once without: the same operation and the same input.
  CHECK_EQ(rig.http->requests.size(), 2u);
  const graphql::Json first = bodyOf(rig.http->requests[0]), second = bodyOf(rig.http->requests[1]);
  CHECK(has(first["query"].asString(), "completeThrough"));
  CHECK(!has(second["query"].asString(), "completeThrough"));
  CHECK_EQ(second["query"].asString(), std::string(domains::VoxelsAPI::kListVoxelUpdatesByDistanceFallbackDocument));
  CHECK_EQ(first["variables"].dump(), second["variables"].dump());
  CHECK_EQ(page["chunks"].size(), 1u);
  // Null, never absent, for the caller who reads it.
  CHECK(page["completeThrough"].isNull());
  CHECK(!domains::VoxelsAPI::completeThroughOf(page).has_value());

  // Remembered for the client's lifetime: no second probe, on any of the three reads.
  CHECK(!rig.voxels.completeThroughServed());
  (void)rig.voxels.listByDistance(region());
  CHECK_EQ(rig.http->requests.size(), 3u);
  CHECK(!has(bodyOf(rig.http->requests[2])["query"].asString(), "completeThrough"));
  const domains::ChunkRegion cells = domains::ChunkRegion::cube({0, 0, 0}, 2);
  (void)rig.voxels.listInRegionCells("7", cells);
  CHECK_EQ(rig.http->requests.size(), 4u);
  CHECK_EQ(bodyOf(rig.http->requests[3])["query"].asString(),
           std::string(domains::VoxelsAPI::kListVoxelUpdatesByDistanceCellsFallbackDocument));
  bool called = false;
  rig.voxels.listInRegionCellsTimedAsync("7", cells, [&](graphql::GraphQLOutcome) { called = true; });
  CHECK(called);
  CHECK_EQ(rig.http->requests.size(), 5u);
  CHECK_EQ(bodyOf(rig.http->requests[4])["query"].asString(),
           std::string(domains::VoxelsAPI::kListVoxelUpdatesByDistanceCellsTimedFallbackDocument));
}

void testAsyncFallsBackTheSameWay() {
  Rig rig;
  rig.http->replies = {{400, unknownField("completeThrough", "VoxelUpdatesByDistanceResponse",
                                          " Did you mean \\\"chunks\\\"?")},
                       {200, R"({"data":{"listVoxelUpdatesByDistance":{"chunks":[{"a":1}],"limit":100,"skip":0}}})"}};
  std::optional<graphql::GraphQLOutcome> got;
  rig.voxels.listByDistanceAsync(region(), [&](graphql::GraphQLOutcome out) { got = std::move(out); });
  CHECK(got.has_value());
  CHECK(got && got->ok());
  CHECK_EQ(rig.http->requests.size(), 2u);
  CHECK(got && got->data["chunks"].size() == 1u);
  CHECK(!has(bodyOf(rig.http->requests[1])["query"].asString(), "completeThrough"));
  CHECK(!rig.voxels.completeThroughServed());
}

void testAnyOtherRefusalIsTheCallersAndSentOnce() {
  const std::string other[] = {
      // Another field of the same type.
      unknownField("somethingElse", "VoxelUpdatesByDistanceResponse"),
      // The same field on another type.
      unknownField("completeThrough", "VoxelUpdateCount"),
      // The sentence, with another code.
      R"({"errors":[{"message":"Cannot query field \"completeThrough\" on type \"VoxelUpdatesByDistanceResponse\".","extensions":{"code":"BAD_USER_INPUT"}}]})",
      // The refusal, and one more thing the API does not know: asking again would fail again.
      R"({"errors":[{"message":"Cannot query field \"completeThrough\" on type \"VoxelUpdatesByDistanceResponse\".","extensions":{"code":"GRAPHQL_VALIDATION_FAILED"}},)"
      R"({"message":"Unknown argument \"x\" on field \"Query.listVoxelUpdatesByDistance\".","extensions":{"code":"GRAPHQL_VALIDATION_FAILED"}}]})",
      // The sentence run into other text: a suggestion follows after a space, nothing else.
      unknownField("completeThrough", "VoxelUpdatesByDistanceResponse", "x"),
      // A longer field name that only starts the same.
      unknownField("completeThroughX", "VoxelUpdatesByDistanceResponse"),
      R"({"errors":[{"message":"The platform is busy.","extensions":{"code":"PLATFORM_BUSY","retryAfterMs":250}}]})",
      R"({"errors":[]})",
  };
  for (const std::string& refusal : other) {
    for (const int status : {400, 200}) {
      Rig rig;
      rig.http->replies = {{status, refusal}};
      std::optional<graphql::GraphQLOutcome> got;
      rig.voxels.listByDistanceAsync(region(), [&](graphql::GraphQLOutcome out) { got = std::move(out); });
      CHECK(got.has_value());
      CHECK(got && !got->ok());
      CHECK_EQ(rig.http->requests.size(), 1u);
      // Nothing is remembered: the next read asks with the field again.
      CHECK(rig.voxels.completeThroughServed());
#ifndef CROWDY_NO_EXCEPTIONS
      bool threw = false;
      try {
        (void)rig.voxels.listByDistance(region());
      } catch (const graphql::CrowdyError&) {
        threw = true;
      }
      CHECK(threw);
#else
      CHECK(!rig.voxels.listByDistance(region()).ok());
#endif
      CHECK_EQ(rig.http->requests.size(), 2u);
      CHECK(has(bodyOf(rig.http->requests[1])["query"].asString(), "completeThrough"));
    }
  }
  // A network failure or a 5xx is not a refusal for the field either.
  Rig rig;
  rig.http->replies = {{502, "bad gateway"}};
  std::optional<graphql::GraphQLOutcome> got;
  rig.voxels.listByDistanceAsync(region(), [&](graphql::GraphQLOutcome out) { got = std::move(out); });
  CHECK(got && !got->ok());
  CHECK_EQ(rig.http->requests.size(), 1u);
  CHECK(rig.voxels.completeThroughServed());
}

void testTheReaderOfTheRefusal() {
  graphql::GraphQLOutcome out;
  CHECK(!graphql::refusedOnlyForUnknownField(out, "T", "f"));  // ok is not a refusal
  out.status = Errc::InvalidArgument;
  out.kind = graphql::GraphQLErrorKind::Http;
  out.httpStatus = 400;
  out.body = unknownField("f", "T");
  CHECK(graphql::refusedOnlyForUnknownField(out, "T", "f"));
  CHECK(!graphql::refusedOnlyForUnknownField(out, "T", "g"));
  out.httpStatus = 500;
  CHECK(!graphql::refusedOnlyForUnknownField(out, "T", "f"));
  out.httpStatus = 400;
  out.body = "not json";
  CHECK(!graphql::refusedOnlyForUnknownField(out, "T", "f"));
  out.body = R"({"errors":"no"})";
  CHECK(!graphql::refusedOnlyForUnknownField(out, "T", "f"));
}

void testCountAnswersNewestCreatedAt() {
  Rig rig;
  rig.http->replies = {{200, R"({"data":{"voxelUpdateCount":{"edits":"3","chunks":1,)"
                             R"("newestCreatedAt":"2026-12-02T09:00:00.000Z"}}})"}};
  graphql::JVal selection;
  selection["appId"] = "7";
  const graphql::Json counted = rig.voxels.count(selection);
  CHECK_EQ(counted["newestCreatedAt"].asString(), std::string("2026-12-02T09:00:00.000Z"));
  const std::string query = bodyOf(rig.http->requests[0])["query"].asString();
  CHECK_EQ(query, std::string(domains::VoxelsAPI::kVoxelUpdateCountDocument));
  CHECK(has(query, "newestCreatedAt"));
  // It is the generated document and that one field.
  // Generated since 0.98.1, when the published schema took the field: the same document.
  CHECK(has(gen::voxels::kVoxelUpdateCountDocument, "newestCreatedAt"));
  CHECK_EQ(std::string(domains::VoxelsAPI::kVoxelUpdateCountDocument), std::string(gen::voxels::kVoxelUpdateCountDocument));
}

void testARefusedWriteIsReadByTheBusyReaderAndNotSentAgain() {
  const std::string busy =
      R"({"errors":[{"message":"The platform is busy. Nothing was written.","extensions":{"code":"PLATFORM_BUSY","retryAfterMs":400}}]})";
  Rig rig;
  rig.http->replies = {{200, busy}};
  graphql::JVal input;
  input["appId"] = "7";
  int called = 0;
  const auto read = [&](graphql::GraphQLOutcome out) {
    ++called;
    CHECK(!out.ok());
    const auto wait = graphql::platformBusyOf(out.errors);
    CHECK(wait.has_value());
    CHECK(wait && wait->retryAfterMs == std::optional<std::int64_t>(400));
  };
  rig.voxels.updateAsync(input, read);
  rig.voxels.rollbackAsync(input, read);
  rig.chunks.updateAsync(input, read);
  CHECK_EQ(called, 3);
  // One request each: the SDK does not send a refused write again.
  CHECK_EQ(rig.http->requests.size(), 3u);
}

// ---- usage ---------------------------------------------------------------------------------

void testUsageCalls() {
  Rig rig;
  rig.http->replies = {
      {200, R"({"data":{"appGraphqlOperations":[{"operationName":"Carry","totalOps":"4","calls":"2","sendBytes":"10","recvBytes":"20"}]}})"},
      {200, R"({"data":{"orgTokenOperations":{"from":"a","to":"b","rows":[{"operationName":"PlayerChanges","minute":null,"calls":"12","errors":"1"}],"truncated":false}}})"},
      {200, R"({"data":{"orgTokenOperations":{"from":"a","to":"b","rows":[],"truncated":false}}})"}};
  graphql::JVal vars;
  vars["orgId"] = "1";
  vars["appId"] = "7";
  vars["since"] = "2026-12-01T00:00:00Z";
  vars["to"] = "2026-12-02T00:00:00Z";
  const graphql::Json rows = rig.usage.appGraphqlOperations(vars);
  CHECK_EQ(rows.at(0)["calls"].asBigIntString(), std::string("2"));
  graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK(has(body["query"].asString(), "$to: DateTime"));
  CHECK(has(body["query"].asString(), "to: $to"));
  CHECK(has(body["query"].asString(), "calls"));
  CHECK_EQ(body["variables"]["to"].asString(), std::string("2026-12-02T00:00:00Z"));

  domains::UsageAPI::OrgTokenOperationsOptions options;
  options.from = "1h";
  const graphql::Json answer = rig.usage.orgTokenOperations("1", options);
  CHECK_EQ(answer["rows"].at(0)["errors"].asBigIntString(), std::string("1"));
  CHECK(!answer["truncated"].asBool());
  body = bodyOf(rig.http->requests[1]);
  CHECK_EQ(body["query"].asString(), std::string(domains::UsageAPI::kOrgTokenOperationsDocument));
  // What is not set is not sent.
  CHECK_EQ(body["variables"].size(), 2u);
  CHECK_EQ(body["variables"]["orgId"].asString(), std::string("1"));
  CHECK_EQ(body["variables"]["from"].asString(), std::string("1h"));

  options.to = "2026-12-02T00:00:00Z";
  options.orgTokenId = "55";
  options.appId = "7";
  options.perMinute = false;
  bool called = false;
  rig.usage.orgTokenOperationsAsync("1", options, [&](graphql::GraphQLOutcome out) {
    called = true;
    CHECK(out.ok());
  });
  CHECK(called);
  body = bodyOf(rig.http->requests[2]);
  CHECK_EQ(body["variables"]["orgTokenId"].asString(), std::string("55"));
  CHECK_EQ(body["variables"]["appId"].asString(), std::string("7"));
  CHECK_EQ(body["variables"]["to"].asString(), std::string("2026-12-02T00:00:00Z"));
  CHECK(body["variables"]["perMinute"].isBool());
  CHECK(!body["variables"]["perMinute"].asBool());
}

// ---- fleet sessions: playerChanges and readPlayer -------------------------------------------

void testPlayerChanges() {
  Rig rig;
  rig.auth->setToken("org-token");
  rig.http->replies = {
      {200, R"({"data":{"playerChanges":{"asOf":"2026-12-02T10:00:05.000Z","players":[)"
            R"({"userId":"9007199254740993","groupsChangedAt":"2026-12-02T10:00:01.000Z","contactsChangedAt":null,)"
            R"("commChangedAt":null,"appStateChangedAt":"2026-12-02T10:00:02.000Z"}]}}})"}};
  const domains::PlayerChanges first = rig.fleet.playerChanges("7", {"9007199254740993", "12"});
  CHECK_EQ(first.asOf, std::string("2026-12-02T10:00:05.000Z"));
  CHECK_EQ(first.players.size(), 1u);
  CHECK_EQ(first.players[0].userId, std::string("9007199254740993"));
  CHECK_EQ(first.players[0].groupsChangedAt, std::string("2026-12-02T10:00:01.000Z"));
  CHECK(first.players[0].contactsChangedAt.empty());
  CHECK(first.players[0].commChangedAt.empty());
  CHECK_EQ(first.players[0].appStateChangedAt, std::string("2026-12-02T10:00:02.000Z"));
  graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK_EQ(body["query"].asString(), std::string(domains::FleetSessionsAPI::kPlayerChangesDocument));
  CHECK_EQ(body["operationName"].asString(), std::string("PlayerChanges"));
  // Ids travel as the decimal strings they were given; no `since` unless one was given.
  CHECK_EQ(body["variables"].size(), 2u);
  CHECK_EQ(body["variables"]["appId"].asString(), std::string("7"));
  CHECK_EQ(body["variables"]["userIds"].dump(), std::string(R"(["9007199254740993","12"])"));
  CHECK_EQ(authorizationOf(rig.http->requests[0]), std::string("Bearer org-token"));

  std::optional<domains::PlayerChanges> next;
  rig.fleet.playerChangesAsync("7", {"12"}, first.asOf, [&](graphql::GraphQLOutcome out, domains::PlayerChanges changes) {
    CHECK(out.ok());
    next = std::move(changes);
  });
  CHECK(next.has_value());
  body = bodyOf(rig.http->requests[1]);
  CHECK_EQ(body["variables"]["since"].asString(), std::string("2026-12-02T10:00:05.000Z"));
}

void testTooManyPlayersIsRefusedHere() {
  CHECK_EQ(domains::kPlayerChangesMaxUserIds, std::size_t{1000});
  Rig rig;
  std::vector<std::string> ids;
  for (std::size_t i = 0; i < domains::kPlayerChangesMaxUserIds; ++i) ids.push_back(std::to_string(880000 + i));
  // The most is taken.
  rig.http->replies = {{200, R"({"data":{"playerChanges":{"asOf":"t","players":[]}}})"}};
  CHECK_EQ(rig.fleet.playerChanges("7", ids).asOf, std::string("t"));
  CHECK_EQ(rig.http->requests.size(), 1u);

  ids.push_back("880999123");
  std::optional<graphql::GraphQLOutcome> got;
  rig.fleet.playerChangesAsync("7", ids, {}, [&](graphql::GraphQLOutcome out, domains::PlayerChanges changes) {
    CHECK(changes.players.empty());
    got = std::move(out);
  });
  CHECK(got.has_value());
  CHECK(got && !got->ok());
  CHECK(got && got->status.code == Errc::InvalidArgument);
  // The count, and no id.
  CHECK(got && has(got->errorMessage, "1001"));
  CHECK(got && !has(got->errorMessage, "880"));
  CHECK_EQ(rig.http->requests.size(), 1u);  // nothing was sent
#ifndef CROWDY_NO_EXCEPTIONS
  bool threw = false;
  try {
    (void)rig.fleet.playerChanges("7", ids);
  } catch (const graphql::CrowdyError& e) {
    threw = true;
    CHECK_EQ(e.code(), std::string("INVALID_ARGUMENT"));
    CHECK(has(std::string(e.what()), "1001"));
    CHECK(!has(std::string(e.what()), "880"));
  }
  CHECK(threw);
#else
  CHECK(rig.fleet.playerChanges("7", ids).asOf.empty());
#endif
  CHECK_EQ(rig.http->requests.size(), 1u);
}

const char* const kPlayerRead =
    R"({"data":{"myTeams":[{"teamId":"3"}],"myChannels":[],"myContacts":[{"userId":"5"}],"myBlocks":[],)"
    R"("userAppState":{"state":"{}"}}})";

void testReadPlayerIsOneRequestWithThePlayersToken() {
  Rig rig;
  rig.auth->setToken("org-token");
  rig.http->replies = {{200, kPlayerRead}, {200, R"({"data":{"playerChanges":{"asOf":"t","players":[]}}})"}};
  const domains::FleetPlayerRead read = rig.fleet.readPlayer("7", "player-token");
  // One HTTP request carries every read.
  CHECK_EQ(rig.http->requests.size(), 1u);
  CHECK_EQ(authorizationOf(rig.http->requests[0]), std::string("Bearer player-token"));
  const graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK_EQ(body["operationName"].asString(), std::string("FleetPlayerRead"));
  CHECK_EQ(body["query"].asString(), std::string(gen::fleetSessions::kFleetPlayerReadIsolatedDocument));
  // The default: teams and channels, contacts and blocks, app state; not the settings.
  const graphql::Json sent = body["variables"];
  CHECK_EQ(sent.size(), 5u);
  CHECK_EQ(sent["appId"].asString(), std::string("7"));
  CHECK(sent["groups"].asBool() && sent["contacts"].asBool() && sent["appState"].asBool());
  CHECK(sent["comm"].isBool() && !sent["comm"].asBool());
  CHECK(read.groups && read.contacts && read.appState && !read.comm);
  CHECK_EQ(read.teams.at(0)["teamId"].asString(), std::string("3"));
  CHECK(read.channels.isArray());
  CHECK_EQ(read.contactList.at(0)["userId"].asString(), std::string("5"));
  CHECK(read.blocks.isArray());
  CHECK(!read.commSettings.ok() || read.commSettings.isNull());
  CHECK(read.state.isObject());

  // The client's own bearer is as it was, and the next request carries it.
  CHECK_EQ(rig.auth->token(), std::string("org-token"));
  (void)rig.fleet.playerChanges("7", {"12"});
  CHECK_EQ(authorizationOf(rig.http->requests[1]), std::string("Bearer org-token"));
}

void testReadPlayerReadsWhatANoticeNames() {
  Rig rig;
  rig.auth->setToken("org-token");
  rig.http->replies = {{200, R"({"data":{"myCommSettings":{"voiceEnabled":true}}})"},
                       {200, R"({"data":{"userAppState":null}})"}};
  replication::FleetPlayerChanged::What what;
  what.comm = true;
  what.raw = 4;
  std::optional<domains::FleetPlayerRead> read;
  rig.fleet.readPlayerAsync("7", "player-token", what, [&](graphql::GraphQLOutcome out, domains::FleetPlayerRead r) {
    CHECK(out.ok());
    read = std::move(r);
  });
  CHECK(read.has_value());
  CHECK_EQ(rig.http->requests.size(), 1u);
  CHECK_EQ(authorizationOf(rig.http->requests[0]), std::string("Bearer player-token"));
  const graphql::Json sent = bodyOf(rig.http->requests[0])["variables"];
  CHECK_EQ(sent.size(), 5u);
  CHECK(sent["comm"].asBool());
  CHECK(sent["groups"].isBool() && !sent["groups"].asBool());
  CHECK(sent["contacts"].isBool() && !sent["contacts"].asBool());
  CHECK(sent["appState"].isBool() && !sent["appState"].asBool());
  CHECK(read && read->comm && !read->groups && !read->contacts && !read->appState);
  CHECK(read && read->commSettings["voiceEnabled"].asBool());
  CHECK(read && !read->teams.isArray());

  // A player with no state in the app: asked for, and answered null.
  const domains::FleetPlayerRead none = rig.fleet.readPlayer("7", "player-token", {false, false, false, true});
  CHECK(none.appState);
  CHECK(none.state.isNull());
}

void testReadPlayerRefusesHereWithoutShowingTheToken() {
  Rig rig;
  rig.auth->setToken("org-token");
  std::optional<graphql::GraphQLOutcome> got;
  rig.fleet.readPlayerAsync("7", "", {}, [&](graphql::GraphQLOutcome out, domains::FleetPlayerRead) { got = std::move(out); });
  CHECK(got && got->status.code == Errc::InvalidArgument);
  got.reset();
  rig.fleet.readPlayerAsync("7", "player-token-secret", {false, false, false, false},
                            [&](graphql::GraphQLOutcome out, domains::FleetPlayerRead) { got = std::move(out); });
  CHECK(got && got->status.code == Errc::InvalidArgument);
  CHECK(got && !has(got->errorMessage, "player-token-secret"));
  CHECK_EQ(rig.http->requests.size(), 0u);

  // The API's refusal of a player's token says nothing of the token either, and the
  // client's own is untouched by it.
  rig.http->replies = {{200, R"({"errors":[{"message":"Not signed in","extensions":{"code":"UNAUTHENTICATED"}}]})"}};
  got.reset();
  rig.fleet.readPlayerAsync("7", "player-token-secret", {},
                            [&](graphql::GraphQLOutcome out, domains::FleetPlayerRead) { got = std::move(out); });
  CHECK(got && !got->ok());
  CHECK(got && !has(got->errorMessage, "player-token-secret"));
  CHECK_EQ(rig.auth->token(), std::string("org-token"));
}

void testBearerOptionOnAnyRequest() {
  Rig rig;
  rig.auth->setToken("own");
  graphql::RequestOptions options;
  options.bearer = "other";
  (void)rig.gql->requestOutcome("query Q { ok }", graphql::JVal(), "Q", options);
  (void)rig.gql->requestOutcome("query Q { ok }", graphql::JVal(), "Q");
  bool called = false;
  rig.gql->requestAsync("query Q { ok }", graphql::JVal(), "Q", options, [&](graphql::GraphQLOutcome) { called = true; });
  CHECK(called);
  CHECK_EQ(authorizationOf(rig.http->requests[0]), std::string("Bearer other"));
  CHECK_EQ(authorizationOf(rig.http->requests[1]), std::string("Bearer own"));
  CHECK_EQ(authorizationOf(rig.http->requests[2]), std::string("Bearer other"));
  // A client that is signed out still sends the one request's token, and stays signed out.
  Rig out;
  (void)out.gql->requestOutcome("query Q { ok }", graphql::JVal(), "Q", options);
  CHECK_EQ(authorizationOf(out.http->requests[0]), std::string("Bearer other"));
  CHECK(out.auth->token().empty());
}

// ---- compute modules -----------------------------------------------------------------------

void testStartFailed() {
  domains::ExecReply reply;
  reply.status = domains::ExecStatus::Unavailable;
  reply.payload = "START_FAILED: the hub's start trapped; the platform tries again";
  CHECK(reply.startFailed());
  CHECK(kit::KitReply::from(reply).startFailed());
  // Only that status with that start: nothing else reads as a failed start.
  reply.payload = "host went away";
  CHECK(!reply.startFailed());
  reply.payload = "START_FAILED";
  CHECK(!reply.startFailed());
  reply.payload = "START_FAILED:no space";
  CHECK(!reply.startFailed());
  reply.payload = "the hub said START_FAILED: x";
  CHECK(!reply.startFailed());
  reply.payload = "START_FAILED: x";
  for (const domains::ExecStatus status : {domains::ExecStatus::Ok, domains::ExecStatus::Denied,
                                           domains::ExecStatus::Busy, domains::ExecStatus::Moved,
                                           domains::ExecStatus::DeadlineExceeded}) {
    reply.status = status;
    CHECK(!reply.startFailed());
  }
  CHECK_EQ(domains::kExecStartFailedCode, std::string_view("START_FAILED"));
}

void testInstancesFilterAndFields() {
  Rig rig;
  rig.http->replies = {{200, R"({"data":{"execInstances":[{"instanceId":"1","heldBackSince":"t","startFailures":3}]}})"}};
  // No filter: none is sent, as before.
  const graphql::Json all = rig.exec.instances("7");
  CHECK_EQ(all.at(0)["startFailures"].asInt64(), 3);
  graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK_EQ(body["query"].asString(), std::string(domains::ExecAPI::kExecInstancesDocument));
  CHECK_EQ(body["variables"].size(), 1u);
  CHECK_EQ(body["variables"]["appId"].asString(), std::string("7"));
  for (const char* field : {"heldBackSince", "startFailures", "nextStartAt", "erasuresWaiting", "lastStartFuel",
                            "lastStartFuelLimit", "lastSnapshotFuel", "lastSnapshotBytes", "fuelPerCall"}) {
    CHECK(has(domains::ExecAPI::kExecInstancesDocument, field));
  }

  domains::ExecInstancesFilter filter;
  filter.heldBack = true;
  (void)rig.exec.instances("7", filter);
  body = bodyOf(rig.http->requests[1]);
  CHECK(body["variables"]["heldBack"].asBool());
  CHECK(!has(body["variables"].dump(), "nodeType"));
  CHECK(!has(body["variables"].dump(), "\"key\""));

  filter.heldBack.reset();
  filter.nodeType = "hub";
  filter.key = "";  // the node type's instance with the empty key, which is not "any key"
  bool called = false;
  rig.exec.instancesAsync("7", filter, [&](graphql::GraphQLOutcome out) {
    called = true;
    CHECK(out.ok());
  });
  CHECK(called);
  body = bodyOf(rig.http->requests[2]);
  CHECK_EQ(body["variables"]["nodeType"].asString(), std::string("hub"));
  CHECK(body["variables"]["key"].isString());
  CHECK(body["variables"]["key"].asString().empty());
  CHECK(!has(body["variables"].dump(), "heldBack"));
}

// The policy calls, read with a check: a missing field is never "off".
void testThePolicyIsReadWithACheck() {
  using domains::ExecCallAsPolicy;
  const auto on = ExecCallAsPolicy::of(graphql::Json::parse(R"({"appId":"7","requiresPass":true})"));
  CHECK(on.has_value());
  CHECK(on && on->requiresPass);
  CHECK(on && on->appId == "7");
  const auto off = ExecCallAsPolicy::of(graphql::Json::parse(R"({"appId":"7","requiresPass":false})"));
  CHECK(off.has_value());
  CHECK(off && !off->requiresPass);
  // What reads as false through asBool() and states nothing.
  for (const char* answer : {R"({"appId":"7"})", R"({"appId":"7","requiresPass":null})",
                             R"({"appId":"7","requiresPass":"true"})", R"({"appId":"7","requiresPass":1})",
                             R"([])", R"(null)", R"(true)"}) {
    CHECK(!ExecCallAsPolicy::of(graphql::Json::parse(answer)).has_value());
  }
  CHECK(!ExecCallAsPolicy::of(graphql::Json{}).has_value());

  Rig rig;
  rig.http->replies = {{200, R"({"data":{"execCallAsPolicy":{"appId":"7","requiresPass":true}}})"},
                       {200, R"({"data":{"execCallAsPolicy":{"appId":"7"}}})"},
                       {200, R"({"data":{"execCallAsPolicy":{"appId":"7","requiresPass":false}}})"},
                       {200, R"({"errors":[{"message":"no","extensions":{"code":"FORBIDDEN"}}]})"}};
  const std::optional<bool> first = rig.exec.requiresPass("7");
  CHECK(first.has_value() && *first);
  // The answer did not say: not known, and never false.
  CHECK(!rig.exec.requiresPass("7").has_value());
  std::optional<std::optional<bool>> third;
  rig.exec.requiresPassAsync("7", [&](graphql::GraphQLOutcome out, std::optional<bool> required) {
    CHECK(out.ok());
    third = required;
  });
  CHECK(third.has_value() && third->has_value() && !**third);
  std::optional<std::optional<bool>> refused;
  rig.exec.requiresPassAsync("7", [&](graphql::GraphQLOutcome out, std::optional<bool> required) {
    CHECK(!out.ok());
    refused = required;
  });
  CHECK(refused.has_value() && !refused->has_value());
}

// The SDK follows no redirect, and says so without naming where one pointed.
void testARedirectIsAFailureThatNamesNoTarget() {
  for (const int status : {301, 302, 303, 307, 308}) {
    Rig rig;
    rig.auth->setToken("bearer-secret");
    // What a redirect may carry: a page that names the target, or even a refusal that
    // names another address. Neither is read.
    rig.http->replies = {
        {status, R"({"errors":[{"message":"moved","extensions":{"code":"WRONG_DATACENTER","applicationApiUrl":"https://elsewhere.invalid"}}]})"}};
    const graphql::GraphQLOutcome out = rig.gql->requestOutcome("query Q { ok }", graphql::JVal(), "Q");
    CHECK(!out.ok());
    CHECK(out.kind == graphql::GraphQLErrorKind::Http);
    CHECK_EQ(out.httpStatus, status);
    CHECK_EQ(out.body, std::string(graphql::kRedirectNotFollowed));
    CHECK_EQ(out.errorMessage, std::string(graphql::kRedirectNotFollowed));
    CHECK(out.errors.empty());
    CHECK(!has(out.body, "elsewhere") && !has(out.body, "bearer-secret"));
    // Sent once, to the address the client was given, and the client did not move.
    CHECK_EQ(rig.http->requests.size(), 1u);
    CHECK_EQ(rig.gql->endpoint(), std::string("http://test/graphql"));

    std::optional<graphql::GraphQLOutcome> got;
    rig.gql->requestAsync("query Q { ok }", graphql::JVal(), "Q", [&](graphql::GraphQLOutcome o) { got = std::move(o); });
    CHECK(got && got->kind == graphql::GraphQLErrorKind::Http && got->httpStatus == status);
    CHECK(got && got->body == graphql::kRedirectNotFollowed);
    CHECK_EQ(rig.http->requests.size(), 2u);
#ifndef CROWDY_NO_EXCEPTIONS
    bool threw = false;
    try {
      (void)rig.gql->request("query Q { ok }", graphql::JVal(), "Q");
    } catch (const graphql::CrowdyHttpError& e) {
      threw = true;
      CHECK(!has(std::string(e.what()), "elsewhere") && !has(std::string(e.what()), "bearer-secret"));
    }
    CHECK(threw);
#endif
  }
  // 300 and 399 are the edges; 299 and 400 are answers read as before.
  Rig rig;
  rig.http->replies = {{300, ""}, {399, ""}, {400, R"({"errors":[{"message":"bad","extensions":{"code":"BAD_USER_INPUT"}}]})"}};
  CHECK_EQ(rig.gql->requestOutcome("query Q { ok }").body, std::string(graphql::kRedirectNotFollowed));
  CHECK_EQ(rig.gql->requestOutcome("query Q { ok }").body, std::string(graphql::kRedirectNotFollowed));
  const graphql::GraphQLOutcome refused = rig.gql->requestOutcome("query Q { ok }");
  CHECK(refused.kind == graphql::GraphQLErrorKind::GraphQL);
  CHECK_EQ(refused.errors.size(), 1u);
}

void testStatusSelectsHeldBack() {
  Rig rig;
  rig.http->replies = {{200, R"({"data":{"execAppStatus":{"appId":"7","heldBack":{"count":1,"erasuresWaiting":2,)"
                             R"("instances":[{"instanceId":"1","nodeType":"hub","key":"a","reason":"START_FAILED","since":"t","startFailures":4,"nextStartAt":"u"}]}}}})"}};
  const graphql::Json status = rig.exec.status("7");
  CHECK_EQ(status["heldBack"]["count"].asInt64(), 1);
  CHECK_EQ(status["heldBack"]["instances"].at(0)["startFailures"].asInt64(), 4);
  const std::string query = bodyOf(rig.http->requests[0])["query"].asString();
  CHECK_EQ(query, std::string(domains::ExecAPI::kExecAppStatusDocument));
  CHECK(has(query, "heldBack {"));
}

}  // namespace

int main() {
  testStoredEditsAskForCompleteThrough();
  testEachHeaderDocumentIsTheGeneratedOnePlusTheField();
  testFallsBackOnlyOnTheExactRefusal(400);
  testFallsBackOnlyOnTheExactRefusal(200);
  testAsyncFallsBackTheSameWay();
  testAnyOtherRefusalIsTheCallersAndSentOnce();
  testTheReaderOfTheRefusal();
  testCountAnswersNewestCreatedAt();
  testARefusedWriteIsReadByTheBusyReaderAndNotSentAgain();
  testUsageCalls();
  testPlayerChanges();
  testTooManyPlayersIsRefusedHere();
  testReadPlayerIsOneRequestWithThePlayersToken();
  testReadPlayerReadsWhatANoticeNames();
  testReadPlayerRefusesHereWithoutShowingTheToken();
  testBearerOptionOnAnyRequest();
  testStartFailed();
  testInstancesFilterAndFields();
  testStatusSelectsHeldBack();
  testThePolicyIsReadWithACheck();
  testARedirectIsAFailureThatNamesNoTarget();
  {
    domains::AppTokenResponse token;
    token.userId = "9007199254740993";
    CHECK(token.userIdUint64() == std::optional<std::uint64_t>(9007199254740993ULL));
    token.userId = "-4";
    CHECK(!token.userIdUint64().has_value());
    token.userId = "";
    CHECK(!token.userIdUint64().has_value());
    token.userId = "12x";
    CHECK(!token.userIdUint64().has_value());
  }
  CHECK_EQ(crowdy::kVersion, std::string_view(CROWDYCPP_VERSION));
  CHECK_EQ(crowdy::kVersionMinor, CROWDYCPP_VERSION_MINOR);
  std::puts("api_v297_test OK");
  return 0;
}
