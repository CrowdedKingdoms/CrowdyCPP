// Counting and removing an app's recorded voxel edits (0.96.0, CrowdyJS 18.42.0, Application
// API v2.95.0): voxels().count, remove (CrowdyJS `delete`) and removeUntilComplete.
//
// The two documents are written in the header until the published schema this SDK generates
// from carries `voxelUpdateCount` and `deleteVoxelUpdates`; they are CrowdyJS 18.42.0's, as
// written. A removal is a dry run unless the input says `dryRun: false`.
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

#include "crowdy/domains/world_data.hpp"
#include "crowdy/graphql/errors.hpp"
#include "crowdy/graphql/graphql_client.hpp"
#include "crowdy/graphql/http.hpp"
#include "test_util.hpp"

using namespace crowdy;

namespace {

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
  domains::VoxelsAPI voxels{gql};
};

graphql::Json bodyOf(const graphql::HttpRequest& request) { return graphql::Json::parse(request.body); }

std::string removed(const char* edits, int chunks, bool complete, bool dryRun = false) {
  return std::string(R"({"data":{"deleteVoxelUpdates":{"dryRun":)") + (dryRun ? "true" : "false") +
         R"(,"edits":")" + edits + R"(","chunks":)" + std::to_string(chunks) + R"(,"complete":)" +
         (complete ? "true" : "false") + "}}}";
}

graphql::JVal box() {
  graphql::JVal input;
  input["appId"] = "7";
  input["lowChunk"]["x"] = 0;
  input["lowChunk"]["y"] = 0;
  input["lowChunk"]["z"] = 0;
  input["highChunk"]["x"] = 3;
  input["highChunk"]["y"] = 0;
  input["highChunk"]["z"] = 3;
  return input;
}

void testCountSendsTheSelection() {
  Rig rig;
  rig.http->replies = {R"({"data":{"voxelUpdateCount":{"edits":"9007199254740993","chunks":12}}})"};
  const graphql::Json counted = rig.voxels.count(box());
  // The count is a BigInt: it stays the decimal string it was sent as.
  CHECK_EQ(counted["edits"].asBigIntString(), std::string("9007199254740993"));
  CHECK_EQ(counted["chunks"].asInt64(), 12);
  const graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK_EQ(body["query"].asString(), std::string(domains::VoxelsAPI::kVoxelUpdateCountDocument));
  CHECK(body["query"].asString().find("query VoxelUpdateCount($input: VoxelUpdateSelectionInput!)") !=
        std::string::npos);
  CHECK(body["query"].asString().find("voxelUpdateCount(input: $input)") != std::string::npos);
  CHECK_EQ(body["variables"]["input"]["appId"].asString(), std::string("7"));
  CHECK_EQ(body["variables"]["input"]["highChunk"]["x"].asInt64(), 3);

  bool called = false;
  rig.voxels.countAsync(box(), [&](graphql::GraphQLOutcome out) {
    called = true;
    CHECK(out.ok());
    CHECK_EQ(out.data["chunks"].asInt64(), 12);
  });
  CHECK(called);
}

void testRemoveIsADryRunUnlessTheInputSaysOtherwise() {
  Rig rig;
  rig.http->replies = {removed("40", 2, true, /*dryRun=*/true), removed("40", 2, true)};
  // The input carries no dryRun: none is sent, and the API's default is a dry run.
  const graphql::Json dry = rig.voxels.remove(box());
  CHECK(dry["dryRun"].asBool());
  CHECK_EQ(dry["edits"].asBigIntString(), std::string("40"));
  CHECK(dry["complete"].asBool());
  graphql::Json body = bodyOf(rig.http->requests[0]);
  CHECK_EQ(body["query"].asString(), std::string(domains::VoxelsAPI::kDeleteVoxelUpdatesDocument));
  CHECK(body["query"].asString().find("mutation DeleteVoxelUpdates($input: DeleteVoxelUpdatesInput!)") !=
        std::string::npos);
  CHECK(body["variables"].dump().find("dryRun") == std::string::npos);

  // The caller says dryRun false: that is what is sent.
  graphql::JVal real = box();
  real["dryRun"] = false;
  const graphql::Json gone = rig.voxels.remove(real);
  CHECK(!gone["dryRun"].asBool());
  body = bodyOf(rig.http->requests[1]);
  CHECK(body["variables"]["input"]["dryRun"].isBool());
  CHECK(!body["variables"]["input"]["dryRun"].asBool());

  bool called = false;
  rig.voxels.removeAsync(real, [&](graphql::GraphQLOutcome out) {
    called = true;
    CHECK(out.ok());
    CHECK(out.data["complete"].asBool());
  });
  CHECK(called);
}

void testRemoveUntilCompleteAddsUpTheCalls() {
  // Three calls: two that stop with edits left, and the one that finishes.
  Rig rig;
  rig.http->replies = {removed("9007199254740000", 500, false), removed("993", 400, false),
                       removed("7", 1, true)};
  graphql::JVal input = box();
  input["dryRun"] = false;
  const domains::VoxelUpdatesDeletion done = rig.voxels.removeUntilComplete(input);
  CHECK_EQ(done.calls, 3);
  CHECK(done.complete);
  CHECK(!done.dryRun);
  CHECK_EQ(done.edits, std::string("9007199254741000"));  // summed as integers, past a double's
  CHECK_EQ(done.chunks, 901);
  CHECK_EQ(rig.http->requests.size(), std::size_t{3});
  // Every call sends the same input.
  const std::string first = bodyOf(rig.http->requests[0])["variables"].dump();
  for (const auto& request : rig.http->requests) CHECK_EQ(bodyOf(request)["variables"].dump(), first);

  // maxCalls bounds a selection that never completes; the totals say it is not complete.
  Rig endless;
  endless.http->replies = {removed("10", 1, false)};
  const domains::VoxelUpdatesDeletion bounded = endless.voxels.removeUntilComplete(input, 4);
  CHECK_EQ(bounded.calls, 4);
  CHECK(!bounded.complete);
  CHECK_EQ(bounded.edits, std::string("40"));
  CHECK_EQ(endless.http->requests.size(), std::size_t{4});
  CHECK_EQ(domains::kVoxelUpdatesDeleteMaxCalls, 40);

  // A dry run completes in one call, and stays a dry run: dryRun is passed as given.
  Rig dry;
  dry.http->replies = {removed("12", 3, true, /*dryRun=*/true)};
  const domains::VoxelUpdatesDeletion counted = dry.voxels.removeUntilComplete(box());
  CHECK_EQ(counted.calls, 1);
  CHECK(counted.dryRun);
  CHECK(counted.complete);
  CHECK_EQ(counted.edits, std::string("12"));
  CHECK(bodyOf(dry.http->requests[0])["variables"].dump().find("dryRun") == std::string::npos);

  // A call that fails stops the loop. With exceptions its error is thrown; without them
  // the totals so far come back, not complete. What the earlier calls removed stays removed.
  Rig failing;
  failing.http->replies = {removed("5", 1, false),
                           R"({"errors":[{"message":"no","extensions":{"code":"FORBIDDEN"}}]})"};
#ifndef CROWDY_NO_EXCEPTIONS
  bool threw = false;
  try {
    (void)failing.voxels.removeUntilComplete(input);
  } catch (const graphql::CrowdyGraphQLError& error) {
    threw = true;
    CHECK_EQ(error.code(), std::string("FORBIDDEN"));
  }
  CHECK(threw);
#else
  const domains::VoxelUpdatesDeletion partial = failing.voxels.removeUntilComplete(input);
  CHECK_EQ(partial.calls, 1);
  CHECK(!partial.complete);
  CHECK_EQ(partial.edits, std::string("5"));
#endif
  CHECK_EQ(failing.http->requests.size(), std::size_t{2});

  // A maxCalls below 1 makes no call.
  Rig none;
#ifndef CROWDY_NO_EXCEPTIONS
  bool refused = false;
  try {
    (void)none.voxels.removeUntilComplete(input, 0);
  } catch (const std::invalid_argument&) {
    refused = true;
  }
  CHECK(refused);
#else
  CHECK_EQ(none.voxels.removeUntilComplete(input, 0).calls, 0);
#endif
  CHECK(none.http->requests.empty());
}

}  // namespace

int main() {
  testCountSendsTheSelection();
  testRemoveIsADryRunUnlessTheInputSaysOtherwise();
  testRemoveUntilCompleteAddsUpTheCalls();
  std::puts("voxel_edits_test OK");
  return 0;
}
