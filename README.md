# CrowdyCPP

The official portable C++ SDK for **Crowded Kingdoms**. CrowdyCPP gives native
games typed clients for auth, GraphQL HTTP and WebSocket APIs, and — unlike
the browser-first [CrowdyJS](https://github.com/CrowdedKingdoms/CrowdyJS) SDK —
a **native UDP replication client** that speaks the
[Replication API wire protocol](https://docs.crowdedkingdoms.com/replication-api/intro)
directly to the replication servers, with zero-copy binary framing and no
GraphQL proxy in the hot path.

CrowdyCPP is designed from first principles to be:

- **Portable.** Standard C++20, CMake, Linux/Windows/macOS. No engine types,
  no framework assumptions. Every platform dependency (HTTP, crypto, clock,
  logging, allocation) sits behind a small interface you can replace.
- **High performance.** Steady-state zero heap allocation on the replication
  path, zero-copy datagram parsing, lock-free queues between the network and
  game threads, batched socket I/O, and no exceptions on hot paths.
- **Embeddable.** Usable directly by a native game, and equally designed to be
  wrapped by engine-specific SDKs — see
  [Wrapping CrowdyCPP in engines](#wrapping-crowdycpp-in-engines) for the
  Unreal Engine plan.

CrowdyCPP mirrors the [CrowdyJS](https://github.com/CrowdedKingdoms/CrowdyJS)
API surface (same domains, same two-token model, same error codes) so the
[platform docs](https://docs.crowdedkingdoms.com) and examples translate
directly. Where CrowdyJS routes realtime traffic through the Application API's
GraphQL UDP proxy (a browser constraint), CrowdyCPP opens a raw UDP socket and
implements the
[wire formats](https://docs.crowdedkingdoms.com/replication-api/wire-formats)
and [HMAC scheme](https://docs.crowdedkingdoms.com/replication-api/hmac)
natively.

**v0.101.0: Player AI Agent Studio Hub & Control.** Extends `client.agents()` with owner readiness (`readiness`), session-only model provider consent (`setModelProviderConsent`), searchable external-agent app picker (`externalAgentApps`), active billable model discovery (`availableModels`), per-agent controller ACLs (`controllers`, `controlledAgents`, `setAccessMode`, `grantController`, `revokeController`, `myControllerPolicy`), remote command queue and live telemetry (`sendCommand`, `commands`, `pollCommands`, `ackCommand`, `reportHeartbeat`, `liveStatus`), and per-agent spend caps, usage, and audit history (`usage`, `setSpendCap`, `auditEvents`), requiring Application API v2.109.0. Mirrors CrowdyJS 18.47.0.

**v0.100.0: AI agents.** Adds `client.agents()` for revocable `cka_` credential sign-in (`signIn`, passing the credential per-request only and adopting the 30-minute app token and `playerPass`) plus owner/organization agent and credential management, `apps().setAgentPolicy`, `admin().managedPlayers().list(..., isAgent)`, and public `isAgent` fields across user/profile/safety-report models (Application API v2.108.0). Mirrors CrowdyJS 18.46.1.

**v0.99.0: the sign-in line.** When more players sign in than the platform can take at that moment, a managed player's sign-in is refused `PLATFORM_BUSY` with a place in a line, an estimated wait, and a ticket (Application API v2.99.0). `graphql::signInQueueOf(errors)` reads that refusal; `portal().exchangeManagedPlayerAssertion` and `signInWithMinecraft` take the ticket as `queueTicket`; `portal().signInQueue(tickets)` reads up to 1,000 places in one call; and `domains::SignInLine` (polled, for an engine) and `domains::waitInSignInLine` (blocking) try, tell you the place, wait what the platform asked, and try again. No existing call changes, and a sign-in that is given no ticket sends what 0.98.1 sent. See [the sign-in line](#the-sign-in-line). Mirrors CrowdyJS 18.45.0.

**v0.98.1: 0.98.0 for test and production, and receiving is as fast as in 0.97.1 again.** No call is added or changed, and a program written for 0.98.0 builds and runs as it is. The nine GraphQL documents 0.98.0 wrote in its headers are generated from the published schema, which now carries them: eight are byte for byte what 0.98.0 sent, and `ExecInstances` differs in white space. 0.98.0 received 7% slower than 0.97.1 on every connection (9% with signed bundles), from one line on the receive path; 0.98.1 is back at 0.97.1's speed (`benchmarks/README.md`). The pin is CrowdyJS 18.44.1. 0.98.0 stayed on dev: this is the release to take from `test` and `prod` tags. It needs what 0.98.0 needs: Application API v2.97.0 for four developer calls, realtime servers v0.52.0 for named refusals and notices, ck-exec 0.28.0 for the held-back fields. All three are on every environment since December 6, 2026.

**v0.98.0: a refusal names its player, a game server is told when a carried player changes, and Application API v2.97.0.** A fleet session asks the realtime server for refusals that name the player they are for and for a notice when something changes for a carried player (realtime servers v0.52.0, on dev since December 3, 2026; an older server ignores both requests). `FleetHandlers::sendRefused` then names the player whatever the session's send rate, and `FleetHandlers::playerChanged` says what changed. `fleetSessions().playerChanges` asks the same of the Application API for many players in one call, and `fleetSessions().readPlayer` reads one player's teams, channels, contacts, blocks, and app state in one request with that player's token. The stored-edits reads answer `completeThrough`, `voxels().count` answers `newestCreatedAt`, `exec().instances` takes a filter and lists the instances the platform holds back, and `ExecReply::startFailed()` reads a hub whose own start failed. Four calls need Application API v2.97.0 from this release on (`voxels().count`, `admin().usage().appGraphqlOperations`, `exec().instances`, `exec().status`); it is on dev, and test and production run v2.96.0. Parity pinned to CrowdyJS 18.44.0. See [What an upgrade to 0.98.0 changes](#what-an-upgrade-to-0980-changes) and [MIGRATION.md](MIGRATION.md).

**v0.97.1: every token answer carries the player's pass, and the token calls need Application API v2.96.0.** `portal().mintAppToken`, `exchangeCode`, `refresh`, `exchangeManagedPlayerAssertion`, and `signInWithMinecraft` select `playerPass`, so `AppTokenResponse::playerPass` is filled and a game server vouches with it at sign-in and at each refresh. Those calls need Application API v2.96.0 from this release on (through 0.97.0 they needed v2.90.0); it has been on dev, test, and prod since December 2, 2026. The three documents 0.97.0 wrote in its headers are generated from `operations/`, byte for byte the same, and `graphql::appTokenRequiredOf` is new. Nothing else changed. 0.97.0 did not leave dev, so on test and prod what v0.97.0 lists below arrives with this release. Parity pinned to CrowdyJS 18.43.0. See [MIGRATION.md](MIGRATION.md).

**v0.97.0: the player pass.** An organization's game server can show that a player is signed in before it makes hub calls for that player. `portal().playerPass()` answers a pass for the player's app token (Application API v2.96.0), `ExecConnection::vouch(player, pass, done)` shows it on the server's hub connection (ck-exec 0.27.0), and `ExecReply::passRequired()` and `passInvalid()` read the two refusals. `exec().callAsPolicy` and `setCallAsPolicy` read and choose whether an app requires a pass. The SDK never vouches by itself: a hub server before ck-exec 0.27.0 ends a session that sends the frame. The calls that answer an app token do not select the pass yet, so ask for it after a mint and after each refresh. A sign-out does not end a pass before its expiry, 30 minutes at most. Your code needs no change. Parity pinned to CrowdyJS 18.42.0, which does not carry the pass yet. See [MIGRATION.md](MIGRATION.md).

**v0.96.1: 0.96.0, with its documents generated from the published schema.** Your code needs no change from 0.96.0. The published schema carries what Application API v2.95.0 added, so the four GraphQL documents 0.96.0 wrote in its headers are generated from `operations/`, byte for byte the same. `execGatewayRefusal` refuses a hub gateway whose host has a percent sign or a character outside ASCII, as `graphql::whyNotFollow` does. 0.95.1 and 0.96.0 did not leave dev: on test and prod this is the first release after 0.95.0, and what v0.96.0 and v0.95.1 list below arrives with it. See [MIGRATION.md](MIGRATION.md).

**v0.96.0: a client whose requests get no answer finds another address, and the HTTP transport keeps its connections.** After three requests in a row that do not reach its API endpoint, a client asks the shared origin where its app is served and moves there, with or without a subscription or a realtime connection. A client that only makes requests names its app in `ClientConfig::appId` (`gameClientConfig()` sets it from the app token). An answer that names an address the client just failed to reach is not followed: the client moves to the shared origin instead, and `rediscoverEndpoint(appId, unreachable)` returns what happened. A client also uses the address its token refresh answers (Application API v2.95.1): when a refresh names another address than the one in use, the client's requests go there from the next request on, and an open subscription socket stays where it is. Every move on a server's word is held to one rule (`graphql::whyNotFollow`): the same estate, an IP address only to itself, and never from `https` to `http`. The HTTP transport follows no redirect, and a token refresh that gets no answer is sent again twice at most. `fleetSessions().list` answers an organization's open fleet sessions and an organization admin's `close` ends any of them, `voxels().count`, `remove`, and `removeUntilComplete` count and remove recorded voxel edits, and `managedPlayers().settings()` answers `fleetSessionsOpen` (Application API v2.95.0). A realtime-server assignment that the Application API refused is returned with its `retryAfterMs` and is not asked again at once. The libcurl transport keeps up to 8 idle connections between calls, so a call no longer pays a DNS lookup, a TCP connection, and a TLS handshake each time. Parity pinned to CrowdyJS 18.42.0. See [MIGRATION.md](MIGRATION.md).

**v0.95.1: the libcurl WebSocket transport builds on Windows.** MSVC compiles it, and CMake keeps it when the configure-time `ws`/`wss` probe cannot start (vcpkg's debug `libcurl-d.dll` is not on `PATH`). Your code needs no change. `makeCurlWebSocketTransport()` still returns null unless the linked libcurl is 8.13 or newer and advertises `ws` and `wss`. See [MIGRATION.md](MIGRATION.md).

**v0.95.0: a player's connection checks what it receives, and Application API v2.90.0.** A player's `Connection` delivers only what the realtime server signed for its app, reassigns on `TOKEN_EXPIRED` only when it is verified, reports a refused keepalive once (`Handlers::notPresent`, for realtime servers v0.51.0), and returns from `disconnect()` whatever is arriving. Every app-token answer carries `userId`, so the token calls need Application API v2.90.0. `admin().managedPlayers().removeMany` deletes up to 100 players in one call, a fleet refresh names its server by an `ip4` or an `ip6`, and `exec().orgComputeCeiling` reads an organization's compute ceiling. The SDK waits 30 seconds at most on a server's `retryAfterMs`. Parity pinned to CrowdyJS 18.41.0. See [MIGRATION.md](MIGRATION.md).

**v0.94.1: the fleet session documents come from the published schema.** Your code needs no change. The published schema has carried Application API v2.89.1 since November 26, 2026, so the four documents that 0.94.0 wrote in its headers (`openFleetSession`, `refreshFleetSession`, `closeFleetSession`, and `execConnectAsServer`) are now generated from `operations/`, as every other document is, with the same text. See [MIGRATION.md](MIGRATION.md).

**v0.94.0: fleet sessions for an organization's game servers.** `replication::FleetSession` is one realtime session that a game server opens for itself and uses for every player on that server. `client.fleetSessions()` opens, refreshes, and closes it with the organization's org token, and `exec().connectAsServer` opens the server's hub connection, where `callAs` makes a call for one of the organization's players. Fleet sessions need Application API v2.89.0 or later, realtime servers v0.50.3, and ck-exec 0.25.0 for the hub connection; all three have been on dev, test, and prod since November 26, 2026. Crowded Kingdoms switches fleet sessions on for an organization. CrowdyJS 18.40.0 carries the same feature. See [Game servers: fleet sessions](#game-servers-fleet-sessions) and [MIGRATION.md](MIGRATION.md).

**v0.93.0: a Studio run survives a dropped read and says what each target holds.** A dropped build-status read (no answer, an HTTP 5xx or 429 that is not the API's answer, or `PLATFORM_BUSY`) is a missed poll in `CrowdyStudioModRunner`, the controller's build wait, and `exec().waitForModBuild`; a run's other reads get one more try. Each run target reports `state` (what the platform holds when the run ends), `modId`, `enabled`, `running`, and `blocked`; a blocked mod ends the run `Blocked`. `expectedServerModuleName` / `expectedClientModuleName` pin the module names, `createCrowdyStudioModRunner(appToken)` makes a runner on its own app token (`setAppToken` rotates it), and every run reaches `onDone`. See [MIGRATION.md](MIGRATION.md).

**v0.92.0: the Game API is now the Application API.** The structs that carried its URLs (`AppTokenResponse`, `AppEndpoint`, `GraphQLErrorDetail`, `DatacenterMove`) gain `applicationApiUrl` / `applicationApiWsUrl` beside the `gameApiUrl` / `gameApiWsUrl` members, which hold the same values and are removed on January 1, 2027. The operations select the new fields (needs Application API v2.85.0). See [MIGRATION.md](MIGRATION.md).

**v0.91.0: choose whose voice and video each player receives.** From Buddy v0.49.0, `Connection::setSpeakers(voice, video)` names the actors a session receives spatial voice and webcam video from (`SpeakerList::only`, `everyone`, `keep`); streams a list leaves out are neither sent nor billed. See [MIGRATION.md](MIGRATION.md).

**v0.90.0: a speaker's own voice and video stop coming back.** From Buddy v0.48.0 a session is not sent its own spatial voice and video; `Connection::setOwnMediaEcho(true)` asks for the copy (`ClientCapability::kOwnMediaEcho`) and `false` stops it, for a game that confirms capture by playing back what came round (`Config::ownMediaEcho` is the starting value). The same Buddy counts keepalives as data in. See [MIGRATION.md](MIGRATION.md).

**v0.89.0: an organization's cap of apps.** `graphql::appLimitReachedOf` reads Game API v2.80.0's `APP_LIMIT_REACHED` (an organization without a funded wallet or auto-billing past 10 apps), and `exec().status` reports the compute ceiling an unfunded organization's apps share. Pinned to CrowdyJS 18.35.0.

**v0.88.0: voice and video reach 1 chunk by default; a full channel says so.** A `sendAudio` or `sendVideo` that leaves `SpatialSend::distance` unset now reaches 1 chunk, as in CrowdyJS and CrowdyPy (other sends keep 8). `graphql::groupLimitReachedOf` reads ck-api v2.77.0's `GROUP_LIMIT_REACHED`, a join, an add or a creation past a channel or team cap. Pinned to CrowdyJS 18.34.0. See [MIGRATION.md](MIGRATION.md).

**v0.87.0: a mod knows the Studio revision it runs.** `exec().modBuild` / `modClientBuild` take the Studio project and saved revision a crate is (`ExecStudioSource`), and the build, the mod version and the CLIENT half deployed from it report them; `CrowdyStudioModRunner`, the controller and `CrowdyStudioModRuntime` send them. `exec().modClientStarter` is the platform's CLIENT half starter, which the starter helpers now use (the SDK's copy when a host answers 503), and `crowdyStudio().links()` is the tier's Studio origin and wallet page. Needs ck-api v2.73.0 (CrowdyJS 18.33.0). See [MIGRATION.md](MIGRATION.md).

**v0.86.0: a Studio dock's platform calls.** For a game that docks Agentic Crowdy Studio: `crowdyStudioAgent().liveModding(appId, action)` (the app's Allow Live Modding, which only this call checks) and `models(appId)` (`GET /v1/model/models`, typed, on the client's transports), CrowdyJS's starter projects (`crowdy/studio/starter_projects.hpp`: the CLIENT half's starter byte for byte, and an async create), `CrowdyStudioModRunner` (`crowdy/studio/mod_runner.hpp`: a draft test or live deploy that never blocks the game thread, with per-target build logs, diagnostics, digests and versions) and the tier's Studio and wallet page (`crowdy/studio_origin.hpp`, `CrowdyClient::studioOrigin()`). The Rust diagnostics parser no longer uses `std::regex`, which overflowed small stacks on long lines. Works with every Game API on dev, test and prod. See [MIGRATION.md](MIGRATION.md).

**v0.85.0: a voxel's time is its chunk's whole-chunk write, and responses have limits.** The ChunkStore dates the voxels of a copy by `Chunk.voxelsUpdatedAt` (ck-api v2.70.0, which lets an `updateChunk` or `world.set_chunk` supersede older edits), so a chunk-state or LOD write no longer drops a newer change; `rowAtMs` orders copies. GraphQL responses are limited to `ClientConfig::maxResponseBytes` (128 MiB, decompressed; `Errc::ResponseTooLarge`), the curl transport takes http and https only, and stored-chunk replies are held to `ChunkReadLimits`. Needs ck-api v2.70.0. See [MIGRATION.md](MIGRATION.md).

v0.84.0: ChunkStore v3, and the realtime servers' acknowledgement of bound control frames. The store merges by the server's time: each voxel keeps the value the server confirmed last and when (`confirmedAtMs()`), a change older than it is dropped, a change that arrives while its chunk loads survives the copy, an echo matches by value, and a confirmed change under one of your unanswered edits shows when that edit is refused. `catchUp()` covers every chunk the store holds or knows was never stored (or the boxes you pass), `evict()` and `pruneIf()` prune any view, `hydrateAsync(coord, done)` calls back after a fresh read, a store can run without a `replication::Connection` (`SendFn`), and `IAsyncChunkSource` lets an engine's own HTTP client carry the store's requests. After a server acknowledges the bound forms (`CONTROL_BOUND_ACK`, realtime servers v0.46.0), legacy reconnects and releases are dropped. Needs ck-api v2.69.0 (`VoxelState.updatedAt`). See [MIGRATION.md](MIGRATION.md).

**v0.83.0: hardening.** `Json::fromMsgpack()` refuses container, binary and extension map keys (a nested key blew up memory); `dump()` writes NaN and infinity as `null` in place and `tryDump()` reports what it cannot write; unchanged keyframes of more than 8 actors no longer count as gameplay input; a legacy `COMMAND_RECONNECT` (22) is paced (`Config::legacyReconnectWindowMs`); `voxels().listInRegionCells()` reads only what rebuilds a cell. See [MIGRATION.md](MIGRATION.md).

**v0.82.0: ChunkStore v2.** Region loads run on the store's I/O thread and `tick()` applies them within a budget; a step reads only the slab it uncovers; realtime edits are paced, and one the server refuses or never echoes is undone (`onEditRefused`); uniform chunks keep one type and states share one buffer per chunk; changes are reported once per tick with neighbour flags. Breaking for `ChunkData`'s fields, `setVoxel()`'s return value and `flush()`. See [MIGRATION.md](MIGRATION.md).

**v0.81.0: reconnect commands verify, control frames a capture cannot replay, and `chunkChanged`.** A server's `COMMAND_RECONNECT` verifies again (the HMAC had been computed over the wrong bytes, so none ever did). Against realtime servers v0.45.0 the reconnect and release frames carry a per-assignment nonce under their HMAC, so one captured earlier is refused, and a verified idle release is final without the idle guard. `Handlers::chunkChanged` and `WorldSessionConfig::onChunkChanged` report a chunk a hub's or mod's `world.set_chunk` replaced. See [MIGRATION.md](MIGRATION.md).

**v0.80.0: region reads.** `domains::ChunkRegion` (a cube or a box, a page, `since`) for `chunks().region()`, `regionVoxels()`, `regionVoxelTypes()` and `voxels().listInRegion()`; stable pages; `voxels().list()` pages; `gameApps().nearbyGrids()` returns your own `permissionKeys`. Needs ck-api v2.67.0. See [MIGRATION.md](MIGRATION.md).

**v0.79.0: a replayed idle release, deep and long JSON, lean chunk reads, and a store that keeps what it loaded.** An idle release that arrives within a minute of this client's own gameplay input reassigns instead of ending the session (`Config::idleReleaseGuardMs`), so a release frame captured earlier and sent again cannot end a playing player's session, and `connect()` no longer reassigns right after an idle release. `Json::toMsgpack()` packs any depth without the call stack, and `forEach()` is linear. `chunks().byDistanceVoxels()` and `byDistanceVoxelTypes()` read only what a renderer draws; `getLods()` requires `lodLevels`; `voxels().history()` sends its variables as the operation takes them. ChunkStore loads the whole cube in pages, keeps the chunks it has loaded, puts unechoed local edits back over a stored copy, and `hydrate()` reads one chunk. See [MIGRATION.md](MIGRATION.md).

**v0.78.0: a new account confirms its email, and CrowdyJS 18.27.0.** Since ck-api v2.65.0 a password account made since 2026-11-11 gets no gameplay token until it opens the link registration emailed: `portal().mintAppToken` and the refresh answer `EMAIL_CONFIRMATION_REQUIRED`, read by `graphql::emailConfirmationRequiredOf`. Tell the player to check their inbox, offer `auth().resendConfirmationEmail(email)`, then mint again. Older accounts, managed players, staff, and dev or test accounts made with a provisioning token are not asked. See [MIGRATION.md](MIGRATION.md).

**v0.77.0: a session released for idleness is final, and CrowdyJS 18.26.0.** The replication server ends a session that sends no gameplay input for the app's idle timeout (15 minutes unless `admin().apps().update()` sets `idleTimeoutSeconds`; 0 for never) with `COMMAND_SESSION_RELEASED` reason 5. The connection moves to the new `ConnState::Inactive` and nothing reassigns until `connect()`, which the game calls on the player's next input. App reads and `update()` return `idleTimeoutSeconds` and `effectiveIdleTimeoutSeconds`. It needs ck-api v2.64.0. See [MIGRATION.md](MIGRATION.md).

**v0.76.0: appointed moderators, regions, the consent refusal's reason, and CrowdyJS 18.25.0.** `graphql::safetyModeratorRequiredOf` reads `SAFETY_MODERATOR_REQUIRED` (a player under 18 in an app whose organization appointed no safety moderator), and `admin().apps().get()` / `update()` return `hasSafetyModerator` to the organization's members. `platform().territoryPolicies()` rows carry `regionCode`, and an organization sends a player's `region` where the country is checked by region. `graphql::parentalConsentUnavailableOf` now returns `std::optional<ParentalConsentUnavailable>` with the refusal's `reason`. It needs ck-api v2.61.0 on the tier. See [MIGRATION.md](MIGRATION.md).

**v0.75.0: teen safety, a session from any app token, and CrowdyJS 18.24.0.** `crowdy::startGameSession(token)` starts the realtime session from an app token the game already holds (a mint, a portal exchange, an organization's sign-in, `signInWithMinecraft`). The player's age and country (`auth().registerUser(RegisterUserInput)`, `recordPlayerAge`, `platform().territoryPolicies()`), documents per app, `client.safety()` (voice and video scopes, contacts, blocks, a parent's consent, reports), `client.moderation()`, the app's recording state (`admin().apps().recording`), the Minecraft sign-in and the gate's refusals (`graphql::territoryNotSupportedOf` and the rest). It needs ck-api v2.60.0 on the tier. See [MIGRATION.md](MIGRATION.md).

**v0.74.0: a deploy's dropped node types, and CrowdyJS 18.22.0.** `exec().instances` returns `orphaned`, true for an instance whose node type the app's active version no longer deploys: ck-exec 0.19 stops such an instance at once when a deploy or a rollback drops its type, and keeps its saved state. It needs ck-api v2.58.0 on the tier. See [MIGRATION.md](MIGRATION.md).

**v0.73.0: a send waiting across a reassignment, and CrowdyJS 18.21.0.** An actor or voxel update still waiting for its echo when the connection is reassigned is resent as soon as the new session is connected, rather than at its timeout, since its echo went to the session it left. That is the send's one retry; text is never resent. `WaitOutcome::sessionChanged` is new. See [MIGRATION.md](MIGRATION.md).

**v0.72.0: a session's first awaited send, and CrowdyJS 18.20.0.** Every `*AndWait` retries the first awaited send of a session (the first connect and each reassignment) once, with a fresh sequence, when it is refused `ErrorCode::Unauthorized` or, for the actor and voxel updates the server echoes, when its echo times out: how a realtime server older than v0.42.0 answers a session's first message. v0.42.0 holds that message until the session's permissions load instead. Text's clean timeout is its success and is never retried. `Connection::sessionEpoch()` is new. See [MIGRATION.md](MIGRATION.md).

**v0.71.0: the draining move, and CrowdyJS 18.19.0.** Game API v2.56.0 tells every client of a draining instance where to go and expires the balancer's affinity cookie, so the next request lands on a live instance. CrowdyCPP moves its HTTP origin and its subscription together on `SERVER_DRAINING`, as before, and its cookie jar honours the expiry. No API change. See [MIGRATION.md](MIGRATION.md).

**v0.70.0: communication permissions, and CrowdyJS 18.18.0.** Game API v2.55.0 adds the app-level `use_text_chat` and `use_direct_messages` keys: without them the realtime servers refuse `sendText`, channel messages and direct messages with `ErrorCode::Unauthorized`. Every tier that grants `access` has both unless the app took them away. A managed player's delete now erases its player-side content, and a legal hold refuses it with `LEGAL_HOLD`. See [MIGRATION.md](MIGRATION.md).

**v0.69.0: the Org-Managed Players Addendum, and CrowdyJS 18.17.0.** ck-api v2.53.0 serves org-managed players on every tier, once an admin of the organization has accepted the addendum in Studio; until then its sign-ins and refreshes answer `ORG_LEGAL_ACCEPTANCE_REQUIRED`, which `graphql::orgLegalAcceptanceRequiredOf(errors)` reads, and `admin().managedPlayers().settings()` says where the organization stands. See [MIGRATION.md](MIGRATION.md).

**v0.68.0: org-managed players, and CrowdyJS 18.16.0.** An organization that runs its own accounts signs its players in itself: its server mints a player's app token with an org token, or its sign-in service signs an assertion. A device stores the first with `portal().adoptAppToken(response)` (which refuses an org token: that stays on the organization's server, and this SDK wraps no org-token mint) or trades the second with `portal().exchangeManagedPlayerAssertion(appId, assertion)`. `admin().managedPlayers()` is the organization's administration (players, provisioning, signing keys, the per-app mods switch). See [MIGRATION.md](MIGRATION.md).

**v0.67.4: a voxel edit that waits for the server, and CrowdyJS 18.15.0.** `ChunkStore::setVoxel(..., optimistic = false)` changes nothing locally until the server's echo of the edit arrives (CrowdyJS's `optimistic: false`). CrowdyJS 18.15.0's `udp.sendGenericSpatial` is the browser counterpart of `Connection::sendGenericSpatial`, so a CrowdyCPP client and a browser client exchange app-defined spatial messages both ways (the browser on the binary relay). CI now builds and tests the optional Opus wrapper (`-DCROWDY_WITH_OPUS=ON`). See [MIGRATION.md](MIGRATION.md).

**v0.67.3: CrowdyJS 18.14.0's schema.** The billing descriptions describe the lossless ledger, and `playerWallet().charges()` is deprecated with the field it wraps: read `transactions()`. **v0.67.2: closing a kit drops what it held.** `KitRuntime::close()` unsubscribes, removes its connection listeners, and runs queued callbacks once. `ExecConnection::onReconnect` and `onAccessEnded` return an id for `removeListener`. Still mirrors CrowdyJS 18.13.0. See [MIGRATION.md](MIGRATION.md).

**v0.67.1: the exec socket names a paused app and a switched-off app or type.** `AppPaused`, `AppDisabled`, and `TypeDisabled` replace a bare denial for those three. Still mirrors CrowdyJS 18.13.0. See [MIGRATION.md](MIGRATION.md).

**v0.67.0: `updateGamertag` sends the disambiguation.** `users().updateGamertag(gamertag, disambiguation)` and `updateGamertagAsync` take both halves of the handle. A rename that sent only the gamertag was refused on every tier (`disambiguation` is required). Still mirrors CrowdyJS 18.13.0. See [MIGRATION.md](MIGRATION.md).

**v0.66.0: the economy.** `crowdy/kit/economy.hpp`: `player()`, the caller's own `player`
hub (its key is the runtime's `playerId`), and its views `inventory()`, `wallet()`,
`progression()`, `achievements()`, `quests()`, `crafting()`, `loot()` and `production()`; and
markets by name, `shops().at(key)` (vendors), `market().at(key)` (order books) and
`trades().at(key)` (trades between two players). It lives in hub state and is not a ledger. A
call with an action id refused `unavailable` is sent again. Mirrors CrowdyJS 18.13.0; the
starters need a compute toolchain with ckx-sdk 0.12.1 on the tier (dev: v1.15.0).

**v0.65.0: the genre starters.** Nine more kit modules, one per ck-exec genre starter
(`crowdy/kit/genres.hpp`): `leaderboards().board(name)`, `tables().table(key)` (the caller's hand
as `PrivateState`), `tactics().battle(key)`, `encounters().encounter(key)`,
`minigames().duel(key)` (`throwHand`, CrowdyJS `throw`), `instances().run(key)`,
`arenas().arena(key)`, `racing().race(key)` / `ball(key)` and `territory().map(key)` /
`zone(key)`, each mirroring its hub's topic (`view()`) and sending changes with an action id.
Mirrors CrowdyJS 18.12.0; the starters need a compute toolchain with ckx-sdk 0.11.0 on the
tier.

**v0.64.0: the Game Kit on ck-exec.** `makeKit(client, appId, &connection)` gains typed clients
for the ck-exec starter hubs, the client half of the game kit whose server half is
`ckx_sdk::kit`: `world()` (conditions and resource nodes mirrored, harvests, liveops for
developers), `matchmaking().queue(name)` (parties matched whole), `sessions().open(key)` (lobby
to result), `npcs().area(key)` (mobs, NPCs, players' pets), `topology()` (compose, check, build
and deploy the starters), and `spectate()`, `emotes()` and `shards()`. They share one
`ExecConnection` that paces calls under the gateway's limit, resends only what is safe, and
mirrors topics with resync on gaps, epochs and reconnects; refusals carry the hub's code
(`KitReply::code()`). `ExecConnection::call` takes a per-call timeout, reconnect waits carry
jitter, and `pinGateway` is public. `makeKit` returns a `std::unique_ptr` now. Mirrors CrowdyJS
18.11.0 (see [docs/compatibility.md](docs/compatibility.md)); the starters need a compute
toolchain with ckx-sdk 0.10.0 on the tier. See [MIGRATION.md](MIGRATION.md).

**v0.63.0: bans, the access-ended close, and the block and ban refusals.** Suspending or
blocking a player cuts every access path in scope. `channels().ban(groupId, userId, reason)` /
`unban` and `teams().ban` / `unban` (each with an `Async` twin; the group's `manage_members`
permission) ban a user: joining, requesting to join and being added are refused with
`GROUP_MEMBER_BANNED` until unbanned. `ExecConnection` treats a host's close with
`kExecCloseAccessEnded` (4403, ck-exec 0.16) as final: no reconnect, calls in flight fail `Denied`,
and `onAccessEnded(listener)` hears the host's reason once. `graphql::accountBlockedOf(errors)` reads
`ACCOUNT_BLOCKED` (`blockedUntil` for a timed block) and `groupMemberBannedOf` reads
`GROUP_MEMBER_BANNED`. Mirrors CrowdyJS 18.10.0 (see
[docs/compatibility.md](docs/compatibility.md)). The bans need the ck-api release after v2.43.1;
against an older ck-exec the 4403 handling never fires. See [MIGRATION.md](MIGRATION.md).

**v0.62.0: the input log says what it lost, when to retry, and stops when you cancel.**
Every session from `inputLog().sessions` carries `missingRecords`, the inputs the replication
server accepted that never reached the log. `graphql::inputLogReadRetryable(errors)` names the
two read refusals worth repeating with the same cursor (`INPUT_LOG_TEMPORARILY_UNAVAILABLE`,
`INPUT_LOG_RATE_LIMITED`), and `graphql::inputLogFundsNeededOf` reads what turning replay logging
on needs. Each read has an overload taking a `graphql::CancelToken`, CrowdyJS's `signal`: cancel
a read nobody will see and it ends (`CrowdyCancelledError`, or `GraphQLErrorKind::Cancelled`
asynchronously), freeing its server read share, while the client's timeout still applies. Parity
with CrowdyJS 18.9.0. Needs the ck-api release after v2.40.2. See [MIGRATION.md](MIGRATION.md).

**v0.61.0: builds report their SDK version.** Every build `exec()` returns (`build`,
`buildStatus`, `waitForBuild`, `modBuild`, `modClientBuild`, `modBuildStatus`) carries
`sdkVersion`: the `ckx-sdk` version the platform compiled it against (`crowdy-client-sdk` for a
CLIENT half), whatever version the crate names. Parity with CrowdyJS 18.8.0. Needs ck-api
v2.40.2 or later; an older API refuses the build documents.

**v0.60.0: voice helpers, opcode 140 and voxel edits in WorldSession, wide voxels.**
`crowdy/media/voice_frames.hpp` is an optional voice payload convention shared with CrowdyJS 18.7.0
(a 10-byte header in the audio payload, `VoicePacketizer`, `VoiceJitterBuffer`; both SDKs replay
one fixture), and `-DCROWDY_WITH_OPUS=ON` (default OFF) adds a libopus wrapper
(`crowdy/media/opus.hpp`). `WorldSessionConfig::onVoxel` hears every voxel update after
`chunks()` merged it, and `onGenericSpatial` forwards opcode 140, which the session used to drop.
`ChunkStore` keeps an edit the one-byte 16³ grid cannot hold (a type outside 0-255, a position
outside 0-15) in `ChunkData::overlay` instead of truncating it, and `voxelTypeAt` returns
`std::int16_t`. No wire change. See [MIGRATION.md](MIGRATION.md).

**v0.59.0: the input log.** `client.inputLog().sessions(appId, first, after, filter)` and
`messages(appId, gameTokenId, first, after, filter)` (each with an `Async` twin) read the client
inputs recorded for an app with replay logging on (`App.replayLoggingEnabled`, now selected on every
app read and set with `admin().apps().update`, so it needs ck-api v2.39.0 or later). Game plane:
the app-scoped client. A player reads their own; `manage_apps` reads every session. A messages page
can be short, or empty, while `pageInfo.hasNextPage` is true, so keep paging until it is false. A
message's `body` is standard base64: `crowdy::core::base64Decode` (`crowdy/core/base64.hpp`) gives
the bytes, from the type byte up to the authentication tail, which is not recorded. Pinned to
CrowdyJS 18.6.0. See [MIGRATION.md](MIGRATION.md).

**v0.58.0: channel messages limited by distance.** `Connection::sendRangedChannelMessage(channelId,
uuid, payload, origin, maxDistance)` publishes to a channel so that only members with a live actor in
the connection's app within `maxDistance` chunks of `origin` receive it (straight-line distance
between chunk coordinates, boundary included, 0 to 2147483647; Buddy v0.35.0). Members receive the
ordinary channel notification through `Handlers::channelMessage`. Pinned to CrowdyJS 18.5.0. 0.57.0's
terms and age gate is unchanged. See [MIGRATION.md](MIGRATION.md).

**v0.56.0: chunk loads apply recorded voxel edits.** A hub's or mod's `world.set_voxels`,
`updateVoxel` and realtime voxel updates land in a chunk's edit log, never in its stored
`voxels`; since ck-api `dev/v2.33.0` the chunk reads return each of them as a `voxelStates`
entry. `ChunkStore::ensureAround`'s one `getChunksByDistance` now selects the entries and puts
each over the grid, so a block a hub placed is there after a reload; before, it vanished.
`IChunkSource::chunksAround` reports them in `StoredChunk::voxelStates`. Still pinned to CrowdyJS
18.1.0. See [MIGRATION.md](MIGRATION.md).

**v0.55.0: parity with CrowdyJS 18.1.0, open grids and where a connect token may go.**
`gameApps().setOpenPermissions` / `openPermissions` open a grid to every player with access
(cks-game-api #436): a zone everyone may build in must grant `update_voxel_data` itself now.
`exec().connect` and `connectAsDeveloper` dial only a gateway `execGatewayRefusal` passes (`wss:`
under an `https:` Application API, on the platform's estate; loopback for a loopback Application API), and a
gateway's refusal of the connect token (`HTTP 401`, ck-exec 0.10.0+) is `Denied` again, with its
reason where the transport can read it; `ExecConnection::lastFailure()` says why an attempt
failed. Also carries #134's `<windows.h>` `far` / `near` fix. See [MIGRATION.md](MIGRATION.md).

**v0.54.0: seams for wrapping the native core.** `Config::onEventsReady` wakes an event loop when notifications are waiting (at most once per `poll()` cycle), `IChunkSource` and `IHostElection` let `ChunkStore` and `WorldSession` run over injected durable services (`WorldSessionServices`) instead of a `CrowdyClient`, and `WorldSessionConfig::onText` forwards proximity text the session used to drop. Additive; no wire or parity change (still CrowdyJS 18.0.4). [CrowdyPy](https://github.com/CrowdedKingdoms/CrowdyPy), the Python SDK, binds this release. See [MIGRATION.md](MIGRATION.md).

**v0.53.0: parity with CrowdyJS 18.0.4, chunk write-backs the server refuses.** One chunk
the server refused, or one that kept failing, no longer stops every other chunk from being
written back. `ChunkStore` sends a refused write-back (FORBIDDEN, a validation error,
`retryable: false`, HTTP 400/403/404/413/422) once and drops it, retries one that can clear up
to 5 attempts (0.7/1.4/2.8/5.6 s) and drops it, and reports both through
`onWriteBackFailed`; `flush()` returns a `ChunkFlushResult` that lists what it dropped, and
`pruneBeyond` evicts a refused chunk. The app queries and `createApp` / `updateApp` select
`wildernessWritesOpen` (ck-api `dev/v2.30.0`). See [MIGRATION.md](MIGRATION.md).

**v0.52.0: parity with CrowdyJS 18.0.3, the P3 W5 client security review.** A player takes
back consent to a CLIENT half and trust in its author: `exec().revokeClientModConsent(appId,
modId)` and `revokeAuthorTrust(appId, gridId, authorId)` (and their `…Async` twins; ck-api
`dev/v2.28.0`). The exec connect token is percent-encoded in the gateway URL, as CrowdyJS
encodes it. CrowdyJS's page
now holds a CLIENT half to rules of its own (`grid_permission_check` answers only for the four
code-permission keys, a half's spatial and channel sends go out under a uuid the page derives,
`voxel_set` takes voxels 0-15 of type 0-255, a chunk named a second way is refused, and the glue
caps what it copies out of a module); a native engine that runs CLIENT halves answers its
sandbox's host calls by the same rules. See [MIGRATION.md](MIGRATION.md).

**v0.51.0: the SDK is for normal clients.** It wraps nothing only a super-admin or a platform
operator can call, and is designed for the production environment; org-admin features stay. Gone:
`client.operator_()` (`creditOrgWallet`), `users()` `paginated` / `listConnection` /
`setSuperAdmin` / `setOperator` / `setEarlyAccessOverride` / `updateType` / `forceLogout`,
`admin().organizations().setStatus`, `admin().apps().setVisibility` (use `update` with
`visibility`), `admin().payments()` `checkouts` / `checkoutsConnection` / `paymentEvents` /
`paymentEventsConnection` (`myCheckouts` stays), and `crowdyStudioAgent()` `platformPolicy` /
`setPlatformPolicy` / `setOperatorAppKill`. `admin().quotas().set` refuses a rule naming neither an
app nor an org before any request. Platform tooling calls the API directly. Parity pinned to
CrowdyJS 18.0.1. See [MIGRATION.md](MIGRATION.md).

**v0.50.0: the legacy engines are gone.** ck-exec (`client.exec()`) replaced the Game API's game
model and its automations, Studio compute, player compute and the player model, and the Game API
deleted them (ck-api v2.27.0 on dev), so their C++ surface is removed: `client.gameModel()`,
`client.compute()`, `client.playerModel()`, `client.playerCompute()` (its CLIENT path too: a
mod's CLIENT half replaces it), the Game Kit's blueprints, `deploy()`, engines and model-backed
kits (`makeKit` keeps `social()`; `kit/wire.hpp` and `kit/actions.hpp` stay), the session layer's
`ContainerMirror`, model lint, the quarantine fields of `GraphQLErrorDetail`, the marketplace's
player-code listings and grid attachments, the player wallet's WASM policies and the operator's
compute ceilings. Tier features moved to `admin().appAccess()`. Crowdy Studio's SERVER target is
a ck-exec mod and its CLIENT target that mod's CLIENT half (`CrowdyStudioModRuntime`). Parity
pinned to CrowdyJS 18.0.0. See [MIGRATION.md](MIGRATION.md).

**v0.49.0: ck-exec CLIENT halves (dev-tier preview).** A mod can carry a CLIENT half: browser WASM
built from a `crowdy-client-sdk` crate, which its grid serves to visitors who consent to its
capability hash or trust its author. `client.exec()` adds `modClientBuild`, `modClientDeploy`,
`modClientDelete`, `gridClientMods`, `consentClientMod`, `trustAuthor` and `modClientArtifact`, and
`modClientArtifactBytes`, which hands a native sandbox the module only after checking its SHA-256
against the served digest, its CLIENT ABI (`kExecClientAbiVersion`) and its capability summary.
The SDK runs no WASM itself. Builds and listings select the new CLIENT fields, so they need ck-api
v2.24.0. `LocalActorStore` resends a failed send on the next tick. Parity pinned to CrowdyJS
17.14.0.

**v0.48.0: ck-exec observability (dev-tier preview).** `client.exec()` adds `endpointStats` /
`endpointStatsAsync` (calls per endpoint by outcome, with latency), the `flow` filter on `logs`
(`ExecLogsQuery::flow`) and `flow` on every log line, and `manifestJson` on `versions`.
`ExecReply::rateLimited()` and `retryAfterMs()` expose the gateway's per-player call limit (120
calls per 10 s per app on a host, refused `Busy` with "rate limited: ...; retry in N ms"); the
SDK never retries `Busy`, so wait `retryAfterMs()` before calling again. Parity pinned to
CrowdyJS 17.13.0.

**v0.47.0: ck-exec mods (dev-tier preview).** `client.exec()` adds players' code on grids they
own: `modStarter`, `modBuild` / `waitForModBuild`, `modDeploy`, `modSetEnabled`, `modDelete`,
`mods`, `myMods`, `modLogs`, the marketplace without payments (`modPublish`, `modListings`,
`modUnpublish`, `modInstall`), and for developers `appMods`, `modSwitches` and the kill ladder
`modSetSwitch`. A mod is the node type `execModType(name)` keyed by the grid id. Parity pinned to
CrowdyJS 17.12.0.

**v0.46.0: ck-exec builds (dev-tier preview).** `client.exec()` adds `starters`, `build`,
`buildStatus` and `waitForBuild`, so a game builds its hubs on the platform, and `deploy` takes
the build's id with types naming their `crate`. Parity pinned to CrowdyJS 17.11.0.

**v0.45.0: ck-exec operations (dev-tier preview).** `client.exec()` adds
`connectAsDeveloper` (studio tools and admin endpoints, as `Caller::Developer`), guest `logs`,
`instances`, `versions`, `status`, `activateVersion` (a rollback) and `setEnabled` (the kill
switch). Parity pinned to CrowdyJS 17.10.0.

**v0.44.0: ck-exec (dev-tier preview).** `client.exec().connect(appId, {.nodeType, .key})`
asks the Application API for an execution host and opens a WebSocket to its gateway; the
`ExecConnection` it returns calls hubs and spokes (`call`, `callRaw`), subscribes to their
topics, pings, and reconnects with subscriptions renewed when the host goes away or a call
is answered `Moved`. Payloads are MessagePack: `graphql::Json::toMsgpack` /
`Json::fromMsgpack`. `exec().deploy(...)` deploys an app's nodes. Callbacks run on
`poll()`. Parity pinned to CrowdyJS 17.9.0.

**v0.43.1: an open circuit says why.** `GraphQLErrorDetail::cause` is `watchdog_timeout` when a breaker opened on watchdog kills, and `PlayerFaultCode` includes `CIRCUIT_OPEN`. Parity pinned to CrowdyJS 17.8.0.

**v0.43.0: grids.** `client.grids()` mints grid-scoped tokens and manages grid channels,
and `gameModel().sessions(..., gridId)` lists the games hosted inside a grid (DN-10:
grid scope is app scope intersected with grid confinement). Parity pinned to CrowdyJS
17.7.0.

**v0.42.1: CLIENT_CAPABILITIES actually leaves the client.** 0.42.0 built opcode 29
and `encodeLongSpatial` refused it, so no datagram was sent and a Buddy never
switched to `MESSAGE_BUNDLE_SIGNED`. 0.42.1 accepts 29 in `isLongSpatialLayout`
and sends the advertisement. Same CrowdyJS 17.6.0 pin as 0.42.0.

**v0.42.0: one HMAC per downlink bundle, parity CrowdyJS 17.6.0 (Buddy v0.30.0).**
`Connection` sends `CLIENT_CAPABILITIES` (29, `wire::ClientCapability::kAll`) once the
session is `Connected` and every `Config::advertiseIntervalMs` (15 s) after
(`Config::advertiseCapabilities`, default on; `Connection::sendCapabilities()` for tests).
A Buddy at v0.30.0+ then sends `MESSAGE_BUNDLE_SIGNED` (30): the bundle framing, members
with `containsAuth = 0`, one trailing HMAC over the datagram. `wire::verifySignedBundle`
checks it (always, one per datagram; a mismatch counts in `Stats::hmacFailures`),
`wire::forEachMessage` walks past the tail, and `Stats::signedBundlesReceived` counts them.
Older Buddies ignore 29 and keep the per-member form. Mirrors CrowdyJS 17.6.0.

**v0.41.0: bulk containers, parity CrowdyJS 17.5.0.** `GameModelAPI` gains
`containerStates` / `containerStatesAsync(appId, containerIds)` (the bulk twin of
`containerState`, up to 500 ids); `GmSessionFields` carries `seededContainerCount`
and the container-type selections read `scope`; the generated inputs carry
`SeedContainerInput.bindingKey`, `SeedContainerTypeInput.scope`,
`UpsertContainerTypeInput.scope` and `CreateSessionInput.seedFromApp`, so
`seed()`, `upsertContainerType()` and `createSession()` accept them as-is.
`containersWhere` states the page contract (default 200, max 1,000). Tracks
ck-api v2.6.0; schema re-synced; the 45 stale session waivers are gone.

**v0.40.0: the game-model session system.** `GameModelAPI` gains
`leaveSession`, `setSessionAdmission`, `transferSessionHost`, `endSession`,
`sessionSnapshot`, `sessionEvents`, `sessionInspect` and the typed
`sessionChanged` GraphQL-WS stream; `GmSession` carries admission, capacity,
host / host term, revision and end fields, and the join result is the roster row
(`state`, `incarnation`, `actorUuid`, ...). `leaveSession` REQUIRES the
incarnation the join returned, and presence is the player's Buddy actor — a
session created with `presence = "none"` opts out, which is what
`kit::MatchesKit` does — see `MIGRATION.md`. Schema synced to cks-game-api PR
#319 on top of v2.3.0; parity
pinned to CrowdyJS 17.3.0 with the session surface classified as covered until
the pin moves to 17.4.0.

**v0.39.0: schema synced to ck-api v2.3 (Studio GitHub `repositorySelection`; Crowdy
Games hosting roots), parity CrowdyJS 17.3.0.** The Crowdy Games hosting surface
(CrowdyJS 17.2.0: `client.hosting`, `EmbeddedHost`, the `*HostedGame*` /
`*GamePublish*` roots) and the Studio card's "Create repository on GitHub"
(17.3.0) are browser exclusions — a native client has no browser bundle to
publish and no tab to open. Schema sync and codegen only; no native API change.
Crowdy Games was retired on 2026-10-29. Its hosting surface was browser-only, no
C++ wrapper is planned, and developers now host their games on their own origins.

**v0.38.0: bound GitHub projects save as commits, parity CrowdyJS 17.1.0.**
`CrowdyStudioAPI::saveProject` commits each changed file on a `GITHUB`
project (`crowdyStudioGitHubPutFile` / `DeleteFile` under `expectedCommitSha`)
and keeps `STUDIO` saves on the project revision. `client.crowdyStudioGitHub()`
is the typed transport; `crowdy/studio/github_layout.hpp` maps Studio files
onto the repository layout the API resolved. The hosted settings card stays
a browser exclusion. See [MIGRATION.md](MIGRATION.md).

**v0.37.0: outbound message bundling.** `replication::Connection` packs the
messages a client sends within a short window into one `MESSAGE_BUNDLE`
datagram — the same framing the server has always used on the downlink, now
accepted on the uplink by Buddy v0.27.0+. On by default (`Config::bundleSends`),
window `Config::bundleWindowMs` (1 ms), forced with `Connection::flushSends()`
and at the end of every `WorldSession::tick()`. A lone message is sent
unwrapped, so a client sending one message per window puts the same bytes on
the wire as before. `Stats::datagramsSent` may now be less than
`messagesSent`; `Stats::bundlesSent` counts the wrappers. `bundleSends = false`
is the 0.36 behaviour. See [MIGRATION.md](MIGRATION.md). Parity CrowdyJS 17.1.0.

**v0.36.0: schema synced to ck-api v2.0 (Crowdy Studio GitHub is optional; a
bound repository is the working tree), parity CrowdyJS 17.0.1.** `CrowdyStudioProject`
carries `source` / `githubOwner` / `githubRepo` / `githubBranch` / `githubSha`;
`playerComputeDeploy` takes `projectId` (+ `commitSha`) and no longer accepts
`sourceFilesJson`; `crowdyStudioGitHubLayout` / `Refresh` / `DeleteFile` are new
and were browser exclusions until 0.38.0 wrapped the transport and bound
save. `crowdyStudioGitHubSetAutosave` is gone. Schema sync and codegen only.

**v0.35.0: micro-USD wallet fields, parity CrowdyJS 16.2.0.** Org and player
wallets carry `balanceMicrousd` / `holdsMicrousd`, transactions `amountMicrousd`
/ `balanceAfterMicrousd` (ck-api v1.100.x lossless billing ledger; the cents
fields stay, deprecated). Schema sync and codegen only.

**v0.34.0: the Crowdy Agent orchestrator is gone, parity CrowdyJS 16.0.0.**
The Studio agent is now the in-browser DeepSeek Harness that CrowdyJS docks
beside the web editor and that spends tokens through the metered REST
`/v1/model` endpoint. The 21 `crowdyStudioAgent*` session/run/lease/tool
roots left the API, and with them this SDK's `crowdy/agent/*`, the Studio host
adapter and agent projection, the player-host lease manager and control gate,
`createCrowdyStudioAgentController`, and the agent fields of
`CrowdyStudioIntegrationOptions`. `CrowdyStudioAgentAPI` keeps policy, usage
and operator controls and gains `providerConsent` / `setProviderConsent` /
`modelUsage`. `player_host/` is observation-only. Breaking; see
[MIGRATION.md](MIGRATION.md). Schema synced to the ck-api that carries the
model endpoint; pin is CrowdyJS `16.0.0`.

**v0.33.0: paid commerce off the public schema, parity CrowdyJS 15.12.0.**
`domains::Marketplace` drops `purchaseGrid`, `createGridListing`,
`gridListings`, `setListingPricing`, renew/top-up/refund, seller
onboarding/payouts, and the risk queue. Free publish / acquire / install /
consent / claim stay. Schema synced from the ck-api that unregistered those
fields.

**v0.32.0: nearbyGrids + bindPolicyJson, parity CrowdyJS 15.9.0.** Tracks
ck-api `v1.93.0`. `gameApps().nearbyGrids` lists overlapping grids (id +
bounds only). Studio ops select `bindPolicyJson` on container types
(authoring surface; no live Titan Assault policy writes). Schema synced
to that API; pin is CrowdyJS `15.9.0` at the `dev` merge of that release.

**v0.31.0: async refresh can name the current server.** `portal().refreshAsync(ip4, port)`
is the async twin of the server-aware blocking refresh: it sends
`refreshAppToken(currentServer)` so a proactive refresh can keep the Buddy.
`CrowdyClient::refreshGameplayTokenAsync` uses that overload when the quiesced
connection still has an assignment. Parity was CrowdyJS 15.7.0.

**v0.30.0: webcam video and the server-announced departure.** Tracks CrowdyJS 15.5.0
(Buddy `v0.25.x`, Game API `v1.87.x`). `Connection::sendVideo` sends one fragment and
`sendVideoFrame` fragments a whole encoded frame (`include/crowdy/media/video_frames.hpp`:
the 6-byte header, at most 16 fragments of 1117 bytes, `VideoFrameAssembler` for the
receiving side -- byte-identical to CrowdyJS, seven shared fixture cases).
`Handlers::video` and `Handlers::actorLeft` are dispatched from opcodes 144 and 145;
`WorldSession` forwards audio/video through `WorldSessionConfig::onAudio` / `onVideo`
(it used to swallow both) and removes an announced actor from `actors()` at once,
firing `onLeave` and `onActorLeft`, instead of after the `staleAfterMs` reap. Video is
gated by `use_video_chat` (bit 9), opt-in on the app's tier. The e2e harness gains
`CROWDY_E2E_OWNER_PASSWORD` so it can sign in a tier's real owner.

**v0.29.2: a native client keeps its Buddy across a token refresh.** `refreshToken`
now names the replication server the client is on (`refreshAppToken(currentServer)`,
Game API v1.83.7+) and the connection keeps its socket when the API reports the new
token `authorizedOnCurrentServer`, re-assigning only when it does not. Before, every
30-minute refresh left the client on a Buddy that had never heard of its new token —
mute until the (opt-in) watchdog re-placed it. `ISessionProvider::refreshToken(const
Assignment*)` is a new virtual with a default that forwards to the old form, so
existing providers compile unchanged (and re-assign after every refresh, as before).

**v0.29.1 ships the default origin its tier actually declares.** The generated
`default_origin.hpp` on the `dev` and `test` lines said `prod` — carried there by promotion
merges, which is the hazard the generated-file-plus-gate arrangement exists to catch. So a
consumer of a `dev` or `test` tag that constructed a client with no explicit origin dialled
**production**. That is the one direction worse than shipping no default at all: it is what
an unconfigured consumer gets, and it fails in a way that looks like the product rather
than like a misconfiguration. Fixing the branch was only half of it — this SDK is consumed
as source, so the tag IS the artifact and nothing reached a consumer until this was cut.
Nothing else changed; parity stays pinned to CrowdyJS 15.4.0, because no surface moved.

**v0.27.0 ships a default origin:** a client constructed with no explicit origin
now dials the public CK API for the tier this build was released for, from the
generated `crowdy/default_origin.hpp` — `kDefaultHttpOrigin`, `kDefaultWsOrigin`,
`kDefaultHost` and `kDefaultTier`. The header is written by the operator tooling
from one per-tier declaration and a gate refuses it when it names the wrong tier,
so the default cannot quietly drift from the host that actually serves. An
explicit origin still wins; nothing that configures one changes behaviour.

**v0.26.0 drops the dev auth bypass:** `devLogin` and `devLoginAsync` are gone,
along with `requestLoginLink`'s `devToken` selection, because ck-api deleted all
three — the mirror cannot offer a field the server does not have. Sign in with
`login(email, password)` or create an account with `registerUser`, which is
`register` renamed because C++ cannot name a method after a keyword. Parity is
pinned to CrowdyJS 15.0.0. Breaking for any caller that used the bypass; there
was no other way to remove it.

**v0.24.0 signs with a pre-keyed MAC:** the replication path signed every
datagram with a one-shot HMAC that re-imported the 64-octet token each time,
which was essentially the entire per-datagram CPU cost — encoding is 4 ns,
signing was 1225. `ICrypto::makeHmacSha256()` now supplies a reusable keyed
`IMac`, cutting sign to 319 ns and notification verify to 337 ns, about 1.5x
less CPU for a 200-entity frame. No wire change. Implementing the new method is
optional: providers that do not fall back to the old path unchanged. Numbers
and method in [benchmarks/README.md](benchmarks/README.md).

**v0.23.0 tells backpressure apart from a broken socket:** a full kernel send
buffer now returns the new transient `Errc::WouldBlock` instead of
`Errc::SocketError`, so a client outrunning its send buffer under burst load is
no longer indistinguishable from a genuine socket fault. The POSIX send is
non-blocking to match Winsock and the receive path, `SO_SNDBUF` is configurable
through `ReplicationConfig::socketSendBufferBytes`, and `Connection::Stats`
separates `sendsDeferred` from `sendsFailed`. See [MIGRATION.md](MIGRATION.md) —
callers that switch exhaustively over `Errc` need a new case.

**v0.22.0 builds on Windows again:** line endings are normalised through
`.gitattributes` so a Windows checkout is byte-reproducible, the generated
headers are regenerated from an LF checkout, and the CMake build compiles and
tests under MSVC. Nothing about the API changed — this is the 0.21.0 surface,
buildable on the platform where 0.21.0 was not.

Released from the `dev` branch as `dev/v0.22.0`. Since 2026-08-12 this repo
carries `dev`, `test` and `prod`, and a release tag names the branch it was cut
from; a bare `vX.Y.Z` tag is the retired convention. **v0.20.0 and v0.21.0 were
never tagged on the remote** despite a commit saying they were, which is why the
tier-tag release path and its gates exist. That is history now: releases have
been tagged from `<tier>/vX.Y.Z` since 0.25.0, and as of 2026-08-21 `dev`,
`test` and `prod` are all **0.26.0**. `main` was fast-forwarded to `prod` and
then **deleted** the same day, with every other repo's — a public branch a
consumer can mistake for the release had already cost a wasted defect report.
Derive the current one from
`git tag --sort=v:refname` rather than from this paragraph.

**v0.21.0 invoke fault attribution:** a failed `gameModelInvoke` now reports
whose fault it was and whether repeating it can work, on both channels the
server uses: `fault { code blame retryable }` in band on a rejection, and
`extensions.blame` on the thrown overload refusal. The parity pin is unmoved at
CrowdyJS 14.1.0 `90f4b7bb2562d007aa62d01d4b21abdb76923e9b`, and the release gate
reported zero portable gaps, unclassified differences, and stale
classifications against it.

The schema sync this needed advanced the published SDL by several server
releases, which added ten root fields. They are wrapped here rather than
waived, so the SDK still reaches every field its schema declares. This release
also builds and tests with MSVC again: the embedded agent fixture had outgrown
the 65535-byte limit on a single string literal, and is now emitted as adjacent
literals that concatenate to the identical constant.

**v0.20.0 one origin, movable endpoints:** the release gate reported zero
portable gaps, unclassified differences, and stale classifications against
CrowdyJS 14.1.0 at
`90f4b7bb2562d007aa62d01d4b21abdb76923e9b`. This is not a claim that the
implementations are identical: the generated matrix retains reviewed native
equivalents and browser-only exclusions. Production Agentic Studio uses typed
GraphQL-WS durable events, reconnect gap-fill, and lifetime-safe controller
construction; the native player-host dispatcher has an exact
`IAgentBrowserToolDispatcher` bridge. Native Studio adds the complete
editor/layout/host/control assembly through
`createCrowdyStudioIntegration()`, with nonblocking `poll()` and an explicit
potentially-blocking maintenance lane. See the
[compatibility matrix](docs/compatibility.md) and
[0.16 migration notes](MIGRATION.md).

Older minors (0.7–0.19) are in [MIGRATION.md](MIGRATION.md). The live data
plane is **PostgreSQL + Citus** via `cks-game-api`; `cks-management-api` is
retired. There is one GraphQL origin since 0.20.0.

## Layout

```text
include/crowdy/          public headers
  core/                  bytes, endian, result, clock, logging, allocator interfaces
  wire/                  zero-copy wire codec + HMAC framing (header-only)
  graphql/               GraphQL HTTP + WebSocket transports, JSON, errors
  replication/           native UDP replication client
  session/               world session layer (actors, chunks, inboxes, host)
  kit/                   Game Kit (social helpers, wire codecs, optimistic actions)
  media/                 webcam video fragments and voice payloads (header-only), optional Opus
  player_host/           typed player observations and their schemas
src/                     implementation
include/crowdy/generated/  committed codegen output (operations + enums)
operations/              GraphQL operation documents (codegen input)
schema.gql               the published API SDL snapshot (codegen input)
scripts/                 schema sync + codegen (Node, maintainers only)
tests/                   unit tests (ctest) + env-gated e2e tests
benchmarks/              micro + end-to-end benchmarks
```

## Build

```bash
sudo apt-get install build-essential cmake libcurl4-openssl-dev libssl-dev   # Ubuntu
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build        # unit tests: no network required
```

A clean external clone builds offline: the schema snapshot (`schema.gql`) and
the generated code (`include/crowdy/generated/`) are committed. Only maintainers run the
schema sync / codegen scripts (see [Schema refresh](#schema-refresh-and-codegen)).

Dependencies (all replaceable through interfaces):

| Dependency | Used by | Replaceable via |
|---|---|---|
| libcurl | default HTTP transport | `crowdy::graphql::IHttpTransport` |
| libcurl 8.13+ WebSocket APIs | hub connections (`exec().connect`, `connectAsServer`, `call`, `callAs`, `vouch`) and GraphQL subscriptions | `crowdy::graphql::IWebSocketTransport` |
| OpenSSL (libcrypto) | HMAC-SHA256 | `crowdy::core::ICrypto` |
| yyjson (vendored) | JSON parse/serialize | internal only, not on the UDP path |
| libopus (optional, `CROWDY_WITH_OPUS=ON`) | `crowdy/media/opus.hpp` | any codec: the voice helpers carry opaque frames |

The wire and replication layers depend only on BSD/Winsock sockets and the
`ICrypto` interface — no libcurl, no JSON.

The default HTTP transport works with older supported libcurl releases. Since
0.96.0 it keeps up to 8 idle connections between calls, each with the names
it resolved and its TLS sessions, and drops them when a call does not reach
its address. A kept connection is used again for 30 seconds after its last
call (libcurl 7.65.0 and later); after that the next call opens a new one,
so the transport does not send on a connection the server is about to close
for its age. A request waits 5 seconds for its connection by default
(`ClientConfig::connectTimeoutMs`), apart from `ClientConfig::timeoutMs` for
the whole request, so a call to an address where nothing answers fails as a
timeout after that long and counts toward re-discovery; 0 sets no connect
timeout. It follows no HTTP redirect, and neither does the WebSocket
transport: a request carries a Bearer token, and a hub connection's URL ends
in its connect token. A transport you inject must not follow redirects
either: hand the 3xx back as the response it is. The client reads a 3xx from
any transport as a failure (`GraphQLErrorKind::Http`, the 3xx as
`httpStatus`, and `graphql::kRedirectNotFollowed` as the text), and never
reads what the redirect carried. It cannot see a redirect that a transport
followed by itself. A transport is one pool and one cookie jar: clients that share a
transport through `ClientConfig::transport` share both. The
optional default WebSocket backend requires libcurl 8.13+ because older
releases do not provide the fragmented-message semantics it needs. CMake
feature-detects that backend. It is left out when those APIs are missing, when
a probe that actually runs reports no `ws` or `wss`, or when
`CROWDY_WITH_CURL_WEBSOCKETS=OFF`. A probe that cannot start (on Windows,
vcpkg's debug DLL is often not on `PATH`) does not count as "no WebSockets":
the transport is built, and `makeCurlWebSocketTransport()` checks the linked
libcurl at run time. On Windows the transport is compiled with `NOMINMAX`, so
`windows.h`'s `max` macro does not break it. Injected engine transports
continue to work on Linux, macOS, and Windows. The factory also checks that
the linked libcurl is 8.13+ and actually advertises both `ws` and `wss`, since
some distributions expose the APIs while compiling those protocols out.

**Hub connections need that libcurl too, and a consumer must link the same one.** The
installed package finds libcurl again when your project calls `find_package(CrowdyCPP)`.
If it finds another libcurl than the SDK was built with (the system's, when your project
does not pass the same `CMAKE_PREFIX_PATH`, or `CURL_INCLUDE_DIR` and `CURL_LIBRARY`), the
program links and then has no WebSocket transport at run time. Since 0.98.0 the package
refuses that at configure time: a libcurl older than 8.13, or one that says it has no
`ws` and `wss`, fails `find_package` with a message that names what it found.
`-DCROWDY_ALLOW_CURL_WITHOUT_WEBSOCKETS=ON` turns the failure into a warning, for a
program that sets `ClientConfig::webSocketTransport` itself. CMake cannot always tell
which protocols a libcurl has, so check `graphql::curlWebSocketTransportAvailable()` at
startup as well. A `CrowdyClient` that starts without a transport its build has logs an
error that says so.

`CROWDY_WITH_OPUS=ON` (default OFF) builds `crowdy/media/opus.hpp`'s libopus wrapper as the
target `crowdy_opus`, which `CrowdyCPP::crowdy` then links and which defines `CROWDY_HAS_OPUS`.
libopus is found through its CMake package (vcpkg, `-DCMAKE_PREFIX_PATH`), else pkg-config
(`libopus-dev`, Homebrew), else a plain header and library search; the installed package finds
it the same way. Configuring it ON without libopus fails. The default build needs neither Opus
nor network, and without the option the header declares only `kOpusAvailable = false`.

`CROWDY_NO_EXCEPTIONS=ON` creates a reduced strict `-fno-exceptions` package:
core GraphQL outcomes, auth/portal, replication, non-authoring domains, and
session stores remain available. The independent Crowdy Studio pane-layout
header remains available. Crowdy Studio project models/API/controller,
Agent/controller, player-host and Game Kit headers are not installed because
their validation contracts throw. Blocking GraphQL failures return an invalid `Json`; use
`*Async` callbacks for typed details. Injected transports must not throw
across the SDK boundary.

## Quick start

```cpp
#include <crowdy/crowdy.hpp>

int main() {
  const std::string appId = "42";  // GraphQL BigInt stays a decimal string.

  // 1) Identity client on the shared entry origin.
  crowdy::CrowdyClient identity(crowdy::ClientConfig{
      .httpUrl = "https://ck.example.com",
  });
  // devLogin was REMOVED in 0.26.0 (ck-api deleted it on every tier).
  // registerUser is `register` renamed, because C++ cannot name a method after a keyword.
  auto login = identity.auth().login("player@example.com", "correct-horse-battery");

  // 2) Mint an app-scoped token. Any app token works from here on: a portal
  //    exchange, an organization's sign-in, portal().signInWithMinecraft(...).
  auto minted = identity.portal().mintAppToken(appId);

  // 3) Start the game session from it: the per-game client on the app's OWN
  //    datacenter (the token's gameApiUrl, where its shards are, with the shared
  //    discoveryUrl to fall back to), holding the token, and the native
  //    replication connection signed with it (assigns a server, installs the UDP
  //    session, waits for session-ready). Handlers fire from your poll().
  crowdy::GameSessionOptions options;
  options.handlers.actorUpdate = [](const crowdy::replication::SpatialNotification& u) {
    // u.uuid, u.chunk, u.payload (span over the datagram — copy if you keep it)
  };
  crowdy::GameSession session = crowdy::startGameSession(minted, std::move(options));
  if (!session.ok()) return 3;  // session.status says why
  crowdy::CrowdyClient& game = *session.client;  // the app token's calls: game.safety(), game.chunks()
  auto conn = session.connection;

  // 4) Join the world.
  conn->sendActorUpdate({.chunk = {0, 0, 0},
                         .uuid = myActorUuid,
                         .payload = poseBytes,
                         .distance = 8,
                         .decay = crowdy::wire::DecayRate::Exponential});

  // 5) Pump notifications from your game loop (or use the owned-thread mode).
  while (running) {
    conn->poll();
    // Inactive (0.77.0): released after the app's idle timeout without gameplay input.
    // Reconnect on the player's next input with conn->connect().
    if (conn->state() == crowdy::replication::ConnState::Failed ||
        conn->state() == crowdy::replication::ConnState::Closed) {
      return 4;
    }
  }
}
```

The full lifecycle (tokens, server assignment, reconnect commands, token
refresh) is documented in
[Authenticate and assign](https://docs.crowdedkingdoms.com/replication-api/authenticate-and-assign)
and handled by `crowdy::replication` automatically.

### Generic GraphQL subscriptions

`GraphQLSubscriptionClient` implements `graphql-transport-ws` for portable
push APIs. It normalizes an HTTP(S) API URL to one WS(S) `/graphql` endpoint,
authenticates with the shared token in `connection_init`, bounds UTF-8 JSON
messages, and replays active operations after capped jittered reconnects.

```cpp
crowdy::graphql::GraphQLSubscriptionCallbacks callbacks;
callbacks.onNext = [](crowdy::graphql::GraphQLSubscriptionOutcome next) {
  if (next.ok()) {
    // Read next.data on the game thread.
  }
};
callbacks.onError = [](crowdy::graphql::GraphQLSubscriptionError error) {
  // Branch on error.kind / error.code; terminal auth, app-scope, and stale
  // client-epoch failures are not reconnected.
};
callbacks.onReconnect = [](crowdy::graphql::GraphQLReconnectInfo replay) {
  // Optionally start a durable gap-fill query before replayed events arrive.
};

// `yourFeed` stands for an application-specific subscription root.
auto subscription = game.subscriptions().subscribe(
    "subscription Feed($appId: BigInt!) { yourFeed(appId: $appId) { id } }",
    crowdy::graphql::JVal::object({{"appId", appId}}), "Feed",
    std::move(callbacks));

while (running) game.poll();  // all callbacks are delivered here
// subscription.cancel() is explicit; destruction also cancels.
```

The published Game API schema's only subscription root is `udpNotifications`, which
CrowdyCPP replaces natively (it replicates over UDP itself); ck-exec pushes arrive on an
`ExecConnection` subscription instead. The generic client remains for
application-specific subscriptions.
See
[GraphQL WebSocket examples](docs/graphql-websocket.md).

## Sub-clients at a glance

CrowdyCPP mirrors CrowdyJS's domain layout. Game-client surface (end-user,
app-scoped token):

| Sub-client | What it does |
|---|---|
| `client.auth()` | Sign-in: `login` / `registerUser` (email + password; `registerUser(RegisterUserInput)` with the birth date, country and parental confirmation), magic link, social/OIDC. The player's age (`recordPlayerAge`) and documents (`playerLegalDocuments`, `appRequiredDocuments`, `recordPlayerConsents` with an app and a method, `playerLegalAcceptance`), and the developer documents. Passwords: `requestPasswordReset` / `resetPassword`, `changePassword`, and `setInitialPassword` for an account created by magic link or a social provider. Log out, linked identities. **No dev bypass** — removed in 0.26.0. |
| `client.users()` | `me` (with `ageBracket` and `country`), `updateGamertag(gamertag, disambiguation)`, profile reads. |
| `client.session()` | Token store, restore, set/get token. |
| `client.portal()` | `mintAppToken`, `refresh`, PKCE portal entry for cross-origin handoffs, org-managed players (`adoptAppToken`, `exchangeManagedPlayerAssertion`), and the Minecraft sign-in for Crowded Kingdoms' own apps (`minecraftChallenge`, `signInWithMinecraft`). Every app-token answer names its player (`userId`). |
| `crowdy::startGameSession(token)` | A game session from any app token: the per-game client on the app's datacenter and the native replication connection signed with the token (`crowdy/game_session.hpp`). |
| `client.safety()` | The player's own controls in an app (app token): who hears and sees them (`commSettings` / `setCommSettings`), a parent's consent (`requestParentalConsent`), contacts, blocks and reports (`fileReport`). The realtime servers enforce them. |
| `client.platform()` | `config`, and the public `territoryPolicies` (the countries Crowded Kingdoms does not serve, and higher minimum ages). |
| `client.serverStatus()` | `gameClientBootstrap(appId)` — version info, spatial limits. |
| `client.chunks()`, `client.voxels()`, `client.actors()`, `client.avatars()`, `client.state()` | World data reads + writes. |
| `client.host()` | Host election reads + actor liveness heartbeat. |
| `client.teleport()` | Teleport requests. |
| `client.channels()`, `client.teams()` | Messaging channels and app-scoped teams: membership, roles, join policies and bans. |
| `client.exec()` | **ck-exec:** an app's server code as hubs and spokes: `connect` / `ExecConnection` (calls, subscriptions, reconnects, and the final close when the player's access ends), `starters` / `build` / `deploy`, the operations (`logs`, `instances`, `versions`, `endpointStats`, `activateVersion`, `setEnabled`), the organization's compute ceiling (`orgComputeCeiling`), players' mods on grids they own (`mod*`, the kill ladder `modSetSwitch`), and a mod's CLIENT half (`modClientBuild` ... `modClientArtifactBytes`, which checks the module against its digest for a native sandbox). |
| `client.marketplace()` | Player-authorized grid claims (`claimGridChunk`, `releaseClaimedGrid`, ownership claims, requests and invites) and studio moderation of player code (admission queue, listing administration, claim policy). |
| `client.crowdyStudio()` | Caller-owned Crowdy Studio projects and reusable files: list/get/create, revision-fenced atomic saves (STUDIO file bodies; GITHUB commits via `saveProject`), metadata/file updates, archives, personal library, curated common files, and copy-by-value imports. |
| `client.crowdyStudioGitHub()` | Bound-repository transport on the same session: `status` / `layout` / `tree` / `getFile` / `getFiles` / `putFile` / `commitFiles` / `deleteFile` / `refresh` (app token), plus `connectUrl` / `repos` / `bind` / `unbind` (identity session). Path helpers in `crowdy/studio/github_layout.hpp`. |
| `client.gameApps()` | App grids, first-class ownership (`ownership` / `assignOwnership` / `transferOwnership`), and grid runtime-permission administration. |
| `client.subscriptions()` | Generic `graphql-transport-ws` operations with RAII cancellation, reconnect/replay notification, and game-thread delivery from `poll()`. |
| `client.crowdyStudioAgent()` | Agentic Studio policy, provider-data consent, metered model usage, the live-modding check (`liveModding`) and the model list (`models`, `GET /v1/model/models`). The agent itself runs in a Studio dock, CrowdyJS's `dsh` in a browser or a game's own, against the REST `/v1/model` endpoint; see [A Studio dock in a game](#a-studio-dock-in-a-game) and [native agent API](docs/native-agent-api.md). |
| `client.replication()` | **Native UDP** replication: connect/assign, spatial sends, notifications, channel publish, single-actor messages, heartbeats. |
| `crowdy::replication::FleetSession` | For an organization's own game servers (0.94.0): one realtime session that carries the server's players, with every `Connection` send for a carried player and the players who may receive each communication. `client.fleetSessions()` opens, refreshes, and closes it with the organization's org token, and `client.exec().connectAsServer()` opens the server's hub connection. See [Game servers: fleet sessions](#game-servers-fleet-sessions). |
| `crowdy::session::WorldSession` | SDK-managed game state: your actor with a fixed-Hz send loop, remote-actor registry with staleness + interpolation history, chunk/voxel cache, inboxes, host tracking — see [the session layer](#the-session-layer-data-structures-that-do-the-bookkeeping). |
| `crowdy::kit::makeKit(client, appId)` | Game Kit: typed clients for the ck-exec starter hubs (`world()`, `matchmaking()`, `sessions()`, `npcs()`, `topology()`), the client conventions (`spectate()`, `emotes()`, `shards()`) and `social()` (parties, guilds and chat over teams and channels); `crowdy/kit/wire.hpp`, `realtime.hpp` and `actions.hpp` stand alone — see [Game Kit](#game-kit-the-starter-hubs-social-helpers-and-wire-codecs). |

Studio-admin surface (privileged; drive with an org/admin token from a trusted
context): `client.admin().organizations() / apps()` (including player-code
admission policy, an app's required documents and its recording state) `/ appAccess() / billing() /
payments() / quotas() / usage() / sharedEnvironment() / moderation()` (an app's safety reports
for its `moderate_safety` holders, also `client.moderation()`) `/ fleetSessions()` (an
organization's game servers, with its org token; see
[Game servers: fleet sessions](#game-servers-fleet-sessions)). The SDK carries
org-admin features but nothing only a super-admin or a platform operator can
call; platform tooling calls those fields directly. The SDK never relaxes
server-side authorization — these are typed wrappers; the caller still needs
the right token and permission.

## Headless Crowdy Studio

`client.crowdyStudio()` targets the Game API with the app-scoped player token.
All ids and revisions remain decimal strings, project source is filtered by
the server's `(app, owner, project)` tuple, and nullable metadata patches use
`CrowdyStudioPatchField<T>` so omit, explicit null, and value stay distinct.
The API exposes no raw operation executor.

For an engine-owned editor, construct the controller from injected interfaces:

```cpp
// The SERVER target is the grid's ck-exec mod; the CLIENT target is that mod's
// CLIENT half, which the engine's artifact runtime runs.
crowdy::studio::CrowdyStudioModRuntime runtime(
    game.exec(), &engineArtifactRuntime, [&game] { game.poll(); });
crowdy::studio::CrowdyStudioController studio(
    {.appId = appId, .gridId = gridId},
    game.crowdyStudio(), runtime, engineCrypto, engineClock,
    &durableSynchronization, &agentApprovalGate);

studio.initialize();
studio.updateFile(crowdy::studio::CrowdyStudioTarget::Server,
                  "src/lib.rs", source);
studio.tick();  // engine-loop autosave/retry/monitor pump
```

`CrowdyStudioState::authoritativeDiagnostics` and `localDiagnostics` are typed
`CrowdyStudioDiagnostic` values with target-relative ranges, severity, source,
message, and optional rustc code. `parseRustcDiagnostics()` accepts bounded
human/JSON rustc output; the string overload of `setLocalDiagnostics()` and
the `*DiagnosticTexts()` helpers remain for older engine views.

Wallet balance is optional observation, not authoring authority. Inject
`CrowdyStudioPlayerWalletProvider` (the read-only adapter over
`PlayerWalletAPI::balance()`) as the controller's final constructor argument
to populate `state.wallet` whenever the visible Usage surface refreshes.
Wallet read failures clear that optional snapshot and do not block editing,
saving, compilation, or deployment.

Runtime actions are revision-bound:

- draft/live plans must name the exact complete project target set;
- live plans additionally bind pairing preference and the canonical
  full-project content hash, then pass through the injected agent approval
  gate before compilation;
- full-stack publication compiles CLIENT, builds the SERVER crate as the
  grid's mod (`modBuild`, then `modDeploy` when the build succeeds), enables
  it (`modSetEnabled`), then starts the exact CLIENT artifact through the
  engine runtime; a mod has no client pairing;
- Invoke calls one of the mod's endpoints (`state` by default) over an exec
  connection, and Logs are its `ctx.log` lines (`CrowdyStudioLogLine`);
- checkpoint restore likewise requires the external agent layer's opaque,
  exact approval grant;
- `state.runtimeSync` explicitly distinguishes never-run, running-saved,
  running-stale, and stopped state.

The published GraphQL schemas have durable agent checkpoint events, but no
generic checkpoint-list, atomic-patch, or approved-restore root.
`ICrowdyStudioSynchronizationProvider` is therefore an explicit
host/orchestrator bridge, not a generated GraphQL adapter. Missing bridge
operations throw `CrowdyStudioCapabilityUnavailableError`. Integrations can
convert a scope-fenced `AgentCheckpoint` with
`crowdyStudioCheckpointEventFromAgentV1()` and feed the metadata to
`ingestCheckpointEvent()`; that observation never creates restore authority.
Approved restore still requires both the injected durable bridge and the exact
external approval gate.

The synchronization and runtime interfaces are intentionally server-free in
unit tests. They do not grant grid permissions or source visibility: Game API
ownership, target write/run permissions, and admission checks still execute on
every mod and CLIENT-half call. The installed Studio parity fixtures pin the common
CrowdyJS runtime projection while retaining native content-hash, module, and
pairing bindings. See [MIGRATION.md](MIGRATION.md) for source-behavior and
runtime-ownership notes.

## A Studio dock in a game

A game that docks Agentic Crowdy Studio (the in-browser harness, hosted in the
game) makes the dock's platform calls on its app-token client. Every callback
below arrives from `game.poll()`; nothing blocks the game thread.

```cpp
// Before the agent's draft test or live deploy: the app's Allow Live Modding,
// which the build, deploy and switch-on calls do not check.
game.crowdyStudioAgent().liveModdingAsync(
    appId, crowdy::domains::CrowdyStudioLiveModdingAction::DraftTest,
    [](crowdy::graphql::GraphQLOutcome out) { /* out.data is the Boolean; else errors[0].code */ });

// The models the app allows, for the harness's boot material.
game.crowdyStudioAgent().modelsAsync(appId, [](crowdy::domains::CrowdyStudioModelList list) {
  if (!list.ok() && list.error) { /* list.httpStatus, error->code, error->retryable */ }
});

// A new project with both halves: the mod starter for SERVER, CrowdyJS's CLIENT starter.
crowdy::studio::createCrowdyStudioStarterProjectAsync(
    game.exec(), game.crowdyStudio(),
    {.appId = appId, .gridId = gridId, .name = "Weather HUD",
     .kind = crowdy::studio::CrowdyStudioProjectKind::FullStack},
    [](crowdy::graphql::GraphQLOutcome out, crowdy::studio::CrowdyStudioProject project) {});

// A draft test of exactly the revision the player saved. The runner carries the
// app token itself, so the engine may install another token on `game` meanwhile.
auto runner = game.createCrowdyStudioModRunner(appToken);
auto run = runner->run(
    {.scope = {appId, gridId}, .projectId = projectId, .expectedRevisionId = revision,
     .expectedServerModuleName = serverModule, .expectedClientModuleName = clientModule},
    [](crowdy::studio::CrowdyStudioRunResult result) {
      // result.outcome: Running, Blocked (targets[i].blocked), CompileFailed
      // (targets[i].buildLog / diagnostics), RevisionConflict, RateLimited, QueueFull,
      // Refused (result.error->code), ...; targets[i].state is what the platform holds.
    },
    [](const crowdy::studio::CrowdyStudioRunProgress& step) { /* Building, Deploying, ... */ });
// When the app token rotates:
runner->setAppToken(newAppToken);

// The only origin the dock opens a popup to, and where it sends a player for funds.
const std::string studio = game.studioOrigin();
const std::string wallet = crowdy::studioWalletUrl(studio);
```

A run reads the project and refuses one that moved past the expected revision
(a bound project can pin `expectedGithubSha`), builds that read's files with the
CLIENT half first so a failed compile publishes nothing, deploys and switches on
the SERVER half (a CLIENT-only project rides a mod of its CLIENT module's name,
deployed from the mod starter), then attaches the CLIENT half and consents to it
as its author. `checkLiveModding` makes the run ask the live-modding check first.
`handle.cancel()` stops it at its next step; destroying the runner ends its runs
without calling back.

A dropped read (no answer, an HTTP 5xx or 429 that is not the API's answer, or
`PLATFORM_BUSY`) does not end a run: the run polls a build's status again,
counting toward `pollLimit`, and gives each other read one more try; it never
repeats a build, deploy, switch-on, attach, or consent call. Whatever the outcome,
each target's `state` is what the platform holds for it (`Built` but not attached,
`SwitchedOn`, `NotStarted`, ...), with the mod's `modId`, `enabled`, `running`, and
`blocked`. A mod the switch-on answer reports blocked ends the run `Blocked` after
the attach and consent, so both halves are current once the block clears. Every
run reaches `onDone` once, as `Failed` if something inside it throws.
`createCrowdyStudioModRunner()` without a token makes a runner on `game`'s own
session instead; its `setAppToken` throws.

## Native player-host observation

`crowdy/player_host/` is the typed observation contract a game can implement
so tooling can read the controlled player and their surroundings:
`PlayerHostAdapterV1`, `GameObservationV1`, the schemas that validate them and
the closed preemption vocabulary. Since 0.34.0 it is observation only. The
lease manager, control gate, native tool dispatchers and Studio host adapter
that executed commands for the Crowdy Agent orchestrator went with that
orchestrator: the Studio agent now runs in a dock and drives Studio through
the public calls in [A Studio dock in a game](#a-studio-dock-in-a-game), never
through the player host.

`CrowdyStudioIntegration` owns the headless controller, layout controller and
editor bridge. Integration `poll()` is a nonblocking platform pump; autosave,
monitoring HTTP and compile polling run only from the explicit serialized
`runStudioMaintenance()` lane, which also drains work queued with
`schedule()`.

World coordinates, distances, health values, fuel, revisions, and other
contract values that may exceed a native or JSON number remain decimal
strings. The typed schemas reject non-canonical forms before an adapter runs.
See the [native player-host notes](docs/native-player-host.md) and
[native Studio integration guide](docs/native-studio-integration.md).

## The native replication client

`client.replication()` implements the public
[Replication API](https://docs.crowdedkingdoms.com/replication-api/intro):

- **Connect** = mint/hold an app token → `serverWithLeastClients` on the Game
  API (which installs your UDP session server-side) → wait for session-ready →
  signed UDP traffic to the returned host and client port.
- **Sends**: actor updates, voxel updates, audio, text, client events, generic
  spatial, single-actor messages, channel publishes, and idle heartbeats — all
  HMAC-SHA256 signed per the
  [HMAC guide](https://docs.crowdedkingdoms.com/replication-api/hmac).
  Sends are packed into `MESSAGE_BUNDLE` datagrams by default: each signed
  message joins the pending bundle and the datagram leaves when
  `Config::bundleWindowMs` (1 ms) has passed, when the next message would not
  fit (1232 bytes), on `Connection::flushSends()`, at the end of
  `WorldSession::tick()`, before an `*AndWait`, and on disconnect. A lone
  message goes out unwrapped. `Config::bundleSends = false` restores one
  datagram per message. Needs a replication server that accepts client
  bundles (Buddy v0.27.0+).
- **Receives**: bundle unpacking, per-notification HMAC verification
  (constant-time), typed dispatch, and error frames correlated by sequence
  number.
- **Lifecycle**: automatic app-token refresh before expiry, verified
  `COMMAND_RECONNECT` handling (reassign within the grace period), and a
  silent-drop watchdog (traffic going out with nothing coming back triggers
  reassignment — see
  [Troubleshooting](https://docs.crowdedkingdoms.com/replication-api/troubleshooting)).

What a connection delivers (0.95.0; see `MIGRATION.md`):

- **Signed, and for its app.** A long-spatial notification reaches a handler when it
  carries its own HMAC that verifies with the player's token, or when it is a member of
  a signed bundle that verifies. One that nothing signed is dropped and counted in
  `stats().unsignedNotifications`. One that names another app than `Config::appId` is
  dropped and counted in `stats().wrongApp`, however it was signed. Both counts should
  stay 0. If one moves, tell Crowded Kingdoms: the SDK's log line names the app, the
  message type, and the chunk.
- **Without a signature of their own.** Channel messages, channel audio, and error
  frames have no room for an HMAC, so they are delivered alone or in either kind of
  bundle. `GenericError::verified` is true for an error frame that arrived in a signed
  bundle that verified. The realtime servers send a player's session every error frame
  alone, so today it is false.
- **`TOKEN_EXPIRED`.** A verified one reassigns the connection. An unverified one moves
  nothing by itself: the connection asks its session provider for a fresh token, at
  most once every 30 seconds, and reassigns only if the answer says the current server
  does not know the new token. With `Config::refreshLeadMs = 0` it asks nothing, and
  your `genericError` handler decides.
- **Switched off.** With `Config::verifyNotifications = false` a notification that
  nothing signed is delivered. A connection whose `Config::appId` is 0 compares no app.
- **A refused keepalive.** From realtime servers v0.51.0 a keepalive (`sendHeartbeat`)
  is accepted only where the player's actor update would be. Where the player has no
  `access`, every keepalive is answered `UNAUTHORIZED`, every few seconds: the actor is
  not present there, and the session stays connected. `Handlers::notPresent` is called
  once for the actor and the place, `connection.notPresent(uuid)` returns the report
  while it stands, and `Handlers::notPresentEnded` is called once when a keepalive there
  is accepted (no refusal for 3 seconds), the actor moves to another chunk, or its
  keepalives stop for 30 seconds. `genericError` still receives every refusal, with
  `GenericError::keepalive` true. Keep sending keepalives at the same rate: never
  faster, and never stop. Once access is granted, the next keepalive is accepted within
  about 6 seconds. The refusal is unsigned, so the report is all it changes.

A failed `connect()` answers one `Errc`. `Connection::lastAssignmentFailure()` (also
`ConnectResult::failure` and `GameSession::failure`) keeps what the Application API
said: its refusal `code`, its `retryAfterMs`, and its `message`. When
`failure.platformBusy()` is true, wait `retryAfterMs` and connect again. The SDK waits
30 seconds at most on a server's hint (`kMaxRetryAfterWaitMs`), and `retryAfterMs` here
is never longer. Pass a hint you read yourself (`graphql::platformBusyOf`) through
`retryWaitMs()` before you wait on it. `code` and `message` are a server's text, kept to
one line of 64 and 500 bytes: show them, and do not act on them.

`disconnect()` returns within 100 milliseconds whatever is still arriving, unless the
session provider is in the middle of a call: the network thread stops at the 16
datagrams it has in hand. One `pump()` reads 1,024 datagrams at most, so a caller that
wants the socket empty calls it until it returns less.

Two integration modes:

- **Owned net thread** (default): the SDK runs a receive/send thread and hands
  you notifications through a lock-free SPSC ring; you drain it with `poll()`
  from your game thread.
- **Manual pump**: no SDK threads at all. You call `pump()` from your own
  network thread (or tick) and `poll()` from the game thread. This is the mode
  engine wrappers use.

Performance characteristics: after connect, the steady-state path performs no
heap allocation (pooled datagram buffers), no copies on parse (payloads are
spans into the receive buffer until you copy them), and no exceptions.
Notification callbacks run on the thread that calls `poll()` — never on the
network thread.

Sends never block. When a burst outruns the kernel send buffer, `send` returns
`Errc::WouldBlock`: the datagram was not transmitted, the socket is healthy,
and the caller should requeue and retry shortly. That is a different outcome
from `Errc::SocketError`, which means a real fault — branch on the two rather
than treating any non-`Ok` as fatal, or a saturated client silently loses
outbound updates at exactly the moment it can least afford to. `Connection`
counts them separately (`stats().sendsDeferred` vs `stats().sendsFailed`), and
`ReplicationConfig::socketSendBufferBytes` (default 1 MiB) sizes the buffer
that absorbs the burst — raise it for clients replicating many entities per
frame.

## Game servers: fleet sessions

A fleet session is one realtime session that an organization's game server opens for
itself and uses for every player on that server. It is for an organization's own servers.
A fleet token signs for every player the session carries, so it stays on the servers that
hold the organization's org token and never reaches a player's device. A game that runs on
a player's device uses `Connection` with that player's own token.

CrowdyCPP 0.94.0 is the first release with fleet sessions. Fleet sessions need Application
API v2.89.0 or later, realtime servers v0.50.3, and ck-exec 0.25.0 for the hub connection. All
three have been on dev, test, and prod since November 26, 2026. Fleet sessions stay off for
an organization until Crowded Kingdoms switches them on, and the organization also needs
org-managed players. Until then, the Application API refuses `fleetSessions().open` with
`FORBIDDEN`.

The game server signs each player in once (`mintManagedPlayerToken`). It opens one fleet
session with `client.fleetSessions().open(appId)`, which answers a 64-character
fleet token, its `gameTokenId`, and a realtime server. Carrying a player is then one UDP
message. When the player moves to another of the organization's servers, that server
carries them and this one is told `CarriedElsewhere`. Neither step calls the Application
API.

```cpp
#include <crowdy/crowdy.hpp>

using namespace crowdy::replication;

// A client for this server, holding the organization's org token (scope fleet:session).
crowdy::CrowdyClient api(crowdy::ClientConfig{.httpUrl = "https://ck.example.com"});
api.setToken(orgToken);
auto& sessions = api.fleetSessions();

auto opened = sessions.open(appId);  // openFleetSession: the token, its id, and the server
FleetSession fleet(crowdy::domains::fleetConfigOf(opened).value(), crowdy::core::opensslCrypto());

FleetHandlers handlers;
handlers.actorUpdate = [&](const SpatialNotification& n, FleetRecipients) {
  world.apply(n);  // state arrives once, however many carried players are in range
};
handlers.text = [&](const SpatialNotification& n, FleetRecipients recipients) {
  for (std::int64_t player : recipients) chat.deliver(player, n);  // only these players
};
handlers.released = [&](const FleetReleased& r) { players.remove(r.playerGameTokenId); };
fleet.setHandlers(std::move(handlers));
fleet.open();

// A player joined this server. The token and its id are the player's app token's.
fleet.carry({playerToken, playerGameTokenId}, [&](const FleetCarryResult& r) {
  if (r.carried()) players.add(r.playerGameTokenId, r.userId);
});

// Every tick:
fleet.poll();                                      // handlers and carry results fire here
fleet.sendActorUpdate(playerGameTokenId, update);  // Connection's sends, the player first

// The player left the game:
fleet.release(playerGameTokenId);

// Now and then: keep the session, and follow it to another realtime server.
if (fleet.refreshDue())
  crowdy::domains::applyFleetRefresh(fleet, sessions.refresh(fleet));

// The server stops:
sessions.close(fleet);
fleet.close();
```

- **Carrying.** `carry` sends `FLEET_CARRY` (49) with a proof that the server holds the
  player's token: an HMAC keyed with that token over the fleet session's `gameTokenId`, the
  player's `gameTokenId`, and the time. The realtime server can leave a carry unanswered,
  so the session sends it again every 250 ms, each time with a new time and proof, and the
  carry ends `TimedOut` after 5 seconds (`FleetConfig::carryResendMs`, `carryTimeoutMs`).
  The server drops carries past 64 a second, so the session sends at most 50 a second after
  a burst of 32 (`carriesPerSecond`, `carryBurst`; `fleetConfigOf` raises the burst to the
  session's `maxPlayers`). A carry answered `NoLiveToken` is asked once more, 250 ms
  later, before it ends that way: a token made a moment ago may not have reached the
  realtime server yet.
  The session's table holds `maxPlayers` rows and 32 more (`tableLimit()`), carried
  players and waiting carries together. A carry for a new player while it is full ends
  `TableFull` at the next `poll()` with nothing sent (`stats().carriesRefusedTableFull`).
  A carry for a player the table already holds, and one whose `replaces` names such a
  player, are never refused this way. Release the players who left, or open another
  session.
  A result does not say which of a player's carries it answers. A `ProofRefused` that
  arrives while another carry for the player has no answer yet can be the answer to an
  earlier carry that reached the server after a later one was accepted. So it ends
  nothing: at the first, the session sends one more carry at once, and it goes on sending
  every 250 ms. The carry ends `ProofRefused` once every carry the session sent for the
  player has been refused, or when the 5 seconds run out after a refusal.
- **A refreshed player token.** After `refreshAppToken` for a carried player, carry the
  player again and name the id they are carried under:
  `fleet.carry({newToken, newGameTokenId, oldGameTokenId})`. The third value is
  `PlayerToken::replaces`. The player stays carried throughout, with their speaker lists,
  and `released` does not fire: the carry made with the old token stands until the new one
  takes effect. From the moment the new `FLEET_CARRY` leaves, every send for the player
  names the new id on the wire, whichever of the two ids you pass, and the realtime server
  holds those sends behind the carry. A send that still named the old id after the new
  carry took effect would be refused. Once the result is `Carried`, the old id names
  nothing in this session. If the new carry is refused, the player stays carried under
  the old id. If nothing answers it in 5 seconds, the session releases both ids and the
  player is carried no more.
- **Carry results.** `Carried` comes with the player's user id. The four refusals are:

  | Status | Meaning |
  |---|---|
  | `NoLiveToken` (1) | No live token by that id in the session's app: it expired, the sign-in ended, or it is a token of another app |
  | `OtherOrganization` (2) | The token belongs to another organization's player |
  | `ProofRefused` (3) | The proof did not hold, its time is more than 30 seconds from the server's, or it is a replay |
  | `NoRoom` (4) | The session carries as many players as it may, or the realtime server has no place for the carry |

- **Sending.** Each of `Connection`'s sends takes the carried player's `gameTokenId`
  first: actor updates, voxel edits, voice, video, text, events, generic spatial messages,
  direct messages, channel messages, channel audio, ranged channel messages, actor
  heartbeats, and `setSpeakers`. The message is the one that player's own session would
  send, signed with the fleet token. A send for a player the session does not carry returns
  `Errc::NotCarried` and puts nothing on the wire. The platform applies each carried
  player's own permissions, blocks, age rules, speaker lists, rate budget, and idle
  timeout. Under its own id the session sends four messages only: its capabilities, which
  bind it to its address and always leave first, `FLEET_CARRY`, `FLEET_RELEASE`, and
  `sendHeartbeat()`, a keepalive with no actor. `release` has no answer; one that is lost
  leaves the carry until the player idles out or is carried elsewhere.
- **Receiving.** Every handler's last argument, `FleetRecipients`, says who the notification
  is for.
  - *State* (actor updates and departures, voxel edits, chunk changes) arrives once, for the
    session: `recipients.forSession()` is true. The game server knows where its players are
    and decides which of them see it.
  - *Client events and app-defined spatial messages* are filtered for each receiver. When
    every carried player in range may receive one, it arrives once for the session. When
    some may not, it arrives listing only the players who may.
  - *Communications* (spatial voice, text and video, direct messages, channel messages,
    channel audio) always arrive listing the carried players who may receive them, at most
    32 in one message. Deliver each to those players only.

  `handlers.released` reports a carry that the platform ended: `CarriedElsewhere`,
  `SignInEnded`, or `Idle`. It fires only for a player the session holds. A reason byte
  this SDK does not know arrives as `Unknown`, with the byte in `FleetReleased::wireReason`,
  and the carry has ended all the same.
- **Crossings.** `FLEET_RELEASED` is sent once. It can be lost, and it can arrive up to
  about 6 seconds late. The sure sign that this session no longer carries a player is the
  refusal of its next send for that player (`UNAUTHORIZED`). Stop sending for a player
  before you hand them to another server. Around a crossing the new session can receive a
  few state updates that the previous session sent for the player just before, so treat
  state that arrives for a player you carry as stale.
- **Your own players' state.** A fleet session is not sent the state its own carried
  players sent. `fleet.setFleetOwnState(true)` (or `FleetConfig::fleetOwnState`) asks for
  it.
- **Threads.** As for `Connection`: `poll()` on the game thread, sends from any thread,
  and `FleetConfig::transport.manualPump` for an engine that pumps the network itself.
- **When a session ends.** A session ends when you close it, when its org token is
  revoked, when fleet sessions are switched off for the organization, or at its
  `expiresAt`. Its carries end with it. The realtime server tells the session once, in a
  message signed with the fleet token (`COMMAND_SESSION_RELEASED`): reason 0 for a session
  that was closed, whose org token was revoked, or whose organization lost fleet
  sessions, and reason 2 for a fleet token that expired. `handlers.sessionReleased`
  reports the reason. `refreshDue()` is true at once, and sends return `NotCarried`.
  `refresh` then answers `NOT_FOUND`: open a new session and carry your players again.
  The server sends the same message with reason 1, 3, or 4 when it lets a live session
  go. Then `refresh` answers a server: give the answer to `applyFleetRefresh`, and the
  session carries every player again.
- **Silence.** That one message can be lost, and a session that was never authorized on
  its server is sent nothing at all. So the session also watches for silence. A live
  session hears an acknowledgement of its capabilities every 15 seconds. After 45 seconds
  with nothing the server signed, `refreshDue()` turns true, and the refresh decides as
  above. The 45 seconds are `FleetConfig::transport.watchdogSilenceMs`. 0 switches the
  timeout off, and the session sends its capabilities at least three times in it. The
  smallest timeout is 3,000 ms, and every value fires between the timeout and one
  capabilities interval later.

### Security notes

- **The socket is connected.** The session's UDP socket is connected to the realtime
  server's address and port, so the operating system drops a datagram from any other
  source. A forged message has to carry that server's address and port as its source.
- **Signed messages.** `FLEET_CARRY_RESULT`, `FLEET_RELEASED`, and `FLEET_DELIVERY` count
  only with an HMAC keyed by the fleet token: their own, or that of the signed bundle they
  arrive in. One whose HMAC does not hold is dropped and counted in `Stats::hmacFailures`.
- **Refusals.** A refusal of one send is three bytes, `[3][sequence][code]`, with no HMAC
  of their own. The realtime servers send a fleet session its refusals inside its signed
  bundles, so they are verified: `GenericError::verified` is true. A lone three-byte
  frame arrives with `verified` false. Anyone who can reach the session's socket could
  have sent it, so take it as a hint. Verified or unverified, a refusal changes nothing
  in the session: no carry ends on it and no refresh comes due. `TOKEN_EXPIRED` is about
  the token of the player the send named. The signed word that the fleet token expired is
  `sessionReleased` with reason 2.
- **Nothing but its own.** A fleet session is in one app. A notification that names
  another app is dropped and counted in `stats().wrongApp`, plain or inside a
  `FLEET_DELIVERY`, however it was signed. A notification that nothing signed is dropped
  and counted in `stats().unsignedNotifications`. Neither reaches a handler. Both counts
  should stay 0. If one moves, tell Crowded Kingdoms: the SDK's log line names the app,
  the message type, and the chunk.
- **Replays.** A signed `FLEET_RELEASED` or `FLEET_CARRY_RESULT` carries no time, so a copy
  of one can be sent again later. When a `FLEET_RELEASED` is replayed, the session marks
  the player released, the game server carries the player again, and the realtime server
  answers that carry, so handle `released` by calling `carry` again when the player is
  still on your server. A replayed `FLEET_RELEASED` for a player the session no longer
  holds does nothing, and a replayed `FLEET_CARRY_RESULT` does nothing unless a carry for
  that player is waiting for its result.
- **Player tokens in memory.** The session keeps each carried player's token to sign the
  carries it sends again. It overwrites that copy with zeros when the player's entry goes
  (a release, a refusal, a timeout, a `FLEET_RELEASED`) and when the session closes. The
  string you passed to `carry` is yours to clear.

### Why a send is refused

`handlers.genericError` receives every refusal, and `handlers.sendRefused` follows for a
refusal that names a carried player.

**From realtime servers v0.52.0 a refusal names the player its send was for** (0.98.0).
The session asks for that by default (`FleetConfig::namedRefusals`,
`setNamedRefusals(bool)`). `sendRefused` is then called for every refusal that verified,
whatever the session's send rate:

| `FleetSendRefused` | Meaning |
|---|---|
| `playerGameTokenId`, `userId` | The player. `userId` is 0 when the session's table no longer holds the player |
| `code`, `sequence`, `verified` | The refusal. `unauthorized()` is true for `UNAUTHORIZED` (7) |
| `named` | The refusal carried the player's id (realtime servers v0.52.0). False: the session found the player by the sequence number |
| `carried` | The session counted the player as carried when the refusal arrived. False for a player it has released, or was told was released, and while a carry still waits for its answer |
| `messageType`, `actorUpdate()` | What the refused send was, when the session still remembers it |
| `heartbeat` | The refused send was a heartbeat |

`unauthorized()` with `carried` true, for a send the session believed it could make (a
player's own pose: `actorUpdate()`), is the sign that the realtime server no longer counts
the player as carried here. Carry the player again. You no longer need a table of your own that maps sequence numbers
to players.

A refusal's player is read only from a frame that verified. Anyone who can send a
datagram to the session's socket can write any id into a refusal, so for an unverified
one `genericError` is called as for a three-byte refusal (`GenericError::named` false)
and `sendRefused` is not called. A refusal of the session's own message
(`GenericError::sessionsOwn()`) calls `genericError` alone.

**On realtime servers before v0.52.0** a refusal echoes the one-byte sequence number of
the send it answers and names no player. `sendRefused` follows a verified refusal when
the session sent nothing for another player under that number in the last few seconds
(`named` false). A busy session reuses a number sooner than that. Then match
`GenericError::sequence` against the numbers your own sends returned.

| Code | Why | What to do |
|---|---|---|
| `TOKEN_EXPIRED` (32) | The send landed just before the player's own token expired | Refresh the player's token (`refreshAppToken`) and carry again with `replaces`. Without a new carry, `FLEET_RELEASED` with reason 2 follows |
| `UNAUTHORIZED` (7) | The player is no longer carried here: released, idle, sign-in ended, or carried by another session | Carry again if you mean to |
| `UNAUTHORIZED` (7) | The send named the player's previous token id after a refreshed token's carry took effect | Carry with `replaces`; the session then names the new id itself |
| `UNAUTHORIZED` (7) | A permission is missing: access, voice, video, text, direct message, or voxel write | Fix the grant |
| `UNAUTHORIZED` (7) | The region's permissions were still loading (over 2 seconds, or too many sends waiting) | Send again |
| `UNAUTHORIZED` (7) | The actor is another player's | Do not send under it |
| `UNAUTHORIZED` (7) | The actor lookup did not answer in 2 seconds | Send again |
| `UNAUTHORIZED` (7) | A communication rule refused it: a minor's direct message, or a scope that is switched off | Nothing |
| `UNAUTHORIZED` (7) | The player's access to the app is suspended or ended | Stop serving the player |
| `APP_PAUSED` (33) | The app is paused | Nothing the player did |

A send past the player's rate budget has no refusal: it is dropped in silence.

`Stats` counts all of it: `namedRefusalsReceived`, `sendRefusalsNamed`,
`sendRefusalsNotCarried`, `ownSendsRefused`, and `sendRecordsDropped` (what the session
forgot of its own sends to stay inside its memory bound).

A refused keepalive is the exception to this table. From realtime servers v0.51.0 a
keepalive for a carried player (`sendHeartbeat(player, chunk, uuid)`) is accepted only
where that player's actor update would be. Where the player has no `access`, every
keepalive is answered `UNAUTHORIZED` inside the session's signed bundle, every few
seconds. `handlers.notPresent` is called once for the player, the actor, and the place,
`session.notPresent(player, uuid)` returns the report while it stands, and
`handlers.notPresentEnded` is called once when it ends. `handlers.sendRefused` is not
called for it. The carry stands. Keep the player's keepalives going at the same rate:
once access is granted, the next one is accepted within about 6 seconds. From realtime
servers v0.52.0 the refusal names the player, so the report is made on a busy session
too.

### When something changes for a carried player

A game server keeps what it read about each player: teams and channels, contacts and
blocks, communication settings, and app state. 0.98.0 gives it two ways to hear that one
of them changed, in place of reading every player again on a timer.

**A notice, a moment after the change** (realtime servers v0.52.0). The session asks for
notices by default (`FleetConfig::playerNotices`, `setPlayerNotices(bool)`), and
`handlers.playerChanged` is called for a player the session carries:

```cpp
handlers.playerChanged = [&](const FleetPlayerChanged& change) {
  // change.what.groups, .contacts, .comm, .appState say what changed.
  const auto read = api.fleetSessions().readPlayer(appId, tokenOf(change.userId), change.what);
  if (read.groups) players.setGroups(change.userId, read.teams, read.channels);
  if (read.contacts) players.setContacts(change.userId, read.contactList, read.blocks);
  if (read.appState) players.setState(change.userId, read.state);
};
```

A notice is delivered only when it verified and names a player the session's table
holds. A notice can be lost, as any datagram can.

What brings a notice:

- **A change of a player's contacts, blocks, or communication settings.** `contacts` and
  `comm` are both set: the realtime servers are told that one of them changed, and are
  not told which. The Application API tells them at the change and again two seconds
  later, so one change can be two notices. Reading twice is harmless.
- **A change of teams, channels, or app state**, from the Application API release that
  sends those changes to the realtime servers. That release was not on a tier on
  December 3, 2026. Until it is, `playerChanges` below is how a server hears of them.

**A question, every few seconds** (Application API v2.97.0).
`fleetSessions().playerChanges(appId, userIds, since)` answers, for the players named,
when each of the four things last changed. Call it with the last answer's `asOf` as
`since`, and read a player again when a time differs from the one you hold. `asOf` is
behind the read on purpose, so the next answer names again every player who changed in
that margin: keep each player's times and compare them. A player's presence in an answer
is no sign of a new change. It is the
backstop behind the notices, and the one way to hear of a change on an older realtime
server. One call names up to `kPlayerChangesMaxUserIds` players; more are refused before
any request is made. The ids are user ids as decimal strings
(`std::to_string(carryResult.userId)`).

**`fleetSessions().readPlayer(appId, playerToken, what)`** reads one player's teams and
channels, contacts and blocks, and app state as one request, sent with that player's app
token. The client keeps its own bearer, the org token. `what` chooses what to read, and
a notice's `what` can be passed as it is. `readPlayer` needs no newer Application API
than the single reads it replaces.

### Opening, refreshing, and closing a session

`client.fleetSessions()` wraps the three Application API calls, and
`client.admin().fleetSessions()` is the same object. Each call takes the organization's org
token (`cko_...`, scope `fleet:session`) as the client's bearer, from the server. The fleet
token in an answer signs the realtime session. The Application API does not accept it as a
bearer.

| Call | Application API | Answer |
|---|---|---|
| `open(appId)` | `openFleetSession` | `FleetSessionResponse`: `token`, `gameTokenId`, `appId`, `expiresAt` (24 hours away), `maxPlayers`, `server` |
| `refresh(session)`, `refresh(appId, gameTokenId, currentServer)`, or `refresh(appId, gameTokenId, currentIp4, currentClientPort)` | `refreshFleetSession` | The same token and id, with `expiresAt` moved to 24 hours from now |
| `close(session)` or `close(appId, gameTokenId)` | `closeFleetSession` | `true` when a session was ended |

Every call has an `...Async` twin whose callback receives the outcome and the answer.

- **The org token that opened a session keeps it and ends it.** Another org token of the
  same organization gets `NOT_FOUND` from `refresh` and `false` from `close`. Revoking an
  org token ends every session it opened and closes the hub connections it opened. A
  session that is neither refreshed nor closed ends at its `expiresAt`.
- **From an answer to the session.** `fleetConfigOf(opened)` is the `FleetConfig` for a new
  session. `applyFleetRefresh(fleet, answer)` gives a live session its new expiry. When the
  answer names the server the session is on, its carries stand: the session sends its
  capabilities again and no `FLEET_CARRY`. When it names another realtime server, that
  server holds no carry. The session reconnects there, sends its capabilities, and carries
  every player again. Each player counts as carried again when its result arrives, and
  sends for it return `NotCarried` until then.
- **When to refresh.** `fleet.refreshDue()` is true once 12 of the token's 24 hours have
  passed, and at once after a realtime server tells the session to move
  (`fleet.moveOrdered()`). `refresh(session)` names the server the session is on, so it
  stays there while that server still serves the app. After a move order it names no
  server, and the answer's `server` is the next one. The SDK makes no call on its own:
  ask `refreshDue()` from your loop. `FleetConfig::reassign` is the other way to answer a
  move order: the session calls it on its network thread and connects to the server it
  returns.
- **One address.** `currentServer` names the server by the address the session connected
  to: an `ip4` or an `ip6`, never both, and the `clientPort`. `refresh(session)` sends the
  server's `ip4`, or its `ip6` when the server has no `ip4` or the session prefers IPv6
  (`FleetConfig::transport.preferIpv6`). `replication::fleetCurrentServer(server)` makes
  one from a session answer's server for the form that takes a `currentServer`. Naming an
  `ip6` needs Application API v2.90.0.
- **Without this client.** `FleetSession` needs only the token, its id, and the server. A
  server that calls the Application API with its own HTTP client fills `FleetConfig`
  itself, sends `fleet.refreshInput()` (the app, the session's id, and its `currentServer`,
  left out after a move order), and passes the answer to `fleet.applyRefresh(token, server)`.

Refusals arrive as GraphQL errors. The throwing calls raise `CrowdyGraphQLError`, and the
async calls deliver them in the outcome's `errors`. `crowdy/graphql/errors.hpp` reads each:

| `extensions.code` | Meaning | Reader |
|---|---|---|
| `ORG_TOKEN_REQUIRED` | The bearer is not an org token | `orgTokenRequiredOf` |
| `ORG_TOKEN_NOT_ALLOWED` | The request came from a browser (it carried an `Origin` header). An org token is used from your own servers only | `errorWithCode` |
| `FLEET_SESSION_LIMIT` | `open`: the organization holds as many sessions as it may (512 unless an operator set another number) | `fleetSessionLimitOf` |
| `NOT_FOUND` | `refresh`: the session expired, was closed, or was opened with another org token. Open a new one | `fleetSessionNotFoundOf` |
| `PLATFORM_BUSY` | The platform is shedding load. Wait `retryAfterMs`, then call again | `platformBusyOf` |
| `ORG_LEGAL_ACCEPTANCE_REQUIRED` | An admin has not accepted the current Org-Managed Players Addendum | `orgLegalAcceptanceRequiredOf` |
| `FORBIDDEN` | Fleet sessions are not switched on for the organization, or the org token lacks the `fleet:session` scope | `errorWithCode` |
| `SCOPE_MISSING` | The app is not in the org token's app list | `errorWithCode` |

### Hub calls from a game server

A game server opens one hub connection for itself in the same way, with the same org
token. `exec().connectAsServer(appId)` asks the Application API (`execConnectAsServer`)
for a gateway, a connect token, and a host, opens the connection, and reconnects with a
fresh connect token when it drops. It needs ck-exec 0.25.0.

```cpp
auto hub = api.exec().connectAsServer(appId);
hub->call("world", "", "tick", args, onReply);                      // the server's own call
hub->callAs(playerUserId, "player", key, "report", args, onReply);  // a call for one player
```

`exec().serverEndpoint(appId)` returns the answer without connecting. A server with its
own HTTP client passes the same three values to `ExecConnection::openAsServer`. A connect
token lasts one minute and opens one socket, so `openAsServer` never reconnects, whatever
`ExecConnectOptions::reconnect` says: when its socket closes, the calls in flight answer
`Unavailable`, and the server opens a new connection with a new connect token. A server
that wants the SDK to reconnect uses `connectAsServer`, which asks for a new connect
token each time. The refusals are those of the table above, and revoking the org token
closes the connection.

When the connect call is refused, the calls that waited on the connection answer
`Unavailable`, and `hub->lastConnectFailure()` keeps what the Application API said: its
refusal `code`, its `retryAfterMs`, and its `message`. For `PLATFORM_BUSY`,
`ExecReply::platformBusy()` is true and `retryAfterMs()` is the wait. The same holds for
`exec().connect` and `connectAsDeveloper`.

`callAs` and `vouch` take the player's user id as a `std::uint64_t`. It is the user the
player's app token signs in: `AppTokenResponse::userId` on the answer that token came in
(a decimal string; `userIdUint64()` converts it, and `userIdInt64()` gives the signed
form), or `FleetCarryResult::userId` once the fleet session carries the player (a
`std::int64_t`).

A call that reaches a hub whose own start failed answers `Unavailable` with
`ExecReply::startFailed()` true (ck-exec 0.28.0). The hub did not run the call, and the
platform holds the hub back and tries its start again later. Do not call again at once.
`exec().instances(appId, {.heldBack = true})` lists the instances the platform holds
back, and `exec().status(appId)` counts them in `heldBack` (Application API v2.97.0).

For a log line, print `hub->describe()`: the host, whether the connection is a server's,
whether it is open, and how many topics it subscribes to. It never shows the connect
token. `lastFailure()`, the reply of a failed call, and the reason an `onAccessEnded`
listener is told have the connect token taken out of any text a transport or a gateway
handed back.

A hub sees the first call as `Caller::Org { player: None }` and the second as
`Caller::Org { player: Some(id) }`. The platform checks that the connection belongs to the
app's organization. By default it does not check which player a call names: the
organization vouches for its own players. `callAs` on a player's or a developer's
connection sends nothing and answers `Denied`.

### The player pass

An app whose players have their own Crowded Kingdoms accounts can require a pass (0.97.0,
ck-exec 0.27.0 and Application API v2.96.0). A pass is the Application API's signed
statement that a player is signed in to the app. With the setting on, a `callAs` is
refused unless the server has shown that player's pass on its connection, so holding the
org token is not enough to act in the app's hubs as that player.

```cpp
// `signedIn` is a client that holds the player's SESSION token. The answer the player's
// app token comes in carries the pass (0.97.1) and the player's user id. A server that
// signs a managed player in with its org token (`mintManagedPlayerToken`) reads the same
// fields from that answer.
const crowdy::domains::AppTokenResponse token = signedIn.portal().mintAppToken(appId);
const std::uint64_t playerUserId = token.userIdUint64().value();

hub->vouch(playerUserId, token.playerPass.valueOrEmpty(), [](crowdy::domains::ExecReply reply) {
  if (reply.passInvalid()) { /* vouch again with the pass of the player's next refresh */ }
});
hub->callAs(playerUserId, "player", key, "report", args, [](crowdy::domains::ExecReply reply) {
  if (reply.passRequired()) { /* vouch for the player, then call again */ }
});

// Later calls for this player (a refresh, playerPass()) go through a client whose bearer
// is the player's APP token. mintAppToken does not install the token it answers:
crowdy::CrowdyClient asPlayer(config);
asPlayer.setToken(token.token);
const auto refreshed = asPlayer.portal().refresh();   // installs the new token on asPlayer
hub->vouch(playerUserId, refreshed.playerPass.valueOrEmpty(), onVouched);
```

- **`mintAppToken` answers a token and does not install it.** The client that mints
  keeps its own bearer. To call as the player afterwards (`portal().refresh()`,
  `portal().playerPass()`), make a client for that player and `setToken(token.token)`.
  `refresh()` does install the token it answers, on the client it was called on.

- `vouch` is explicit. The SDK never sends it by itself, because a hub server before
  ck-exec 0.27.0 ends a session that sends the frame.
- A pass belongs to the connection it was shown on and expires with the app token it
  came with. Vouch again for every player after a reconnect, and after each refresh of a
  player's token with the pass the refresh answered.
- Every call that answers an app token answers the pass with it since 0.97.1
  (`AppTokenResponse::playerPass`, null where hubs are not set up), so those calls need
  Application API v2.96.0. `portal().playerPass()` answers a pass for a token in hand,
  called on a client whose bearer is that player's app token.
- `exec().setCallAsPolicy(appId, true)` turns the requirement on, with a person's session
  that holds `manage_apps`. Turn it on last, after the app's servers vouch.
  `exec().requiresPass(appId)` reads it as a `std::optional<bool>` (0.98.0): no value
  when the answer did not say, so a missing field never reads as "off".
  `exec().callAsPolicy(appId)` answers the JSON as it came; read it with
  `ExecCallAsPolicy::of(answer)`, which makes the same check.
- A sign-out does not end a pass before its expiry, 30 minutes at most.

## The sign-in line

When more players sign in than the platform can take at that moment, a managed player's
sign-in is refused `PLATFORM_BUSY` with a place in a line, an estimated wait, and a ticket
(0.99.0, Application API v2.99.0). The sign-in is let in when its turn comes. Three sign-ins
stand in the line: `portal().exchangeManagedPlayerAssertion`, `portal().signInWithMinecraft`,
and the `mintManagedPlayerToken` request your own server sends. Crowded Kingdoms switches
the line on or off for a whole environment. While it is off no place arrives, and everything
below still works.

**Read the refusal** with `graphql::signInQueueOf(errors)`, on `CrowdyGraphQLError::errors()`
or `GraphQLOutcome::errors`. It answers nothing for any other error, and otherwise:

| Field | Meaning |
| --- | --- |
| `ticket` | Send it as `queueTicket` with the next try of the same sign-in. A string of 1 to 512 characters; a refusal whose ticket is anything else reads as nothing |
| `place` | How many sign-ins are ahead |
| `estimatedWaitMs` | The wait until its turn, estimated when the refusal was made |
| `line` | Which line holds the sign-in: `TIER` (the platform is admitting sign-ins as fast as it can), `ORGANIZATION` (your organization is at its own sign-ins a minute), `MOJANG` (Minecraft's own sign-in service is slow), or empty when the Application API does not say. Always a short upper-case word or empty |
| `retryAfterMs` | When to try again; wait `crowdy::retryWaitMs` of it, and at least 200 ms |
| `newChallenge` | `signInWithMinecraft` only: true when the next try needs a new server id |

**Let the SDK wait.** You give it a function that makes one try of your sign-in. It tries,
tells you the place, waits the time the platform asked, and tries again with the ticket,
until the player is in. `domains::SignInLine` is the form for an engine: it starts no thread
and never sleeps. Call `tick()` every frame, after `client.poll()`:

```cpp
#include "crowdy/domains/sign_in_line.hpp"

crowdy::domains::SignInLineOptions options;
options.onPlace = [&](const crowdy::domains::SignInLinePlace& at) {
  showWait(at.place, at.estimatedWaitMs, at.line);  // place is absent when the platform named none
};
options.maxWaitMs = 5 * 60 * 1000;  // default: ten minutes

crowdy::domains::SignInLine line(
    [&](const crowdy::domains::SignInLineTry& attempt, crowdy::domains::SignInLine::Done done) {
      client.portal().exchangeManagedPlayerAssertionAsync(appId, assertion, attempt.queueTicket,
                                                          std::move(done), attempt.options);
    },
    [&](crowdy::graphql::GraphQLOutcome out, crowdy::domains::AppTokenResponse token) {
      if (out.ok()) enterTheWorld(token); else showRefusal(out);
    },
    options);
line.start();
// every frame:
client.poll();
line.tick();
```

`domains::waitInSignInLine` is the blocking form, for a tool or a server's own thread (it
needs exceptions):

```cpp
auto token = crowdy::domains::waitInSignInLine([&](const crowdy::domains::SignInLineTry& attempt) {
  return client.portal().exchangeManagedPlayerAssertion(appId, assertion, attempt.queueTicket,
                                                        attempt.options);
}, options);
```

- **How long it waits on one answer:** what the platform asked, never less than 200 ms
  (`kSignInLineMinWaitMs`) and never more than 30 seconds. The platform's longest hints are
  about 33 seconds, so a try can come back up to 3 seconds before the platform asked. That
  try is told to wait again and keeps its place.
- **Pass `attempt.options` on to your sign-in.** They carry a `CancelToken` that ends the
  request when the wait is cancelled (and, in `SignInLine`, when `maxWaitMs` has passed
  during `tick()`). The blocking `waitInSignInLine` checks `maxWaitMs` between tries and
  relies on `GraphQLClientConfig::timeoutMs` to bound each individual HTTP request.
- `onPlace` is told no place when the platform is busy and named none (a line that is full,
  or the line switched off). The helper waits on that answer too.
- Any other refusal is the answer at once, as it is: `ASSERTION_REJECTED`, `RATE_LIMITED`,
  the player gate's refusals. Waiting does not help those.
- When `maxWaitMs` would be passed the last busy refusal is the answer, so `signInQueueOf`
  still reads the place. A cancel (`SignInLine::cancel()`, or the `CancelToken` in the
  options) answers `Errc::Cancelled`.
- A sign-in that is told to wait has not spent its assertion: send the same one again while
  it lasts. An assertion lives at most 300 seconds, so for a longer wait your function asks
  your sign-in service for a new one.
- A Minecraft sign-in asks `minecraftChallenge` for a new server id only when
  `attempt.newChallenge` is true.

**A game server that holds many waiting players** reads all their places with one call.
`portal().signInQueue(tickets)` takes up to 1,000 tickets (`kSignInQueueMaxTickets`) and
answers `{ place, estimatedWaitMs, ready, expired }` for each, in the order asked. It tries
no sign-in, needs no credential, and costs the platform far less than a sign-in:

```cpp
// Once a second, for every player your server keeps waiting.
const std::vector<Waiting> asked = waiting;  // players come and go while the call is away
std::vector<std::string> tickets;
for (const auto& player : asked) tickets.push_back(player.queueTicket);  // empty: no ticket yet
const auto places = client.portal().signInQueue(tickets);
for (std::size_t i = 0; i < places.size(); ++i) {
  if (places[i].ready) signIn(asked[i], asked[i].queueTicket);  // its turn has come: try now, with the ticket
  else if (places[i].expired) signIn(asked[i], {});             // no ticket, or one no longer good: try without it
  else tell(asked[i], places[i].place, places[i].estimatedWaitMs);
}
```

Take each player's first ticket from `signInQueueOf` on the errors your server's own mint
answered, and replace it with the ticket of each later refusal.

- **A player with no ticket is safe in the list.** An entry that cannot be a ticket (empty,
  or over 512 characters) is answered `expired` without being sent, and the rest are sent in
  their order. A string the platform does not know answers `expired` too.
- **The answer is checked.** A list of another length, or an entry that is not a place, is
  refused whole with a `CrowdyProtocolError`: no place is given to the wrong player.
- Reads are counted by network address, in tickets. An address that reads far more than
  once a second is refused `RATE_LIMITED` with a `retryAfterMs`. Send only tickets the
  platform handed your own sign-ins.

A try without its ticket keeps its place, so a client that sends none is served in its turn
as well. The ticket lets the platform skip work, and `signInQueue` needs it.

**An Application API without the line** (one before v2.99.0) has no `queueTicket` field and
refuses a sign-in that carries one, in a text that repeats the request, the assertion or the
joined server id included. The SDK drops that refusal, sends the sign-in once more without
the ticket, and gives you the second answer. Only an environment taken back to an older
release while clients hold tickets meets this.

## The session layer: data structures that do the bookkeeping

The replication client moves datagrams; `crowdy::session::WorldSession` turns
them into game state. Every store below is a structure that multiplayer games
otherwise hand-write (and debug) themselves — using them means your first
playable build is a render loop over ready-made state instead of weeks of
netcode bookkeeping. One connection feeds all of them; you call
`session.tick()` once per frame and read plain snapshots (single-threaded by
design, so reads never lock).

| Structure | What it replaces | How it makes you faster |
|---|---|---|
| `LocalActorStore` (`session.self()`) | your presence loop | Joins the world, re-sends state at a fixed Hz with send-on-change dedup, periodic keyframes, and cheap idle heartbeats so presence never lapses; tracks `lastAck()` from self-echoes. You just `setState(bytes)` from the game loop — or `moveTo(chunk)` on boundary crossings for an immediate send. |
| `RemoteActorStore` (`session.actors()`) | everyone-else tracking | Self-filtered registry keyed by actor uuid with staleness reaping, `onJoin`/`onLeave`/`onUpdate` callbacks, and a per-actor sample history (state + server timestamp pairs) ready for interpolation/extrapolation. Render directly from `list()`. |
| `RemoteActorLane` (`actors().lane("mobs", ...)`) | per-kind actor lists | Filtered sub-registries (players vs mobs vs vehicles) so each kind is classified once at ingest — no per-frame re-scanning or re-decoding of the full registry. |
| `ChunkStore` (`session.chunks()`) | terrain sync | Chunk/voxel cache: bulk `ensureAround()` hydration from the durable store (with each chunk's recorded voxel edits, its `voxelStates`), realtime merge of incoming voxel edits, optimistic `setVoxel()` (applies locally, replicates, queues persistence), worldgen write-back via `seed()`, `pruneBeyond()`/`flush()` for streaming worlds, `onWriteBackFailed()` for write-backs it dropped (refused, or out of attempts), and `voxelTypeAt()`/`voxelStateAt()` reads for meshing/collision. |
| `EventRouter` (`session.events()`) | RPC dispatch switch | Routes typed client/server events (`[u16 eventType][state]`) to per-type handlers and retains `lastEvent(type)` — your gameplay events become `events().on(kDoorOpened, ...)` instead of a hand-rolled switch over payload bytes. |
| `Inbox` (`channelInbox()` / `directInbox()`) | chat/message queues | Bounded queues for channel and direct messages with `drain()`, non-consuming `messages()`, `onMessage` callbacks, and channel discovery — plus `send()` helpers back through the connection. |
| `ErrorStore` (`session.errors()`) | "why was that send rejected?" | Correlates server error frames (sequence-numbered, uint8 wrap) with the *kind* of send that used that sequence, so a permission denial points at "your voxel edit", not a bare error code. |
| Host tracking (`amIHost()` / `onHostChanged`) | election polling | Heartbeats host eligibility on a cadence and caches the elected host with a change callback; gate host-only simulation without writing the polling loop. |
| `SaveStateStore` / `AvatarStateStore` | persistence plumbing | Byte-level caches over the durable save/avatar surfaces with explicit `load()`/`save()`; base64 stays at the wire boundary, your code sees bytes. |
| `PodCodec<T>` / `UnrealPose` | wire layout code | Your replicated state as a packed struct: the struct layout *is* the little-endian wire layout (static-asserted), with the 88-byte Unreal-compatible pose included. No serializer to write, nothing to keep in sync. |
| `IUuidStore` (memory/file) | identity persistence | Persist your actor uuid across restarts so remote registries treat you as the same actor. |

Under the hood these sit on the same primitives the hot path uses — the
lock-free SPSC ring between network and game thread, pooled fixed-size
buffers, and zero-copy parsed views — so the convenience layer does not trade
away the performance story.

What the session has no store for it forwards through `WorldSessionConfig`: `onAudio`,
`onVideo`, `onText`, `onGenericSpatial` (opcode 140, an app-defined spatial payload; 0.60.0),
`onActorLeft`, and `onVoxel`, called for every inbound voxel update after `chunks()` has merged
it, with its sender and state blob, for a game that keeps its own world (0.60.0). `ChunkStore` is a
helper for 16×16×16 chunks with one byte per voxel. Voxel positions and types are the app's signed
16-bit values, which the platform does not check: an edit the grid cannot hold (a type outside
0-255, a position outside 0-15) is kept whole in `ChunkData::overlay` (keyed by
`voxelKey(x, y, z)`), and `voxelTypeAt` / `voxelStateAt` return it. A game with other addressing
reads the raw edits through `onVoxel` and `StoredChunk::voxelStates`.

Where the player has no access, the realtime servers refuse every keepalive (v0.51.0).
The session tells the game once: `WorldSessionConfig::onNotPresent` when the first
keepalive there is refused, `session.notPresent()` while the report stands, and
`onNotPresentEnded` when it ends. `errors()` records that first refusal as a
`SendKind::Heartbeat` error. The session's actor keeps sending its keepalives every 2
seconds and its keyframes every 3, as it does anywhere else, so access granted later
takes effect within about 6 seconds.

Buddy v0.37.0 echoes every accepted voxel edit back to its sender. `ChunkStore::setVoxel` records
each send (uuid, sequence, voxel) for 10 s and `ingest()` does not apply its echo again, so a local
edit fires `onChunkChanged` once; the echo is applied only when another client's edit of the voxel
arrived in between and no newer local edit is pending. `setVoxel(..., optimistic = false)` (0.67.4)
changes nothing locally and applies the edit when its echo arrives instead, so the cache holds only
what the server accepted. `onVoxel` sees the echoes too. A state over
1,024 bytes (`wire::voxel::kMaxStateSize`) is `InvalidArgument` before anything changes; the server
answers it with `INVALID_REQUEST` (15). A paused app's sends are refused with
`wire::ErrorCode::AppPaused` (33).

## Voice payloads

An audio payload is opaque to the server, and a game with a voice format of its own keeps it.
`crowdy/media/voice_frames.hpp` is an optional one shared with CrowdyJS 18.7.0 (both SDKs replay
the same fixture, `tools/parity/fixtures/voice-frames.json`): a 10-byte header in front of each
codec frame, little-endian — the version (1), the codec (0 raw, 1 Opus 48 kHz mono, 2 G.711 µ-law
8 kHz), a `u16` seq, a `u32` timestamp in codec samples, the frame's duration in milliseconds and
two talk-spurt flags. `decodeVoicePacket` refuses a packet shorter than the header or of another
version. `VoicePacketizer` numbers one sender's frames; `VoiceJitterBuffer` puts each sender's
packets back in order, plays them 60 ms (`targetDelayMs`) after the first packet of a talk spurt
arrived, reports a frame that never came as a gap, drops one that arrives after its playout time,
and holds at most 64 frames a sender. It is single-threaded: push and pull from one thread.

```cpp
#include <crowdy/media/voice_frames.hpp>
using namespace crowdy::media;

VoicePacketizer packetizer({static_cast<std::uint8_t>(VoiceCodec::Opus), 20});
// Every 20 ms while the player talks (opusFrame from your encoder, or OpusVoiceEncoder):
const auto packet = packetizer.packetize(opusFrame, /*last=*/talkKeyReleased);
conn.sendAudio({chunk, session.actorUuid(), crowdy::Bytes(packet.data(), packet.size()), 1});
// ...and packetizer.skip() for every 20 ms of silence that is not sent.

VoiceJitterBuffer voices;
sessionConfig.onAudio = [&](const crowdy::replication::SpatialNotification& n) {
  voices.push(std::string(n.uuid, 32), n.payload, nowMs());
};
sessionConfig.onActorLeft = [&](const crowdy::core::ActorUuid& u, std::uint8_t) {
  voices.forget(std::string(u.data(), u.size()));
};
// At least once a frame:
for (const VoicePlayout& slot : voices.poll(nowMs())) {
  if (slot.gap) conceal(slot.key, slot.frameMs);  // the frame never came
  else play(slot.key, slot.codec, slot.frame);
}
```

### Channel audio (party and guild voice)

`sendAudio` reaches players near a chunk. `Connection::sendChannelAudio(channelId, uuid, payload)`
(opcode 35, Buddy v0.37.0) reaches every active member of a channel wherever they are, at most
1,024 payload bytes. The sender needs the channel's `send_voice` (`channels().create` with
`membersCanSpeak: true`, or `grids().createChannel(appId, gridId, name, true)`, gives it to the
member role) and the app's `use_voice_chat`; without them the server answers `UNAUTHORIZED` (7).
There is no echo. Members get opcode 36 through `Handlers::channelAudio` /
`WorldSessionConfig::onChannelAudio` (a `ChannelNotification`, like a channel message); key the
jitter buffer by channel and sender.

```cpp
const auto packet = party.packetize(opusFrame, talkKeyReleased);
conn.sendChannelAudio(channelId, session.actorUuid(), crowdy::Bytes(packet.data(), packet.size()));

sessionConfig.onChannelAudio = [&](const crowdy::replication::ChannelNotification& n) {
  partyVoices.push(std::to_string(n.channelId) + ":" + std::string(n.senderUuid, 32), n.payload, nowMs());
};
```

No codec is built by default. With `-DCROWDY_WITH_OPUS=ON` (see [Build](#build)),
`crowdy/media/opus.hpp` adds `OpusVoiceEncoder` (48 kHz mono 16-bit PCM in, one frame of 10, 20,
40 or 60 ms out) and `OpusVoiceDecoder` (`decode`, and `conceal` for a gap). Where a voice sits in
the world (panning, distance attenuation) stays the game's.

## Game Kit: the starter hubs, social helpers and wire codecs

`makeKit(client, appId, &connection)` returns the app's Game Kit (a `std::unique_ptr`): typed
clients for the ck-exec starter hubs whose server half is `ckx_sdk::kit`, the client
conventions, and the social helpers. Mirrors CrowdyJS's `client.kit(appId)`:

| | What it drives |
|---|---|
| `world()` | The root hub: `conditions()` and `nodes()` mirrored, `harvest`, liveops `schedule` / `cancel` (developers) |
| `matchmaking().queue(name)` | Queues with parties matched whole: `join`, `accept`, `place()`, `watch`, `onMatched` |
| `sessions().open(key)` | A session from lobby to result: `join`, `ready`, `startGame`, `act`, `state()` mirrored |
| `npcs().area(key)` / `areaAt(x, z)` | An area's mobs, NPCs and players' pets: `attack`, `talk`, `adopt`, `summon`, `myPets` |
| `topology()` | Composing a manifest from `exec().starters`, checking it as the manager would, building and deploying it (developers, blocking) |
| `spectate()`, `emotes()`, `shards()` | A viewer's heartbeat, emotes (client event 101), shard keys as the hubs compute them |
| `social()` | Parties, guilds and chat over teams and channels |

```cpp
auto kit = crowdy::kit::makeKit(game, appId, &connection);
kit->world().conditions().start();
auto& queue = kit->matchmaking().queue("ranked");
queue.onMatched([&](const std::string& session) { kit->sessions().open(session).watch(); });
queue.join({.rating = 1200}, [](crowdy::kit::KitReply r) {
  if (r.code() == "conflict") { /* a match to accept */ }
});
queue.watch();
game.poll();  // replies, topic messages and mirror changes are delivered here
```

The hub modules share one `ExecConnection` (`runtime()`), opened on first use: it paces what
it sends under the gateway's 120 calls per 10 s, sends a call again only when that is safe (it
did not run, or it carries an `action_id` the hub answers once), holds at most 256
subscriptions, and reads a hub's `kit:<code>:` refusal into `KitReply::code()`. Mirrors
(`HubState`, `CollectionMirror`, `PrivateState`) subscribe, take a snapshot, apply what comes
after it in `seq` order, and take a new one on another epoch, a gap or a reconnect. Every
callback runs from `poll()`; the kit's own waits (pacing, resends, a queue's `watch`, a
spectator's heartbeat) run on one timer thread of its own, as `ExecConnection`'s deadlines do.
`kit_runtime_test` replays ck-exec's golden record of the starters
(`tools/parity/fixtures/kit-protocol.json`) through a gateway that answers only the next
recorded step.

Three kit headers stand alone: `crowdy/kit/wire.hpp` (the 48-byte engine pose codec and the
parsers for server events 77 and 90-101), `crowdy/kit/realtime.hpp` (`decodeKitActorState`
for the mobs, NPCs, pets and balls hubs show), and `crowdy/kit/actions.hpp`
(`runOptimisticAction`: apply locally, ask a hub endpoint, roll back on a refusal).

## Wrapping CrowdyCPP in engines

CrowdyCPP is the intended foundation for engine-specific SDKs, including the
official [Crowdy Unreal SDK](https://github.com/CrowdedKingdoms/CrowdySDK-Unreal)
(docs: [Unreal SDK guide](https://docs.crowdedkingdoms.com/unreal-sdk/intro)).
The design rules that make it wrappable:

1. **No engine types, ever.** The public API uses `std::span`, `std::string_view`,
   and POD structs. Nothing in CrowdyCPP allocates with `new` on hot paths or
   leaks platform handles, so an engine can marshal at the boundary it chooses.
2. **Pluggable platform services.** Engines inject their own implementations:
   - `IHttpTransport` — Unreal wraps `FHttpModule` so all GraphQL traffic uses
     the engine's HTTP stack, proxies, and certificate handling. (Alternatively
     link the default libcurl transport; Unreal ships libcurl + OpenSSL in its
     ThirdParty tree.)
   - `IWebSocketTransport` / `IWebSocketConnection` — create a dormant socket,
     install its event callback in `start()`, and provide thread-safe,
     non-blocking `send()` / `close()`. The engine may complete on any thread;
     CrowdyCPP fences stale connections and posts user callbacks to `poll()`.
   - `ICrypto` — Unreal binds its bundled OpenSSL for HMAC-SHA256. Implement
     `makeHmacSha256()` as well: it returns a keyed `IMac` reused across
     datagrams, and it is the single largest CPU win on the replication path.
     Omitting it is supported and falls back to the one-shot call.
   - `ILogger` / `IAllocator` / `IClock` — adapters onto `UE_LOG`, `FMemory`,
     and engine time so SDK activity shows up in engine tooling.
3. **Threading stays with the engine.** Use manual-pump mode: the plugin runs
   `pump()` on an `FRunnable` network thread (or the task graph) and `poll()`
   on the game thread from a ticker. Callbacks therefore fire on the game
   thread, where `UObject`s are safe to touch. Nothing in CrowdyCPP spawns
   threads in this mode.
4. **Binary state stays binary.** Actor-state payloads are opaque bytes on the
   wire. An Unreal wrapper maps its entity replication snapshots directly into
   the payload span — no base64, no JSON, no intermediate copies. The
   open-source [cks-loadtest](https://github.com/CrowdedKingdoms/cks-loadtest)
   tool includes an Unreal-compatible 88-byte actor-state layout that
   interoperates with the current Unreal SDK's pose format.
5. **Session layer maps to entity systems.** `WorldSession`'s remote-actor
   registry (staleness, sample history) is exactly the input an engine wrapper
   needs to drive owner/proxy entity components and interpolation; the chunk
   cache backs voxel/terrain streaming; inboxes back chat and direct messages.

The expected Unreal integration shape: CrowdyCPP builds as a static library in
a `ThirdParty` module of the plugin; the plugin's subsystems (connection,
entities, voice, teams, persistence) become thin adapters over
`crowdy::CrowdyClient`, `crowdy::replication`, and `crowdy::session::WorldSession`,
replacing the plugin's bespoke networking while keeping its Blueprint-facing
API stable. Other engines (custom C++ engines, Godot via GDExtension, Unity
via a C shim) follow the same recipe.

## Two tokens, two clients

There is one API origin since 0.20.0, but still two tokens. CrowdyCPP follows the
platform's
[portal / app-scoped token model](https://docs.crowdedkingdoms.com/management-api/portals-and-app-tokens):

1. Sign-in (`login` / `registerUser`, magic link, or social/OIDC) yields an
   **identity session token** — account, studio
   admin and minting. Not accepted for gameplay.
2. Gameplay requires a short-lived **app-scoped token** per app
   (`portal().mintAppToken(appId)`), which is also the 64-octet HMAC key for
   native UDP. Its answer (`AppTokenResponse`) names the player it signs in
   as `userId`, as every call that answers an app token does (0.95.0), so a
   game server needs no `me` call to learn who a token is for. Since 0.97.1
   the answer also carries the player's pass (`playerPass`), so every call
   that answers an app token needs Application API v2.96.0. With an active native connection, rotate it through
   `refreshGameplayToken()` so the old socket is quiesced before the bearer
   changes and the same handlers reconnect under the fresh token. Use
   `portal().refresh()` directly only when no replication lifecycle needs to
   be preserved.
3. Build one identity client and one client per game. All world/UDP calls run
   on the game client. The identity client points at the shared entry origin;
   the game client points at the app's own datacenter (`gameApiUrl`) with
   `discoveryUrl` set so it can recover if that instance stops answering.
   `crowdy::startGameSession(token)` builds that client and its replication
   connection from any app token.
4. A game client recovers by itself when its instance goes away (0.96.0).
   After `ClientConfig::rediscoverAfterFailures` requests in a row with no
   answer (3 by default), it asks `discoveryUrl` where its app is served and
   moves there. A client with a realtime connection reads its app from the
   connection. A client that only makes requests, such as a game server's
   client for one player, needs `ClientConfig::appId`:
   `crowdy::gameClientConfig(token, base)` sets `httpUrl`, `wsUrl`,
   `discoveryUrl`, and `appId` from the app token. When the shared origin
   names an address the client just failed to reach, the client uses the
   shared origin itself. `rediscoverEndpoint(appId, unreachable)` does the
   same on your word and returns a `RediscoverResult`.
5. A game client uses the address its token refresh answers (0.96.0). From
   Application API v2.95.1 an instance answers `refreshAppToken` with its own
   address while it stays in service, and with another instance's address
   when it is about to be removed. When the answer names another address than
   the one in use, the client's requests go there from the next request on.
   An open subscription socket stays where it is until its instance says it
   is draining, and the realtime connection keeps its server. A client that
   only makes requests therefore leaves an instance with its refresh, before
   the instance is removed. `ClientConfig::followRefreshAddress = false`
   keeps a client on the endpoint you configured.
6. An address a server names is followed only when one rule allows it
   (0.96.0, `graphql::whyNotFollow`): it is on the estate the client is on,
   an IP address is followed only to itself, a client on `https` or `wss`
   is never moved to `http` or `ws`, and a host with a percent sign or a
   character outside ASCII is refused. A `WRONG_DATACENTER` answer, a
   re-discovery, the fall back to the shared origin, and a refresh's address
   all ask it, for the API address and the WebSocket address. The answer of
   your own `ClientConfig::rediscover` callback is held to it too, as it was
   held to the estate before.
7. A token refresh that gets no answer is sent again (0.96.0, Application
   API v2.95.0): twice at most, 0.5 and then 2 seconds later, with the token
   still held, to the endpoint of the first send. A refusal is an answer and
   is sent once.

Persisting them keeps the same split. `FileTokenStore::sessionPath(dir, origin)`
names the session file, `FileTokenStore::appPath(dir, appId)` the gameplay one:

```cpp
crowdy::ClientConfig identityCfg;
identityCfg.httpUrl = apiOrigin;
identityCfg.tokenStore = std::make_shared<crowdy::graphql::FileTokenStore>(
    crowdy::graphql::FileTokenStore::sessionPath(stateDir, apiOrigin));
```

A session is **one per origin** and an app token is **one per app**, and the
naming is not a formality. Browser games keyed their credential by the game's own
path, so two games on one origin could not see each other's login: a player who
signed in for one was anonymous to the next and got bounced back to the portal.
What they stored was an app token anyway, which is per-game by definition, so
there was nothing to share even had the keys matched. Do not key a session by
anything per-game — that is the bug, not the fix.

## Versioning and binary compatibility

CrowdyCPP remains pre-1.0. Within a minor line, patch releases preserve public
source compatibility and ABI compatibility for the installed libraries.
Each new minor release may make source or ABI changes, even though the major
version remains `0`; consumers must review the migration notes and rebuild.

The installed CMake package follows that policy with `SameMinorVersion`.
For example, `find_package(CrowdyCPP 0.16 CONFIG REQUIRED)` can select a newer
`0.16.x` package, but it will not accept `0.17.x`. No compatibility is promised
between arbitrary `0.x` minors.

`crowdy/version.hpp` (0.98.0) states the version to the program: `crowdy::kVersion`
(`"0.98.0"`), `kVersionMajor`, `kVersionMinor`, `kVersionPatch`, and the macros
`CROWDYCPP_VERSION` and `CROWDYCPP_VERSION_MAJOR` / `_MINOR` / `_PATCH`. The umbrella
header and `crowdy/client.hpp` include it. A CMake consumer also has `CrowdyCPP_VERSION`.

### What an upgrade to 0.98.0 changes

For a game that changes none of its code. [MIGRATION.md](MIGRATION.md) has the detail.

| You use | On an older platform release | On the new one |
|---|---|---|
| A fleet session | Realtime servers v0.51.0: nothing you can see. The session advertises two more capability bits, which that server ignores | Realtime servers v0.52.0: `sendRefused` is called for every verified refusal that names a carried player, `genericError` judges a refused heartbeat by its player, and notices arrive (counted, and delivered if you set `playerChanged`) |
| `voxels().count`, `admin().usage().appGraphqlOperations`, `exec().instances`, `exec().status` | Application API before v2.97.0: **refused with HTTP 400**. Stay on 0.97.1 there | Application API v2.97.0: the same answers with the new fields |
| `voxels().listByDistance`, `listInRegionCells`, `listInRegionCellsTimed` | Application API before v2.97.0: one extra request, once for each client, then as before | Application API v2.97.0: the answer has `completeThrough` |
| The kit runtime's calls | ck-exec before 0.28.0: nothing | ck-exec 0.28.0: a call to a hub whose start failed is answered at once and is not sent again |
| A request answered with an HTTP redirect | The failure's text is `graphql::kRedirectNotFollowed`; the redirect's own body is no longer handed over | The same |
| A consumer build that finds a libcurl without WebSockets | `find_package(CrowdyCPP)` fails and says why | The same |

## Server compatibility

CrowdyCPP targets the current platform APIs and degrades gracefully on older
deployments:

- **`userAppState` round-trip:** older game-api builds stored the base64
  `state` input verbatim and re-encoded on read (reads returned
  base64(base64(bytes))); newer builds round-trip symmetrically. Decode
  defensively if you must read rows written through an old server.
- **ck-exec (`client.exec()`):** a Game API that does not serve the `exec*`
  roots rejects the call with a GraphQL validation error. A ck-exec 0.16 host
  closes a session with 4403 when the player's access ends; an older host never
  does, and every other close reconnects as before.
- **Channel and team bans (`ban` / `unban`):** need the ck-api release after
  v2.43.1; an older Game API rejects the four mutations with a GraphQL
  validation error.

## Errors

GraphQL-layer failures throw structured exceptions mirroring CrowdyJS:
`CrowdyHttpError`, `CrowdyGraphQLError` (preserves `extensions.code`,
`remediation`), `CrowdyNetworkError`, `CrowdyTimeoutError`,
`CrowdyProtocolError`. Branch on `error.code()` rather than parsing messages.
`graphql::accessRefusalOf(errors)` (ACCESS_REVOKED, ACCESS_SUSPENDED with `suspendedUntil`,
ACCESS_NOT_GRANTED), `appPausedOf` (APP_PAUSED, `reason`), `actorExistsOf` (ACTOR_EXISTS,
`ownedByCaller`), `accountBlockedOf` (ACCOUNT_BLOCKED, with `blockedUntil` for a timed block) and
`groupMemberBannedOf` (GROUP_MEMBER_BANNED) read the refusals a player should be told about from
`CrowdyGraphQLError::errors()` or `GraphQLOutcome::errors`. A paused app still mints: check
`domains::isAppPaused(token.runtimeGate)` before entering the world.
A managed player's sign-in that must wait in [the sign-in line](#the-sign-in-line) is a
PLATFORM_BUSY: `graphql::signInQueueOf(errors)` (0.99.0) reads its place, wait and ticket,
and `platformBusyOf` still reads its `retryAfterMs`.
Subscriptions are non-throwing: `onNext` receives
`GraphQLSubscriptionOutcome`, while `onError` receives a typed terminal
`GraphQLSubscriptionError`. Destroying its move-only handle suppresses queued
callbacks and sends protocol `complete` when connected.

The replication layer never throws on the hot path: sends return
`crowdy::Result` codes, server-reported failures arrive as
`GenericError` notifications correlated by sequence number, and connection
state changes surface through a status callback. Note the protocol's
documented semantics: UDP is best-effort, sequence numbers are correlation
(not idempotency), and **auth failures are often silent drops** — see
[Operations](https://docs.crowdedkingdoms.com/replication-api/operations).

## Schema refresh and codegen

The GraphQL surface is generated from committed artifacts so external builds
never need network access or sibling repos:

```bash
# Maintainer-only Node dependencies (not part of a CMake consumer build).
npm ci

# Maintainers: refresh the unified published SDL
node scripts/schema-sync.mjs            # writes schema.gql from application-api.graphql
node scripts/codegen.mjs                # regenerates include/crowdy/generated/
# commit schema.gql and include/crowdy/generated/ together
```

`scripts/schema-sync.mjs` downloads the published unified SDL
(`https://docs.crowdedkingdoms.com/schema/application-api.graphql`); `--game <path|url>`
overrides the source. There is one schema because there is one origin: the
published management SDL is a **derived** subset for the docs tab, not a second
endpoint. A sync also records where the snapshot came from, in
`package.json`'s `publishedSchemaSnapshot` — commit that alongside `schema.gql`.

`schema.gql` is the **pinned artifact**: it is what every external build compiles
against, and CI checks it **offline**
(`node scripts/schema-sync.mjs --check --offline`) — that it is in canonical form
and matches its provenance record, both of which are properties of the commit.
CI used to compare it against the live SDL, which meant an unrelated commit could
turn red hours after it was pushed because someone republished the docs site.
Whether the snapshot has fallen *behind* the published SDL is a real question and
is asked daily by `.github/workflows/schema-drift.yml`, which files an issue
naming the `cks-docs` commit that published the change, which fields moved, and
what to run. `--check` without `--offline` performs that live comparison by hand. Operation documents live in `operations/<domain>/*.graphql` and follow
the same shapes as CrowdyJS. Codegen isolates each named operation with only
its transitive fragments and embeds schema and operation-input digests in
generated headers; `node scripts/codegen.mjs --check` verifies them without
modifying files.

### Parity maintenance gates

CrowdyCPP tracks CrowdyJS **18.0.0**. The source of truth is
`crowdyjsParityTarget` in `package.json` — quote it from there, not from this
sentence, which said 14.1.0 at a commit hash for a day after 0.26.0 moved the pin; CI reads that commit before checkout,
and the parity/fixture tools reject a checkout whose package version or HEAD
does not match. After either SDK changes its public surface:

```bash
# Optional for nonstandard layouts. Otherwise tools resolve ../CrowdyJS,
# ./CrowdyJS (CI), then the sibling of this worktree's primary git checkout.
export CROWDYJS_PATH=/path/to/CrowdyJS

# Compare both schemas in both directions, audit roots/methods, and refresh docs.
node tools/parity/parity.mjs --crowdyjs "$CROWDYJS_PATH" \
  --write docs/parity-matrix.md --strict
npm run check:operations
npm run check:parity

# CrowdyJS must be built first. Every fixture tool rejects tracked checkout
# changes, a wrong package version, or a wrong commit.
npm run check:layout-fixtures
npm run check:studio-state-fixtures

# Parser/gate behavior.
npm test
```

An explicitly configured `CROWDYJS_PATH` is authoritative and fails clearly
when invalid. Automatic resolution likewise fails if no deterministic
sibling/CI/worktree checkout exists; it never skips or weakens parity.

The reviewed baseline accepts only named classifications. A **portable gap** is
shown as missing work and is not presented as parity; native equivalents and
inherently browser-only surfaces are the only waivers. New differences and
stale classifications fail. `--strict` additionally fails on every remaining
portable gap and is the strict portable-parity release gate used by CI.

When intentionally changing the target, update the pinned CrowdyJS SHA, sync
the descriptor/preemption, control-gate, 11-tool Studio host, and layout
fixtures with their `tools/parity/*-fixtures.mjs --write` commands, validate
the shared Studio state fixtures, regenerate `docs/parity-matrix.md`, and
commit the pin plus changed fixtures and generated evidence together. Include
schema snapshots and generated headers whenever the target also changes SDL.
None of these maintainer gates run during a normal external CMake build.

## Tests

- `ctest` — offline unit tests (wire codec golden vectors, HMAC vectors,
  GraphQL-WebSocket handshake/reconnect/frame/cancellation behavior, bundle
  parsing, malformed-input fuzz, codec round-trips, the fleet session against a
  loopback server, and the CrowdyJS cases the
  native code replays: the exec gateway and voice payload fixtures). A build
  configured with `CROWDY_WITH_OPUS=ON` adds `opus_test`.
- A build configured with `CROWDY_NO_EXCEPTIONS=ON` compiles with
  `-fno-exceptions` and runs the applicable reduced-surface matrix. The
  package omits exception-contract layers listed in [Build](#build), and its
  install test verifies those unsupported headers are not shipped.
- `npm test` — offline Node tests for schema/parity parser behavior.
- `tests/e2e/` — end-to-end suites (two-client fan-out, gamer journey, token
  refresh/reconnect, opt-in marketplace chunk claim/release, and the complete
  native Studio factory/edit/BUILD/draft/Play takeover lifecycle) that run
  against a deployment you configure via
  environment variables (`CROWDY_E2E_API_URL`, `CROWDY_E2E_HTTP_URL`,
  `CROWDY_E2E_EMAIL`, `CROWDY_E2E_APP_ID`, …). Skipped when unset.
- `tests/prodsmoke/` — a read-only smoke test of the discovery and endpoint-move
  path against a live tier. Not part of any build and not run by CI; it needs the
  network. It exists because the estate rule is the one piece that cannot be
  proven by a fixture: a guard that refused
  `ck.<tier>.crowdedkingdoms.com -> ck-<dc>.<tier>.crowdedkingdoms.com` would pass every
  test in this repo and then decline every redirect in production. Build it
  against an installed package and run:

  ```bash
  cmake -S tests/prodsmoke -B build-prodsmoke -DCMAKE_PREFIX_PATH=<install-prefix>
  cmake --build build-prodsmoke
  ./build-prodsmoke/prod_smoke https://ck.prod.crowdedkingdoms.com <appId>
  ```
- `benchmarks/` — codec ns/op, the send-path cost breakdown (`bench_send`:
  encode vs MAC vs socket write, with the alternatives for each priced side by
  side), the receive path of a player's connection (`bench_receive`: read and
  verify, then dispatch), and end-to-end echo latency against an env-configured deployment. See
  [benchmarks/README.md](benchmarks/README.md) for how to run them and the
  recorded results.

## Docs

- [Replication API (native UDP)](https://docs.crowdedkingdoms.com/replication-api/intro)
- [Wire formats](https://docs.crowdedkingdoms.com/replication-api/wire-formats) · [HMAC](https://docs.crowdedkingdoms.com/replication-api/hmac)
- [Management API](https://docs.crowdedkingdoms.com/management-api/intro) · [Game API](https://docs.crowdedkingdoms.com/game-api/intro)
- [Agentic Studio from a native client](docs/native-agent-api.md)
- [Native Studio integration](docs/native-studio-integration.md) · [Native player host](docs/native-player-host.md) · [GraphQL WebSockets](docs/graphql-websocket.md)
- [CrowdyJS / CrowdyCPP / Game API compatibility](docs/compatibility.md)
- [Release verification checklist](docs/release-checklist.md)
- [Grids & permissions](https://docs.crowdedkingdoms.com/game-api/grids-and-permissions)
- [CrowdyJS](https://github.com/CrowdedKingdoms/CrowdyJS) — the TypeScript SDK this API surface mirrors
- Agent index: [llms.txt](https://docs.crowdedkingdoms.com/llms.txt)

## License

MIT
