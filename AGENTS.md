# CrowdyCPP agent guidance

**RULE: THE SDK IS FOR NORMAL CLIENTS, AND IT IS DESIGNED FOR PRODUCTION (operator decision,
2026-09-28).** It serves players, developers and org-admins. It may carry org-admin features
(there will be many org-admins), but NEVER a wrapper for something only a super-admin or a
platform operator can call, and no testing helper. Platform tooling and test helpers live in
our own repos as scripts that call GraphQL directly. The per-release default origin
(`kDefaultTier`) is unaffected. So, before wrapping a root field:

- Read its resolver in cks-game-api at the same tier (`git show origin/dev:src/...`).
  `@RequiresSuperAdmin()`, `@RequiresOperator()`, `OperatorGuard` (on the method or on its
  resolver class), or a body that refuses everyone but a super-admin or an operator means it
  does not belong here. Also read the services the body calls for such a refusal.
- A field with an org-admin path and a platform path is wrapped for the org-admin path only,
  and the SDK refuses the other before any request: `setQuota` / `deleteQuota` with neither
  an org nor an app are platform-global, so `admin().quotas().set` needs an `appId` or an
  `orgId` (`deleteQuota` takes only a quota id, so its scope is the server's to judge).
- `tests/parity/sdk-audience.test.mjs` (`npm test`, CI `parity-baseline`) fails when any
  document under `operations/` or inline `R"gql(...)gql"` document in `include/` selects a
  root field on its platform-only list, or one whose schema description says operator- or
  super-admin-only. When cks-game-api adds such a field, add it to that list; do not wrap
  it. CrowdyJS carries the same test (`test/unit/sdk-audience.test.mjs`); this list holds
  every field on its list, plus the platform-only fields CrowdyJS never wrapped.
- 0.51.0 removed the last ones (MIGRATION.md lists them). A published release tag is never
  moved: a change after `dev/vX.Y.Z` shipped is a new version.

CrowdyCPP is a standalone public C++20 SDK. A normal configure, build, install,
or unit-test run must not require network access, Node, CrowdyJS, or private
platform repositories. Schema and generated artifacts are committed. Optional
libraries stay behind options that default OFF: `CROWDY_WITH_OPUS` (0.60.0) builds
the libopus wrapper only when asked, and fails the configure if libopus is missing.
CI's `opus-build-test` job (0.67.4) is the only one that turns it on: a change to
`crowdy/media/opus.hpp`, `src/media/opus.cpp` or `cmake/CrowdyFindOpus.cmake` is judged there.

GitHub default is **`prod`**. Work lands on `dev`. Parity pin is CrowdyJS —
read `crowdyjsParityTarget` in `package.json` (source of truth CI checks out);
do not hardcode the version number in this sentence. One GraphQL origin since 0.20.0 (`managementUrl` removed). Paid
player-code commerce and grid sales are off the public schema; do not
re-add those Marketplace operations until ck-api flips
`PAID_PLAYER_COMMERCE_ENABLED`. Gameplay
is PostgreSQL + Citus, not galaxy. `cks-management-api` is not a running
service (GitHub repo still exists, **archived**; not a schema source).

**TIER ALIGNMENT (hard rule).** This branch’s CrowdyJS parity pin must point at
a commit that exists on the **same** CrowdyJS tier branch (`dev`↔`dev`,
`test`↔`test`, `prod`↔`prod`). Do not re-pin CrowdyCPP `dev` to a SHA that only
lives on CrowdyJS `prod`/`latest`, and do not promote this repo’s pin to a
higher-tier CrowdyJS artifact on a `dev` PR — promote each ladder separately.
CI holds the pin to the commit of CrowdyJS's tag for **this** tier
(`tools/parity/pin-tag.mjs`: the pull request's base, a feature branch counting
as `dev`), so the pin differs per tier and a promotion re-pins to the
destination's tag.

## Public-surface maintenance

When the unified GraphQL surface changes:

1. Run `npm ci` for maintainer-only schema tooling.
2. Refresh `schema.gql` with `scripts/schema-sync.mjs` from the published
   unified SDL (`/schema/application-api.graphql`; `/schema/game-api.graphql` until January 1, 2027). The management docs SDL is
   derived from that schema; do not sync a second endpoint.
3. Run `node scripts/codegen.mjs`; commit `schema.gql`, `package.json` (the sync
   rewrites its `publishedSchemaSnapshot` provenance record in the same act),
   `include/crowdy/generated/enums.hpp`, and
   `include/crowdy/generated/operations.hpp` together. CI's schema gate is
   offline and checks the snapshot against that record, so committing the
   snapshot without the record — or either without the regenerated headers —
   is refused on the branch rather than discovered later.
4. Run `node scripts/codegen.mjs --check`. An enum value spelled like a C++ keyword or like a
   macro `<math.h>` defines on MSVC and macOS (`DOMAIN`, `OVERFLOW` and the other SVID codes;
   `PLATFORM_MACROS` in the generator) gets a trailing underscore (`FreeTierLevel::DOMAIN_`); its
   wire spelling is unchanged. Linux compiles either, so only the Windows and macOS jobs catch a
   new one (0.89.0).
5. Compare the reviewed CrowdyJS checkout with
   `node tools/parity/parity.mjs --crowdyjs <path> --write
   docs/parity-matrix.md`, then run the same command with `--check`.
6. If portable Studio layout changed, build CrowdyJS and run
   `node tools/parity/layout-fixtures.mjs --crowdyjs <path>`. Use `--write`
   only for an intentional coordinated fixture update.
7. If Studio diagnostics parsing or CrowdyJS's starter projects changed, run
   `studio-state-fixtures.mjs` the same way; `--record` rewrites every case's
   expected answer from CrowdyJS (after adding a case, or when CrowdyJS changed
   on purpose). (The agent, control-gate and Studio-host fixtures went with the
   Crowdy Agent orchestrator in 0.34.0; the agent runs in the browser now and
   this SDK only reads its policy, consent and usage.) Bound-project saves
   are portable as of 0.38.0 (`saveProject` commits through
   `crowdyStudioGitHubPutFile` / `DeleteFile`); the hosted GitHub settings
   card on `CrowdyStudioController` stays a browser exclusion.

### CrowdyPy wraps this tree

CrowdyPy (the Python SDK) vendors this repository at a pinned release and binds the
replication `Connection`, `WorldSession` and the wrapper seams added for it in 0.54.0:
`Config::onEventsReady`, `IChunkSource` with the injectable `ChunkStore` constructor (since
0.82.0 called on the store's I/O thread, or on the thread that calls `runIo()`; CrowdyPy turns
`Options::ioThread` off and its staged source answers inline),
`IHostElection` and `WorldSessionServices`. Since 0.84.0 a source should fill
`StoredVoxelState::updatedAtMs` (the entry's `updatedAt`): without it the store merges by arrival
order. A change to those contracts is a change to
CrowdyPy too: say so in `MIGRATION.md`, and CrowdyPy re-vendors at its next release
(`scripts/vendor_crowdycpp.py`). Its Windows build includes these headers after
`<windows.h>`, whose `far` and `near` macros are empty, so no public header may use
either as an identifier (`tests/windows_macros_test.cpp` holds that).

## Releasing

**Cut the tag.** This SDK has no registry — consumers clone a ref and
`cmake --install` it — so the tag IS the artifact, and a release nobody can pin
is not a release. From 0.20.0 to 0.24.0 this repo had no release path at all,
four versions shipped untagged, and an SDK author re-reported a defect that had
been fixed five days earlier because the newest tag was `v0.19.0`.

Work through [`docs/release-checklist.md`](docs/release-checklist.md), then tag
the tier branch after the merge lands on it:

```bash
git checkout dev && git pull
V="v$(node -p "require('./package.json').version")"
git tag -a "dev/$V" -m "CrowdyCPP dev $V" && git push origin "dev/$V"
```

Annotated, and tier-prefixed. The push runs
[`.github/workflows/release.yml`](.github/workflows/release.yml), whose guard
refuses a tag outside the branch it names and a tag that is not the version the
tree builds, before installing the package and linking `tests/consumer` against
it. Both gates have self-tests and CI runs them on every branch push.

The version lives in **six** places and `npm test` refuses when they disagree.
Two of them — `package-lock.json` and `docs/compatibility.md` — were added to
that gate at 0.25.0, after the lock file was found six releases stale.

## Moving the CrowdyJS pin

The CrowdyJS commit in `package.json` is deliberately pinned and consumed by
CI, which checks out that exact commit. Update the target, the generated
matrix, and every fixture in one reviewed change:

```bash
npm run parity:repin -- --crowdyjs /path/to/CrowdyJS   # built, and clean
rg -l '<old-commit-prefix>' tests docs                 # literal assertions
npm run check:release
```

For a **promotion** (`dev` → `test` → `prod`) that whole sequence, plus the
origin regen, the `docs/compatibility.md` pin and the schema resync from
CrowdyJS at `origin/<to>`, is
`infra-control-plane/scripts/ops/promote.mjs --repo CrowdyCPP --from <tier> --to <tier>` — it builds CrowdyJS at exactly
`origin/<to>` in a temporary worktree, takes the source side of the pin-carrying
files on conflict, re-pins, runs `check:release` with `CROWDYJS_PATH` at that
worktree, and opens the PR. It refuses when CrowdyJS at `origin/<to>` is not the
version this repo's pin names: promote CrowdyJS first.

`parity:repin` rewrites the pin, copies the fixtures CrowdyJS owns (the ck-exec
gateway cases, `tools/parity/fixtures/exec-gateway-cases.json`, and since 0.60.0
the voice payload cases, `tools/parity/fixtures/voice-frames.json`, which
`exec-gateway-fixture.test.mjs` and `voice-frames-fixture.test.mjs` hold to the
pinned commit's), and reruns the fixture generators plus the matrix; it prints
the steps it cannot do for you. A C++ test replays each copy (`exec_test`,
`voice_frames_test`), so a behaviour change lands in CrowdyJS's fixture first.
Some wire vectors are literal in both repos' tests instead of a fixture: the opcode 35
(channel audio) bytes in `wire_test` are the ones CrowdyJS's
`test/unit/channel-audio.test.mjs` asserts, so a layout change edits both.
`docs/compatibility.md` names the pin too and is edited by hand. When the new
CrowdyJS carries surface the matrix does not classify yet, `parity:repin` stops at
its last step with the pin, the literals and the fixtures already written and a
failing matrix on disk: classify what `docs/parity-matrix.md` lists under
"Unclassified failures" and "Stale baseline failures", write it again with
`node tools/parity/parity.mjs --crowdyjs <path> --strict --write docs/parity-matrix.md`,
then do the steps the tool would have printed (the `rg`, `check:release`, the build
dirs). If CrowdyJS's `schema.gql` moved, run `npm run schema:drift` first: 0.94.0
synced the published SDL in the same change, which left only the fields it did
not carry yet for a dated group, and 0.94.1 is what that group cost the same day
("Fleet sessions"). Five things reliably bite when this is done by hand:

- **The two repos have a merge order.** A CrowdyCPP change that mirrors new
  CrowdyJS behavior cannot go green until that CrowdyJS commit is fetchable
  from GitHub (CI checks out the pinned SHA). CrowdyJS's default branch is
  **`prod`**; land the commit on `dev` and promote so the SHA exists remotely,
  then re-pin here. A pin pointing at an unpushed commit fails at checkout.
- **`parity.mjs` embeds its own gate mode**, so a matrix written without
  `--strict` never satisfies the `--strict` check CI runs. Write and check with
  the same flags. `parity:repin` always writes the strict form.
- **Reconfigure existing CMake build dirs after touching a fixture.** The agent
  and Studio-layout fixtures are embedded into headers by `configure_file`, and
  the JSONs are registered in `CMAKE_CONFIGURE_DEPENDS` so a rebuild picks them
  up — but a build tree configured before that was added will keep serving a
  stale header and fail the replay tests against a file you just fixed.
- **Some fixtures assert the pin literally** in C++ tests and
  `docs/parity-matrix.md`. The `rg` above is how you find them.
- **A schema synced ahead of the pin is a dated group.** When `schema.gql` comes
  from a Game API branch before the CrowdyJS that mirrors it is released on the
  tier, the differences go in a dated `SCHEMA_BASELINE` group in
  `tools/parity/parity.mjs` (0.40.0 and 0.63.0 did this). The re-pin turns every
  entry stale and the gate refuses until you delete the group; update the pin
  paragraph in `docs/compatibility.md` and the README target line with it.

Parity classifications are strict:

- `portable gap` means missing implementation that remains visible and must be
  removed as work lands;
- `native equivalent` is allowed only when CrowdyCPP provides the same contract
  through its native architecture;
- `browser exclusion` is allowed only for browser/UI/worker-specific behavior.

Do not label planned native WebSockets, Crowdy Studio, agent control, leases, or
player-host work as browser-only. New differences and stale classifications
must fail the baseline gate. `parity.mjs --strict` must pass before declaring
strict portable parity complete.

The class scan reads only `src/domains`, `src/kit`, `src/kit/modules` (since 0.64.0),
`src/stores`, `world.ts` and the Studio modules. A CrowdyJS module outside it enters the matrix through
`CROSS_CUTTING_EXPORT_MODULES`, where every export is classified and a new one
fails: the CLIENT-half runner, broker and glue (`src/grid-mods/exec-client-halves.ts`,
`src/player-runtime/player-code-broker.ts`, `glue-runtime.ts`,
`client-host-calls.ts`) sit there as browser exclusions since 0.49.0, because
this SDK runs no WASM. A behaviour
change that adds no method moves no row: pin it in `CROSS_CUTTING_BEHAVIORS`
with markers from the CrowdyJS source, as 0.49.0 did for 17.14.0's three World
Stores changes, so the matrix says what it means here and goes stale when that
source changes.

## The legacy engines (removed in 0.50.0)

The game model and its automations, Studio compute, player compute (both
targets) and the player model are gone, from the Game API too (ck-api
v2.27.0): ck-exec (`client.exec()`) replaced them. Since 0.64.0 the Game Kit is the client
half of `ckx_sdk::kit`: typed modules for ck-exec's starter hubs over one `KitRuntime`
(`crowdy/kit/runtime.hpp`, `mirror.hpp`, `modules.hpp`, `topology.hpp`, `realtime.hpp`, and
since 0.65.0 `genres.hpp` for the genre starters and since 0.66.0 `economy.hpp` for the
`player` and `market` hubs, whose `PlayerKit` makes its mirrors once the runtime knows the
player's id and relays them into stores that exist from the start; `Duel.throw` is `throwHand`, aliased in
`METHOD_ALIASES`),
beside `social()`, `kit/wire.hpp` and `kit/actions.hpp`. Its protocol is held to ck-exec's
golden record (`tools/parity/fixtures/kit-protocol.json`, copied by `parity:repin` from the
pinned CrowdyJS): `kit_runtime_test` replays each starter's script through a gateway that answers
only the next recorded step. A starter change rewrites the record in ck-exec, CrowdyJS copies it,
then this repo and CrowdyPy do, on the same tier. The runtime's waits run on one timer thread
(like `ExecConnection`'s deadlines) and post to the dispatcher; module state lives in a
`shared_ptr` core that callbacks hold weakly, so a module destroyed with a reply in flight is
never touched. Crowdy Studio's SERVER target
is a mod and its CLIENT target that mod's CLIENT half (`CrowdyStudioModRuntime`).
Do not re-add a wrapper for a `gameModel*`, `compute*`, `playerModel*`,
`playerCompute*`, player-code marketplace or WASM-policy field: the schema no
longer has them, and codegen refuses an operation that names one. The Game API
keeps tier features (`admin().appAccess()`), grid claims, the studio moderation
fields and the compute budget (`gen::computeUnits`).

## Teen safety (0.75.0, 0.76.0)

`client.safety()`, `client.moderation()` (the same `ModerationAPI` as `admin().moderation()`), the
age, country and document calls on `AuthAPI`, `platform().territoryPolicies()`,
`admin().apps().recording()` / `setRequiredDocuments()`, `portal().minecraftChallenge()` /
`signInWithMinecraft()` and the `graphql::*Of` refusal readers mirror CrowdyJS 18.24.0 and
18.25.0 name for name (`safetyModeratorRequiredOf`, `hasSafetyModerator` on app reads,
`TerritoryPolicy::regionCode`, and `parentalConsentUnavailableOf` returning the refusal with its
`reason` since 0.76.0). Do not read `minimumAge` or `ageBracket` from `AGE_REQUIREMENT_NOT_MET`:
program decision 35 says no refusal names an age, and ck-api v2.61.0 sends neither. CrowdyJS
keeps a shared fragment in a file of its own; this codegen resolves fragments only within one
file, so `operations/safety/` and `operations/moderation/` keep each domain's fragments and
operations together.

`crowdy::startGameSession` (`crowdy/game_session.hpp`) starts a session from any app token
(a mint, a portal exchange, an organization's sign-in, `signInWithMinecraft`); the Minecraft
mod's native libraries build on it. A `GameSession`'s connection refreshes its token and moves
through its client, so its assignment and destruction release the connection first; keep that
if you change the struct. `e2e_teen_safety` exercises it live with `CROWDY_E2E_MANAGED_FILE`.

**Never sign up or record an age under 13 against a shared tier.** Since ck-api v2.61.0 an age
refusal at `register` or `recordPlayerAge` locks the caller's address and user agent out of both
for 24 hours, which on the shared builder blocks every harness; a managed player's refusal locks
only that player (its organization and external id). `e2e_teen_safety` therefore registers its
one CK account only with `CROWDY_E2E_TEEN_SIGNUPS=1`, and reads the existing-player cases from
`CROWDY_E2E_PLAYER_EMAIL` / `_PASSWORD`.

## ChunkStore merging (0.84.0)

`ChunkStore::confirm()` is the one path a confirmed value takes (a notification, a catch-up edit,
an echo settling a voxel): it compares the server's time with the voxel's (`ChunkData::times_`,
16 bytes per voxel newer than `storedAtMs`) and drops an older change. `arrivals_` and `mergeSeq_`
order merges for a source without times. `applyStored()` keeps a merged value newer than the
copy's entry (or row) for its voxel. A voxel with unanswered edits is a `PendingCell`: its edits
over the confirmed `base`; `finishEdit()` shows the next optimistic edit or the base. `show()`
reports a change only when what the voxel shows differs, so `ingest()` returns false for most
echoes. An `IAsyncChunkSource` answer reaches the store through `ReplySink` (detached in the
destructor, so a late answer is dropped) and is parsed in `serviceIo()`. Session tests that fake
an echo must carry the edit's state. `CONTROL_BOUND_ACK` (46) records the nonce it verified in
`boundNonce_`; legacy 22 and 28 are dropped only while that is the current `controlNonce_`, so a
reassignment that races an acknowledgement cannot carry it over.

## The voxels write and the read limits (0.85.0)

ck-api v2.70.0 supersedes the edits recorded at or before a whole-chunk write and reports it as
`Chunk.voxelsUpdatedAt`; chunk-state and LOD writes move only `updatedAt` (OI-2026-11-13-003).
`applyStored()` dates a copy's voxels by `StoredChunk::voxelsUpdatedAtMs` (an `std::optional`: 0 is
the server's null, no floor; unset is a source that does not say, dated by `updatedAtMs` as before)
into `storedAtMs`, and keeps the row's time in `rowAtMs`, which the hydration and catch-up
staleness checks compare. `ingestChunkChanged()` still compares `storedAtMs`: `world.set_chunk`
sends its voxels write. The parsers (`storedChunkOf`, `chunkPage`, `editsPage`) take a
`ReadBudget` over `ChunkReadLimits` and check a base64 length before decoding it. The curl
transport's `BodySink` counts the decompressed body against `HttpRequest::maxResponseBytes`;
`interpret()` refuses a larger body from any transport (`Errc::ResponseTooLarge`, kind Protocol).
`limitProtocols()` keeps requests and redirects on http and https (https stays on https).
`graphql_client_test`'s `LoopbackHttp` serves the over-the-limit bodies; it is POSIX-only.

## Spatial distance by message type; group caps (0.88.0)

`SpatialSend::distance` defaults to `replication::kTypeDefaultDistance` (0xFF), which
`Connection::sendLongSpatial` resolves before encoding: 1 chunk for `ClientAudioPacket` and
`ClientVideoPacket`, 8 for every other type, as CrowdyJS's `binary-wire.ts` and CrowdyPy's
`replication.py` default them (operator, 2026-11-19, cks-biz BIZ-031 Q1). Nothing puts 0xFF on the
wire; `replication_test`'s `runSpatialDistanceDefaults` reads each type's byte off the socket. A
new message type that should not reach 8 chunks by default goes into that resolution too.
`graphql::groupLimitReachedOf` reads ck-api v2.77.0's `GROUP_LIMIT_REACHED` from
`GraphQLErrorDetail::limit` and `limitValue` (extensions `limit` and `max`; not `max`, which
`<windows.h>` defines as a macro), and since 0.89.0 `graphql::appLimitReachedOf` reads
ck-api v2.80.0's `APP_LIMIT_REACHED` from the same two fields.

## The native Studio dock calls (0.86.0, 0.87.0, 0.93.0)

The Unreal SDK docks Agentic Crowdy Studio in its games, so this SDK carries what that dock calls on
the app-token client. `crowdyStudioAgent().liveModding` wraps `crowdyStudioLiveModding` (the parity
matrix lists it covered; CrowdyJS leaves it to its dock's host). `models()` is `GET
/v1/model/models` over `GraphQLClient::getOutcome` / `getAsync`, the one REST seam: the origin of
`endpoint()`, the bearer `AuthState` holds at send time, the client's transports, timeout,
response limit, dispatcher and `AsyncScope`. Add another REST route there, never a second HTTP path.

`crowdy/studio/starter_projects.hpp` is CrowdyJS's `createCrowdyStudioStarterProject` byte for
byte, JavaScript's `trim()` and the two non-ASCII letters `toLowerCase()` turns into ASCII (U+0130,
U+212A) included. `tools/parity/fixtures/crowdy-studio-starter.v1.json` holds its cases, recorded
from CrowdyJS (`studio-state-fixtures.mjs --record`) and replayed by `studio_dock_test`; a CrowdyJS
starter change lands there first. The en dash in the CLIENT `Cargo.toml` is a `\xE2\x80\x93` escape,
as `runtime.hpp` writes its curly apostrophes: MSVC reads a source's bytes by its code page.

`CrowdyStudioModRunner` (`crowdy/studio/mod_runner.hpp`) is the controller's draft test and live
deploy over the `...Async` calls: one `Run` per call, every callback holding it weakly and checking
`cancel()`, build polls on one timer thread that posts to the client's dispatcher (KitRuntime's
pattern), and `finish()` called once. It needs a dispatcher; `createCrowdyStudioModRunner()` gives
it the client's. `crowdyStudioIsModName` and `crowdyStudioModCrate` in `runtime.hpp` are the crate
rules it shares with `CrowdyStudioModRuntime`. `crowdy/studio_origin.hpp` derives Studio from the
endpoint (`ck.<root>` or `ck-<label>.<root>` to `studio.<root>`); `default_origin.hpp` stays
generated and untouched.

`parseRustcDiagnostics` uses no `std::regex`, and nothing here may again: MSVC's throws
`error_stack` and libstdc++'s overflows a 1 MiB stack on an 8 KiB line. Its four scanners each give
exactly the match of the pattern written above them, lazy `.+?` groups giving back a leading space
included, and they stay linear: `LineScan` finds the next `]` once and the trailing spaces once.
`crowdy_studio_state_test` reads hostile 16 KiB lines against a time bound.

0.87.0 (ck-api v2.73.0, CrowdyJS 18.33.0) adds the platform's half. Every build the runner, the
controller and `CrowdyStudioModRuntime` queue sends `ExecStudioSource` (the project and the
`revision.id` its files are), never the rider mod built from the mod starter. A new project's
CLIENT target is the platform's starter (`exec().modClientStarter`, through
`ICrowdyStudioRuntime::clientStarter` or the async helper), and `crowdyStudioClientStarterFiles`
is the fallback for a host that answers 503: keep it byte for byte the platform's
`compute-toolchain/client-starters/client-half` (cks-game-api), whose copy CrowdyJS also carries.
`crowdyStudio().links()` is `crowdyStudioLinks`; `studioOriginFor` stays the offline derivation.
`tools/parity/repin.mjs` restamps the fixtures even when the pin does not move: a promotion merges
in fixtures stamped for the source tier.

0.93.0 (CrowdyJS 18.39.1, the Unreal SDK's follow-up asks) makes a run survive a dropped read.
`crowdy/graphql/dropped_read.hpp` (`graphql::detail`, not API) is the one rule, shared with
CrowdyJS's `src/dropped-read.ts` and CrowdyPy's `_dropped_read.py`; change the three together. A
dropped read is Network, Timeout, Protocol other than `Errc::ResponseTooLarge`, an Http 5xx or 429
without GraphQL errors, or a GraphQL error with `retryable && blame == "PLATFORM"` (`retryable`
alone defaults true; that pair is `PLATFORM_BUSY`). `isDroppedReadException()` is the same verdict
for what `GraphQLClient::request` throws, called inside a catch block; it rethrows to classify, so
it needs no RTTI. The runner's `poll()` counts a dropped status read as a missed poll (toward
`pollLimit`, waiting at least `retryAfterMs`, the limit's message naming the last miss) and
`later()` reads the project, live-modding, listing and starter reads once more; mutations are never
repeated. `CrowdyStudioModRuntime::buildStatus` reports a dropped read as
`CrowdyStudioRuntimeVersion::readFailure`, outside the deploy that follows a success, and the
controller counts it as a missed poll; `ensureClientOnlyMod` reads its two reads once more and
`ExecAPI::waitForModBuild` reads again until its deadline (exceptions build only).
`readFailure = std::nullopt` keeps a runtime's three-member brace init free of
`-Wmissing-field-initializers`.

Each `CrowdyStudioRunTarget` settles: `state` moves as a step completes (Building once a build is
queued, Built or BuildFailed, Deployed, SwitchedOn, Attached, Consented), and `recordModState`
copies `modId`, `enabled`, `running` and `blocked` from the deploy, switch-on and listing answers;
a `blocked` of null clears it, a missing key leaves it (`Json::isNull` is true for a missing member,
so it checks `ok()`). The CLIENT target carries the mod it rides. A switch-on answer with `blocked`
still attaches and consents (the API attaches to a blocked mod and filters at serve time), then
`succeed()` ends `Blocked`. `guard()` and `start()` catch everything a step or `onProgress`
throws and finish `Failed`; `finish()` drops what `onDone` throws.
`createCrowdyStudioModRunner(appToken)` builds a `GraphQLClient` with its own `AuthState` over
the client's sync and async transports and dispatcher, at `gql_->endpoint()`; its
`WRONG_DATACENTER` handler holds the client weakly (never `this`, which a `CrowdyClient` move
leaves dangling), asks `graphql::whyNotMove` about both addresses of the answer (0.96.0) and
moves only itself. The runner keeps that `AuthState` for `setAppToken`.

## Fleet sessions (0.94.0)

0.94.0 (CrowdyJS 18.40.0) is the release that carries them. The platform's parts are on dev, test
and prod since 21:08 UTC on 2026-11-26 (Application API v2.89.1, realtime servers v0.50.3, ck-exec
0.25.0), and fleet sessions are off for every organization until Crowded Kingdoms switches them on
for one, so `open` answers `FORBIDDEN` until then.

`replication::FleetSession` (`crowdy/replication/fleet_session.hpp`) is one realtime session of an
organization's game server that carries its players (the fleet session design, step F3). An
organization's
own server is an audience this SDK serves, beside players, developers and org-admins: it holds the
org token, and nothing here is for a platform operator.

It owns a `Connection` and adds to it through three private seams, all inert on any other
connection: `Connection::FleetHooks` (`fleet_`: the three server messages queued as
`Event::Kind::Fleet`, a `tick` at the end of every housekeeping pass, an `advertised` call after
each capabilities advertisement, extra capability bits), the `Sender` argument of the private send
workers (whose `gameTokenId` the tail carries; the HMAC is always the connection's token), and
`src/replication/dispatch.hpp` (the typed dispatch both `poll()`s use). Keep `Connection`'s public
API and its behaviour without `fleet_` as they are; a new `Connection` send needs its `...As`
worker and a `FleetSession` form.

The carried table changes on two threads under `playersMutex_`: `carry()`, `release()` and the
sends from any thread, the resends from the network thread's `tick`, and results, releases and
deadlines from `poll()`, which is also the only thread a callback fires on (after the lock is
dropped). A carry that is refused or times out removes its row.

The wire is the realtime servers' v0.50.3 as built (the docs site's wire formats page has the
bytes). v0.50.3 is the first release with fleet sessions to leave dev: name v0.50.3 in anything
public. (The two wire changes below date from v0.50.1, which never left dev either.) What a
change here must keep:

- 51, 52 and 53 are read in both forms, whatever the session advertised: followed by their own
  HMAC (alone, or in a plain bundle; `wire::verifyFleetFrame`), or bare inside a verified signed
  bundle. `Connection::handleDatagram` verifies and strips the HMAC and queues the frame without
  it, which is why a 1,242-byte datagram fits the event ring's 1,232-byte slots.
- The notification inside a 53 is the unsigned form. `parseFleetDeliveredSpatial` refuses
  anything else, so nothing an ordinary session would have had to verify gets in that way.
- Under its own id the session sends 29, 49, 50 and 26 and nothing else. Its capabilities are
  always on and leave first (`ready()`); a new send that is the session's own needs the servers
  to take it first.
- Carries are paced (`takeCarryTurnLocked`: 50 a second after a burst) and each send has a new
  time and proof.
- A new session epoch on the server the carries were made on leaves them standing; another
  server, another fleet token or id, and a session opened again carry every player again with
  `carried` false until each 51 (`recarryAllLocked`).
- An error frame has no HMAC of its own; v0.50.1 sends a fleet session's inside its signed
  bundles, so `GenericError::verified` is true for them. With `fleet_` set no error frame
  changes anything, verified or not: `TOKEN_EXPIRED` answers one send and is about that
  player's token (the fleet token's own expiry is a signed 45, reason 2), and of the eight
  reasons for `UNAUTHORIZED` most are not about the carry. `FleetSession::onGenericError`
  hands every frame to `genericError` and, for a verified one, names the player through
  `sendRefused` when the sequence number allows it: `sentBySequence_` (filled by the
  `FleetHooks::sent` hook in Connection's three send workers) keeps, per number, the last
  player and when a message for anyone else last left under it, and a player is named only
  when nothing for anyone else left under the number in `kFleetRefusalWindowMs`. A player's
  `Connection` reassigns on a verified `TOKEN_EXPIRED` only (0.95.0, below). Anything new a
  fleet session or a connection does on the server's word needs a verified frame.
- A verified COMMAND_SESSION_RELEASED (45, or 28 before the bound forms are acknowledged)
  with any reason but 5 ends the session's carries (`FleetHooks::sessionReleased`, on the
  network thread; the handler fires from `poll()` through a two-byte `Fleet` event). Rows
  stay, `carried` false and an attempt begun, and `carriesHeld_` keeps every FLEET_CARRY in
  until `place()`, a new token or a new epoch that carries again: a server that ended the
  session would answer none, and each would time out and take its row along. v0.50.1 sends
  reason 0 to a session closed through the API. Reason 5 is Connection's idle path.
- A refreshed token's carry (`PlayerToken::replaces`, the contract's 9.3) moves the row to
  the new id (`supersedeLocked`, by node handle: a row holds two `ScrubbedToken64` and does
  not move) and keeps `previousId` and `previousKey` to go back to. `aliases_` maps the old
  id to the row while it waits, `retired_` remembers ids for a minute so their late 51 and
  52 are counted (`Stats::replacedIdFrames`) and ignored. `Player::sendId` is the id the
  player's sends name: it switches in `sendCarryLocked` when the new 49 leaves, after
  `sendsInFlight_` reaches 0 (`SendScope` counts a send from its check to its transmission,
  under `playersMutex_`), so no message names the old id after the carry has left. A send
  worker for a player goes through `SendScope`; do not send for a player around it.
- A status 1 is asked once more (`Player::noLiveToken`): the first sets the next send a
  resend interval away, and only a status 1 after that carry left settles.
- 51 and 52 carry no time, so a signed one can be replayed. A 52 for a row the table does not
  hold reports nothing (it is still counted in `messagesReceivedByType`); a 51 with no carry
  waiting is ignored; a reason byte other than 1, 2 and 5 is `FleetReleaseReason::Unknown`
  (never a cast). A 51 does not say which carry it answers, so a status 3 settles the carry
  only when every carry that left has had one (`Player::refusals == sends`); until then the
  first sends one more carry at once, the resends go on, and the deadline ends the carry
  `ProofRefused`. Do not settle on "the second status 3": two late carries, or a follow-up
  sent in the millisecond of the carry before it (the same bytes, a replay), each give one
  while the server carries the player.
- A row's token is a `wire::ScrubbedToken64`, zeroed by its destructor (a `volatile` byte
  loop, `wire::scrub`): keep a player's token out of any member that outlives the row.
- The socket is `connect()`ed to the server, so the kernel drops other sources. `UdpSocket`
  takes its `gate_` shared in `send()` and `wake()` and exclusively in `open()` and `close()`,
  because a fleet session's game thread sends while the network thread reopens the socket;
  `recv` stays on the network thread and takes no lock.
- A full send buffer is `WouldBlock` on every platform (`socket_errors.hpp`: EAGAIN,
  EWOULDBLOCK, ENOBUFS; macOS loopback gives ENOBUFS on a burst). A test that sends in a burst
  sends again on `WouldBlock` only: `SocketError` is a fault, `UdpSocket::lastSendFault()` and
  the WARN line name it, and retrying it in a test would hide it.

**`fleet_session_test` must not depend on how long a datagram takes to cross the loopback.**
Linux hands a loopback datagram to its receiver before `sendto()` returns; macOS does not, and
a step that pumped once or read "what has arrived by now" failed there in one job of four.
The fake server therefore knows its session (`FakeServer::serves`, which `openConnected`
calls) and waits on counts, in real time, with the test's clock standing still: a read first
takes as many datagrams as `Stats::datagramsSent` says left and hands them over in the order
of their sequence numbers, and `FakeServer::send` returns when `Stats::datagramsReceived` has
moved. A new case binds its server before the session opens, reads with `recvOne`, `takeAll`
(`sentSoFar`, `drain`) or `expectNothing`, and never sleeps or pumps "long enough". Reproduce
a loopback that takes time on Linux in a network namespace of its own (the head of the test
has the commands; never put netem on the host's `lo`), and **reproduce a failure on purpose
before calling it fixed**: four green macOS jobs can be chance. Two things about that tool:

- netem reorders. With jitter always; with a plain delay on any machine with more than one
  CPU (about 300 of 140,000 datagrams of one thread at 2 ms on eight cores). The count-and-
  sequence harness holds under both. `runSendsInFlightSwitchWithTheCarry` cannot: it judges by
  the order of arrival from two sending threads, which is the point of it (sequence order
  would hide a send that left after the carry). Run it under `taskset -c 0`, or leave it out
  with `FLEET_TEST_LOOPBACK_REORDERS=1`; it names the reordering it saw when it fails.
- `replication_test` and `fleet_sessions_api_test` use the same fake-server pattern and held
  under a delay of 2 ms and of 5 ms (2026-11-27: every run, but for one of 95 runs of
  `replication_test` at 5 ms, at `members == 2` in `runBundlingNetThread`, a real-clock case
  about a 2 ms window; it did not come back in 70 more runs, 30 of them under CPU load, so
  nothing was changed for it). `replication_test` fails under jitter, at checks that read two
  datagrams sent in one pass in the order they arrive. No loopback reorders, so it was left
  as it is; give it this harness if it ever fails on macOS. `session_test`'s first case
  (`run`) does the same and fails under jitter in the same way (5 of 8 on 2026-11-27); its
  two keepalive cases keep one datagram in flight at a time and held, as the whole file
  does under a plain 5 ms delay (8 of 8).

`e2e_fleet_session` is the live suite (`CROWDY_FLEET_*`, label `e2e_optional`; its header says
what it leaves on a tier). It passed on dev on 2026-11-26 against the realtime servers' build
before v0.50.1 and Application API v2.89.1 (`docs/e2e-coverage.md`). Three of its steps
differ on v0.50.1 (a closed session is told, a refusal is verified, a refreshed token's carry
has no refused send): each prints what it saw, and `CROWDY_FLEET_REALTIME_MIN=0.50.1` makes
that behaviour required. It ran so on dev on 2026-11-26 against v0.50.1 and against v0.50.3
(exit 0: a closed session told after 10 ms, refusals verified, no send refused across a refreshed
token's carry, no notification of another app and none unsigned). What the runs
showed, which a change here should keep in mind:

- That earlier build sent a refusal (`UNAUTHORIZED`) outside a signed bundle, so
  `GenericError::verified` was false for it.
- It sent a session closed through the API nothing more: no error frame, no 46 for its
  capabilities, no 52. v0.50.1 sends a signed 45 with reason 0, once, which can be lost; a
  session never authorized on its server is still sent nothing. So the silence timeout is on
  by default for a fleet session (Michael, 2026-11-26): `FleetConfig::transport` starts from `fleetTransportDefaults()`, 45,000 ms, and
  a player's `Connection` keeps 0. The rule is `FleetSession::checkSilence`, on the network
  thread at the end of every housekeeping pass, and `Connection`'s own watchdog is skipped
  when `fleet_` is set. It counts only what verified (`Connection::lastVerifiedMs_`: a signed
  bundle, a bound control frame, a frame with its own HMAC, or the assignment itself). It
  fires once per silence: `moveOrdered()` and `refreshDue()` turn true, the socket and the
  state stay, and `place()` (setServer, applyRefresh) starts the clock again and carries
  every player again, the same server included. With `FleetConfig::reassign` it asks for a
  reassignment instead. Keep these two: the capabilities interval is at most a third of the
  timeout, and the answer to the advertisement that leaves as the timeout passes has
  `kAcknowledgementGraceMs` to arrive, so two lost acknowledgements in a row are not silence.
  That wait is the smaller of `kAcknowledgementGraceMs` and the capabilities interval, counted
  from the last advertisement (0.95.0): at a timeout of 3,000 the interval is 1,000 ms, as long
  as the grace, so the check always found a fresh advertisement to wait for and never fired.
  `runEverySilenceTimeoutFires` holds 3,000, 3,002, 3,300, 4,500 and 45,000 to "after the
  timeout, and no later than one interval after it".
  `configFor` in `fleet_session_test` switches the timeout off, because those cases read every
  datagram and move a manual clock past a silent server; `watchedConfigFor` has the default.
- A fleet session takes nothing that is not its own (`Connection::handleDatagram`, under
  `fleet_`): a long-spatial notification naming another app is dropped and counted in
  `Stats::wrongApp`, plain and inside a 53, and a plain one that nothing signed in
  `Stats::unsignedNotifications` (`countNotOwn` logs each at the first and at every doubling).
  The dev servers were seen sending a fleet session another app's state inside signed bundles
  that verify; that is a server defect, and the guard stays whatever the servers do. A
  player's `Connection` makes both checks since 0.95.0 ("A player's connection", below).
  `e2e_fleet_session`'s last step requires both counts and the HMAC failures to be 0 and
  prints what the log named when they are not.
- `Connected` does not wait for the 46: after `sessionReadyWaitMs` (1.5 s) the session is
  `Connected` whether or not the server acknowledged its capabilities.

The golden bytes in `wire_test` and `fleet_session_test` (FLEET_CARRY, FLEET_RELEASE, a carried
player's actor update, and a signed 51, 52 and two 53s) were computed independently in Python
(the script is quoted in `wire_test`) and are what the realtime servers' tests are checked
against: a layout change edits both sides.

`ExecConnection::openAsServer` / `connectAsServer` mark a connection as a server's
(`Impl::server_`), which is what lets `callAs` send client frame 0x05; the role is how the
connection was made, never read from the connect token. `openAsServer` never reconnects (it
forces `reconnect` off, as `open` does); `connectAsServer` does, with a dialer.
`tools/parity/fixtures/exec-client-frames.json` is ck-exec's own
`crates/ckx-proto/tests/client-frames.json`, byte for byte, and the same file CrowdyJS tests
against: copy it over again when ck-exec's changes, never edit it here. Since 0.97.0 it is
ck-exec 0.27.0's (the vouch frame and three replies), and it is byte for byte the copy
CrowdyJS 18.43.0 carries (checked with `cmp` for 0.97.1). `exec_test` counts the vouch
cases, so a copy without them fails. Cases
only this SDK has (a player id past 2^53, an empty key, a multi-byte key) are a table in
`exec_test`.

The Application API calls are `client.fleetSessions()`, the same instance as
`client.admin().fleetSessions()` as CrowdyJS has both (`crowdy/domains/fleet_sessions.hpp`:
`open`, `refresh`, `close`), and `exec().serverEndpoint` / `connectAsServer`. They are the first
wrappers here that only an org token can call: the bearer is whatever the client holds, so a
game server gives its client the org token with `setToken`. `mintManagedPlayerToken` stays
unwrapped. **Refresh and close work only with the org token that opened the session**; say so
wherever these calls are described. Since 0.94.1 the four documents are generated
(`operations/fleetSessions/FleetSessions.graphql`, CrowdyJS's directory name, and
`operations/exec/Exec.graphql`), byte for byte what 0.94.0 wrote as `R"gql(...)gql"` constants in
its headers; `FleetSessionsAPI::k...Document` and `ExecAPI::kExecConnectAsServerDocument` are
aliases of the generated constants, kept because 0.94.0 published them.

**0.94.1 is what a dated `SCHEMA_BASELINE` group costs when the published SDL moves.** 0.94.0
synced `schema.gql` to the published SDL of 2026-11-25 (v2.88.0) and listed the 14 fleet fields
CrowdyJS 18.40.0's copy had beyond it (the Application API's dev schema, v2.89.1) as a dated
group. The SDL was published with v2.89.1 at 21:44 UTC that day, seven minutes after that sync
and 43 minutes before the tag; nothing on `dev` noticed, because CI's schema gate is offline,
and `promote.mjs` to test was refused at
`parity:repin` with `stale=14`. The fix was the sync, the group's removal and the documents'
move, and because generated headers ship, a patch version. So: before a release that carries
such a group, and again before promoting it, run `npm run schema:drift`. If the SDL has caught
up, sync first and release without the group. The published SDL now orders its types as the
Application API's own schema does, so that sync rewrote the snapshot's 14,000 lines once; the
matrix compares by meaning.

`replication::FleetSession` makes no API call. `refreshDue()` (half the token's lifetime gone, or
`moveOrdered()`) is the only policy it holds, and the caller acts on it: `fleetSessions().refresh(
session)` names the server the session is on unless a move was ordered, and
`domains::applyFleetRefresh` hands the answer to `FleetSession::applyRefresh`. A move order
with no `FleetConfig::reassign` reopens the session at the server it has and sets `moveOrdered()`.

What the 0.94.0 release pass did, and what is left (0.94.1 changed none of it):

- The pin moved to CrowdyJS 18.40.0 (`dev/v18.40.0`, 13ac165), so `NATIVE_FIRST_SURFACES` in
  `tools/parity/parity.mjs` is empty again (it lists a surface this SDK carries before CrowdyJS
  does, and goes stale, on purpose, when CrowdyJS carries it). CrowdyJS keeps fleet sessions
  outside the class scan, so `src/fleet-wire.ts`, `src/fleet/session.ts`, `src/fleet/socket.ts`
  and `src/server-only.ts` are in `CROSS_CUTTING_EXPORT_MODULES` with every export mapped, and
  seven `fleet-*` entries in `CROSS_CUTTING_BEHAVIORS` hold the rest. A new export in one of
  those modules fails the gate at the next re-pin: map it.
- **The table cap is CrowdyJS's since 0.95.0** (`fleet-session-table-cap` in
  `CROSS_CUTTING_BEHAVIORS` now says so). `tableLimit()` is `maxPlayers` (1,024 when
  `FleetConfig::maxPlayers` is 0 or above it) and `kFleetTableMargin` (32) more rows. `carry()`
  for a new player at the limit sends nothing, makes no row and returns `Ok`: the result,
  `FleetCarryStatus::TableFull`, waits in `endedHere_` for the next `poll()`, where every other
  result is reported (`expireCarries`), and `Stats::carriesRefusedTableFull` counts it. A carry
  for a player in the table, and one whose `replaces` names a row, pass (`supersedeLocked`
  runs before the check). `fleetConfigOf` and `applyFleetRefresh` carry `maxPlayers`.
- `CrowdyClient::fleetSessions()` was added for CrowdyJS's `client.fleetSessions`.
- CrowdyPy has no fleet session. Its next release re-vendors at `dev/v0.94.1` and moves its own
  CrowdyJS pin to 18.40.0 in the same change (`MIGRATION.md`, 0.94.0 and 0.94.1).
- `e2e_fleet_session` has run on dev only. Nobody has run it on test or prod.

## A player's connection (0.95.0)

What `Connection::handleDatagram` does for a connection with no `fleet_`, and why
(`tests/player_connection_checks_test.cpp` holds every line of it; OI-2026-11-26-005):

- **Dropped and counted, never dispatched:** a long-spatial notification that nothing signed
  (`containsAuth` 0 outside a signed bundle whose HMAC held) in `Stats::unsignedNotifications`,
  unless `Config::verifyNotifications` is off; and one that names another app than
  `Config::appId` in `Stats::wrongApp`, however it was signed. The signature is read first, so
  an unsigned notification of another app counts once, as unsigned. `countNotOwn` is the one
  place both are counted and logged, for a fleet session too.
- **Still delivered, on purpose:** each of the 11 notification types with its own HMAC (alone
  or in a plain bundle), as a member of a signed bundle, and a frame too large for a bundle
  alone with its own HMAC; channel notifications (18, 36) and error frames (3) in any form,
  because their layouts have no HMAC; anything when `Config::appId` is 0 or the notification
  names app 0 (0 is no app, so it names no other); an unsigned one when
  `verifyNotifications` is off. Those are the forms the realtime servers send a player's
  session, per the public wire formats. A new form the servers start sending needs a case in
  `runWhatACorrectServerSendsArrives` before a check that could drop it.
- **`TOKEN_EXPIRED`:** `poll()` reassigns on a verified one. An unverified one sets
  `tokenCheckRequested_`, and housekeeping runs the proactive refresh's own code for it
  (`provider_->refreshToken(&current)`), at most once in `kTokenCheckIntervalMs` and only with
  `refreshLeadMs` above 0 and the state `Connected`. A refresh that fails changes nothing. The
  realtime servers send a player's session every error frame alone, so today every
  `TOKEN_EXPIRED` takes the unverified path. Do not add a reassignment, or any other state
  change, on an unverified frame: 3 bytes on the flow would move the player.
- **Still settled by an unverified refusal:** the awaited send it names (`pendingWait_`), and
  what `WorldSession` and `ChunkStore` do with a `GenericError` (an optimistic edit rolled
  back). That is how the servers refuse a player's send, so it cannot wait for a signature.

**A refused keepalive makes one report** (realtime servers v0.51.0, on dev since 2026-11-27;
test and prod follow). What a client can see, and all this repo may say of it: a keepalive
(26) is accepted only where the player's actor update would be; where the player has no
`access` every keepalive is answered `[3][seq][7]`, unsigned to a player's session and inside
a fleet session's signed bundle; the session stays connected; access granted later admits
the next keepalive within about 6 seconds. So the SDK must keep the keepalives going at the
same rate, change no connection state on the refusal, and tell the game once.

- `Connection` remembers each keepalive under its sequence number (`keepalivesSent_`, written
  only by a keepalive send). `sendNumber_` is 32 bits, the wire's sequence number its low
  byte, so `keepaliveAnswered` can tell that no later message took the number (fewer than
  257 sends since) without any other send writing anything. An answer more than
  `kKeepaliveAnswerWaitMs` (3 s) after the keepalive is not its answer.
- `poll()` sets `GenericError::keepalive`, counts `Stats::keepalivesRefused`, and on
  `UNAUTHORIZED` makes or sustains the report (`keepaliveRefused`, `notPresent_` keyed by
  carried player and actor; `Handlers::notPresent` at the first). `presencePass` at the end
  of `poll()` ends reports: `Accepted` when a keepalive there has gone 3 s without a
  refusal, `Stopped` after `kNotPresentIdleMs` (30 s) without a keepalive. A keepalive or an
  update that names another chunk ends it `Moved` from the sending thread, and `poll()`
  hands that over. The actor's own update coming back from that chunk ends it `Accepted`
  (a player's connection only: that echo is signed, where the refusal is not).
- The 3 s is longer than the 2 s between two of `LocalActorStore`'s keepalives on purpose:
  one lost refusal is answered for by the next keepalive's, and the report does not flap.
  A new assignment forgets which keepalives wait for an answer (`presenceRestart`), since
  the server the connection left answers nothing.
- A player's session is sent the refusal unsigned. The report, the two counters and the
  `keepalive` flag are all it may change. Do not add a reconnect, a token check, a change
  of rate or anything else to that path: 3 forged bytes would then drive it.
- `WorldSession` keeps a keepalive's refusal away from `LocalActorStore::recordError` and
  `ChunkStore::ingestError` (it used to pass every refusal to both, by sequence number
  alone) and records one `SendKind::Heartbeat` error per report in `errors()`. It never
  recorded keepalive sends, so each refusal used to arrive there as an error of unknown or
  stale kind. `LocalActorStore` already kept its rate: nothing in `tick()` reads an error.
  `runKeepalivesKeepTheirRate` (`session_test`) holds that: the same datagrams at the same
  times over 30 simulated seconds, refused or not. A refused update is still recorded each
  time, as before; where a player has no access that is one every keyframe (3 s).
- `FleetSession::onGenericError` makes the report for a carried player. The first one needs
  a verified refusal and `refusedPlayer(sequence)` naming the keepalive's player, as
  `sendRefused` does; once a report stands, any verified refusal of that player's keepalive
  there sustains it, because a busy session (over about 85 messages a second) reuses a
  number too soon to name anyone, and the report would otherwise end as `Accepted` every
  3 s. A keepalive's `UNAUTHORIZED` no longer reaches `sendRefused`. Nothing here ends a
  carry or sends one.
- Reports are capped at `kMaxNotPresentReports` (4,096); past it no new one is made.

**The SDK waits 30 s at most on a server's word** (`kMaxRetryAfterWaitMs`, `retryWaitMs()`
in `core/result.hpp`; the security review of a90ca15, medium). Every place a `retryAfterMs`
or a gateway's "retry in N ms" becomes a wait goes through it: `connectRetryWaitMs`
(`startGameSession`), `graphql::detail::retryAfterMsOf` and `isDroppedReadException` (the
Studio runner's timer, the Studio runtime's and `waitForModBuild`'s sleeps),
`ExecReply::retryAfterMs()` (the kit runtime's `hold`), and `crowdy::bounded()` where an
`ApiFailure` is made or kept (`apiFailureOf`, `Connection::failAssignment`, the dial's
explanation). A new wait on anything a server sent uses `retryWaitMs()`; a test of it
records the wait instead of sleeping (`GameSessionOptions::sleep`). `error_extensions.hpp`
reads a hint past int64 as the largest int64, where the conversion used to be out of range.

**A server's text is untrusted** (the same review, low). `serverText()` makes it one line
of 500 bytes at most; `bounded()` applies it to an `ApiFailure`'s code (64) and message.
Anything new that logs or stores what the Application API or a gateway said passes it
through one of them first. The gateway's HTTP refusal reason (`kRefusalReasonMaxChars` in
`exec.cpp`) has its own loop of the same kind.

**The receive path is measured.** `benchmarks/bench_receive.cpp` (and `benchmarks/README.md`
for the recorded numbers) times `pump()` and `poll()` apart over datagrams sent before the
clock starts. 0.94.0 cost a player 15 to 17 % there (found by CrowdyPy's benchmark of the
vendored core): a `clock_.monotonicMillis()` for every verified notification, and the fleet
frames handled inside the per-message lambda. Keep both off that path: one clock read a
datagram (`now`, used for `lastRecvMs_` and `lastVerifiedMs_`), and anything only a fleet
session receives in an out-of-line member (`admitFleetFrame`). Before a change to
`handleDatagram`, build the tag before it and the change as Release in scratch worktrees, link
the same `bench_receive.cpp` against each, and run them in turn pinned to one core; this
builder has no hardware counters and no valgrind, so removing one thing at a time and
measuring again is the method. Forcing `parseLongSpatial` inline and testing for a
notification first were both tried and measured no gain.

**A receive pass ends.** `receiveBatch` reads `kReceivePassDatagrams` at most, and the network
thread leaves it at the batch in hand once `running_` is false, so housekeeping, the bundle
window and `disconnect()` do not wait on what is arriving. The flood tests do not depend on
speed: `HookedCrypto` sends two datagrams for every HMAC the connection computes, so the
socket never drains, and the disconnect test holds the network thread inside a batch until
`disconnect()`'s debug log line ("disconnect: stopping the network thread") says `running_`
is false. Keep that log line where it is, between the store and the join: the test's
ordering hangs on it. "Never drains" holds only where the loopback hands a datagram over
before `sendto()` returns, so the test asks first (`loopbackIsImmediate`) and makes the
exact-count checks only then; on macOS, or under netem, it checks that both calls return
and that `disconnect()` waited for less than one batch. Every other case in the file sends
through `deliver`, which pumps until `Stats::datagramsReceived` has moved (15 of 15 under
a 5 ms delay and under 3 ms of jitter, in a namespace of its own).

**Why a connection could not be made.** `ApiFailure` (`core/result.hpp`) is the one type:
`replication::AssignmentFailure` and `domains::ExecConnectFailure` are aliases of it.
`ISessionProvider::assignServerOrSayWhy` is what `Connection::doAssign` calls;
`ClientSessionProvider` fills it from `serverStatus().serverWithLeastClientsOutcome` through
`graphql::apiFailureOf`. `ExecAPI::dialer` keeps the last refusal in a `DialRefusal` the
connection reads (`explainDialFailures`), and the dial's failure message carries the code
and the wait so `ExecReply::platformBusy()` and `retryAfterMs()` can read them. A new call
that can be refused `PLATFORM_BUSY` on the way to a connection should hand its caller an
`ApiFailure` the same way.

**What the 0.95.0 release pass did, and what is left** (2026-11-27; CrowdyJS 18.41.0, Application
API v2.90.0, realtime servers v0.51.0 and ck-exec 0.26.1 on every tier that day):

- The pin is CrowdyJS 18.41.0 (`dev/v18.41.0`, 2388502). `schema.gql` is the published SDL with
  v2.90.0, synced **after** the docs site's production deploy carried it (`curl` the SDL and
  `grep -c deleteManagedPlayers` before a sync: it was 0 for two minutes after the deploy's tag,
  and a sync then would have left CrowdyJS's schema ahead, which is the dated group that made
  0.94.0 unpromotable). The matrix lists no schema difference and no dated group.
- Wrapped, each with its document in `operations/`: `AppTokenResponse::userId` on the eight
  selections in `portal.hpp` and `Minecraft.graphql` (`app-token-fields.test.mjs` holds them to
  CrowdyJS's, and its pattern names `userId` now), so the token calls need v2.90.0;
  `ManagedPlayersAPI::removeMany` (CrowdyJS `deleteMany`, aliased in `METHOD_ALIASES` as
  `delete` is to `remove`); the fleet limits on `settings`; `ExecAPI::orgComputeCeiling`
  (its root's "CrowdyJS does not wrap it" classification is gone); and `currentServer` as one
  address (`replication::FleetCurrentServer`, `fleetCurrentServer`, `FleetSession::refreshInput()`,
  `FleetSessionsAPI::refresh(appId, gameTokenId, currentServer)`).
- `replication::connectAddress(server, preferIpv6)` is the one place the address is chosen
  (`Connection::doAssign`, `FleetSession::place` and `applyRefresh`, `fleetCurrentServer`): the
  `ip6` with `preferIpv6`, else the `ip4`, else the `ip6`. CrowdyJS has no `preferIpv6`.
- The rest of 18.41.0 is in `CROSS_CUTTING_BEHAVIORS` with markers (`retry-wait-ceiling`,
  `managed-players-delete-many-limit`, `fleet-current-server-one-address`, `app-token-user-id`,
  `fleet-not-present-report`, `fleet-refresh-input`, `player-datagram-checks`,
  `player-receive-stats`, `binary-relay-dropped-callback`) and four exports of
  `src/fleet/session.ts`. CrowdyJS's player client sends no keepalive of its own, so the
  not-present report on a player's `Connection` and `WorldSession` is native only.
- From 18.41.0's point 9 only the gateway's name was taken: a refused gateway is named by its
  scheme, host and port (`gatewayName` in `exec.cpp`). `callAs` takes a `std::uint64_t`, so it
  has no value to describe.
- `e2e_fleet_session` checks the sign-in's `userId` against the carry's, sends each carried
  player's keepalive where it has access and requires no refusal (step 4b), and its hub step
  takes `CROWDY_FLEET_HUB_NODE_TYPE` / `_KEY` / `_METHOD` for an app without the probe, with
  the player defaulting to the suite's player 0. It passed on dev on 2026-11-27, **the hub step
  included** (ck-exec 0.26.1, `arena` / `m1` / `state`), once a libcurl 8.13.0 was built on this
  builder at `~/.local/opt/curl-ws` (`/tmp/curl-ws` is a link to it, and `/tmp` does not last:
  point `CURL_INCLUDE_DIR` / `CURL_LIBRARY` at the first). Nobody has made a player
  without access live: the refused-keepalive report is proven against the fake server.
- Left: cks-docs has nothing on the refused keepalive, the 30 s ceiling, `removeMany` or
  `orgComputeCeiling`; CrowdyPy re-vendors at `dev/v0.95.0` with its pin at 18.41.0; the
  promotion to test and prod (`promote.mjs --repo CrowdyCPP`), which needs CrowdyJS 18.41.0 at
  the destination, as it is.
- This pass touched `.github/workflows/ci.yml` (the Opus job's `find_package(CrowdyCPP 0.95`),
  a CODEOWNERS path, as every minor bump does.

## The request path finds another address, and connections are kept (0.96.0)

The incident: on 2026-12-01 the platform removed an API instance while live app tokens named
it. Under direct connect `applicationApiUrl` names one instance, its name stopped resolving,
and a game server's per-player clients (requests only: no subscription socket, no realtime
connection) failed every request, token refreshes included, until their players were signed in
again. Three asks came from that server's team (cks-minecraft-mod MC-31, MC-42, MC-44).
`MIGRATION.md` has what a caller sees; this is what a change here must keep.

**An answered refusal is never asked again by the SDK (MC-31).**
`ClientSessionProvider::assignServerOrSayWhy` re-discovers and retries once only when
`serverWithLeastClients` got no answer (`graphql::gotNoAnswer`, below). Anything
the API answered goes back as it is, so the caller waits `retryAfterMs` (`connectRetryWaitMs`).
Do not add a retry, a re-discovery or any other request on an answered refusal, here or in a
new call that can be refused `PLATFORM_BUSY`: the measured cost was a second assignment 174
to 199 ms after a busy answer that named 1300 ms. `WRONG_DATACENTER` is the one answer that
is followed, inside `GraphQLClient`, once.

**The request path's count (MC-42)** is `GraphQLClient::noteReach`, under `endpointMutex_`
with the endpoint it is about:

- Unreachable is `graphql::gotNoAnswer(outcome)`, one rule with CrowdyJS's `gotNoAnswer` and
  CrowdyPy's `got_no_answer` (change the three together): `Network`, `Timeout`, `Protocol`
  other than `ResponseTooLarge` (a body that is not GraphQL), and `Http` 502, 503 or 504,
  which is a gateway's answer when the API behind it is not there (`Http` means the body
  carried no GraphQL errors). A refusal is an answer whatever status it came with: the API's
  busy answer is a 503 with `PLATFORM_BUSY`, kind `GraphQL`, and it resets the count. The
  same rule decides an assignment's one re-discovery and a refresh's resend. For
  `getOutcome` / `getAsync` it is still a transport failure other than `Cancelled` or
  `ResponseTooLarge`: a REST route's own 502 can be the API's answer. `Cancelled` neither
  counts nor resets. An outcome for an endpoint the client has left is ignored (a request
  that named its own, `RequestOptions::endpoint`, included), and `setEndpoint()` resets. A
  new failure kind must be placed in `gotNoAnswer` on purpose.
- The handler runs outside the lock, once, on the thread that delivered the outcome, before
  the caller's callback. `unreachableHandlerRunning_` keeps failures that arrive meanwhile
  from counting, which is what makes "sixteen threads fail together" one re-discovery. The
  async path notes the outcome inside the wrapper that runs under the `AsyncScope`, never
  where the transport completes: there the client may be gone.
- The failed request is not sent again. A timed-out mutation may have been applied.
- `setUnreachableHandler` keeps the count: `installSelfHandlers()` sets the handler again
  after a move of the client.
- The probe (`bootstrapRediscover`) is a separate `GraphQLClient` with no handler, so its
  failures neither count nor recurse. It waits `kRediscoverProbeTimeoutMs` (10 s) at most,
  because it runs on the thread of a request that already waited its own timeout.

**The app of a request-only client** is `ClientConfig::appId`. Nothing else in the client
knows it: `PortalAPI` and `AuthState` hold the token alone, and `activeAppId()` read only the
live connection. `gameClientConfig()` sets it from the token. `bootstrapRediscover` logs once
(`warnedNoAppId_`) when it has no app to ask about.

**No answer is followed onto an address that failed** (`CrowdyClient::rediscoverFrom`).
`graphql::UnreachableAddresses` holds at most 8 addresses for 5 minutes each, keyed by
`addressKey` (host, and the port when it is not the scheme's own), so an instance's `https`
and `wss` URLs are one address. The request path's handler reports the endpoint it could not
reach. An answer that names a remembered address, or the address in use when the caller says
it does not answer (the two-argument `rediscoverEndpoint`), moves the client to
`config_.discoveryUrl` through `moveToDatacenter`, so the rule for a server-named address
holds. The default
probe's answer forgets the shared origin's own entry, because it has just answered; a
caller's `rediscover` callback proves nothing about it. `bool rediscoverEndpoint(appId)`
keeps "an answer naming the address in use is no move" for its callers (the subscription
socket's count, `SERVER_DRAINING`, a failed assignment) and shares the memory. There is no
way back from the shared origin except the next move, and the client cannot control the
clock the memory uses: `rediscover_test` tests the five minutes on the class.

**One rule for an address a server names: `graphql::whyNotFollow(current, candidate)`**
(`crowdy/graphql/estate.hpp`; `mayFollow` is its yes or no; CrowdyJS's `whyNotFollow` in
`src/estate.ts`, phrase for phrase). The security reviews of CrowdyJS and CrowdyPy, made
when their clients began to send a player's bearer to an address a server answer names,
found two gaps in the same-estate rule and one path with no check. This SDK was checked
against the same list on 2026-12-01:

- What the rule refuses: an address that is not an absolute `http`, `https`, `ws` or `wss`
  URL; one outside the estate (`isSameEstate`, the last two labels); any other host when
  either host is an IP literal (`detail::isIpLiteral`: bracketed, or a numeric last label,
  so `127.1`, `2130706433` and `0x7f.0.0.1` count); a host with an empty label (a trailing
  dot: two such names would both reduce to `com.`); `http` or `ws` when the endpoint in
  use is `https` or `wss`; and userinfo, a backslash, a space or a control character, which
  CrowdyJS leaves to `new URL()` and this SDK refuses outright, because the HTTP stack is
  whatever an engine injects and stacks disagree about which host such a URL means.
  `http` to `http` stays allowed: local development.
- **Every path asks it in one place, `CrowdyClient::moveEndpoints`,** for the API address
  and for the WebSocket address when the answer names one, and refuses the whole move when
  either fails: a `WRONG_DATACENTER` answer (the handler calls `moveToDatacenter`), a
  re-discovery's answer (the default probe's and a caller's callback's), the fall back to
  the shared origin, a draining event (which re-discovers), and a refresh's address
  (`followRefreshAddress`). `moveEndpoints` has no switch to skip the rule, on purpose.
- **A move is asked about with `graphql::whyNotMove(current, httpUrl, wsUrl)`**, which asks
  `whyNotFollow` about both addresses and says which was refused. `moveEndpoints` calls it,
  and so does `createCrowdyStudioModRunner(appToken)`'s own `WRONG_DATACENTER` handler,
  which moves a GraphQL client of its own and so cannot go through `moveEndpoints`. Until
  the security review of 2026-12-01 that handler asked `mayFollow` about the API address
  only and never looked at the WebSocket address the answer named. **A new path that moves
  a client on a server's word goes through `moveEndpoints` or calls `whyNotMove`; it never
  writes the two questions out again.** `studio_dock_test` holds the runner's cases.
- **A host is never decoded: one with a percent sign or a byte outside ASCII is refused**
  (the security review's medium finding). `estate.hpp` compares host strings, and libcurl
  decodes a percent-encoded host and converts a name outside ASCII before it connects, so
  the rule could say yes to a string that is dialed as another peer. Before the fix
  `https://ck-va-2%2eprod.crowdedkingdoms.com` was followed from the estate
  (`server_named_address_test` shows it when the check is taken out). The check is on the
  candidate's whole authority (host and port), it refuses a host to itself as well, and an
  IPv6 zone id (`%25eth0`) falls under it. Since 0.96.1 the check is a function of its own,
  `graphql::whyHostNotPlain(url)`, which `execGatewayRefusal` asks as well. CrowdyJS needs
  none of this: `new URL()`
  normalizes the host it compares, and `fetch` dials the same parse. Do not add decoding
  here to "support" such hosts: no address the platform names has one.
- **What was there before:** `moveToDatacenter()` checked the API address with
  `isSameEstate`, so `WRONG_DATACENTER` and re-discovery were bounded to the estate. It had
  the IP-literal gap and no scheme rule, and it never looked at the WebSocket address: a
  server answer could name an API address on the estate and a socket address anywhere.
- **The caller's own re-discovery callback is bounded too** (`ClientConfig::rediscover`):
  its answer goes through `moveEndpoints` like the shared origin's. It was held to the
  estate before 0.96.0 and stays held, now by the whole rule. CrowdyPy bounds it as well;
  CrowdyJS does not yet, which is a follow-up for CrowdyJS. **A security bound is not
  loosened to match a sibling** (Michael, 2026-12-01: one commit of this branch did, on a
  reading of "the caller's word", and the next pass put it back). What IS the caller's
  word and is not asked about: the URLs in `ClientConfig`, `GraphQLClient::setEndpoint`,
  and a bare client's own handlers. Not covered, and worth knowing: the addresses a
  sign-in answer names are used as given to build a client (`gameClientConfig`), and the
  re-discovery probe goes to `discoveryUrl` as configured.
- A refusal is logged once for each address (`refusedAddress_`), and every log line this
  pass added names an address by host and port (`named()`), never the URL: a server-named
  URL can carry userinfo or a query.
- `estate_test` holds the rule case by case (the look-alikes `evil-crowdedkingdoms.com`,
  `crowdedkingdoms.com.evil.tld`, userinfo, a trailing dot, upper case).
  `server_named_address_test` holds each path, and its proof of a refusal is that the
  transport was sent nothing for the address.

**No HTTP redirect is followed.** The curl transport followed up to five, to any `http` or
`https` host (from `https`, to `https`), for every request. Each carries the bearer and,
for a sign-in, a password in the body: a 307 or 308 re-sends the body on every libcurl, and
the `Authorization` header went to another host before 7.58.0 (CVE-2018-1000007) and to
another port or scheme of the same host before 7.83.0 (CVE-2022-27776). The re-discovery
probe carries the bearer to the shared origin through this transport. `CURLOPT_FOLLOWLOCATION`
is 0 now and a 3xx is the response (`http_curl_reuse_test`: the second server is sent
nothing). The WebSocket transport never set it. `IHttpTransport`'s contract says an
injected transport must not follow redirects; nothing can check that.

**The transports say what they trust.** `CURLOPT_SSL_VERIFYPEER` 1 and
`CURLOPT_SSL_VERIFYHOST` 2 are set on every HTTP request (`verifyTls`, beside
`limitProtocols`) and on every WebSocket dial. They are libcurl's defaults; a kept handle is
put back to defaults by `curl_easy_reset` between calls, and what a request that carries the
bearer trusts should not rest on a default (the security review's low finding). No test
covers it: it would take a TLS server with a certificate the machine does not trust.

**A refresh that got no answer is sent again** (cks-minecraft-mod MC-38's SDK half; it did
not exist here before this pass). `PortalAPI::refreshBlocking` and `refreshAsyncFrom`:
`gotNoAnswer`, the token still held (`auth_->token() == held`), the endpoint of the first
send (`RequestOptions::endpoint`, read once), `kAppTokenRefreshResendWaitsMs` (500 and
2,000, CrowdyJS's values), and the last failure reported as `request()` would
(`graphql::throwOutcome`). It rests on Application API v2.95.0 answering the same new token
to a refresh sent again with the old one within a minute; every other mutation is still
sent once, and a new resend needs the server to make it safe first. The blocking form waits
on the calling thread (`setResendWait` for a caller's scheduler and for tests, as
`GameSessionOptions::sleep`), which on the realtime connection's refresh is its network
thread, for 2.5 seconds at most. The async form waits on the Dispatcher with a task that
posts itself again until the time has come (one look per `drain()`, no thread; `drain()`
defers what is posted during it), and without a Dispatcher it does not wait at all. Three
lost sends are three unanswered requests, so the request path re-discovers after the third
while the refresh still reports its failure. `refresh_resend_test` takes about four seconds
because its async cases wait in real time. `RefreshAttempt` holds the GraphQL client weakly:
a transport keeps the completion of a request in flight, the completion keeps the attempt,
and the client keeps the transport, so a strong pointer was a cycle that LeakSanitizer
found in `async_lifetime_test`. State that an async completion keeps must not own the client.

**When an async refresh's caller is told, and when it is not** (the security review's low
finding: "an async refresh whose client or scope is gone mid-flight drops its completion").
Two different things were behind it:

- **The PortalAPI is alive and the refresh cannot go on:** its wait finds no Dispatcher on
  the client (it was taken off), or no client. These ended with no callback. They now
  deliver the failure that began the wait (`abandonRefresh`), once. It is safe because
  both run inside the PortalAPI's `AsyncScope`, so the caller is still there.
- **The PortalAPI is gone** (its `CrowdyClient` was destroyed while the refresh was in
  flight or waiting): the callback still does not run, and **this was left on purpose**.
  The callback is the caller's code and what it captured is the caller's, most often the
  object that owned the client. Running it after that, even to report a failure, runs it
  over freed state that the SDK cannot see. `AsyncScope` is that promise for every async
  call in the SDK (`DomainBase` closes it in its destructor), and a refresh that broke it
  would be the only call that did. Nothing of the SDK's own is touched either way.
- Not covered: a Dispatcher that is destroyed, or never drained, with the wait's task in
  it. A `CrowdyClient` owns its Dispatcher for its life, so this is a bare `GraphQLClient`
  whose owner swapped Dispatchers and dropped the old one.
- `refresh_resend_test` holds all three: told once when the Dispatcher is taken off, not
  told after the PortalAPI is gone, and not told after the whole client is gone.

**Callbacks that outlive a move of the client go through `self_`,** never `this`.
`installSelfHandlers()` rebinds what lives in `gql_`, `rediscover_` and `subscriptions_`.
The session provider lives in the replication client and its connections, which a caller can
hold past a move, so its re-discovery callback reads the `self_` slot (until 0.96.0 it
captured `this` and a reassignment after a move called into the moved-from client).
`moveToDatacenter()` takes `moveMutex_`: a failing request's thread can now move the client,
as the subscription timer and the replication thread could. `config()` is still read without
it.

**A client uses the address its token refresh answers** (`CrowdyClient::followRefreshAddress`).
What a client can see, which is all this repo says of it: from Application API v2.95.1 a
refresh is answered with the address of the instance that answered it while that instance
stays in service, and with another instance's when it is about to be removed. So a refresh answer differs from the address in use in two cases:
the instance is leaving, or the client called through the shared origin. Before v2.95.1 a
refresh answer named an instance chosen anew, another one most of the time, so against an
older API the client moves to another in-service instance at each refresh. That is correct
(each address serves the app) and not harmless for load: the older API picks the instance
with the fewest realtime connections, request-only clients are not in that count, and every
one that follows can land on one instance. MIGRATION and the compatibility page tell such a
caller to set `followRefreshAddress = false` there (corrected 2026-12-02; 0.96.0's tag
carries the first wording). There is no version check. Until
0.96.0 no path read the answer's address (the first report of this pass found that), and a
request-only client stayed on a leaving instance until its name was gone.

- **Every refresh that installs a token follows the address, once, right after the install.**
  `PortalAPI::refresh` / `refreshAsync` tell `PortalAPI::setRefreshedHandler`'s handler
  (`ClientSessionProvider::refreshToken` goes through `portal_.refresh`, so the connection's
  own refresh is covered there). `install=false` tells nobody: `installGameplayRefresh`
  follows the address when it installs, before the reconnect, so the reconnect's assignment
  is the first request at the new address. A new refresh path must do one or the other.
- **The handler lives in a slot of its own** (`PortalAPI::Refreshed`, a `shared_ptr`):
  `refreshAsync`'s completion can outlive the `PortalAPI`, and reads the handler set at that
  time. `CrowdyClient` sets it in `installSelfHandlers()` through `self_`, as the gameplay
  refresh's async callback reaches the client through `self_`.
- **It is a narrower move than `moveToDatacenter()`** (`moveEndpoints(..., everything=false)`):
  the request endpoint and `config_.httpUrl` move now; the subscription client gets
  `setNextEndpoint` (a live socket stays, the next dial goes to the new address); the
  realtime connection is NOT asked to reassign (the refresh put the new token on the server
  it is on, and an API instance's address is not the realtime server's); a hub connection
  dials a gateway and is not touched. Do not make a refresh tear down a socket that works.
- **A socket left behind follows at the next real move.** After a refresh moved the requests,
  a draining event's re-discovery can name the address they are already on.
  `moveEndpoints(everything=true)` then still calls `subscriptions_->setEndpoint`, which
  reconnects a live socket that was dialed elsewhere (`dialedEndpoint_`) even though the
  endpoint is "already current". Without both halves `moveToDatacenter()` answers "already
  there" and the socket sits on a draining instance until it stops.
  `graphql_subscription_test` holds this.
- **The answer is trusted over the remembered addresses, with one exception.** The rules of
  `rediscoverFrom` (avoid what is remembered, fall back to the shared origin) do not apply.
  An answer that names an address this client could not reach in the last five minutes
  (`UnreachableAddresses`) is not followed: the client is on an address that has just
  answered. That, and an address outside the estate, are logged once for each address
  (`refusedRefreshAddress_`). The address in use, or no address, changes nothing and logs
  nothing.
- **A refresh is the way back from the shared origin.** After a fall back to it, the next
  refresh goes through the shared origin and the instance that answers names itself.
- **Kept connections to the address left are not closed at the move.** The transport can be
  shared by clients still using that address, so they age out there (the idle limit below).
- The compared thing is the address (`addressKey`), so `https://host`, `https://host/graphql`
  and `https://HOST:443` are the address in use and move nothing.

**Left as it was, and seen while testing:** a move asks the active connection for a
reassignment (`requestReassignment`), and that includes the move made by a failed
assignment's own re-discovery, so the connection asks for a server once more at its next
housekeeping pass after the retry that already succeeded. `game_session_test` reads the
assignment's own requests with `connectTimeoutMs = 0` for that reason.

**The curl transport's pool (MC-44)** is in `src/graphql/http_curl.cpp`:

- A handle is in the pool or in one call's hands. `returnHandle` resets it
  (`curl_easy_reset` keeps live connections, the DNS cache, TLS sessions and the share
  attachment), so an idle handle holds no pointer into the call it served. The header list
  is freed after the handle is put away.
- At most `kMaxIdleHandles` (8) idle handles; calls in flight are not bounded.
- **Do not put the connection cache in the share object** (`CURL_LOCK_DATA_CONNECT`):
  libcurl's documentation says sharing connections between concurrent threads is not
  supported. The share carries cookies only.
- `didNotReach` (could not resolve, could not connect, TLS connect failure, or a timeout
  with `CURLINFO_PRETRANSFER_TIME` 0) frees the failing handle and every idle one. A failure
  after the connection was made does not.
- libcurl sends a request once more on a new connection when the server closed a kept one
  before any byte of an answer. `http_curl_reuse_test` pins that: a server that dies between
  applying a mutation and answering can receive it twice. Say so wherever kept connections
  are described.
- **A kept connection is used for 30 seconds after its last call** (`kMaxIdleConnectionSeconds`,
  `CURLOPT_MAXAGE_CONN`, libcurl 7.65.0 and later; libcurl's default is 118). The common case
  of the re-send above is a connection the server closed for its age, so the transport stops
  using one before that. Measured on dev on 2026-12-01 (20:07 to 20:20 UTC, read-only, 20
  requests, one easy handle, libcurl 8.5.0 over HTTP/2, `CURLOPT_MAXAGE_CONN` raised to 900
  so libcurl did not close first, `CURLINFO_NUM_CONNECTS` of the call after the idle time):
  the shared origin reused the connection after 5, 15, 30, 35, 40, 45, 50 and 55 seconds idle
  and had closed it after 60, 120 and 300; one instance's own address reused it after 5, 15,
  30, 60 and 120 and had closed it after 300. So the shared origin closes between 55 and 60
  seconds and an instance between 120 and 300, and 30 is half of the shorter. Test and prod
  were not measured. libcurl closes an over-age connection at the next call on that handle,
  so a handle that is never used again keeps its socket until the transport is destroyed or
  a call fails to reach its address; the handles themselves are kept for their DNS cache and
  TLS sessions. No test waits 30 seconds. It was checked by hand on 2026-12-01 against a
  loopback HTTP/1.1 server that counts the connections it accepts: three calls through one
  transport, 20 and then 33 seconds apart, arrived on two connections (reused after 20,
  re-made after 33). These figures stay out of README and MIGRATION, which say the
  behaviour only.
- The file includes `curl/curl.h`, which includes `windows.h` on MSVC: no `std::min` or
  `std::max` in it.
- `http_curl_reuse_test` (POSIX) proves reuse by the server's own count of accepted
  connections, and brings calls together with `holdUntilTogether` instead of sleeping. A
  new case counts connections; it never times a call. The connect-timeout cases are the
  exception, since a timeout is a time: each checks a floor well under its timeout and a
  ceiling of 8 seconds, which is under the 10-second request timeout that a transport
  without the connect timeout would run to.
- **The connection has a timeout of its own (cks-minecraft-mod MC-42, ask 4, added
  2026-12-01 16:30 UTC).** The mod's words: one timeout for the whole request meant a call
  to an address where nothing answers took all of it, 15 seconds for its players' clients,
  and on a local pair 140 calls hung 15 seconds each before all 64 clients had moved.
  `ClientConfig::connectTimeoutMs` → `GraphQLClientConfig::connectTimeoutMs` →
  `HttpRequest::connectTimeoutMs` → `CURLOPT_CONNECTTIMEOUT_MS` (`limitConnectTime`), 5,000
  by default (`graphql::kDefaultConnectTimeoutMs`), the shorter of it and the request's
  timeout, 0 for none. The re-discovery probe and the Studio mod runner's client carry it
  too. libcurl reports `CURLE_OPERATION_TIMEDOUT` for both timeouts; `didNotReach` tells
  them apart by `CURLINFO_PRETRANSFER_TIME` 0, so a connect timeout is `Errc::Timeout`
  (which `gotNoAnswer` counts), says "before a connection was made", and drops the kept
  handles. It covers the name lookup, the TCP connection and the TLS handshake. The test's
  listener accepts nothing and says nothing, dialed over `https`: the kernel completes the
  TCP connection and the handshake is never answered, which is portable. On Linux a second
  case hangs the TCP connection itself (a listener with a backlog of 0 and connections
  already waiting, whose next SYN the kernel drops), asked first with a plain `connect` and
  skipped where a kernel behaves otherwise. `HttpRequest::connectTimeoutMs` is the struct's
  last member so that positional initialization keeps its meaning. An injected transport
  is handed the value and nothing checks that it honors it. Seen and left: the HTTP
  transport does not set `CURLOPT_NOSIGNAL` (the WebSocket one does); with a libcurl built
  on the synchronous resolver, a timeout during the name lookup uses a signal, as the
  request's timeout always has. Looked at again for 0.96.1 and left: "`CURLOPT_NOSIGNAL` on
  the HTTP transport", below.
- One timing run over TLS, from the build machine against dev's shared origin on 2026-12-01,
  six `{ __typename }` requests in a row through one transport: 43 to 50 ms each with the
  transport of 0.95, and 48 ms for the first and 15 to 16 ms for each of the other five
  with the pool. It is the only evidence of reuse over TLS, and it is kept here, out of
  README and MIGRATION.

**The switch.** `ClientConfig::followRefreshAddress` (default true) is CrowdyJS's
`followRefreshAddress`: false installs a refresh's token and moves nothing. The automatic
paths read it (the portal's handler, both gameplay refreshes); a caller's own
`followRefreshAddress(token)` is not stopped by it.

**The release pass of 2026-12-01 (0.96.0): the pin, the schema, and what was written in
headers until 0.96.1.** The dated group and the four header documents below lasted one day:
"0.96.1" after this list says what became of them.

- The pin is CrowdyJS 18.42.0 (`dev/v18.42.0`, eaf8792). The parity tools ran against a
  clone at that tag in `/tmp`, built there, with `CROWDYJS_PATH` set: a sibling checkout on
  another branch is refused ("parity target mismatch"), and `/tmp` does not last.
- `schema.gql` is the published SDL again (`npm run schema:drift` said it had moved:
  v2.91.0's `newOrganizationGraceDays`, an operator's field that nothing here selects). The
  SDL the docs site serves has that field and none of what v2.95.0 added; which Application
  API release it was taken from was not read. Dev and test run v2.95.1 (the release brief's
  word, not checked from here).
- **CrowdyJS 18.42.0's schema is ahead of the published one by what v2.95.0 added**, nine
  differences: the roots `fleetSessions`, `voxelUpdateCount` and `deleteVoxelUpdates`, their
  inputs and answers (`FleetSessionInfo`, `VoxelUpdateSelectionInput`, `VoxelUpdateCount`,
  `DeleteVoxelUpdatesInput`, `DeleteVoxelUpdatesResult`) and
  `OrgManagedPlayerSettings.fleetSessionsOpen`. They are a dated group in `SCHEMA_BASELINE`
  (three `classifySchema` blocks, "2026-12-01, CrowdyCPP 0.96.0"), every one `COVERED`,
  as 0.94.0's fleet group was.
- **They are covered because the calls are wrapped from documents written in the headers**
  (0.94.0's way; codegen validates `operations/` against `schema.gql`, so a document that
  names a field the published SDL lacks cannot be generated, and a generated file is never
  edited by hand): `FleetSessionsAPI::kFleetSessionsDocument` (`list`),
  `VoxelsAPI::kVoxelUpdateCountDocument` and `kDeleteVoxelUpdatesDocument` (`count`,
  `remove`, `removeUntilComplete`), and `ManagedPlayersAPI::kOrgManagedPlayerSettingsDocument`
  (the generated settings document with `fleetSessionsOpen`). Each is CrowdyJS 18.42.0's
  document, as written. The root scan and the audience test read `R"gql(...)gql"` constants.
  `settings()` therefore needs Application API v2.95.0 now, as CrowdyJS 18.42.0's does.
- The audience was read in cks-game-api at `origin/dev` before wrapping: `fleetSessions` is
  behind `OrgTokenAuthGuard` (an org token, or an organization admin's session), and the two
  voxel fields behind `manage_apps` on the app. None is an operator's.
- `voxels().remove` and `removeUntilComplete` are CrowdyJS's `delete` and
  `deleteUntilComplete` (`METHOD_ALIASES`; `delete` is a C++ keyword).
  `removeUntilComplete` has no async twin (`ASYNC_TWIN_WAIVERS`: a blocking loop, as
  `waitForBuild`). Its comments and MIGRATION give no figure for how long one call removes
  or how many chunks it announces: those are the platform's to change.
- `fleetSessions().close` had no guard here to change (CrowdyJS's page guard is a browser
  exclusion): its comments now say an organization admin's session may end any session of
  the organization (Application API v2.95.0).
- The two `NATIVE_FIRST_SURFACES` entries went stale at the re-pin, as written, and are
  gone. In their place: `src/estate.ts` and `src/unreachable-addresses.ts` in
  `CROSS_CUTTING_EXPORT_MODULES`, two more exports mapped (`REDISCOVER_PROBE_TIMEOUT_MS` to
  `graphql::kRediscoverProbeTimeoutMs`, `assertOrganizationServerForOrgToken` a browser
  exclusion), and eleven `CROSS_CUTTING_BEHAVIORS` entries with markers
  (`request-path-unreachable-count`, `request-names-its-endpoint`, `got-no-answer`,
  `request-path-rediscovery`, `request-only-client-app-id`, `rediscover-callers-callback`,
  `refresh-answer-address`, `follow-refresh-address-switch`, `refresh-resend`,
  `voxel-updates-delete-max-calls`, `fleet-session-listing`). Two of them record a
  difference kept on purpose: CrowdyJS moves nothing on a refresh while its realtime
  connection is wanted (its requests and its socket share an instance), and CrowdyJS
  follows its caller's re-discovery callback as given.

**0.96.1 (2026-12-02): the published schema caught up, and 0.96.0 never left dev.** The docs
reached production at about 03:31 UTC, a day after 0.96.0 was tagged. `promote.mjs` to test
had already refused 0.96.0 at `parity:repin` (the dated group stale against the schema of
CrowdyJS `test/v18.42.0`), as 0.94.0 was refused. 0.96.1 is the release that goes through
the tiers. **Test and prod are at 0.95.0** (`test/v0.95.0`, `prod/v0.95.0`): 0.95.1 was
merged to dev and never tagged, and 0.96.0 has `dev/v0.96.0` only, so the promotion of
0.96.1 carries all three, and MIGRATION's 0.96.1 entry says so. What it did, which is the recipe for the next dated group:

1. Checked the served SDL itself, after the docs site's production deploy and not at its
   tag: `curl -s https://docs.crowdedkingdoms.com/schema/application-api.graphql | grep -c deleteVoxelUpdates`
   above 0, then `npm run schema:drift` (it said the SDL had moved).
2. `node scripts/schema-sync.mjs && node scripts/codegen.mjs`. Parity then said
   `schema differences=0 ... stale=9`: every entry of the group stale, as written.
3. Deleted the dated group from `SCHEMA_BASELINE` and left a note in its place.
4. Moved the four documents to `operations/`, copied from the pinned CrowdyJS: the
   `FleetSessions` query appended to `operations/fleetSessions/FleetSessions.graphql`,
   `operations/voxels/VoxelUpdateCount.graphql` and `DeleteVoxelUpdates.graphql` as files,
   and `fleetSessionsOpen` into the settings query of
   `operations/managedPlayers/ManagedPlayers.graphql`. `node scripts/codegen.mjs` again
   (365 operations).
5. Made the header constants aliases of the generated ones under the names 0.96.0
   published (`FleetSessionsAPI::kFleetSessionsDocument` is
   `gen::fleetSessions::kFleetSessionsIsolatedDocument`; `gen::fleetSessions::kFleetSessionsDocument`
   is the whole file, a different thing with nearly the same name). **Compare each generated
   document with the one the last release sent, byte for byte, before committing** (the
   header at the release's tag against `crowdy/generated/operations.hpp`): all four were
   identical. `managed_players_test` holds the settings document equal to the generated one.
6. `node tools/parity/parity.mjs --crowdyjs <checkout at the pin> --strict --write docs/parity-matrix.md`
   (`schema differences=0 ... stale=0`), `npm run check:release`, the builds and `ctest`.
7. A patch version, because generated headers ship. A patch needs no change to the Opus
   job's `find_package(CrowdyCPP 0.96 ...)` or the consumer's: the package's compatibility is
   `SameMinorVersion`.

**A release that carries a dated `SCHEMA_BASELINE` group stays on dev** (0.94.0, 0.96.0: twice
in a week). The group is honest on the day it is written and stale the day the docs reach
production, and the promotion re-syncs the schema from CrowdyJS at the destination, which
already has the fields. Either wait for the published SDL before tagging, or tag on dev
knowing that the patch release that removes the group is the one that is promoted, and say
so in MIGRATION as 0.96.1's entry does.

**`CURLOPT_NOSIGNAL` on the HTTP transport was looked at for 0.96.1 and left, on purpose.**
It is not a few lines that are clearly right:

- libcurl's own words (`libcurl-thread`, 8.13): with several threads, set it to 1 on every
  handle; with it set, "your application needs to deal with the risk of a SIGPIPE (that at
  least the OpenSSL backend can trigger)"; and left at 0 it "does not work in a threaded
  situation", because libcurl saves and restores the process's SIGPIPE handler around each
  call and another thread can be mid-transfer when it is restored.
- So setting it trades one exposure for another. Without it, a libcurl built on the
  synchronous resolver times a name lookup out with SIGALRM (the builder's 8.5.0 reports
  `AsynchDNS`, the threaded resolver, where no signal is used; other builds were not
  looked at), and the SIGPIPE guard is racy. With it, libcurl stops guarding SIGPIPE at all, and whether a write on a
  connection the server closed can raise one depends on the libcurl and the TLS backend.
  libcurl 8.13 writes through its own `send` with `MSG_NOSIGNAL` for OpenSSL
  (`lib/vtls/openssl.c`, `ossl_bio_cf_out_write`); the HTTP transport supports older
  releases, where that was not read. A kept connection the server closed is exactly what
  0.96.0's pool writes to.
- Doing it properly means the SDK also owns SIGPIPE for the length of a call (block it on
  the calling thread and consume a pending one, POSIX only, differently on macOS), or the
  HTTP transport gets a minimum libcurl, or the host application is told to ignore SIGPIPE.
  Each is a decision for Michael, and none can be tested here without a libcurl that
  raises one.
- The WebSocket transport sets `CURLOPT_NOSIGNAL` 1 and has since it was written. It needs
  libcurl 8.13, where the OpenSSL path above applies.

## The player pass (0.97.0 and 0.97.1, cks-minecraft-mod MC-35)

The contract is `SPEC-2026-12-02-player-pass.md` in the workspace's project records (section 8 has the as-built wire and
schema facts) and cks-game-api's `docs/PLAYER-PASS.md`. Application API v2.96.0 and ck-exec
0.27.0 are on dev, test and prod since 2026-12-02, and CrowdyJS 18.43.0 is published on
every tier. **0.97.0 stayed on dev** (`dev/v0.97.0`): it was written the day before, pinned
to CrowdyJS 18.42.0, and its promotion to test was refused (`parity:repin`, `stale=3`)
because `promote.mjs` re-pins to the tier's CrowdyJS and the three native-first entries
were stale against 18.43.0. **0.97.1 is the release that leaves dev**: "0.97.1", below.
The pass was proven live on dev and test with ck-exec's tier smoke and with CrowdyJS
18.43.0's calls. **CrowdyCPP's own calls have not run against a tier.**

- **`ExecConnection::vouch` is explicit, and nothing in the SDK may send frame 0x06 by
  itself.** A host before ck-exec 0.27.0 ends a session that sends a frame it does not
  know. No reconnect hook, no token-refresh hook and no `callAs` path vouches; `exec_test`
  (`testVouch`) checks that connecting, a call and a call-as send no 0x06. For the same
  reason a vouch is not one of the frames a lost connection sends again (`isCall`): the
  second send would end the next session too, and the new connection needs every pass
  anyway.
- **Passes belong to the connection** and expire with the app token they came with. The
  server vouches again after a reconnect and after each token refresh. A connection holds
  a bounded number of passes and drops the one that expires soonest when it is full, so
  `passRequired()` always means "vouch, then call again".
- A pass that is empty or longer than `kExecPlayerPassMaxBytes` (2,048, ck-exec's bound) is
  refused in `Impl::vouch` with the gateway's own code (`PASS_INVALID: ...`), so the caller
  reads one thing. A host ends the session of a vouch it cannot decode.
- `ExecReply::passRequired()` / `passInvalid()` match the code and the colon on a `Denied`
  reply, nothing after it: ck-exec's fixture says the sentence may change, and there are
  already two wordings of `PASS_REQUIRED`.
- **The token answers select `playerPass` since 0.97.1, and that is the floor of every
  sign-in.** `PortalAPI`'s token documents are written in `portal.hpp` (eight selections,
  held to CrowdyJS's `APP_TOKEN_FIELDS` by `tests/parity/app-token-fields.test.mjs`) and
  `operations/portal/Minecraft.graphql` is the ninth. An Application API before v2.96.0
  refuses a selection it does not know, so **from 0.97.1 on every call that answers an app
  token needs v2.96.0** (v2.90.0 through 0.97.0, for `userId`). 0.97.0 left the field out
  on purpose, because production ran v2.95.1 that day; it was added only once v2.96.0 was
  on every tier the release reaches. **A new field on `AppTokenResponse` is a floor for
  every sign-in: add it to the selections only after the Application API that has it is on
  every tier, and say the new floor in MIGRATION, README and `docs/compatibility.md`.**
  `player_pass_test` holds each token call to the selection and to a filled
  `AppTokenResponse::playerPass`.
- `portal().playerPass()` needs the player's app token as the client's bearer; a game
  server calls it on the per-player client it built from that token. `callAsPolicy` /
  `setCallAsPolicy` need a person's session with `manage_apps`. The audience was read in
  cks-game-api's `docs/PLAYER-PASS.md` and its schema at `origin/dev` (79cb03a7): none of
  the three root fields is an operator's.

**0.97.1 (2026-12-02): the pin pass and the schema pass in one, after the published
schema had v2.96.0.** 0.97.0 wrote three documents in its headers and three
`NATIVE_FIRST_SURFACES` entries, and no dated `SCHEMA_BASELINE` group (the published SDL and
CrowdyJS 18.42.0 both lacked v2.96.0, so there was nothing to classify). What 0.97.1 did,
in this order:

1. Checked the served SDL (`curl -s https://docs.crowdedkingdoms.com/schema/application-api.graphql | grep -c setExecCallAsPolicy`
   above 0), `npm run schema:drift` (moved), `node scripts/schema-sync.mjs && node scripts/codegen.mjs`.
2. `npm run parity:repin -- --crowdyjs <a built worktree at dev/v18.43.0>`. It stopped at
   the matrix with `stale=3`: the three native-first entries, which were deleted with a
   note in their place. The class scan lists `ExecConnection.vouch`,
   `PortalAPI.playerPass` and `ExecAPI`'s two policy calls by the same names; four
   `CROSS_CUTTING_BEHAVIORS` entries hold the rest (`exec-pass-refusals`,
   `exec-vouch-frame-and-result`, `player-pass-in-token-answers`,
   `app-token-required-reader`).
3. **`parity:repin` rewrites the old version string wherever it stands in `tests/`**, comments
   included: "0.96.0 (CrowdyJS 18.42.0, ...)" became "18.43.0" in four files. Those say which
   CrowdyJS a feature came from. `git diff tests/` after a re-pin and put such lines back.
4. Moved the documents to `operations/`: `ExecCallAsPolicy` and `SetExecCallAsPolicy` into
   `operations/exec/Exec.graphql`, copied from CrowdyJS. CrowdyJS writes its `PlayerPass`
   document in `portal.ts`, with no file to copy, so `operations/portal/PlayerPass.graphql`
   is this SDK's own text, the one 0.97.0 sent. The header constants are aliases of the
   generated ones. All three compared byte for byte with the headers at `dev/v0.97.0`
   before committing.
5. Added `playerPass` to the eight selections of `portal.hpp` and to
   `operations/portal/Minecraft.graphql`, where CrowdyJS's `APP_TOKEN_FIELDS` has it
   (between `launchUrl` and `runtimeGate`). See the bullet above for what that costs.
6. `graphql::appTokenRequiredOf` and `kAppTokenRequiredCode`: CrowdyJS 18.43.0 exports
   them and nothing in the gate lists an export of `src/errors.ts` this SDK lacks, so
   read `git diff <old tag> <new tag> -- src/errors.ts src/index.ts` at every pin pass.
7. `tools/parity/fixtures/exec-client-frames.json` is byte for byte CrowdyJS 18.43.0's
   copy of ck-exec's file (`cmp`), so the copy 0.97.0 took from ck-exec's open branch is
   the released one.
8. Rewrote the matrix (`schema differences=0 portable gaps=0 unclassified=0 stale=0`),
   `docs/compatibility.md`'s pin by hand, a patch version.
9. **Simulated the promotion before pushing**, which is what 0.96.0 and 0.97.0 lacked. See
   the next paragraph.

**Before a release is pushed, check that it can be promoted.** A release leaves dev only
if strict parity passes against the CrowdyJS of test and of prod, because `promote.mjs`
re-pins to the destination's tag. Two things have refused a promotion: a dated
`SCHEMA_BASELINE` group (0.94.0, 0.96.0) and a native-first entry (0.97.0), each written
because this SDK was ahead of the published schema or of the pinned CrowdyJS on the day.
The check, in a scratch clone of this repository and never in the checkout:

1. Worktrees of CrowdyJS at `test/v<version>` and `prod/v<version>` under `/tmp`
   (`git -C ../CrowdyJS worktree add --detach`), each with `npm ci && npm run build`; remove
   them afterwards.
2. `git clone --no-hardlinks . /tmp/<scratch>`, fetch this repository's `origin/test` and
   `origin/prod` into it, merge the release branch into the tier branch, take the release's
   side of the pin-carrying files on conflict (`docs/compatibility.md`,
   `docs/parity-matrix.md`, `package.json`, the tests that assert the pin, the Studio
   fixtures), then `npm run parity:repin -- --crowdyjs <the tier's worktree>` and
   `CROWDYJS_PATH=<it> npm run check:release`. Then the same from that result into prod.
3. Both must end `stale=0 unclassified=0 portable gaps=0 schema differences=0`. If the
   tier's CrowdyJS is a version this release was not written against, that is the finding:
   fix the release, do not push it and hope.

It is not `promote.mjs` itself: the tool's own merge, its edit of the pin in
`docs/compatibility.md` and its pull request are not exercised.

**What is left after 0.96.0 and 0.96.1** (2026-12-02):

- This pass touched `.github/workflows/ci.yml` (the Opus job's `find_package(CrowdyCPP 0.96`),
  a CODEOWNERS path, as every minor bump does.
- cks-docs has nothing on `ClientConfig::appId`, the request path's re-discovery, the fall
  back to the shared origin, the address a refresh answers, the rule for a server-named
  address or the kept connections.
- CrowdyJS follows its caller's re-discovery callback as given; holding it to the rule is a
  follow-up for CrowdyJS. CrowdyPy re-vendors at the 0.96.1 tag of its tier (0.96.0 exists
  on dev only).
- Nobody has run this against a tier with an instance removed or draining, or against
  Application API v2.95.1 (the proof is the fake transports and the loopback server, one
  timing run and the idle measurement against dev). v2.95.1 is on every tier since
  2026-12-02, prod at 03:16 UTC (the 0.96.1 brief's word, not checked from here). `e2e_fleet_session` has no step for
  `list` or an admin's `close`, and nothing live has called `voxels().count` or `remove`.
- The promotion of 0.96.1 to test and prod: CrowdyJS 18.42.0 is at both destinations
  (`test/v18.42.0`, `prod/v18.42.0`), and `npm run schema:drift` first, as always.
- `execGatewayRefusal` refuses a gateway whose host or port has a percent sign or a byte
  outside ASCII since 0.96.1, by `graphql::whyHostNotPlain`, the function `whyNotFollow`
  asks. It was recorded here as left after 0.96.0's security review. Its other checks are
  still a rule of their own (a hub connect token may also go to the default origin's
  estate and to a loopback pair), and CrowdyJS's copy needs no such case because `new URL`
  normalizes the host it compares; the shared fixture has no such gateway.
- `CURLOPT_NOSIGNAL` on the HTTP transport: left, see above.
- The player pass (0.97.0, 0.97.1): CrowdyCPP's own calls have not run against a tier
  (`vouch`, `playerPass()`, the policy calls, and a sign-in that selects `playerPass`).
  CrowdyPy 0.43.0 vendors 0.97.1.

## Named refusals, player notices and Application API v2.97.0 (0.98.0, cks-minecraft-mod MC-36 and MC-37)

0.98.0 mirrors CrowdyJS 18.44.0 (`dev/v18.44.0`, aa13593c). The realtime half was written
from the wire description in the workspace's project records (`WIRE-v0.52.md`) and from
CrowdyJS's fixture, never from the realtime servers' source. **0.98.0 stays on dev**: see
"The pin, and why 0.98.0 cannot be promoted" below. 0.98.1 is the release that leaves dev.

**What needs what.**

| Platform release | On (2026-12-02) | What of 0.98.0 needs it |
|---|---|---|
| Realtime servers v0.52.0 | dev since 2026-12-03 21:48Z (test and prod run v0.51.0) | An 11-byte refusal that names its player (`GenericError::named`, `sendRefused` by name, the not-present report by name) and `FLEET_PLAYER_CHANGED` (`playerChanged`). An older server ignores capability bits 16 and 32 |
| Application API v2.97.0 | dev (test and prod run v2.96.0) | `fleetSessions().playerChanges`, `usage().orgTokenOperations` (new). **`voxels().count`, `usage().appGraphqlOperations`, `exec().instances`, `exec().status`: these four worked before and are refused HTTP 400 by an older API from 0.98.0 on.** `completeThrough` (the three stored-edits reads fall back), a voxel write refused `PLATFORM_BUSY` |
| ck-exec 0.28.0 | dev (test and prod run 0.27.0) | `ExecReply::startFailed()` is ever true |
| nothing newer | | `fleetSessions().readPlayer`, `RequestOptions::bearer`, `ExecConnection::describe`, `ExecCallAsPolicy::of`, `exec().requiresPass`, `AppTokenResponse::userIdUint64`, `crowdy/version.hpp`, the package's libcurl check |

**What an upgrade changes for a caller who touches nothing.** MIGRATION.md's 0.98.0 entry
and the README's "What an upgrade to 0.98.0 changes" say it for developers; keep the two
and this list true together.

- On realtime servers v0.51.0: two more capability bits in the advertisement (ignored),
  and a fleet session drops a type-3 frame that is not 3 or 11 bytes (a v0.51.0 server
  sends 3). Nothing else. A player's `Connection` reads refusals as before.
- On realtime servers v0.52.0: both requests are on by default, so `sendRefused` fires for
  every verified named refusal (through 0.97.1 only when the sequence number could belong
  to one player, which a busy server rarely saw), also for a player the table no longer
  holds (`carried` false, `userId` 0); `genericError` gets the same refusals with `named`
  and `playerGameTokenId` set and `keepalive` judged for that player; `notPresent` is
  made on a busy session; notices are counted and, with no handler, dropped. 8 more bytes
  for each refusal and each notice are data out.
- On an Application API before v2.97.0: the four calls above are refused; the three
  stored-edits reads make one extra request once for each client (the fallback), then ask
  without the field.
- Everywhere: a 3xx's text is `kRedirectNotFollowed` and its own body is gone; a consumer
  that finds a libcurl without WebSockets fails to configure; the kit runtime does not
  re-send a call answered `START_FAILED`.

**How the realtime half is built** (commit "A fleet session asks for refusals that name
their player..."). `Connection::FleetHooks` is where `Connection` hands a fleet session what
only it reads: `parseFleetRefusal` (3 or 11 bytes exactly, for a fleet session only),
type 61 in `admitFleetFrame`, and `sent(sequence, player, type, heartbeat)` for the send
records. **The id of an 11-byte refusal is read only when the frame verified**
(`e.verified` in the dispatch): an unverified one is delivered exactly as a 3-byte refusal
with the same sequence and code, and `fleet_v052_test` holds that for every fixture case.
`FleetSession::onNamedError` is the named path and `onError` keeps the sequence guess for
three bytes. The send records are 256 rings under `sentMutex_`, each bounded by
`sendRecordsPerSequence()` (`ceil(players x 2,500 / 256) + 4`; players is `maxPlayers`,
1,024 at most; the per-player budget constants are in the .cpp and are CrowdyJS's). The
fixture is `tools/parity/fixtures/fleet-v0.52-frames.json`, CrowdyJS's
`test/unit/fixtures/fleet-v0.52-frames.json` byte for byte (sha256 `2524bebc...6ac9`):
re-copy it when CrowdyJS's changes, never edit it here.

**How the Application API half is built.** Nine documents are written in headers because
the published schema carries v2.96.0: `FleetSessionsAPI::kPlayerChangesDocument`,
`UsageAPI::kAppGraphqlOperationsDocument` and `kOrgTokenOperationsDocument`,
`VoxelsAPI::kVoxelUpdateCountDocument`, `kListVoxelUpdatesByDistanceDocument`,
`kListVoxelUpdatesByDistanceCellsDocument` and `kListVoxelUpdatesByDistanceCellsTimedDocument`,
`ExecAPI::kExecInstancesDocument` and `kExecAppStatusDocument`. Each is the generated
document (or CrowdyJS's) plus what v2.97.0 added. `tests/parity/header-documents.test.mjs`
validates every `R"gql(...)gql"` in `include/crowdy/domains/` against `schema.gql` and holds
the exact refusals (`NEEDS_V2_97`), so a typo fails there. `FleetPlayerRead` needs nothing
new and is generated (`operations/fleetSessions/FleetPlayerRead.graphql`, CrowdyJS's query
with its two fragments written inline, because this repository's operations hold no
shared fragments for them).

- **The fallback is one rule, `graphql::refusedOnlyForUnknownField`** (`schema_floor.hpp`,
  CrowdyJS `src/schema-floor.ts`): every error `GRAPHQL_VALIDATION_FAILED` with graphql's
  own sentence for that field on that type (a suggestion may follow after a space), on a
  400 or a 200. `VoxelsAPI::storedEdits` asks with the header document, and on that
  refusal with the generated one, and remembers in `completeThroughServed_` (a
  `shared_ptr<atomic<bool>>`, because an async completion can outlive the API object; the
  async path holds the GraphQL client weakly so that no cycle forms). Any other refusal is
  the caller's, sent once, nothing remembered. Do not widen the rule: a wider one would
  hide a real refusal behind a second request.
- **A new field on a call a game makes at run time gets a fallback; a new field on an
  operator's or a developer's read gets a floor** (count, the usage calls, instances,
  status: CrowdyJS made the same choice). Say the floor in the header, MIGRATION, the
  README table and `docs/compatibility.md`.
- `readPlayer` sends `RequestOptions::bearer`, which `buildHttpRequest` reads in place of
  the client's token. Nothing is stored and `AuthState` is not touched; the
  WRONG_DATACENTER retry keeps the attempt's own Authorization, as before.
- `session::ChunkStore` still uses the generated cells-timed document, without
  `completeThrough` (CrowdyJS's ChunkStore reads it). Left for a follow-up.

**No redirect, and nothing printed shows a token.** `interpret()` in `graphql_client.cpp`
reads a 3xx first, from any transport, as `Http` with `kRedirectNotFollowed` as body and
message, and never parses what it carried. Both libcurl transports set
`CURLOPT_FOLLOWLOCATION 0`. A caller's transport must hand the 3xx back (`http.hpp`,
`websocket.hpp`); the client cannot see a redirect a transport followed by itself. The
one place a credential could reach text was a hub connection: its URL ends in the connect
token, and a transport's error, a gateway's refusal or a close reason can quote it.
`ExecConnection::Impl::withoutTokenLocked` takes the token out in `loseLocked` and
`onAccessEndedClose`, which every such text passes through, and `describe()` is the line
to log. It finds the token in every form a URL can carry it in: each byte as it is or
percent-encoded, with hex digits of either case, in any mix (a proxy may hand back `%2f`
where this SDK sent `%2F`, or encode a byte this SDK left alone). **Every way that text
leaves the class takes the scrubbed copy: `lastFailure_`, the replies of the pending
calls, and the `onAccessEnded` listeners.** The security review of 0.98.0 found the
listeners were handed the raw close reason (low; fixed before the merge):
a new place that hands a gateway's or a transport's words to the application starts from
`withoutTokenLocked`, never from the event. The SDK's own log lines name addresses by
`graphql::addressKey` and game token ids, never a token. Subscriptions carry the Bearer
in `connection_init`, not in a URL. **A new message built from something a transport or a
server said goes through the same scrub if the connection holds a secret.**

**The package refuses a libcurl without WebSockets** (`cmake/CrowdyCurlWebSocketCheck.cmake`,
included by `CrowdyCPPConfig.cmake.in` when the build had the transport;
`tests/cmake/curl_websocket_check_test.cmake` is its ctest). It knows the version always
and the protocols only sometimes, so the run-time check and the client's error log stay.
**FindCURL's protocol list is pkg-config's, and pkg-config answers for the libcurl it
knows:** with `CURL_INCLUDE_DIR` and `CURL_LIBRARY` at `~/.local/opt/curl-ws`, the list
was still the system's 8.5.0's, and the first version of this check refused a consumer
that linked the right libcurl. `crowdy_curl_known_protocols` takes the list only from
curl's own CMake package (`CURL_CONFIG`) or when pkg-config's libcurl has the version and
the directory of the library that was found. `CROWDY_ALLOW_CURL_WITHOUT_WEBSOCKETS=ON` makes it a warning. CI's Linux image
has libcurl 8.5, so its builds have no curl WebSocket transport and the check is inert
there; it was exercised on the builder against `~/.local/opt/curl-ws` and the system's.

**`crowdy/version.hpp` is written by hand** and `release-version-agreement.test.mjs` holds
it to `project(CrowdyCPP VERSION ...)`: a version bump now touches CMakeLists.txt,
package.json, package-lock.json (twice), `tests/consumer/CMakeLists.txt`, the Opus job in
`.github/workflows/ci.yml` (for a minor), and that header.

### Proven live on dev (2026-12-04)

0.98.0, built from this branch at `78aa186` and installed, ran against dev (all three
realtime servers on v0.52.0, Application API v2.98.2, ck-exec 0.28.0) from a small program
that uses the public API only, in an organization and an app of its own: 69 of 69 checks.
The program, its fixtures helper, its log and its notes for a first-time integrator are in
the workspace's project records (`cpp-live-098`). The security review's low finding (the
`onAccessEnded` listeners' close reason) was fixed in `ccb8c39` before it.

**How to provoke each thing on a new app, with nothing configured.** Use these in a live
test; each was answered on dev within 40 ms:

| Wanted | Do | Answered |
|---|---|---|
| A named refusal for a carried player | `sendVideo` for the player (a new app does not grant video) | `UNAUTHORIZED`, 11 bytes, `messageType` `ClientVideoPacket` |
| The same for an actor update | `sendActorUpdate` for player B under player A's actor, after A has sent under it | `UNAUTHORIZED`, `actorUpdate()` |
| A place without `access` | A chunk beyond 1,000,000,000 on an axis: the world grid ends there, and no grid covers it | An actor update there is refused by name |
| A refused heartbeat, told by `notPresent` | `sendHeartbeat(player, chunk, uuid)` at that place | `keepalive` true, one report, `sendRefused` not called |
| The session's own message refused | `release(0)` | `INVALID_REQUEST`, 11 bytes with id 0, `sessionsOwn()` |
| Named, and not carried | A refused send, then `release(player)` at once | `carried` false, `userId` 0, `sendRefusalsNotCarried` |
| A notice | The player's `safety().block`, `unblock` or `setCommSettings` with the player's token | `what` 6 (`contacts` and `comm`), within about 10 ms of the call's answer, and again 2 s later |

**What does not work as a provocation.** A new grid with no grant does not take `access`
away (any covering grid that grants it is enough, and the world grid covers everything
inside its bound). A heartbeat under another player's actor is not refused: a heartbeat is
held to `access` for its chunk, and an actor update is also held to the actor's owner. A
setting written with the value it has brings no notice and moves no time.

**What the platform does that the docs here now say.** `contacts` and `comm` arrive
together. A block is told to both players. `playerChanges`' `asOf` is 30 s behind the
read, so an answer since the last `asOf` names again whoever changed in that margin (a
player's first sign-in sets the comm time, so every player is in the first answers):
keep the times and compare. An app-state change moves `playerChanges` and brings no
notice until the Application API sends it. A capability switch has reached the server
when `stats().boundControlAcks` has moved.

**Left for a decision** (the proof's notes, points 5 to 13): no SDK wraps
`mintManagedPlayerToken`; there is no hook that hands over a datagram the session dropped;
`FleetPlayerReadSelection` is four positional booleans; `sendRefusalsNamed` counts every
`sendRefused` call, the three-byte ones included.

### The pin, and why 0.98.0 cannot be promoted

The pin is CrowdyJS 18.44.0, the release this one mirrors, as 0.96.0 pinned 18.42.0. The
alternative (stay on 18.43.0 with everything native first) would have listed every new
surface as a native-first entry, each of which goes stale at the next pin, with nothing
checking them against the source they mirror. With 18.44.0 the gate checks the surface for real, and the only thing
ahead of the snapshot is the schema: CrowdyJS copies the Application API's dev schema
(v2.97.0) and `schema.gql` is the published one (v2.96.0, `npm run schema:drift` says
current). The 23 differences are a dated `SCHEMA_BASELINE` group, all covered.

So 0.98.0 cannot leave dev, for two reasons that are one fact seen twice: test and prod
have CrowdyJS 18.43.0 (`promote.mjs` re-pins to the destination's tag, and against 18.43.0
the dated group and the 18.44.0 surfaces are stale), and Application API v2.97.0 is not
there.

**The simulation of 2026-12-02** (a scratch clone, `origin/test` b3219ef and `origin/prod`
0547e9e, both 0.96.1; CrowdyJS worktrees at `test/v18.43.0` 6d39f43e and `prod/v18.43.0`
9de505ba). The merge conflicts in the nine pin-carrying files, as every promotion's does,
and takes the release's side. Then, the same on both tiers:

- `npm run parity:repin` against the tier's CrowdyJS 18.43.0: **refused**,
  `schema differences=0 portable gaps=0 unclassified=0 stale=44`. The 44 are the 23
  entries of the dated schema group (18.43.0's schema is the published one, so nothing
  differs and every entry is stale), the 10 new exports of `src/fleet-wire.ts` and
  `src/fleet/session.ts`, the alias `ExecConnection.toJSON`, and the 10 surfaces of
  18.44.0 (two of them `source missing`: `src/schema-floor.ts` and `src/no-redirect.ts`
  do not exist in 18.43.0). `npm run check:release` fails on the same line.
- `pin-tag.mjs --ref <tier>` and `scripts/ci/assert-default-origin.sh <tier>` pass.
- What if the tier had CrowdyJS 18.44.0: re-pinned against the 18.44.0 worktree in place
  of the tier's, both tiers end `schema differences=23 ... unclassified=0 stale=0` and
  `check:release` passes (60 of 60). So the gate would take 0.98.0 as it is once
  `test/v18.44.0` and `prod/v18.44.0` exist AND the published schema still carries
  v2.96.0. When the published schema carries v2.97.0, `schema:drift` says behind and the
  sync turns the group stale: that is 0.98.1.

**What 0.98.0 waits on, in order:** the mod team's test on dev (the operator's word:
nothing is promoted before it); Application API v2.97.0 and ck-exec 0.28.0 on the tier
(four calls are refused without v2.97.0); realtime servers v0.52.0 on the tier for the
named refusals and the notices (an older server ignores the requests, so this holds
nothing back); CrowdyJS 18.44.0 released on the tier; and the docs site serving the
v2.97.0 schema, after which the release to promote is 0.98.1.

### What to do when the published schema has v2.97

That is 0.98.1, the release that is promoted. It needs the docs site (prod) to serve the
SDL of Application API v2.97.0, and CrowdyJS 18.44.0 (or later) on the destination tier.

1. `npm run schema:drift` says the snapshot is behind. `npm run schema:sync`, then
   `npm run codegen`. `tests/parity/header-documents.test.mjs` now FAILS, on purpose: its
   list names refusals that no longer happen.
2. Move each of the nine documents to `operations/`:
   - `PlayerChanges` into `operations/fleetSessions/` and `OrgTokenOperations` into
     `operations/usage/` (new operations; copy CrowdyJS's files).
   - `AppGraphqlOperations`, `VoxelUpdateCount`, `ExecInstances` and `ExecAppStatus`
     replace the operations of the same name: add what the header document has.
   - The three stored-edits reads need BOTH documents, for the fallback, and the fallback
     sends the same operation name, so `operations/` can hold only one of each pair. Add
     `completeThrough` to the three operations under `operations/voxels/` (the generated
     documents are then the ones that ask with the field), and write the three documents
     WITHOUT it in the header as the fallback's (today's generated text). They validate
     against every schema, so list them in `header-documents.test.mjs` as the fallback's
     documents, which its third test must let through. In `VoxelsAPI` swap the two
     arguments of `storedEdits` / `storedEditsAsync`, and in `api_v297_test` the two
     columns of `testEachHeaderDocumentIsTheGeneratedOnePlusTheField`.
3. Alias each header constant to its generated document (`= gen::...`), as
   `PortalAPI::kPlayerPassDocument` is, and compare each generated document with
   `git show dev/v0.98.0:<header>` byte for byte. A difference in whitespace changes
   nothing for the API; say it in MIGRATION if there is one.
4. Empty `NEEDS_V2_97`: nothing in a header is refused by the published schema any more.
5. Delete the dated group of 2026-12-02 from `SCHEMA_BASELINE` (the gate says each entry
   is stale) and leave the note that it was there, as the earlier groups have.
6. Re-pin if CrowdyJS moved, rewrite the matrix
   (`schema differences=0 portable gaps=0 unclassified=0 stale=0`), `docs/compatibility.md`
   by hand, a patch version (the list under "`crowdy/version.hpp`" above).
7. Simulate the promotion ("Before a release is pushed, check that it can be promoted",
   above) against the CrowdyJS of test and of prod. It passes only when both tiers have
   CrowdyJS 18.44.0 or later.
8. Before promoting to a tier, that tier's Application API must be v2.97.0: four calls
   are refused on an older one. Check `deployed-versions.sh --tier <tier>`.

### 0.99.0 (2026-12-07): the sign-in line

Branch `feat/sign-in-line`. CrowdyJS 18.45.0 is the reference, rule for rule; its security
review's five findings are carried here from the start.

- **`graphql::signInQueueOf(errors)`** (`include/crowdy/graphql/errors.hpp`) is the one reader
  of the refusal: a PLATFORM_BUSY whose `extensions.queue` carries a ticket. The fields are
  parsed in `src/graphql/error_extensions.hpp` into `GraphQLErrorDetail` and kept only when
  each is what it should be: the ticket when `graphql::isQueueTicket` (1 to 512 characters,
  kept byte for byte because it is sent back), the line when `isSignInLineName` (a short
  upper-case word: a game may show it). `line` falls back to `MOJANG` for
  `extensions.reason` "mojang". `platformBusyOf` is unchanged.
- **`isQueueTicket` is the one check of what a ticket is.** The reader, the two sign-ins and
  `signInQueue` ask it. No message holds a ticket: a message names a count, a position and a
  length.
- **`queueTicket` is put in a request only for a ticket** (`PortalAPI::exchangeVars`,
  `minecraftVars(input, withTicket)`), so a sign-in without one sends what 0.98.1 sent.
  `MinecraftSignInParams::queueTicket` is the struct's LAST member: it is an aggregate, and
  a member added anywhere else breaks a program that fills it by position.
- **A sign-in that carried a ticket and is refused because the API has no such field is sent
  once more without it, and the first outcome is dropped** (`PortalAPI::signInOutcome`,
  `signInAsync`, `queueTicketFieldRefused`). An Application API before v2.99.0 answers
  HTTP 400 `BAD_USER_INPUT` with a text that repeats the whole input, the assertion or the
  joined server id included (run on a local boot of v2.96.1 for CrowdyJS). This SDK reads
  the errors of a 400's body, so the refusal arrives as kind GraphQL; the Http branch is
  for a transport that does not hand the body's errors on.
- **`PortalAPI::signInQueue`** (`kSignInQueueMaxTickets`, 1,000). `SignInQueueAsk` copies the
  list, sends the entries that can be tickets in their order, answers the others as expired,
  and checks the answer (as many entries as sent; numbers of 0 or more; booleans), else a
  protocol failure. The document is `operations/portal/SignInQueue.graphql`. It does not
  select `line`: the published schema has no such field.
- **`domains::SignInLine` and `waitInSignInLine`** (`include/crowdy/domains/sign_in_line.hpp`)
  share one rule, `detail::signInLineWaitOf`: the wait on one answer is
  `max(200, retryWaitMs(hint))`, and 1,000 to 1,100 ms when a busy answer named none. Only
  PLATFORM_BUSY is waited on. `SignInLine` is polled (`tick()` after `poll()`), starts no
  thread, and is the only form in a `CROWDY_NO_EXCEPTIONS` build; each try is handed
  `RequestOptions` with a `CancelToken` of its own, which `tick()` cancels when the caller
  cancels and when `maxWaitMs` passes during a try. Its state is a `shared_ptr` the try's
  completion holds weakly, so a destroyed line drops a late answer.
- **A bug the test found while it was written:** `signInAsync` moved `vars` into the
  completion in the same call that used it. The order of a call's arguments is not fixed;
  make what a request needs before the lambda takes its captures.
- **A hint under one millisecond reads as no hint** (`retryAfterMs` is parsed as a whole
  number): the default wait is made. CrowdyJS waits its floor there. Both are over 200 ms.
- **Not wrapped:** `mintManagedPlayerToken`, as before. A game server reads its own
  request's outcome with `signInQueueOf` and gives its own mint to `SignInLine`.
- Tests: `tests/sign_in_line_test.cpp` (25 cases on a scripted transport and a fake clock).
- **The pin is CrowdyJS 18.45.0 at the head of its pull request until `dev/v18.45.0`
  exists**; re-pin to the tag before this leaves draft.

### 0.98.1 (2026-12-06): the published schema caught up, the pin moved, the receive path

Branch `release/0.98.1`. The recipe above, carried out, with three things it did not foresee.

**What was done.** `schema.gql` synced to the published SDL (Application API v2.100.0);
the nine header documents moved to `operations/` and each header constant aliased to its
generated document (`gen::exec::kExecInstancesIsolatedDocument` and
`kExecAppStatusIsolatedDocument` for the two in `Exec.graphql`, which holds many
operations); `NEEDS_V2_97` emptied; the dated group of 2026-12-02 deleted; the pin moved
to CrowdyJS 18.44.1; the version 0.98.1. Eight generated documents are byte for byte the
header text of `dev/v0.98.0`; `ExecInstances` differs in white space (the generator puts
each argument on its own line).

**1. The pinned CrowdyJS must carry the schema `test` and `prod` serve, byte for byte in
canonical form, descriptions included.** CrowdyJS 18.44.0 carried Application API
v2.97.0's schema on dev. A promotion resyncs CrowdyJS's `schema.gql` from the API on the
destination, so on test and prod it would have carried v2.100.0's, and this gate, which
compares the two schemas in both directions and refuses a covered difference that is
gone, could not be green against both: against dev's it read `schema differences=46
unclassified=64 stale=23`, against test's `unclassified=18 stale=23`. CrowdyJS 18.44.1
carries v2.100.0's on every tier. **An argument's description is part of a root field's
signature here**: against a CrowdyJS whose schema lacked twelve argument descriptions
the API had just added, the gate read six `type:` differences. So before a pin, and
before a release is pushed: sync a scratch copy of this snapshot from the Application
API's schema on `test` and on `prod` (`scripts/schema-sync.mjs --game <file>`) and from
the pinned CrowdyJS's `schema.gql`, and compare the three.

**2. The fallback's documents live in the header.** `operations/` holds one document for
each operation name, and the generated stored-edits reads now ask for `completeThrough`.
The same three reads without it are `VoxelsAPI::kListVoxelUpdatesByDistanceFallbackDocument`
and its two siblings: 0.98.0's generated text, byte for byte.
`tests/parity/header-documents.test.mjs` lets exactly those three validate against the
schema and holds them to not asking for the field. `session::ChunkStore`'s catch-up sends
the timed fallback, as it sent the generated document before: it does not read
`completeThrough`, and its floor must not move.

**3. The eighteen root fields of Application API v2.98.0 to v2.100.0** (seat plans, the
sign-in line) are in `ROOT_CLASSIFICATIONS`, none wrapped, as in CrowdyJS 18.44.1: the
operator's seven (also on `sdk-audience.test.mjs`'s platform-only list), support's four,
and seven a game server or a join page calls (`playerSeats`, `seatPlans`,
`redeemSeatCode`, `beginSeatCheckout`, `issueSeatCode`, `releaseSeat`, `signInQueue`).
**The last seven are calls a native game server makes.** They are listed as waivers only
because the matrix reads from CrowdyJS toward this SDK and CrowdyJS has no method for
them. The release that reads the sign-in line wraps `signInQueue`, CrowdyJS first.

**The receive path.** 0.98.0 was 7% slower than 0.97.1 on plain bundles and 9% on signed
ones, for every connection, from one line: the refusal test written inline in
`handleDatagram`. It is `refusalWellFormed` now, out of line (`CROWDY_NOINLINE` in
`connection.cpp`), and `pump` is at 0.97.1's cost again (`benchmarks/README.md`,
"bench_receive (0.98.1)"). Run `bench_receive` against the release before on every change
to `handleDatagram`: no test fails on a slower path.

**Not in 0.98.1, for 0.98.2 with a security review:** the hub connection's scrub is
whole-token only and has no `token=` rule (`src/domains/exec.cpp`, `withoutTokenLocked`),
the refused upgrade's body is cut at 500 characters before the scrub, and a Bearer token
with a line break is handed to libcurl as given (`graphql_client.cpp`). CrowdyJS 18.44.1's
`src/credential-text.ts` is the rule to mirror.

### What is left after 0.98.0

- 0.98.0 ran live on dev on 2026-12-04 ("Proven live on dev", below). Not exercised
  there: `ExecReply::startFailed()` against a hub whose start failed, a voxel write
  refused `PLATFORM_BUSY`, the `completeThrough` fallback against an older Application
  API (dev serves the field), a notice for a change of teams, channels or app state (the
  Application API does not send those to the realtime servers yet), and the case MC-36 is
  for, a carry the realtime server lost while the session still holds it (the proof shows
  its two halves: the server names a player it does not carry, and the table's `carried`).
- `tests/e2e/e2e_fleet_session.cpp` has no step for a named refusal, a notice,
  `playerChanges` or `readPlayer`. The live proof's program is the recipe for them.
- `session::ChunkStore` does not read `completeThrough`.
- Hub calls still have no blocking form and the SDK has two error styles in one flow
  (the live run's points 3 and 4): not changed here.
- cks-docs has no CrowdyCPP page for any of this yet.
- This pass touched `.github/workflows/ci.yml` (the Opus job's `find_package(CrowdyCPP 0.98`),
  a CODEOWNERS path, as every minor bump does, and the request path
  (`graphql_client.cpp`, `websocket_curl.cpp`, `exec.cpp`): the pull request carries a
  `## security-review` heading for the review.

## libcurl WebSockets on Windows (0.95.1)

`src/graphql/websocket_curl.cpp` includes `curl/curl.h`, which includes `windows.h`
on MSVC. `crowdy_websocket_curl` defines `NOMINMAX`, the file defines it again
before that include, and `src/graphql/curl_windows.hpp` (after `<limits>`)
undefines `min` and `max`, because MSVC's `<limits>` restores them. The queued-byte
cap calls `(std::numeric_limits<std::size_t>::max)()`. `tests/windows_curl_max_test.cpp`
compiles that shape with the macros defined; `tests/parity/windows-curl-websocket.test.mjs`
holds the include order. A `#error` in the cpp fires if the macros are still defined.

The configure probe is `try_run`, not `check_cxx_source_runs`. A result of
`FAILED_TO_RUN` (Windows: the debug `libcurl-d.dll` is not on `PATH`, so
`CreateProcess` fails) or exit 127 (the dynamic linker could not load a shared
library) is inconclusive: `cmake/CrowdyCurlWebSockets.cmake` keeps the transport
and CMake warns. Exit 0 builds it. Any other exit after a successful compile
means libcurl did not advertise `ws` and `wss`, and the transport stays out.
A probe that fails to compile also leaves it out. On Windows, configure prepends
the libcurl DLL directories it can see (an import library in `lib/` contributes
the sibling `bin/`, including `debug/bin`) to `PATH` for the probe only, then
restores `PATH`. The factory still checks `ws` and `wss` at run time.
`tests/curl_ws_probe_result.cmake` is the decision table (`ctest -R curl_ws_probe_result`).

Do not switch this probe back to `check_cxx_source_runs`. That macro stores
`FAILED_TO_RUN` as a failed test, the transport disappears, and every
`ExecConnection` then fails `NotConnected` ("no WebSocket transport"). The
symbols check (`curl_ws_recv` / `curl_ws_send`, libcurl 8.13+) stays a compile
check; only the protocol advertisement is a run check.

## Writing tests against `graphql::Json`

Index arrays with `at(i)`. `json[0]` is now a compile error: `operator[]` takes
a `string_view`, and the literal `0` used to bind to it as a null pointer and
segfault in `strlen` at runtime. Iterate with `forEach` / `forEachMember`, never a
loop over `at(i)`: an index into an array of objects or arrays walks from its first
element, so the loop is quadratic (0.79.0 found one chunk's 65,536 voxel states
taking about two billion steps that way). `toMsgpack()` is iterative on purpose:
keep it free of recursion, because a response's depth is the server's to choose.
`fromMsgpack()` decodes peers' and mods' bytes: never write a container key as text
(0.83.0 refuses array, map, binary and extension keys; a key nested in keys was
escaped again at every level, gigabytes from 130 bytes), and keep `dump()` writing
NaN and infinity as `null` rather than failing the whole value.
