# CrowdyCPP migration notes

## 0.99.0 The sign-in line

Pinned to CrowdyJS 18.45.0. **Nothing in your code has to change**: 0.99.0 adds calls and changes none, and a
program written for 0.98.1 builds and runs as it is, against the same Application API.

When more players sign in than the platform can take at that moment, a managed player's sign-in is refused
`PLATFORM_BUSY` with a place in a line, an estimated wait, and a ticket (Application API v2.99.0). A program
that does nothing about it still works: it is told `PLATFORM_BUSY`, as before, and a try without a ticket keeps
its place. What 0.99.0 adds lets a game show the wait:

| New | What it does |
| --- | --- |
| `graphql::signInQueueOf(errors)` | Reads a refused sign-in's `ticket`, `place`, `estimatedWaitMs`, `line`, `retryAfterMs` and `newChallenge`; nothing for any other error. `platformBusyOf` is unchanged |
| `queueTicket` and request options on `portal().exchangeManagedPlayerAssertion` (and its `Async`), and `MinecraftSignInParams::queueTicket` | Sends the ticket with the next try. Sent only for a string of 1 to 512 characters |
| `portal().signInQueue(tickets)` and `signInQueueAsync` | Up to 1,000 tickets' places in one call, for a server that holds many waiting players |
| `domains::SignInLine` and `domains::waitInSignInLine` (`crowdy/domains/sign_in_line.hpp`) | Try, report the place (`onPlace`), wait the time the platform asked (200 ms at least, 30 seconds at most), and try again with the ticket. `SignInLine` is polled from your frame and works in a `CROWDY_NO_EXCEPTIONS` build |
| `GraphQLErrorDetail::queueTicket`, `queuePlace`, `queueEstimatedWaitMs`, `queueLine`, `newChallenge` | The refusal's fields as parsed; read them through `signInQueueOf` |

**Source compatibility.** `MinecraftSignInParams` gains `queueTicket` as its last member, so a program that fills the struct by position builds as before. The new forms of `exchangeManagedPlayerAssertion` and its `Async` are overloads beside the existing ones.

**What needs which Application API.** A sign-in that is given no ticket sends exactly what 0.98.1 sent.
`signInQueue`, and a sign-in that sends a ticket, need v2.99.0. Against an older API a sign-in that carried a
ticket is refused at validation; the SDK drops that refusal, which repeats the request, and sends the sign-in
once more without the ticket.

**The line is switched on or off for a whole environment.** While it is off, no place arrives:
`signInQueueOf` answers nothing, the helper waits on a busy answer as the platform asks, and `signInQueue`
answers every ticket `ready`.

## 0.98.1 The same release for test and production, and the receive path at 0.97.1's speed

Pinned to CrowdyJS 18.44.1. **Nothing in your code changes**: no call, argument, type, or default differs from
0.98.0, and it needs the platform releases 0.98.0 needs (below). 0.98.0 stayed on dev, so this is the first
release after 0.96.1 with a `test` and a `prod` tag. If you come from 0.96.1 or 0.97.x, read the 0.98.0 entry
below: everything in it applies.

- **The documents are the same requests.** The nine GraphQL documents 0.98.0 wrote in its headers are
  generated from the published schema, which carries Application API v2.100.0. Eight are byte for byte what
  0.98.0 sent. `ExecAPI::kExecInstancesDocument` differs in white space only: each argument is on its own
  line. The constants keep their names.
- **Three constants are new**: `VoxelsAPI::kListVoxelUpdatesByDistanceFallbackDocument`,
  `kListVoxelUpdatesByDistanceCellsFallbackDocument`, and `kListVoxelUpdatesByDistanceCellsTimedFallbackDocument`,
  the three stored-edits reads without `completeThrough`. `listByDistance` and its region forms send them
  once an Application API has refused the field, as 0.98.0 did with the generated documents of that day.
  `session::ChunkStore` sends the timed one, as before.
- **If you used `gen::voxels::kListVoxelUpdatesByDistance...Document` or `gen::voxels::kVoxelUpdateCountDocument`
  directly**, they now select `completeThrough` and `newestCreatedAt`, which need Application API v2.97.0.
  Use the `VoxelsAPI` calls, which fall back, or the fallback constants.
- **Receiving is as fast as in 0.97.1 again.** 0.98.0 added a test to the branch that reads a refusal, and
  the compiler's code for every received message became about 30 ns slower: 7% on plain bundles, 9% on signed
  ones. The test is the same and is now out of line. Nothing is read or delivered differently.

## 0.98.0 A refusal names its player, notices of a carried player's change, and Application API v2.97.0

Pinned to CrowdyJS 18.44.0, which carries the same. This is the SDK's part of cks-minecraft-mod MC-36 and MC-37.
What each part needs from the platform:

- **Realtime servers v0.52.0** for a refusal that names its player and for the notices. They have been on dev
  since December 3, 2026; test and production run v0.51.0. An older realtime server ignores both requests, and
  the session works as 0.97.1's does.
- **Application API v2.97.0** for `fleetSessions().playerChanges`, `admin().usage().orgTokenOperations`, the
  held-back instances, `completeThrough`, and `newestCreatedAt`. It has been on dev since December 2, 2026;
  test and production run v2.96.0.
- **ck-exec 0.28.0** for a hub that answers `START_FAILED`. On dev since December 2, 2026; test and production
  run 0.27.0.
- **Nothing newer** for `fleetSessions().readPlayer`, `RequestOptions::bearer`, `ExecConnection::describe`,
  `ExecCallAsPolicy::of`, `exec().requiresPass`, and `crowdy/version.hpp`.

**0.98.0 stays on dev.** The published schema this SDK generates from carries Application API v2.96.0, so the
documents that select what v2.97.0 added are written in headers and the parity matrix lists 23 schema
differences as covered. 0.98.1 follows when the published schema carries v2.97.0, and is the release that
reaches test and production.

### Your code needs a change in two cases

- **It calls `voxels().count`, `admin().usage().appGraphqlOperations`, `exec().instances`, or `exec().status`
  against an Application API before v2.97.0.** From 0.98.0 those four select fields that v2.97.0 added, and an
  earlier Application API refuses the request with HTTP 400. Stay on 0.97.1 there until that Application API is
  v2.97.0. (`voxels().count` needed v2.95.0 before; the other three needed nothing newer than v2.85.0.)
- **It reads `GraphQLOutcome::body` of a request that was answered with an HTTP redirect.** The body is now
  `graphql::kRedirectNotFollowed`, and the redirect's own body is not handed over. See "No redirect" below.

A consumer build may also stop configuring: see "The package refuses a libcurl without WebSockets" below.

### What changes for a game server that upgrades and touches nothing

**On realtime servers v0.51.0, nothing you can see.**

- The session's capabilities advertisement carries two more bits (16 and 32). That server ignores them.
- A fleet session reads a refusal of exactly 3 or 11 bytes. A type-3 frame of another length is dropped and
  counted as malformed; a v0.51.0 server sends only 3 bytes.
- `genericError`, `sendRefused`, `notPresent`, and every send behave as in 0.97.1. `sendRefused` still needs a
  sequence number that names one carried player.

**On realtime servers v0.52.0, a session that changes nothing is told more.** Both requests are on by default.

- Every refusal for a carried player's send is 11 bytes and names the player. It is 8 bytes more data out for
  each refusal.
- **`sendRefused` is called for every verified refusal that names a player**, whatever the session's send rate.
  Through 0.97.1 it was called only when the sequence number could belong to one player, which a busy server
  rarely saw. A handler that does work for each call now does it more often. It is also called for a player the
  session's table no longer holds (`carried` false, `userId` 0): do not carry again on those.
- `genericError` is called for the same refusals as before, with `GenericError::named` true and
  `playerGameTokenId` set, and `keepalive` true when the refused send was that player's heartbeat (before, it
  was judged by the sequence number alone).
- `notPresent` is made on a busy session too: a heartbeat refused `UNAUTHORIZED` is matched by its player.
- **Notices arrive.** With no `playerChanged` handler they are counted (`Stats::playerNoticesReceived`) and
  dropped. Each is a datagram of data out.
- To keep 0.97.1's behaviour exactly, set `FleetConfig::namedRefusals = false` and `playerNotices = false`.

**On Application API v2.96.0 with 0.98.0**, the four calls above are refused, and the three stored-edits reads
make one extra request, once for each client (see `completeThrough` below). Everything else is as before.

### Realtime servers v0.52.0

- **`FleetConfig::namedRefusals` and `playerNotices`** (both true) ask for `FLEET_NAMED_REFUSAL` (capability
  bit 16) and `FLEET_PLAYER_NOTICES` (bit 32). `FleetSession::setNamedRefusals(bool)` and
  `setPlayerNotices(bool)` change them on a live session and advertise at once; `namedRefusals()` and
  `playerNotices()` read them. `ClientCapability::kFleetNamedRefusal` and `kFleetPlayerNotices` are the bits.
- **A refusal of 11 bytes names its player** (`wire::parseFleetRefusal`, `wire::kNamedGenericErrorSize`): the 3
  bytes of before, then the player's game token id. The session reads the id only from a frame that verified.
  An unverified 11-byte refusal is delivered exactly as a 3-byte one with the same sequence number and code.
- **`GenericError`** gains `named` and `playerGameTokenId`, with `namesPlayer()` and `sessionsOwn()` (a named
  refusal of the session's own message, id 0).
- **`FleetSendRefused`** gains `named`, `carried`, `heartbeat`, `messageType`, `unauthorized()`, and
  `actorUpdate()`. The README's table says what each means. `unauthorized() && carried && actorUpdate()` is the
  sign that the realtime server no longer counts the player as carried here: carry again.
- **`FleetHandlers::playerChanged`** is called with `FleetPlayerChanged { playerGameTokenId, userId, what }` for
  `FLEET_PLAYER_CHANGED` (61). `what.groups`, `contacts`, `comm`, and `appState` say what changed, and
  `what.raw` is the byte as sent. Only a notice that verified and names a player the table holds is delivered.
  The session reads nothing again by itself.
  - A change of contacts, blocks, or communication settings sets `contacts` and `comm` together: the realtime
    servers are told that one of them changed, and are not told which. It can arrive twice, two seconds apart.
  - A change of teams, channels, or app state brings a notice from the Application API release that sends
    those changes to the realtime servers, which was not on a tier on December 3, 2026. Until then
    `fleetSessions().playerChanges` is how a server hears of them.
- **`FleetSession::Stats`** gains `namedRefusalsReceived`, `sendRefusalsNotCarried`, `ownSendsRefused`,
  `playerNoticesReceived`, `playerNoticesIgnored`, and `sendRecordsDropped`.
- **What the session remembers of its sends is bounded.** For each sequence number it keeps a fixed number of
  records that follows `FleetConfig::maxPlayers`, forgets the oldest past that, and counts each one forgotten
  in `sendRecordsDropped`. A refusal of a forgotten send still names its player; only `messageType` is empty.

### Application API v2.97.0

- **`fleetSessions().playerChanges(appId, userIds, since)`** (`playerChangesAsync`) answers
  `PlayerChanges { asOf, players }`: for each player named that has a time to answer, when their teams and
  channels, contacts and blocks, communication settings, and app state last changed. Pass the last answer's
  `asOf` as `since`. A call names up to `kPlayerChangesMaxUserIds` players; more are refused before any request
  (`INVALID_ARGUMENT`; `Errc::InvalidArgument` in the async form), and the message names the count and no id.
- **`fleetSessions().readPlayer(appId, playerToken, what)`** (`readPlayerAsync`) reads a player's teams and
  channels, contacts and blocks, and app state, and the communication settings on request, as one request sent
  with that player's app token. It answers `FleetPlayerRead { teams, channels, contactList, blocks,
  commSettings, state }`. The client's own bearer is not changed. `what` is a `FleetPlayerReadSelection`, and a
  notice's `what` converts to it.
- **`graphql::RequestOptions::bearer`** sends one request with another Bearer token than the client's own.
- **`completeThrough` on the stored-edits reads.** `voxels().listByDistance`, `listInRegionCells`, and
  `listInRegionCellsTimed` (and `listInRegion`, which calls the first) select it, and
  `VoxelsAPI::completeThroughOf(page)` reads it as an optional string. **The reads keep working on an older
  Application API:** when the API refuses the request for that field alone, the client asks once more without
  it, answers `completeThrough` as null, and asks without it from then on (`voxels().completeThroughServed()`
  is false). Any other refusal is yours, sent once. `session::ChunkStore` reads as before, without the field.
- **`voxels().count`** answers `newestCreatedAt`.
- **`admin().usage().appGraphqlOperations`** takes `to` and answers `calls` in each row. Read `calls` for the
  number of calls. **`admin().usage().orgTokenOperations(orgId, options)`** is new: what your servers called
  with your org tokens, by operation, with the calls and the errors.
- **`exec().instances(appId, filter)`** takes an `ExecInstancesFilter { heldBack, nodeType, key }`, and each
  instance answers `heldBackSince`, `startFailures`, `nextStartAt`, `erasuresWaiting`, `lastStartFuel`,
  `lastStartFuelLimit`, `lastSnapshotFuel`, `lastSnapshotBytes`, and `fuelPerCall`. **`exec().status`** answers
  `heldBack { count, erasuresWaiting, instances }`.
- **A refused voxel write.** From v2.97.0 `voxels().update`, `voxels().rollback`, and `chunks().update` can be
  refused `PLATFORM_BUSY` with nothing written. `graphql::platformBusyOf` reads it, as it reads every busy
  refusal. The SDK never sends a write again by itself.

### ck-exec 0.28.0

- **`ExecReply::startFailed()`** (and `kit::KitReply::startFailed()`) is true only for an `Unavailable` reply
  whose message starts `START_FAILED: `: the call reached a hub whose own start failed. The hub did not run
  the call and the platform holds it back. `ExecConnection` never sent a replied call again. The kit runtime,
  which sends a call with an action id again on `Unavailable`, does not send this one again.

### What the live run of 0.97.1 found

- **The package refuses a libcurl without WebSockets.** `find_package(CrowdyCPP)` finds libcurl again in your
  project. When it finds one older than 8.13, or one that says it has no `ws` and `wss`, and the SDK was built
  with the WebSocket transport, the package is not found and the message names what it found. Before, the
  program linked and had no transport for hub connections and subscriptions at run time. Pass the same
  `CMAKE_PREFIX_PATH` (or `CURL_INCLUDE_DIR` and `CURL_LIBRARY`) the SDK was built with, or
  `-DCROWDY_ALLOW_CURL_WITHOUT_WEBSOCKETS=ON` when the program sets `ClientConfig::webSocketTransport` itself.
  `graphql::curlWebSocketTransportBuilt()` is new, and a `CrowdyClient` that starts without a transport its
  build has logs an error.
- **The policy calls have a checked reader.** `ExecCallAsPolicy::of(answer)` answers a policy only when the
  answer states one, and `exec().requiresPass(appId)` (`requiresPassAsync`) answers `std::optional<bool>`.
  `callAsPolicy` and `setCallAsPolicy` keep their signatures and answer the JSON as it came, where
  `["requiresPass"].asBool()` is false for a missing field.
- **`AppTokenResponse::userIdUint64()`** answers the user id as `callAs` and `vouch` take it.
- **`Status::error()`** answers the code under the name `Result<T>` has it, beside `Status::code`.
- **`crowdy/version.hpp`**: `crowdy::kVersion`, `kVersionMajor`, `kVersionMinor`, `kVersionPatch`, and the
  `CROWDYCPP_VERSION` macros.
- **The README's pass example** minted on a client and then called as the player on it. `mintAppToken` answers
  a token and does not install it; the example now makes a client for the player.

### No redirect, and nothing printed shows a token

- **No transport follows an HTTP redirect.** The HTTP transport followed none since 0.96.0; the WebSocket
  transport now says so too. A 3xx from any transport, one you supply included, is a failure of kind `Http`
  with the 3xx as `httpStatus` and `graphql::kRedirectNotFollowed` as `body` and `errorMessage`. What the
  redirect carried is not read, so a refusal inside it does not move the client. A transport you supply must
  hand a 3xx back as the response it is: the client cannot see a redirect that a transport followed by itself.
- **`ExecConnection::describe()`** is the connection in one line for a log, without the connect token.
  `lastFailure()`, the reply of a failed call, and the reason an `onAccessEnded` listener is told have the
  connect token taken out of any text a transport or a gateway handed back, in whatever form the URL carried
  it (as it is, or percent-encoded with digits of either case). A WebSocket transport you supply is handed a URL that ends in the connect token: keep
  that URL out of your logs.

## 0.97.1 Every token answer carries the player's pass, and Application API v2.96.0

Pinned to CrowdyJS 18.43.0, which carries the player pass and selects the same fields. **The calls that answer
an app token need Application API v2.96.0 from this release on.** `portal().mintAppToken`, `exchangeCode`,
`completeEntry`, `refresh` (and `refreshGameplayToken`, which calls it), `exchangeManagedPlayerAssertion`, and
`signInWithMinecraft` now select `playerPass`, and an earlier Application API refuses a selection it does not
know. Through 0.97.0 those calls needed what 0.96.1 needs, Application API v2.90.0. Application API v2.96.0 and
ck-exec 0.27.0 have been on dev, test, and prod since December 2, 2026. 0.97.0 did not leave dev, so on test and
prod this is the first release after 0.96.1: read the notes for 0.97.0 below with it.

Your code needs a change in one case:

- It runs against an Application API before v2.96.0, such as a stack of your own. Stay on 0.97.0 there until
  that Application API is v2.96.0: with 0.97.1 every sign-in and every token refresh is refused.

What changed since 0.97.0, and nothing else did:

- **The token answers carry the pass.** `AppTokenResponse::playerPass` is filled by every call that answers an
  app token. A game server takes the pass from the answer the player's token came in, at sign-in and at each
  refresh, and shows it with `ExecConnection::vouch`. It no longer needs a `portal().playerPass()` call after a
  mint or a refresh. `portal().playerPass()` stays, for a server that was given a player's token without the
  answer it came in. The field is null where hubs are not set up. A value that is not a string of 1 to 2,048
  bytes is read as no pass, so `playerPass.has_value()` means there is a pass a hub server can read.
- **The three documents are generated from `operations/`.** The published schema has carried Application API
  v2.96.0 since December 2, 2026, so the documents 0.97.0 wrote in its headers moved: `PlayerPass` is in
  `operations/portal/PlayerPass.graphql`, and `ExecCallAsPolicy` and `SetExecCallAsPolicy` are in
  `operations/exec/Exec.graphql`. Each generated document is byte for byte the one 0.97.0 sent.
  `PortalAPI::kPlayerPassDocument`, `ExecAPI::kExecCallAsPolicyDocument`, and
  `ExecAPI::kSetExecCallAsPolicyDocument` keep their names and values.
- **`graphql::appTokenRequiredOf(errors)`** reads the refusal `portal().playerPass()` answers when the client's
  bearer is a session token (`APP_TOKEN_REQUIRED`, `graphql::kAppTokenRequiredCode`). It is new, as CrowdyJS
  18.43.0 has it.
- **`schema.gql` is the published schema of December 2, 2026**, with Application API v2.96.0: the root fields
  `playerPass`, `execCallAsPolicy`, and `setExecCallAsPolicy`, their types, and `AppTokenResponse.playerPass`.
  It matches the schema of the pinned CrowdyJS, and the parity matrix lists no schema difference.

Everything else is as 0.97.0 has it. `vouch` is still explicit: the SDK never sends it by itself. A sign-out
still does not end a pass before its expiry, 30 minutes at most.

## 0.97.0 The player pass: a game server shows that its players are signed in

Pinned to CrowdyJS 18.42.0, which does not carry the player pass yet. Your code needs no change: everything here
is new, and the SDK sends none of it unless you call it. What the new calls need from the platform:

- ck-exec 0.27.0 on the hub servers for `ExecConnection::vouch`, and for an app to require a pass. A hub server
  before 0.27.0 ends a session that sends the vouch frame.
- Application API v2.96.0 for `portal().playerPass()`, `exec().callAsPolicy`, and `exec().setCallAsPolicy`. An
  earlier Application API refuses them.
- Nothing newer for the rest: every other call works with what 0.96.1 worked with.

Neither was on a tier when this was written, on December 2, 2026. This is the SDK's part of cks-minecraft-mod
MC-35.

- **What a pass is for.** An organization's game server holds one hub connection for itself
  (`exec().connectAsServer`) and makes calls for a player it names (`callAs`). The hubs took the server's word
  for which player that is. That is sound for the organization's own managed players. For a player with their
  own Crowded Kingdoms account it means that whoever holds the org token can act in the app's hubs as that
  player. A pass is the Application API's signed statement that this player is signed in to this app. An app can
  now require it: a hub call for a player is then refused unless the server has shown that player's pass.
- **`ExecConnection::vouch(player, pass, done)`** shows a pass on a server connection (client frame 0x06) and
  reports the gateway's reply: `ok()`, or a refusal. `player` is the player's user id, as for `callAs`.
  - It is explicit. The SDK never vouches by itself, because a hub server before ck-exec 0.27.0 ends a session
    that sends the frame. Call it only where the hub servers run 0.27.0.
  - A pass belongs to the connection it was shown on. Vouch again for every player after a reconnect
    (`onReconnect` says when), and after each refresh of a player's app token, with the new token's pass. A
    later vouch for the same player replaces the earlier one.
  - A vouch caught by a lost connection is not sent again, unlike a call: `done` gets `Unavailable`.
  - A pass that is empty or longer than `kExecPlayerPassMaxBytes` is not sent, and answers as `passInvalid()`.
  - On a player's or a developer's connection nothing is sent and `done` gets `Denied`.
- **`ExecReply::passRequired()` and `passInvalid()`** read the two refusals. Both are `Denied` replies whose
  message starts with a code and a colon (`kExecPassRequiredCode`, `kExecPassInvalidCode`).
  `passRequired()` is a `callAs` the app refused for want of a pass: no handler ran, so vouch and call again.
  `passInvalid()` is a vouch whose pass the gateway did not take: get a new pass.
- **`portal().playerPass()`** (`playerPassAsync`) answers `domains::PlayerPass { pass, expiresAt }` for the app
  token the client holds: that token's player and app, expiring when the token does. The client's bearer must
  be the player's app token. A session token is refused `APP_TOKEN_REQUIRED` and an org token
  `ORG_TOKEN_NOT_ALLOWED`. On a game server this is the client it built for the player from the player's token.
- **The token answers do not carry the pass in this release (0.97.1 changed this).** From Application API v2.96.0 every answer that
  carries an app token also carries a pass, and `AppTokenResponse::playerPass` is where it is read. The calls
  of this SDK that answer an app token (`mintAppToken`, `refresh`, `exchangeCode`, and the rest) do not select
  that field yet, so it is null. An Application API before v2.96.0 refuses a selection it does not know, and
  selecting the field would fail every sign-in and refresh there. So call `portal().playerPass()` after a mint
  and after each refresh, and vouch with what it answers. A later release selects the field and needs
  Application API v2.96.0 for every sign-in.
- **`exec().callAsPolicy(appId)` and `exec().setCallAsPolicy(appId, requiresPass)`** read and choose whether
  the app requires a pass (`execCallAsPolicy`, `setExecCallAsPolicy`), each with an `Async` twin, answering
  `{ appId, requiresPass }`. Both need a person's session with `manage_apps` on the app: an org token and an
  app token are refused. Turn it on last, after the app's servers vouch, because from then on a call for a
  player without a pass is refused. It needs no deploy. An app with no hubs deployed answers `NOT_FOUND`, and
  where the hub servers do not check passes yet, turning it on answers `FEATURE_DISABLED` and changes nothing.
  Turning it off always works.
- **A game server's order.** For each player: get the player's app token as before, call
  `portal().playerPass()` on that player's client, then `hub->vouch(userId, pass.pass, done)`, then `callAs`.
  When a `callAs` answers `passRequired()`, do the two steps again and call again.
- **What is not in this release.** A sign-out does not end a pass before its expiry, and neither does access
  that is revoked or suspended: a server that holds a player's pass can call for that player until the pass
  expires, 30 minutes at most. Requiring a pass needs ck-exec 0.27.0 and Application API v2.96.0, and it is off
  for every app until its developer turns it on.
- **Documents written in the headers, for now.** The published schema this SDK generates from does not carry
  what Application API v2.96.0 added. The three documents that name it are written in the headers until it
  does: `PortalAPI::kPlayerPassDocument`, `ExecAPI::kExecCallAsPolicyDocument`, and
  `ExecAPI::kSetExecCallAsPolicyDocument`. Your calls do not change when they move to the generated set.

## 0.96.1 The documents of 0.96.0 come from the published schema

Everything 0.96.0 changed, with the platform releases 0.96.0 needs; pinned to CrowdyJS 18.42.0. Your code needs
no change from 0.96.0: no call or type changed. The headers this SDK generates changed, which is why the release
has a number of its own. 0.95.1 and 0.96.0 did not leave dev. On test and prod this is the first release after
0.95.0, so read the notes for 0.96.0 and 0.95.1 below for what changes. Application API v2.95.1 has been on dev,
test, and prod since December 2, 2026.

- **The four documents are generated from `operations/`.** The published schema has carried what Application
  API v2.95.0 added since December 2, 2026, so the documents 0.96.0 wrote in its headers moved. `FleetSessions`
  is in `operations/fleetSessions/FleetSessions.graphql` (`gen::fleetSessions` in
  `crowdy/generated/operations.hpp`), `VoxelUpdateCount` and `DeleteVoxelUpdates` are in `operations/voxels/`
  (`gen::voxels`), and the settings query in `operations/managedPlayers/ManagedPlayers.graphql` selects
  `fleetSessionsOpen` (`gen::managedPlayers`). Each generated document is byte for byte the one 0.96.0 sent.
  `FleetSessionsAPI::kFleetSessionsDocument`, `VoxelsAPI::kVoxelUpdateCountDocument`,
  `VoxelsAPI::kDeleteVoxelUpdatesDocument`, and `ManagedPlayersAPI::kOrgManagedPlayerSettingsDocument` keep
  their names and values.
- **`schema.gql` is the published schema of December 2, 2026.** Beyond 0.96.0's snapshot it has the root fields
  `fleetSessions`, `voxelUpdateCount`, and `deleteVoxelUpdates`, their inputs and answers, and
  `OrgManagedPlayerSettings.fleetSessionsOpen`. It matches the schema of the pinned CrowdyJS, and the parity
  matrix lists no schema difference.
- **A hub gateway whose host has a percent sign or a character outside ASCII is not dialed.** This is the one
  change in behaviour. `execGatewayRefusal`, which decides where `exec().connect` sends a connect token, compares
  the gateway's host as it is written, and a WebSocket stack may decode `%2e` to a dot or convert such a name
  before it dials. It now refuses such a host or port, on the platform's estate as well, as
  `graphql::whyNotFollow` has since 0.96.0. Both ask `graphql::whyHostNotPlain(url)`, which is new. No gateway
  the platform names has such a host.

## 0.96.0 A client whose requests get no answer finds another address, and connections are kept

Pinned to CrowdyJS 18.42.0 (`dev/v18.42.0`), which carries the same changes with the two differences named
below. What it needs from the platform:

- Application API v2.95.0 for the calls that release adds: `fleetSessions().list`, an organization admin's
  `fleetSessions().close`, `voxels().count`, `voxels().remove`, and `voxels().removeUntilComplete`. The same
  release makes a repeated token refresh safe, which the refresh resend relies on.
- Application API v2.95.0 for `admin().managedPlayers().settings()`, which now selects `fleetSessionsOpen`. An
  earlier Application API refuses the selection. This is the one call whose requirement rose.
- Application API v2.95.1 for the rule that a client uses the address its token refresh answers. An earlier
  Application API answers a refresh with the instance that has the fewest realtime connections. Each such
  address serves the app, but clients that only make requests are not in that count, so they can all be sent to
  one instance: set `ClientConfig::followRefreshAddress = false` on such clients against it.
- Nothing newer for the rest: re-discovery from the request path, the rule for a server-named address, the kept
  connections, and no redirects work with any Application API this SDK supported before.

Application API v2.95.1 is on dev and test. Your code needs a change in seven cases:

- It builds a client that only makes requests (no subscription, no realtime connection) for an app, and that
  client should recover when its API instance goes away. Set `ClientConfig::appId` and `ClientConfig::discoveryUrl`
  on it, or build its configuration with `gameClientConfig(token, base)`, which sets both from the app token.
- It counted on a refused realtime-server assignment being asked again at once. A refusal is now returned to you.
  Wait `failure.retryAfterMs`, then call `connection->connect()`, or give `startGameSession` more
  `connectAttempts`, which waits for you.
- It must not move because requests failed. Set `ClientConfig::rediscoverAfterFailures = 0`, which switches off
  the request path's count and the subscription socket's. A client with no `discoveryUrl` and no `rediscover`
  callback never re-discovers, as before. To keep a client on its endpoint when a token refresh answers another
  address, set `ClientConfig::followRefreshAddress = false`.
- It reads `admin().managedPlayers().settings()` against an Application API before v2.95.0. Move that tier to
  v2.95.0 first, or stay on 0.95.1 there.
- It relies on the default HTTP transport following a redirect. The transport follows none now, and a 3xx is
  returned as the response it is. Point `ClientConfig::httpUrl` at the address that answers.
- It injects an HTTP transport of its own (`ClientConfig::transport` or `asyncTransport`). Switch off redirect
  following in the HTTP stack it wraps, for the reason under "No redirect is followed" below.
- It reaches the Application API through something that takes more than 5 seconds to make a connection. Raise
  `ClientConfig::connectTimeoutMs`, or set it to 0 for no connect timeout, as before.

What happened. On December 1, 2026 an API instance was removed while live app tokens still named it. Under direct
connect an app token's `applicationApiUrl` names one instance, and that instance's name stopped resolving. A game
server that held one request-only client for each player saw every request fail with `Could not resolve
hostname`, including the token refreshes, until its players had to sign in again. The SDK already knew how to
ask the shared origin where to go (`discoveryUrl`), but only a failing subscription socket or a realtime
connection made it ask. The game server's team reported three things (cks-minecraft-mod MC-31, MC-42, and MC-44),
and each is a change below.

What changed:

- **A refused assignment is not asked again at once (MC-31).** When `serverWithLeastClients` failed for any
  reason, the client re-discovered and, if that moved it, asked for a server again immediately. Measured with a
  pass-through that answered `serverWithLeastClients` with the Application API's busy answer (`PLATFORM_BUSY`,
  `retryAfterMs` 1300): the client asked the shared origin 1 ms later and asked for a server again 174 to 199 ms
  after the refusal. Now the client re-discovers and retries once only when the assignment got no answer from the
  Application API (`graphql::gotNoAnswer`, below). An answer is returned as it is: `PLATFORM_BUSY` with its wait,
  any other refusal code, whatever HTTP status it came with, or an answer that names no server.
  `GameSession::failure` and `Connection::lastAssignmentFailure()` carry the code and `retryAfterMs`, as since
  0.95.0. A `WRONG_DATACENTER` answer is still followed inside the request, before you see an outcome.
- **Requests that get no answer start a re-discovery (MC-42).** The client counts requests in a row that got
  no answer from the Application API. `graphql::gotNoAnswer(outcome)` is the rule, the same one CrowdyJS and
  CrowdyPy count by: a network failure, a timeout, a body that is not GraphQL, or a 502, 503, or 504 that
  carries no GraphQL errors, which is what a gateway in front of the API answers when the API behind it is not
  there. A REST call (`getOutcome`, `getAsync`) counts when it ends in a transport failure other than a
  cancellation or an oversized body. Any answer starts the count again, and a refusal is an answer whatever
  status it came with: the API's busy answer is a 503 that carries `PLATFORM_BUSY`, and it never starts a
  re-discovery. A cancelled request counts for nothing either way. At
  `ClientConfig::rediscoverAfterFailures` (3 by default, the number the subscription socket already used) the
  client asks the shared origin where its app is served and moves there: its requests, its subscription socket,
  and its next realtime-server assignment. The request that failed is not sent again, because a mutation that
  timed out may have been applied. Your next request goes to the new address.
- **A request-only client knows its app.** Re-discovery asks about an app, and until now the client read the
  app only from its live realtime connection, so a client without one could not ask. `ClientConfig::appId` is
  the app as a decimal string. `activeAppId()` answers the live connection's app when there is one and
  `ClientConfig::appId` otherwise. `gameClientConfig()` and `startGameSession()` set it from the token. A client
  that knows no app logs one warning the first time it would have re-discovered, and stays where it is.
- **The client does not follow an answer onto an address that just failed.** Measured after the incident, with both
  instance names of a datacenter unreachable: re-discovery moved one client of 64, and that one onto the other
  unreachable name. For the rest the shared origin named an address the client had just failed to reach, or
  the one it was on. The client now remembers the addresses it could not reach: at most 8, each for 5 minutes
  (`graphql::UnreachableAddresses`). When the shared origin's answer names one of them, the client moves to the
  shared origin itself (`ClientConfig::discoveryUrl`), which has just answered. Gameplay requests then go
  through the shared balancer until something moves the client again: a `WRONG_DATACENTER` answer, a
  `SERVER_DRAINING` event, or another re-discovery. The rule for a server-named address (below) applies to this
  move as to any other.
- **You can say what you could not reach, and learn what happened.**
  `RediscoverResult rediscoverEndpoint(appId, unreachable)` takes URLs or hosts you failed to reach, treats the
  address in use as one of them, and returns `moved`, the `endpoint` now in use, `onSharedOrigin`, and
  `nowhereElse` (the client asked and had nowhere to go). `bool rediscoverEndpoint(appId)` works as before: an
  answer that names the address in use is no move. Both share the remembered addresses.
- **The curl transport keeps its connections (MC-44).** Every call used to create a libcurl handle and free it,
  so every call resolved the name, opened a TCP connection, and made a TLS handshake. The transport now keeps
  up to 8 idle handles, each with its connections (used again for 30 seconds after their last call), its DNS
  cache (libcurl keeps a name for 60 seconds), and its TLS sessions. A call on a kept connection skips the DNS
  lookup, the TCP connection, and the TLS handshake. The pool belongs to one transport. Clients that share a
  transport (`ClientConfig::transport`) share its connections and its cookie jar, and clients that each use the
  default each keep their own. Timeouts, cancellation, the response limit, headers, cookies, and the protocol limits
  are unchanged.
- **What the kept connections change.** A kept connection that has been idle for 30 seconds is not used again:
  the next call opens a new one and the transport closes the old one. A server closes a connection that has
  been idle for long enough, and 30 seconds keeps the transport from sending on one at that moment. A call
  that does not reach its address (the name does not resolve, nothing accepts the connection, the TLS
  handshake fails, or the time runs out before the connection is made) frees the handle it used and every idle
  one, so the next call resolves and connects from nothing. When a
  server closes a kept connection after it read a request and before it sent any of an answer, libcurl sends
  that request once more on a new connection. With the 30-second limit that is left to a server that stops
  while it holds a request: one that dies between applying a mutation and answering it can receive that
  mutation twice.
- **The connection has a timeout of its own (MC-42).** `ClientConfig::timeoutMs` is for the whole request, and
  it was the only timeout, so a call to an address where nothing answers waited all of it before it counted as
  a request that got no answer. `ClientConfig::connectTimeoutMs` (5 seconds by default) is the time allowed for
  the connection alone: the name looked up, the TCP connection made, and the TLS handshake done. When it runs
  out the call fails as a timeout (`Errc::Timeout`, `CrowdyTimeoutError`) whose message says "before a
  connection was made". It counts toward the request path's re-discovery, which therefore starts sooner, and
  it frees the kept connections, as any call that does not reach its address does. The shorter of the two
  timeouts is used, so the connect timeout is never longer than `timeoutMs`. Set it to 0 for no connect
  timeout. A slow answer is unchanged: once the connection is made, only `timeoutMs` applies.
  `GraphQLClientConfig::connectTimeoutMs` is the same for a bare `GraphQLClient`, and a transport you inject
  receives it in `HttpRequest::connectTimeoutMs`. The subscription socket and the realtime connection keep
  their own (`SubscriptionOptions::connectTimeoutMs`, `GameSessionOptions::connectTimeoutMs`).
- **The re-discovery probe waits 10 seconds at most**, or the client's own timeout when that is shorter. It now
  runs on the thread of a request that has just failed, before that request's result is returned or delivered.
- **A moved `CrowdyClient` keeps working with its connection.** The realtime connection's re-discovery callback
  held the address of the client it was made in. After `CrowdyClient b = std::move(a)`, a reassignment that
  re-discovered called into `a`. It now reaches the client that owns the connection.
- **A bare `GraphQLClient`** gets the same signal from `setUnreachableHandler(afterFailures, handler)`. The
  handler receives an `UnreachableEndpoint` (the endpoint, the count, and the transport's message) and runs
  outside the client's locks, once for requests that fail together. A probe made from it must use another
  `GraphQLClient`, because this one's endpoint is the address that does not answer.
- **A client uses the address its token refresh answers.** From Application API v2.95.1, an instance answers
  `refreshAppToken` with its own address while it stays in service, and with another instance's address when it
  is about to be removed. So the answer's `applicationApiUrl` differs from the address in use in two cases: the
  instance is leaving, or the client called through the shared origin. Until now the client installed the new
  token and stayed where it was, so a client that only makes requests kept refreshing on an instance that was
  about to be removed. Now, once a refresh has installed its token, the client's requests go to the answered
  address from the next request on. Every refresh does this: `portal().refresh()` and `refreshAsync()`,
  `refreshGameplayToken()` and `refreshGameplayTokenAsync()`, and the realtime connection's own refresh.
  The deprecated `gameApiUrl` is read when `applicationApiUrl` is empty.
- **What a refresh's address does not move.** A subscription socket that is open stays open on the address it
  has. The next socket to open, which is a first subscribe or a reconnect after a failure, dials the answer's
  `applicationApiWsUrl`, or the address derived from `applicationApiUrl` when that field is empty.
  `watchRealtimeControl()` still moves an open socket when its instance says it is draining. The realtime
  connection keeps its server and a hub connection is untouched, because neither uses the API instance's
  address. The HTTP transport's kept connections to the address left are not closed at the move, because
  another client may share the transport. The transport stops using them once they have been idle for 30
  seconds, as it does with every kept connection.
- **When a refresh's address is not used.** The client stays where it is when the answer names no address, the
  address in use, an address the rule for a server-named address refuses (below), or an address the client
  could not reach in the last 5 minutes. It logs the last two once for each address.
- **With an Application API before v2.95.1** a refresh answer names an instance chosen anew, which is another
  instance most of the time. The client then moves its requests to another instance in service at each
  refresh. Every request still reaches an instance that serves it. Each move opens a new connection.
- **For code of your own.** `CrowdyClient::followRefreshAddress(token)` applies the same rule to an answer you
  obtained by a path of your own, and returns whether the requests moved.
  `PortalAPI::setRefreshedHandler(handler)` is called with a refresh's answer once its token is installed, for
  a `PortalAPI` you built over a bare `GraphQLClient`. `GraphQLSubscriptionClient::setNextEndpoint(url)` sets
  where the next socket dials and leaves an open one alone.
- **One rule for an address a server names.** A client is moved on a server's word in four ways: a
  `WRONG_DATACENTER` answer, the shared origin's answer to a re-discovery, the fall back to the shared origin,
  and the address a token refresh answers. Each sends the player's token to the address named. All four now ask
  `graphql::whyNotFollow(current, candidate)` first, for the API address and for the WebSocket address when
  the answer names one, and the client stays where it is when either is refused. It logs the refusal once for
  each address, by host and port only. The rule refuses:
  - an address outside the client's estate, as before (the last two labels of the host must match);
  - any other host when either host is an IP literal. `1.2.3.4` and `5.6.3.4` share their last two labels and
    counted as one estate. A host is an IP literal when it is a bracketed IPv6 address or its last label is a
    number, which covers the shorter spellings a resolver also reads as an address;
  - `http` or `ws` when the address in use is `https` or `wss`. A client on `http` may still be moved to `http`,
    which is what a local stack does, and any client may be moved to `https` or `wss`;
  - an address with userinfo (`https://name@host`), a backslash, a space, or a control character, a host with
    a trailing dot or an empty label, and anything that is not `http`, `https`, `ws`, or `wss`;
  - a host or port with a percent sign or a character outside ASCII, even the client's own. The rule compares
    the host as it is written and decodes nothing, and an HTTP stack may decode `%2e` to a dot or convert such
    a name before it connects. An IPv6 address with a zone id is such a host.
  Until now the WebSocket address of a `WRONG_DATACENTER` answer, of a re-discovery answer, and of a refresh
  answer was not checked at all: only the API address was held to the estate. `moveToDatacenter()` applies the
  rule, so a call of your own with a server's addresses is held to it too. `graphql::mayFollow` is the same
  rule as a yes or no.
- **Your own re-discovery callback is held to the same rule.** An answer from `ClientConfig::rediscover` was
  held to the estate before this release, and it still is: it goes through `graphql::whyNotFollow` as the
  shared origin's answer does, for the API address and the WebSocket address. What such a callback answers is
  most often a server's answer passed on, such as a re-mint's `applicationApiUrl`. The addresses you put in
  `ClientConfig` yourself are your word and are not checked.
- **No redirect is followed.** The default HTTP transport used to follow up to five redirects, to any `http` or
  `https` host (from `https`, to any `https` host). Every request carries the player's token, and a sign-in
  carries a password in its body. A 307 or 308 sends the same body to wherever the `Location` header says, and
  libcurl before 7.58.0 sent the `Authorization` header to another host as well (before 7.83.0, to another port
  or scheme of the same host). The re-discovery probe is such a request. The transport now follows no redirect
  and returns the 3xx as the response. A transport you inject must do the same.
- **A refresh that gets no answer is sent again (cks-minecraft-mod MC-38).** From Application API v2.95.0 the
  old token stays valid for one minute after a refresh, and a refresh sent again with it in that minute answers
  the same new token. When a refresh gets no answer (`graphql::gotNoAnswer`), `portal().refresh()` sends it
  again with the token still held, to the endpoint the first send went to, twice at most, 0.5 and then 2
  seconds later (`domains::kAppTokenRefreshResendWaitsMs`), and then reports the last failure as it always
  reported one. A refusal is an answer and is sent once. Nothing is sent again when the token the client holds
  changed during the wait. If every send fails, the token held is unchanged, and a refresh you make within the
  minute answers the same new token. `refreshGameplayToken()` and the realtime connection's own refresh do the
  same, because they refresh through `portal()`. The blocking forms wait on the calling thread, so a refresh
  that gets no answer three times returns up to 2.5 seconds later than before, plus the two extra requests.
  `PortalAPI::setResendWait(fn)` replaces the sleep with a function of your own. The async forms wait on the
  client's dispatcher, so the resend leaves from a later `poll()`; a `PortalAPI` over a `GraphQLClient` with no
  dispatcher reports the first failure. With an Application API before v2.95.0 the old token ends at once, so
  a resend after a lost answer is refused, which is the failure you had before. Every other mutation is still
  sent once. `RequestOptions::endpoint` is how a request names the endpoint it goes to, and
  `graphql::throwOutcome(outcome)` throws what `request()` throws for a failed outcome.
- **The switch for a refresh's address.** `ClientConfig::followRefreshAddress` is true by default, as CrowdyJS's
  `followRefreshAddress` is. Set it false and a refresh installs its token and moves nothing. A call of your own
  to `CrowdyClient::followRefreshAddress(token)` still follows.
- **The open fleet sessions, and an admin's close (Application API v2.95.0).** `fleetSessions().list(orgId,
  appId)` answers the organization's open sessions as `FleetSessionListing` values: the session's `gameTokenId`,
  its app, the id of the org token that opened it, `maxPlayers`, and when it was opened, last refreshed, and
  when it expires. No answer carries a session's token. Leave `appId` empty for every app of the organization.
  Two callers may list: an org token with the `fleet:session` scope, for its own organization, and an admin of
  the organization with a session that holds `manage_players`. `fleetSessions().close(appId, gameTokenId)` now
  takes that admin's session as well, and with it ends any session of the organization in the app, whichever
  org token opened it. A game server that is killed leaves its session open: `list` finds it, and an admin's
  `close` ends it. With an org token, `close` still ends only a session that token opened.
- **How many fleet sessions are open.** `admin().managedPlayers().settings()` answers `fleetSessionsOpen` beside
  `maxFleetSessions`.
- **Counting and removing recorded voxel edits (Application API v2.95.0).** `voxels().count(selection)` counts
  an app's recorded edits and the chunks that hold them, for the whole app, a box of chunks, a time window, or
  a box and a window. `voxels().remove(input)` removes them (`deleteVoxelUpdates`; CrowdyJS calls it `delete`,
  which C++ cannot). It is a dry run unless the input says `dryRun: false`, and `dryRun: false` cannot be
  undone. One call removes for a bounded time and answers `complete: false` when edits are left.
  `voxels().removeUntilComplete(input, maxCalls)` calls it again with the same input until the answer is
  complete or `maxCalls` calls were made (40 by default, `kVoxelUpdatesDeleteMaxCalls`), and answers a
  `VoxelUpdatesDeletion` with the totals. All three need `manage_apps` on the app. `count` and `remove` have
  `Async` forms; `removeUntilComplete` blocks, so an event loop calls `removeAsync` until `complete`.
- **Where CrowdyJS 18.42.0 differs.** A CrowdyJS client moves nothing on a refresh while its realtime
  connection is wanted, because its requests and its socket share an instance. A native client's requests move,
  and its sockets stay. CrowdyJS follows the answer of the caller's own re-discovery callback as given; this
  SDK holds it to the rule for a server-named address, as it held it to the estate before.
- **Documents written in the headers, for now.** This SDK generates its GraphQL documents against the
  published schema, which does not carry the fields Application API v2.95.0 added. The four documents that
  name them are written in the headers until it does: `FleetSessionsAPI::kFleetSessionsDocument`,
  `VoxelsAPI::kVoxelUpdateCountDocument`, `VoxelsAPI::kDeleteVoxelUpdatesDocument`, and
  `ManagedPlayersAPI::kOrgManagedPlayerSettingsDocument`. They are CrowdyJS 18.42.0's documents, as written.
  Your calls do not change when they move to the generated set.
- **CrowdyPy** binds the replication `Connection`, `WorldSession`, and their wrapper seams. None of them
  changed, so re-vendoring at this release changes nothing it binds.

## 0.95.1 The libcurl WebSocket transport builds on Windows

Your code needs no change. Pinned to CrowdyJS 18.41.0, the same as 0.95.0.

- **MSVC compiles the transport.** `curl/curl.h` includes `windows.h`. Without `NOMINMAX`, that header's `max` macro breaks `std::numeric_limits<std::size_t>::max()` in `src/graphql/websocket_curl.cpp` (C4003, C2589) and the file does not compile. The target defines `NOMINMAX`, the source defines it again before the include, and the call is written `(std::numeric_limits<std::size_t>::max)()` so a restored macro cannot take it.
- **A protocol probe that does not start no longer drops the transport.** CMake runs a small program to see whether libcurl advertises `ws` and `wss`. On Windows that program links vcpkg's debug `libcurl-d.dll`, which is not on `PATH`, so the process fails to start (`FAILED_TO_RUN`). That used to be read as "no WebSockets". The transport was left out, and every `ExecConnection` then failed with `NotConnected` ("no WebSocket transport"). A probe that does not start is inconclusive: the transport is built, CMake warns, and `makeCurlWebSocketTransport()` still returns null unless the loaded libcurl is 8.13 or newer and advertises both protocols. A probe that runs and reports neither protocol still leaves the transport out. On Windows, configure adds the libcurl DLL directory it can see (`lib/`'s sibling `bin/`, including `debug/bin`) to `PATH` for that probe only.
- **CrowdyPy** vendors this tree and picks the fix up when it next re-vendors. Until then its Windows build of 0.95.0 still needs `NOMINMAX` on the curl WebSocket target and the vcpkg `bin` and `debug/bin` directories on `PATH` while configuring.

## 0.95.0 A player's connection checks what it receives, and Application API v2.90.0

This release needs Application API v2.90.0 or later, because every call that answers an app token now selects
`userId`. It works with realtime servers v0.50.3 and later, and reports a refused keepalive with v0.51.0. Both,
and ck-exec 0.26.1, have been on dev, test, and prod since November 27, 2026. Pinned to CrowdyJS 18.41.0, which
carries the same changes. Your code needs a change in six cases:

- It sends a `Connection` notifications from a server of your own that does not sign them. Sign them, or set
  `Config::verifyNotifications = false`.
- It set `Config::refreshLeadMs = 0` and relied on the connection to reassign on `TOKEN_EXPIRED`. Call
  `connection.requestReassignment()` from `Handlers::genericError` when the code is `TokenExpired`, after your
  own token refresh.
- It expects one `pump()` to read everything that is waiting. Call `pump()` until it returns less than 1,024.
- It switches over `FleetCarryStatus` without a `default`. Add `TableFull`.
- It reads a carried player's refused keepalive from `FleetHandlers::sendRefused`. Read it from
  `FleetHandlers::notPresent`, which is called once for the player, the actor, and the place.
- It counts on `WorldSession::errors()` holding every refused keepalive. It now holds the first one of each
  report, as a `SendKind::Heartbeat` error. `WorldSessionConfig::onNotPresent` and `notPresent()` say the rest.

What changed:

- **A player's connection takes only what the realtime server signed for its app.** A long-spatial notification
  (actor and voxel updates, voice, video, text, events, single-actor messages, actor left, and chunk changed) is
  delivered when it carries its own HMAC that verifies with the player's token, or when it is a member of a
  signed bundle that verifies. One that nothing signed is dropped and counted in
  `Connection::Stats::unsignedNotifications`. One that names another app than `Config::appId` is dropped and
  counted in `Stats::wrongApp`, however it was signed. A dropped notification reaches no handler, counts as no
  received message, and answers no `*AndWait`. The realtime servers sign every long-spatial notification they
  send a session and send a session only its own app's, so both counts stay 0. If one moves, tell Crowded
  Kingdoms: the SDK's log line names the app, the message type, and the chunk. `FleetSession` has made both
  checks since 0.94.0, under the same names.
- **What a connection still delivers.** Channel messages, channel audio, and error frames have no room for an HMAC
  of their own, so they arrive as before, alone or in either kind of bundle. With `Config::verifyNotifications`
  off, a notification that nothing signed is delivered, as one with a wrong HMAC is. A connection whose
  `Config::appId` is 0 compares no app, and a notification that names app 0 is delivered.
- **`TOKEN_EXPIRED` reassigns only when it is verified.** An error frame is 3 bytes with no HMAC, and the realtime
  servers send a player's session every one alone, so `GenericError::verified` is false for it. Until now a
  connection reassigned on any `TOKEN_EXPIRED`, which let anyone who could put 3 bytes on the session's flow move
  the player to another server. Now only a `TOKEN_EXPIRED` inside a signed bundle that verifies reassigns. For an
  unverified one, the connection asks its session provider for a fresh token (`refreshToken`), at most once every
  30 seconds (`kTokenCheckIntervalMs`), and reassigns only if the answer says the current server does not know
  the new token. It asks nothing when `Config::refreshLeadMs` is 0. Either kind still reaches
  `Handlers::genericError` and still settles the `*AndWait` whose sequence number it names.
  `Stats::unverifiedTokenExpired` counts the unverified ones.
- **Receiving is within 4 % of 0.93.0 again.** 0.94.0 read the clock once for every verified notification and
  handled a fleet session's frames on the path every notification takes, which cost a player's connection 15 to
  17 %. `benchmarks/bench_receive.cpp` measures one connection that reads, verifies, and dispatches loopback
  bundles of 6 signed actor updates of 64 bytes on one pinned core of our build machine (Release build, the
  fastest of 300 rounds of 1,000 datagrams, 5 runs): 2.07 to 2.16 million notifications a second in 0.93.0, 1.72
  to 1.82 million in 0.94.1, and 2.02 to 2.07 million now. `benchmarks/README.md` has the table.
- **`disconnect()` and `pump()` return whatever is arriving.** A receive pass used to end only when the socket was
  empty. While datagrams arrived faster than the connection verified them, `pump()` did not return and
  `disconnect()` waited for a network thread that never stopped. A pass now reads 1,024 datagrams at most
  (`kReceivePassDatagrams`), and the network thread stops at the 16 it has in hand (`kReceiveBatchDatagrams`)
  once `disconnect()` is called. `disconnect()` returns within 100 milliseconds unless the session provider is
  in the middle of a call.
- **A fleet session's silence timeout fires at every value.** `FleetConfig::transport.watchdogSilenceMs` from
  3,000 to about 3,300 never fired, because the acknowledgement of each capabilities message restarted the wait.
  Every value from 3,000 up now fires between the timeout and one capabilities interval later.
- **A fleet session's table has a limit.** `FleetSession::tableLimit()` is `maxPlayers` and 32 more rows
  (`kFleetTableMargin`), as in CrowdyJS. A carry for a new player while the table is full ends
  `FleetCarryStatus::TableFull` at the next `poll()`, with nothing sent, and
  `Stats::carriesRefusedTableFull` counts it. A carry for a player the table already holds, and a carry whose
  `replaces` names one, are never refused this way. `FleetConfig::maxPlayers` holds the number
  (`fleetConfigOf` sets it from `openFleetSession`'s answer, and 0 means 1,024), and `setMaxPlayers` takes a
  refresh's (`applyFleetRefresh` calls it). Release the players who left, or open another session.
- **A refused keepalive is reported once.** For realtime servers v0.51.0. An older realtime server never refuses
  a keepalive, so with one the report is never made and nothing else differs. From v0.51.0 a keepalive
  (`Connection::sendHeartbeat`, `CLIENT_ACTOR_HEARTBEAT`) is accepted only where the player's actor update would
  be. Where the player has no `access`, the server answers every keepalive `UNAUTHORIZED`: 3 unsigned bytes to a
  player's session, or a member of a fleet session's signed bundle. The actor is not present there, other
  players are not told of it, and the session is sent nothing of the place. The session stays connected.
  The SDK now makes one report for the actor and the place, an `ActorNotPresent` (`uuid`, `chunk`, `sequence`,
  `verified`, and for a fleet session `playerGameTokenId`):
  - `Handlers::notPresent` is called once, at the first refused keepalive. `Connection::notPresent(uuid)` returns
    the report while it stands. `Handlers::notPresentEnded` is called once when it ends, with the reason:
    `Accepted` (a keepalive there had no refusal for 3 seconds, or the actor's own update came back from the
    server), `Moved` (the actor's next keepalive or update named another chunk), or `Stopped` (no keepalive was
    sent for the actor there for 30 seconds).
  - `Handlers::genericError` still receives every refusal, and `GenericError::keepalive` is true for one that
    answers a keepalive. `Stats::keepalivesRefused` counts them, and `Stats::notPresentReports` counts reports.
  - Nothing else changes on such a refusal: the connection's state, its server, and its token stay as they are.
    A player's session is sent the refusal unsigned, so anyone who can reach the session's socket could send
    one. The report is all it can cause.
  - Keep sending keepalives at the rate you send them now: never faster, and never stop. Once access is
    granted, the next keepalive is accepted within about 6 seconds, with no new sign-in. `LocalActorStore`
    already keeps its rate whatever the server answers. Access that is removed takes effect at the session's
    next token refresh, at most 30 minutes later, as it does for updates.
  - `WorldSessionConfig::onNotPresent` and `onNotPresentEnded` forward the two calls, and
    `WorldSession::notPresent()` reads the report for the session's own actor. `errors()` records the first
    refused keepalive of a report as a `SendKind::Heartbeat` error. Until now it recorded every one, each as an
    error of unknown kind, and passed each to the actor store and the chunk store, which could take it for the
    refusal of an update or an edit that used the same sequence number 256 sends earlier.
  - `FleetHandlers::notPresent` and `notPresentEnded` do the same for a carried player's keepalive
    (`FleetSession::sendHeartbeat(player, ...)`), and `FleetSession::notPresent(player, uuid)` reads the report.
    A fleet session reports only a refusal that verified. The first report also needs a sequence number that
    only that keepalive can have used in the last 3 seconds, as `sendRefused` does. A keepalive's `UNAUTHORIZED`
    no longer reaches `sendRefused`. The carry stands, and the session carries nobody again because of it.
  - The server does not count a refused keepalive as gameplay input for the idle timeout, or as data in.
    Unchanged: apps where every region is open, paused apps (a keepalive is still accepted wherever the player
    has access), an idle player's first keepalive after a move or a reconnect, and a fleet session's own
    keepalive.
- **The SDK waits 30 seconds at most on a server's `retryAfterMs`.** The platform's own hints run from 200 ms to
  10 s. `kMaxRetryAfterWaitMs` is 30,000: three times the longest of them, and half of the 60 seconds one API
  request may take by default. `retryWaitMs(hint)` is the function every such wait goes through: 0 for a hint
  of 0 or below, the hint up to 30,000, and 30,000 for anything longer. It bounds the wait between
  `startGameSession`'s attempts (`connectRetryWaitMs`), the Studio runner's, the Studio runtime's, and
  `exec().waitForModBuild`'s wait before a dropped build-status read is read again, and the kit runtime's hold
  after a rate-limit refusal. `ApiFailure::retryAfterMs` and `ExecReply::retryAfterMs()` are bounded the same
  way. `GraphQLErrorDetail::retryAfterMs` and `platformBusyOf` still hold what the API sent: pass it through
  `retryWaitMs` before you wait on it. `GameSessionOptions::sleep` replaces the thread sleep between attempts.
- **A server's text is logged short and on one line.** The log lines for a failed assignment, a failed
  reassignment, and a failed token refresh, `ApiFailure::code` and `message`, and the message of a failed hub
  dial pass through `serverText()`: control characters and runs of whitespace become one space, and the text is
  cut at 500 bytes (64 for a code), never inside a UTF-8 character. Show such text to a person. Do not act on
  it.
- **Every app-token answer carries `userId`.** `portal().mintAppToken`, `refresh`, `exchangeCode`,
  `completeEntry`, `exchangeManagedPlayerAssertion`, and `signInWithMinecraft` return `AppTokenResponse::userId`:
  the user the token signs in, as `users().me()` returns it. `userIdInt64()` reads it as the integer
  `ExecConnection::callAs` and `FleetCarryResult::userId` use. A game server reads the player from the answer
  and makes no `me` call. These calls needed Application API v2.85.0 through 0.94.1 and need v2.90.0 now: an
  earlier API refuses the selection. `GameSession::token` and `refreshGameplayToken`'s result carry it too.
- **`managedPlayers()` deletes up to 100 players in one call.** `admin().managedPlayers().removeMany(orgId,
  externalIds)` (CrowdyJS `deleteMany`; Application API v2.90.0, with the authorization `remove` takes) answers
  `deleted`, `notFound`, `held`, and each external id's outcome: `DELETED`, `NOT_FOUND`, or `LEGAL_HOLD`
  (`gen::ManagedPlayerDeletion`). A held player is kept and does not fail the call, and an id sent twice is
  deleted once. No ids, or more than 100 (`kRemoveManyMax`), is refused before any request, with a message
  that says how many it was given and names none. `settings(orgId)` now also reports the organization's fleet
  limits: `fleetSessionsEnabled`, `maxFleetSessions`, and `maxFleetPlayers` (Application API v2.89.0).
- **A fleet refresh names an `ip4` or an `ip6`.** `refreshFleetSession`'s `currentServer` takes exactly one
  address. `fleetSessions().refresh(session)` names the address the session connected to: the server's `ip4`,
  or its `ip6` when it has no `ip4` or when `FleetConfig::transport.preferIpv6` is set. Through 0.94.1 it sent
  the `ip4` whatever the session used. `FleetSession::refreshInput()` returns what it sends, for a game server
  with an HTTP client of its own, and `replication::fleetCurrentServer(server)` makes a `FleetCurrentServer`
  from a session answer's server. `refresh(appId, gameTokenId, currentServer)` is the form that takes one, and
  refuses both addresses or neither before any request. Naming an `ip6` needs Application API v2.90.0. The
  `ip4` form of 0.94.0 is unchanged.
- **A connection reaches a server that has an `ip6` alone.** `Connection` and `FleetSession` open their socket
  to `replication::connectAddress(server, preferIpv6)`: the `ip6` with `preferIpv6` when there is one, otherwise
  the `ip4`, and the `ip6` when the server has no `ip4`. Until now such a server was refused unless
  `preferIpv6` was set.
- **`exec().orgComputeCeiling(orgId)`** is new: what each of the organization's apps may run in one datacenter
  once the organization is funded (`maxInstances`, `maxReservedMb`), the platform's defaults, whether the
  organization is `funded`, and whether a Crowded Kingdoms operator set those numbers (`operatorSet`, `reason`,
  `updatedAt`). It needs `view_compute_diagnostics` on the organization and Application API v2.88.0.
- **A refused gateway is named by its scheme, host, and port.** The message of a hub connection that
  `execGatewayRefusal` refuses used to contain the gateway URL as it was given. A URL can carry credentials, or
  a connect token in its query, and a message is logged. Change a test that matched the whole URL. An
  Application API URL that is not absolute is described the same way, by its length, and is not shown.
- **`schema.gql`** is the published schema of November 27, 2026 (Application API v2.90.0), and the generated
  headers follow it: `gen::ManagedPlayerDeletion`, `gen::managedPlayers::kDeleteManagedPlayersIsolatedDocument`,
  and `gen::exec::kOrgComputeCeilingIsolatedDocument` are new.
- **CrowdyPy** vendors this release: `dev/v0.95.0` takes the place of `dev/v0.94.1`, and its own CrowdyJS pin
  moves to 18.41.0 in the same change.
- **A refused server assignment says why.** `connect()` still answers one `Errc`.
  `Connection::lastAssignmentFailure()`, `ReplicationClient::ConnectResult::failure`, and `GameSession::failure`
  now hold an `ApiFailure`: the Application API's refusal `code`, its `retryAfterMs`, and its `message`.
  `failure.platformBusy()` means the platform was shedding load: wait `retryAfterMs`, then connect again.
  `startGameSession` waits that long between its attempts when it is longer than `connectRetryDelayMs`. A session
  provider of your own reports the same through `ISessionProvider::assignServerOrSayWhy`, whose default forwards
  to `assignServer`. `serverStatus().serverWithLeastClientsOutcome` and `graphql::apiFailureOf` are the two
  pieces it is made of.
- **A refused hub connection says why.** `ExecConnection::lastConnectFailure()` holds the same `ApiFailure` for
  `execConnect`, `execConnectAsDeveloper`, and `execConnectAsServer`. A call that waited on the connection still
  fails `Unavailable`, and its message now names the code and the wait: `ExecReply::platformBusy()` is true for
  `PLATFORM_BUSY`, and `retryAfterMs()` reads the wait. `connectAsync`, `connectAsDeveloperAsync`, and
  `connectAsServerAsync` each have an overload whose callback also receives the failure. A connection over an
  `ExecDial` of your own learns it through `explainDialFailures`.

## 0.94.1 The fleet session documents come from the published schema

For the platform releases 0.94.0 needs; pinned to CrowdyJS 18.40.0. Your code needs no change: no call, type, or
behaviour changed. The headers this SDK generates changed, which is why the release has a number of its own.

- **The four documents are generated from `operations/`.** The published schema has carried Application API
  v2.89.1 since November 26, 2026, so the documents 0.94.0 wrote in its headers moved. `OpenFleetSession`,
  `RefreshFleetSession`, and `CloseFleetSession` are in `operations/fleetSessions/FleetSessions.graphql`
  (`gen::fleetSessions` in `crowdy/generated/operations.hpp`), and `ExecConnectAsServer` is in
  `operations/exec/Exec.graphql` (`gen::exec`). Each generated document is byte for byte the one 0.94.0 sent.
  `FleetSessionsAPI::kOpenFleetSessionDocument`, `kRefreshFleetSessionDocument`, `kCloseFleetSessionDocument`,
  `ExecAPI::kExecConnectAsServerDocument`, and `kExecConnectAsServerOperationName` keep their names and values.
- **`schema.gql` is the published schema of November 26, 2026** (Application API v2.89.1). Beyond 0.94.0's
  snapshot it has `FleetSession`, the three fleet session inputs, the four mutations above, and three fleet
  settings on an organization's managed-player settings, which Crowded Kingdoms' operators set. The published
  schema also lists its types in a new order, so the snapshot's text moved throughout. `crowdy/domains/exec.hpp`
  and `fleet_sessions.hpp` now include `crowdy/generated/operations.hpp`.
- **CrowdyPy** vendors this release: `dev/v0.94.1` takes the place of `dev/v0.94.0` in the three steps listed
  under 0.94.0 below.

## 0.94.0 Fleet sessions for an organization's game servers

For Application API v2.89.0 or later, realtime servers v0.50.3, and ck-exec 0.25.0 (for the hub connection). All
three have been on dev, test, and prod since November 26, 2026. Pinned to CrowdyJS 18.40.0, which carries the
same feature. Fleet sessions stay off for an organization until Crowded Kingdoms switches them on, and the
organization also needs org-managed players. Until then, the Application API refuses `fleetSessions().open` with
`FORBIDDEN`. Every other call works with the Application API releases that 0.93.0 works with. Your code needs no
change unless it switches over `Errc` or `exec_wire::ClientFrame::Kind` without a `default`.

- **`client.fleetSessions()`** (`crowdy/domains/fleet_sessions.hpp`) wraps the Application API's
  `openFleetSession`, `refreshFleetSession`, and `closeFleetSession`: `open(appId)`, `refresh(...)`, and
  `close(...)`, each with an `...Async` twin. `client.admin().fleetSessions()` is the same instance. The
  client's bearer is the organization's org token (`cko_...`, scope `fleet:session`). `open` and `refresh`
  answer a `FleetSessionResponse` (`token`, `gameTokenId`, `appId`, `expiresAt`, `maxPlayers`, `server`); the
  fleet token in it signs the realtime session and is never an API
  bearer. **Refresh and close work only with the org token that opened the session:** another org token of the
  same organization gets `NOT_FOUND` from `refresh` and `false` from `close`. Revoking an org token ends every
  session it opened and closes the hub connections it opened, and a session that is neither refreshed nor
  closed ends at its `expiresAt`, 24 hours after it was opened or last refreshed.
- **From an answer to the session.** `domains::fleetConfigOf(opened)` is the `FleetConfig` for a new
  `FleetSession`, and `domains::applyFleetRefresh(session, answer)` gives a live session its new expiry and, when
  the answer names another realtime server, moves it there. `FleetSession::refreshDue()` is true once half of the
  token's lifetime has passed (12 of 24 hours) or a realtime server told the session to move
  (`moveOrdered()`). `FleetSession::applyRefresh(token, server)` takes a refresh without this client. The
  session makes no Application API call of its own.
- **`exec().connectAsServer(appId)`** asks `execConnectAsServer` for a game server's own hub connection with the
  same org token and opens it; `exec().serverEndpoint(appId)` returns the answer for
  `ExecConnection::openAsServer`.
- **Refusals** are GraphQL errors, read by `graphql::orgTokenRequiredOf` (`ORG_TOKEN_REQUIRED`),
  `fleetSessionLimitOf` (`FLEET_SESSION_LIMIT`), `fleetSessionNotFoundOf` (`NOT_FOUND` on a refresh), and
  `platformBusyOf` (`PLATFORM_BUSY`, with `retryAfterMs`), beside `orgLegalAcceptanceRequiredOf`.

- **`replication::FleetSession`** (`crowdy/replication/fleet_session.hpp`) is one realtime session that an
  organization's game server opens for itself and uses for every player on that server. It is for an
  organization's own servers: the fleet token signs for every player the session carries and never reaches a
  player's device. `FleetConfig` holds the fleet token (64 characters), its `gameTokenId`, the app, and the realtime
  server, all from `openFleetSession`. `setToken` takes a refreshed token and `setServer` a new realtime server.
- **Carrying.** `carry({token, gameTokenId}, callback)` sends `FLEET_CARRY` (49) every 250 ms, each time with a
  new time and proof, until `FLEET_CARRY_RESULT` (51) arrives, for at most 5 seconds. The session sends at most
  50 carries a second after a burst of 32 (`FleetConfig::carriesPerSecond`, `carryBurst`), because the server
  drops carries past 64 a second. The result is a `FleetCarryStatus`: `Carried` (with the user id), `NoLiveToken`
  (1, also a token of another app), `OtherOrganization` (2), `ProofRefused` (3, also a replay), `NoRoom` (4, also
  no place for the carry), or `TimedOut`. `release(gameTokenId)` sends `FLEET_RELEASE` (50), which has no answer.
  `FleetHandlers::released` reports `FLEET_RELEASED` (52) with `CarriedElsewhere` (1), `SignInEnded` (2), or
  `Idle` (5), only for a player the session holds. Any other reason byte arrives as
  `FleetReleaseReason::Unknown` with the byte in `FleetReleased::wireReason`. A `ProofRefused` that arrives
  while another carry for the player has no answer yet does not end the carry: at the first, the session sends
  one more at once, and the carry ends `ProofRefused` once every carry sent for the player has been refused, or
  at the deadline. A carry answered `NoLiveToken` is sent once more, 250 ms later, before it ends that way
  (`Stats::noLiveTokenRetries`).
- **A refreshed player token.** `PlayerToken` gains `replaces`: after `refreshAppToken` for a carried player,
  call `carry({newToken, newGameTokenId, oldGameTokenId})`. The player stays carried throughout and `released`
  does not fire. From the moment the new `FLEET_CARRY` leaves, the player's sends name the new id on the wire,
  whichever of the two ids you pass. When the result is `Carried`, sends for the old id return `NotCarried`, and
  a late frame about the old id is ignored and counted (`Stats::replacedIdFrames`). A refused replacement
  leaves the player carried under the old id; one that nothing answers releases both ids.
- **Sending for a player.** Every send `Connection` offers has a `FleetSession` form that takes the carried
  player's `gameTokenId` first, `setSpeakers` included. The message is the one that player's own session would
  send, with the HMAC keyed by the fleet token. Under its own id the session sends `CLIENT_CAPABILITIES` (29),
  `FLEET_CARRY` (49), `FLEET_RELEASE` (50), and its keepalive (26) only, and its capabilities always leave first.
- **Receiving.** `FleetHandlers` are `Connection`'s `Handlers` with a `FleetRecipients` argument last. State
  arrives plain and once: `forSession()` is true, and the game server decides which of its players see it. A
  communication always arrives inside `FLEET_DELIVERY` (53), listing the only carried players who may receive it
  (at most 32). A client event (138) or an app-defined spatial message (140) arrives plain when every carried
  player in range may receive it, and inside a `FLEET_DELIVERY` when only some may.
- **Signing.** A session reads `FLEET_CARRY_RESULT`, `FLEET_RELEASED`, and `FLEET_DELIVERY` in both forms the
  server sends: followed by their own 32-byte HMAC (alone, or in a `MESSAGE_BUNDLE`), and bare inside a
  `MESSAGE_BUNDLE_SIGNED`. A frame whose HMAC does not hold is dropped and counted in `Stats::hmacFailures`. The
  notification inside a `FLEET_DELIVERY` is the unsigned form. The largest datagram a fleet session is sent is
  1,242 bytes (`wire::fleet::kMaxReceiveDatagramSize`).
- **Refusals.** `GenericError::verified` is new, on `Connection` and `FleetSession` alike: true when the error
  frame arrived inside a signed bundle whose HMAC held. The realtime servers send a fleet session its refusals
  inside its signed bundles, so they are verified; a lone three-byte frame is a hint. No error frame changes
  anything in a fleet session, `TOKEN_EXPIRED` included: that one is about the token of the player the send
  named. `FleetHandlers::sendRefused` names the player of a verified refusal (`FleetSendRefused`) when no send
  for another player used the same sequence number in the last 3 seconds. A `Connection` acts on
  `TOKEN_EXPIRED` as it did before. Code that builds a `GenericError` with two values still compiles.
- **When a session ends.** The realtime server tells the session once, signed (`COMMAND_SESSION_RELEASED`):
  reason 0 for a session that was closed through the Application API, whose org token was revoked, or whose
  organization lost fleet sessions, reason 2 for an expired fleet token, and 1, 3, or 4 when the server lets a
  live session go. `FleetHandlers::sessionReleased` reports it (`FleetSessionReleased`). At once
  `moveOrdered()` and `refreshDue()` are true and the session carries nobody. The refresh answers `NOT_FOUND`
  for a session that has ended: open a new one. When it answers a server, apply it, and the session carries
  every player again.
- **Silence.** That message can be lost, and a session never authorized on its server is sent nothing. A
  `FleetConfig` therefore starts with `transport.watchdogSilenceMs` 45,000 (`fleetTransportDefaults()`; a
  player's `Connection` keeps 0): when nothing the server signed has arrived for 45 seconds, `moveOrdered()`
  and `refreshDue()` turn true. The session keeps its socket and its state meanwhile, and after a refresh
  that answers a server it carries every player again. With `FleetConfig::reassign` set, the session calls
  it when the server ends the session or the timeout passes. 0 switches the timeout off, a smaller value
  than 3,000 is 3,000, and `transport.advertiseIntervalMs` is held to at most a third of it.
- **`FleetSession::Stats`** is `Connection::Stats` with the session's own counts: `noLiveTokenRetries`,
  `replacedIdFrames`, `sessionReleases`, and `sendRefusalsNamed`.
- **Nothing but its own.** A fleet session drops a notification that names another app than its own
  (`Stats::wrongApp`) and a plain notification that nothing signed (`Stats::unsignedNotifications`), and logs
  each at WARN at the first and each time the count doubles. Both are new members of `Connection::Stats` and
  stay 0 on a player's `Connection`, which makes neither check.
- **A send fault is named.** `UdpSocket::lastSendFault()` is the operating system's error code of the last send
  that failed `SocketError`, and `Connection` logs it at WARN at the first such fault and each time their
  count doubles. A full buffer is `WouldBlock`, as before, and is not logged.
- **Replays.** A signed `FLEET_RELEASED` that is sent again makes the session mark the player released; the
  game server carries the player again, and the realtime server answers that carry. Handle `released` by
  calling `carry` again when the player is still on your server.
- **Player tokens in memory.** A session overwrites its copy of a carried player's token with zeros when the
  player's entry goes and when the session closes (`wire::ScrubbedToken64`, `wire::scrub`).
- **Coming back.** On the realtime server its carries were made on, a session's carries stand: after a refresh
  it sends its capabilities again and no `FLEET_CARRY`. On another server (a refresh that names one, or a move the
  server ordered) it sends its capabilities, then a new `FLEET_CARRY` for every player, and counts each as carried
  again when its result arrives.
- **`ClientCapability::kFleetOwnState`** (bit 3, value 8) asks for the state a session's own carried players sent.
  `FleetSession::setFleetOwnState` sets it; it is off by default.
- **`wire::MessageType`** gains `FleetCarry` (49), `FleetRelease` (50), `FleetCarryResult` (51), `FleetReleased`
  (52), and `FleetDelivery` (53). `isLongSpatialLayout` is true for 49 and 50. `crowdy/wire/codec.hpp` gains
  `fleetCarryProof`, `encodeFleetCarryPayload`, `encodeFleetReleasePayload`, `verifyFleetFrame`,
  `parseFleetCarryResult`, `parseFleetReleased`, `parseFleetDelivery`, `parseFleetDeliveredSpatial`, and
  `parseFleetDeliveredChannel`. A `Connection` ignores all five types, as it did before they had names.
- **`ExecConnection::openAsServer` and `connectAsServer`** open a hub connection for a game server from an
  `execConnectAsServer` result. On it, `callAs(player, type, key, method, args)` and `callAsRaw` send client frame
  0x05 for one of the organization's players, and plain calls are the server's own. On any other connection
  `callAs` sends nothing and answers `Denied`. `openAsServer` never reconnects, as `open` never does, and
  ignores `ExecConnectOptions::reconnect`: its connect token opens one socket. `connectAsServer` reconnects
  with a new connect token each time.
- **New enumerators.** A `switch` over `Errc` without a `default` needs `NotCarried` (a `FleetSession` send that
  named a player the session does not carry). A `switch` over `exec_wire::ClientFrame::Kind` needs `CallAs`, and
  `ClientFrame` gains `player` as its last member.
- **`Connection` is unchanged** in its behaviour, and its public API gains only `GenericError::verified`. Its
  `UdpSocket` now lets a send from one thread run while the network thread closes and reopens the socket.
- **The four documents are written in the headers**, as `PortalAPI`'s are. The published schema this SDK
  generates its operations from does not carry the fields yet; they move to `operations/` when it does.
- **The schema is the published one of November 25, 2026** (Application API v2.88.0). `crowdy/generated/enums.hpp`
  gains `gen::ProjectProfileStatus` (`INCOMPLETE`, `WAITING_FOR_REVIEW`, `APPROVED`, `DECLINED`). No operation
  changed, and this SDK wraps none of the fields that came with it: Studio shows an organization its project
  profile and compute ceiling, and Crowded Kingdoms' operators set the profile's review and the ceiling.
- **CrowdyJS 18.40.0 has the same calls under its own names:** `client.fleetSessions`, `FleetSession` from
  `@crowdedkingdoms/crowdyjs/fleet` (Node), and `exec.connectAsServer` with `callAs`. `docs/parity-matrix.md`
  maps each of its exports to the name here. One behaviour differs. CrowdyJS refuses a carry for a new player
  once its table holds the session's `maxPlayers` and 32 more rows (`tableFull`). `FleetSession` has no limit of
  its own: the realtime server answers a carry past `maxPlayers` with `NoRoom`, and a carry that is refused or
  times out leaves the table.
- **CrowdyPy** vendors this repository at a pinned release (0.93.0 on November 26, 2026) and binds `Connection`,
  `WorldSession`, `Config::onEventsReady`, `IChunkSource`, `IHostElection`, and `WorldSessionServices`. None of
  those contracts changed. At its next release CrowdyPy does three things:
  1. It vendors this repository again at `dev/v0.94.0`
     (`scripts/vendor_crowdycpp.py --crowdycpp ../CrowdyCPP --ref dev/v0.94.0`). The new sources
     (`src/replication/fleet_session.cpp` among them) build with the library, so its build files need no edit.
  2. It moves its own CrowdyJS pin to 18.40.0 (`dev/v18.40.0`) in the same change, because its vendor check
     requires this repository's CrowdyJS pin and its own to be equal.
  3. It adds what is new on the types it already binds: `GenericError::verified`, `Connection::Stats::wrongApp`
     and `unsignedNotifications` (both stay 0 on a player's `Connection`), and `Errc::NotCarried` in any table
     of `Errc` names it keeps.

  A Python `FleetSession` is CrowdyPy's own work for a later release. Nothing in 0.94.0 requires it.

## 0.93.0 A Studio run survives a dropped read and says what each target holds

For any Application API on dev, test, and prod; pinned to CrowdyJS 18.39.1. Your code needs no change unless you
switch over `CrowdyStudioRunOutcome`, which gains `Blocked`.

- **A dropped read no longer ends a run.** Until this release, one failed read of a build's status ended a
  `CrowdyStudioModRunner` run. A dropped read is one with no answer (a network failure or a timeout), an answer
  that is not the API's (an HTTP 5xx or 429 without GraphQL errors, or a body that does not parse), or
  `PLATFORM_BUSY`. A dropped status read is now a missed poll: it counts toward `pollLimit`, the next poll waits at
  least the API's `retryAfterMs`, and a run that reaches the limit names the last failure. A run reads its project,
  live-modding check, mod listing, and mod starter once more after `pollIntervalMs`. A refusal still ends the run
  at once, and a run never repeats its build, deploy, switch-on, attach, or consent call. The blocking
  paths follow the same rule: `CrowdyStudioController`'s build wait (through `CrowdyStudioModRuntime`, whose
  `CrowdyStudioRuntimeVersion::readFailure` marks a missed poll) and `exec().waitForModBuild`, which reads again
  until its deadline.
- **What each target holds.** `CrowdyStudioRunTarget::state` (`CrowdyStudioRunTargetState`: `NotStarted`,
  `Building`, `BuildFailed`, `Built`, `Deployed`, `SwitchedOn`, `Attached`, `Consented`) is what the platform holds
  for the target when the run ends, whatever the outcome. `modId`, `enabled`, `running`, and `blocked` are the facts
  about the mod the target is (SERVER) or rides (CLIENT), from the switch-on answer, or from the listing for a
  CLIENT-only project's mod that was already on.
- **`CrowdyStudioRunOutcome::Blocked`.** When the switch-on answer says the mod is blocked (a kill-ladder switch,
  the app's own switch, its budget, or the owner's access), the run still attaches and consents, then ends
  `Blocked` with the reason in `message` and in the target's `blocked`. Nothing runs until that clears, and then
  both halves are this run's. `ok()` is still true only for `Running`.
- **Module-name pins.** `CrowdyStudioRunRequest::expectedServerModuleName` and `expectedClientModuleName` refuse,
  as a `RevisionConflict`, a project whose module is named otherwise now.
- **A runner on its own app token.** `CrowdyClient::createCrowdyStudioModRunner(appToken)` builds the runner over
  an API client of its own that carries only that token, for an engine that switches the shared client between
  a management and an app token. The runner's client starts at the shared client's endpoint, shares its
  transports and dispatcher, follows a `WRONG_DATACENTER` move within the shared client's estate on its own, and
  keeps the token in memory.
  `CrowdyStudioModRunner::setAppToken` rotates it; on a runner without its own token it throws
  `std::logic_error`, and an empty token `std::invalid_argument`.
- **Every run reaches `onDone`.** An exception thrown inside a run, by its own steps or by your `onProgress`, ends
  it `Failed` with the exception's message; the runner drops what `onDone` throws. `run()` throws only for a
  malformed request, before it sends anything.

## 0.92.0 The Game API is now the Application API

For Application API v2.85.0; pinned to CrowdyJS 18.39.0. Rename as you go; nothing breaks before January 1, 2027.

| Was (deprecated) | Now |
|---|---|
| `AppTokenResponse::gameApiUrl`, `gameApiWsUrl` | `applicationApiUrl`, `applicationApiWsUrl` |
| `AppEndpoint::gameApiUrl`, `gameApiWsUrl` (`discovery().apps`) | `applicationApiUrl`, `applicationApiWsUrl` |
| `GraphQLErrorDetail::gameApiUrl`, `gameApiWsUrl`; `DatacenterMove` likewise | `applicationApiUrl`, `applicationApiWsUrl` |

The old members hold the same values. A token you build yourself with only the old members still routes. The
operations select the new GraphQL fields, so this release needs Application API v2.85.0 or later; a
`WRONG_DATACENTER` from an older API still moves, through its `gameApiUrl`.

## 0.91.0 Choose whose voice and video each player receives

For Buddy v0.49.0 and Game API v2.83.0; pinned to CrowdyJS 18.38.0. Nothing changes until you call it.

- **`Connection::setSpeakers(voice, video)`** names the actors whose spatial voice and webcam video this session
  receives: `SpeakerList::only(actors)` (only those; none when empty), `SpeakerList::everyone()` (everyone in range
  again) or `SpeakerList::keep()` (leave that kind as it is). Streams a list leaves out are neither sent nor billed. A
  changed kind is sent at once; every list goes again with each capabilities advertisement, since the server forgets
  them with the session. Over `wire::kMaxSpeakers` (32) names returns `InvalidArgument`; the app's own numbers are
  `gameClientBootstrap.maxVoiceSpeakers` / `maxVideoSpeakers`, and the server refuses a longer list `INVALID_REQUEST`.
- `wire::MessageType::ClientMediaSpeakers` (47) and `wire::SpeakerMode` are the wire form.

## 0.90.0 A speaker's own voice and video stop coming back

For Buddy v0.48.0; pinned to CrowdyJS 18.37.0. Works with every Game API on dev, test and prod.

- **From Buddy v0.48.0 a session is not sent its own `ClientAudioPacket2` or `ClientVideoPacket2`.** Nobody listening
  needed the copy, and it was billed as data out. Channel audio never came back to its speaker. If your game confirms
  capture by playing back what the server returns, call `Connection::setOwnMediaEcho(true)` for the check and
  `setOwnMediaEcho(false)` after it: each change adds or removes `ClientCapability::kOwnMediaEcho` (bit 2) and is
  advertised at once (it needs `advertiseCapabilities`, on by default). `Config::ownMediaEcho` is the starting value.
  An older Buddy ignores the bit and keeps sending the copy.
- **Keepalives count as data in** on the same Buddy (`CLIENT_ACTOR_HEARTBEAT`, `CLIENT_CAPABILITIES`), as the Billing
  Basis says. Nothing to change in a client.
- `schema.gql` carries the rate card's `allowancePerOrganization` (Game API v2.81.0).

## 0.89.0 An organization's cap of apps

With Game API v2.80.0; pinned to CrowdyJS 18.35.0.

- **An organization without a funded wallet or auto-billing may have 10 apps.** `createApp`, or restoring an archived
  app, past 10 apps that are not archived fails with `APP_LIMIT_REACHED` (HTTP 409). `graphql::appLimitReachedOf(errors)`
  returns the cap (`limit`: `apps`) and its value (`cap`). New apps are created `UNLISTED`.
- **`exec().status` returns the organization's shared ceiling** (`orgMaxInstances`, `orgMaxReservedMb`, `orgInstances`,
  `orgReservedMb`; null without one) and needs Game API v2.80.0.

## 0.88.0 Voice and video reach 1 chunk by default

With Game API v2.77.0; pinned to CrowdyJS 18.34.0. Works with every Game API on dev, test and prod.

- **A voice or video send that leaves the distance unset reaches 1 chunk, not 8.** `SpatialSend::distance` now
  defaults to `replication::kTypeDefaultDistance`, which `sendAudio` and `sendVideo` read as 1 and every other send
  (`sendActorUpdate`, `sendText`, `sendGenericSpatial`) as 8, as CrowdyJS and CrowdyPy do. A game that relied on
  voice or video carrying 8 chunks sets `distance = 8` on those sends; one that already sets a distance sees no
  change. Fewer chunks means fewer listeners receive each frame, and the bytes they would have received are not
  delivered or billed (cks-biz BIZ-031). Code that reads `SpatialSend{}.distance` expecting 8 now reads
  `kTypeDefaultDistance` (0xFF), which no send puts on the wire.
- **A channel or team cap now refuses.** Game API v2.77.0 enforces `maxMembers` and `maxGroupsPerUser`
  (`channelPolicy` / `teamPolicy`): a join, an add (including approving a request) or a creation past either fails
  with `GROUP_LIMIT_REACHED` (HTTP 409). `graphql::groupLimitReachedOf(errors)` returns the cap (`limit`:
  `maxMembers` or `maxGroupsPerUser`) and its value (`cap`); `GraphQLErrorDetail` carries them as `limit` and
  `limitValue`.
- **`payment_method_required`** on `APP_PAUSED` means the app's organization has no saved card and no exemption;
  from Game API v2.77.0 wallet funds do not count. Nothing a game does changes.

## 0.87.0 A mod knows the Studio revision it runs

The platform half of the Unreal SDK's asks, with Game API v2.73.0; pinned to CrowdyJS 18.33.0.
**Needs ck-api v2.73.0**: every mod build, mod and CLIENT half read selects `studioProjectId` and
`studioRevision`, which an older Game API refuses. Nothing is removed.

- **A build names its Studio source.** `exec().modBuild(appId, crate, studio)` and
  `modClientBuild(appId, crate, studio)` take an optional `domains::ExecStudioSource`
  (`{ projectId, revision }`, the project's saved `revision.id`); `modBuildAsync` and
  `modClientBuildAsync` have an overload that takes one. It must be a Studio project of yours in
  the app, at a revision it has reached: another player's project is `NOT_FOUND`, a revision past
  the project's `BAD_REQUEST`. The build, and the mod version (`modDeploy`, `mods`, `myMods`,
  `modSetEnabled`, `appMods`) and CLIENT half (`modClientDeploy`) deployed from it, report
  `studioProjectId` and `studioRevision`; an install, a build that named none and a version
  deployed before v2.73.0 report null.
- **The runners send it.** `CrowdyStudioModRunner` sends the project and the revision it read;
  `CrowdyStudioController` fills `CrowdyStudioDeployTargetInput::projectRevisionId` (new) and
  `CrowdyStudioModRuntime` sends it with `projectId`. A runtime of your own reads the new field.
  The rider mod a CLIENT-only project deploys from the mod starter names none.
- **The CLIENT half starter comes from the platform.** `exec().modClientStarter(appId)` /
  `modClientStarterAsync` return the `client-half` crate `crowdyStudioClientStarterFiles` holds.
  `CrowdyStudioNewProjectOptions::clientStarter` (new) takes it, renamed to the CLIENT module as
  the mod starter is; without it the CLIENT target is the SDK's copy.
  `createCrowdyStudioStarterProjectAsync` fetches it for a CLIENT target, and
  `CrowdyStudioController::createProject` asks `ICrowdyStudioRuntime::clientStarter(scope)` (new,
  default none; `CrowdyStudioModRuntime` asks the platform). An API host that answers it with HTTP
  status 503 (its toolchain predates it) leaves the SDK's copy; any other refusal is the call's.
- **Studio's address from the platform.** `crowdyStudio().links()` / `linksAsync(cb)` answer
  `crowdyStudioLinks` (public) as `crowdy::CrowdyStudioLinks { origin, walletUrl }`. Prefer it to
  `CrowdyClient::studioOrigin()`, which derives the same from the host name and asks nothing; an
  older API answers `GRAPHQL_VALIDATION_FAILED`.

## 0.86.0 A Studio dock's platform calls

The Unreal SDK's asks for its in-game Studio dock (the agentic Crowdy Studio inside a game).
Nothing is removed. Works with every Game API on dev, test and prod; pinned to CrowdyJS 18.32.0, as
0.85.0 was. CrowdyPy needs no change and re-vendors at its next release.

- **The live-modding check.** `crowdyStudioAgent().liveModding(appId, action)` and
  `liveModdingAsync(appId, action, cb)` (`CrowdyStudioLiveModdingAction::DraftTest` /
  `DeployLive`, serialised `draft_test` / `deploy_live`, or a string) ask `crowdyStudioLiveModding`:
  the app's Allow Live Modding, which the mod build, deploy and switch-on calls do not check, so a
  dock asks it before the agent's draft test or live deploy. True when the player may; a refusal is
  a GraphQL error whose code says why: `AGENT_SCOPE_DENIED` (another action, or a token for another
  app), `AGENT_PERMISSION_DENIED`, `AGENT_DISABLED` (an app's kill included),
  `AGENT_OPERATOR_KILLED`, `AGENT_PROVIDER_POLICY_UNSATISFIED`. Without exceptions the sync call
  returns false on any failure.
- **The model list.** `crowdyStudioAgent().models(appId)` and `modelsAsync(appId, cb)` (with an
  optional `RequestOptions` for a `CancelToken`) send `GET {origin}/v1/model/models?appId=<id>` with
  the client's bearer on its own transports (an injected async transport included), timeout and
  response limit. `CrowdyStudioModelList` carries each model's `id`, `name`, `contextWindow`
  (unset for null), `inputModalities` and `pricingMicrousdPerMillion`; on a refusal the HTTP status
  and the body's `code`, `message`, `type` and `retryable` (when the body has none, true only for a
  5xx); otherwise the transport's `Errc`. `crowdyStudioModelListFrom(HttpOutcome)` reads an answer
  your own HTTP stack fetched. It keeps at most `kCrowdyStudioModelListMax` (1,024) models. The
  list refuses only with the policy's 403s and a 503; the 400, 402 and 429 codes are the chat
  endpoint's.
- **`GraphQLClient::getOutcome(pathAndQuery)` / `getAsync(...)` and `origin()` (new).** A GET to a
  REST route beside the GraphQL endpoint (the scheme and host of `endpoint()`, which follows a
  datacenter move; `origin()` drops any `user:password@` the endpoint carries), with the bearer
  `AuthState` holds when it is sent. `pathAndQuery` is a path on that origin, starting with `/`:
  build it from constants, not from input. There is no automatic token refresh here or on GraphQL
  calls: refresh the app token as before.
- **Starter projects (`crowdy/studio/starter_projects.hpp`).** `crowdyStudioClientStarterFiles(name)`
  is CrowdyJS's CLIENT half starter byte for byte (`crowdy-client-sdk = "0.1.0"`,
  `[package.metadata.crowdy] tick_interval_ms`, `serde_json`, and its tick and HUD example);
  `createCrowdyStudioStarterProject(options)` is CrowdyJS's helper (module names `<base>-server` /
  `<base>-client` from a slug of the name, pairing `NONE`, the SERVER target from the mod starter
  with its package renamed); `createCrowdyStudioStarterProjectAsync(exec, projects, options, done)`
  fetches the mod starter for a SERVER target and creates the project without blocking.
  `crowdyStudioModStarterOf(json)` reads `exec().modStarter()`'s answer.
  `CrowdyStudioController::createProject(CrowdyStudioNewProjectOptions)` takes CrowdyJS's shape,
  fetching the mod starter through `ICrowdyStudioRuntime::modStarter(scope)`: a new virtual with a
  default that throws, so existing runtimes compile; `CrowdyStudioModRuntime` implements it.
- **`sdkVersion` defaults to `"0.1.8"`** in `CreateCrowdyStudioProjectInput` and
  `SaveCrowdyStudioProjectInput` (it was `"0.1.5"`): the schema's default and what CrowdyJS sends.
  It is the retired crowdy-compute-sdk pin a project still records; no build reads it.
- **`CrowdyStudioModRunner` (`crowdy/studio/mod_runner.hpp`, new).** The draft test and live deploy
  of `CrowdyStudioModRuntime` and the controller, for a game thread:
  `CrowdyClient::createCrowdyStudioModRunner()`, then
  `run(CrowdyStudioRunRequest, onDone, onProgress)`, which returns a `CrowdyStudioRunHandle`
  (`cancel()`, `done()`). A run reads the project and refuses with `RevisionConflict` when it is not
  at `expectedRevisionId` (or a bound project's commit, `expectedGithubSha`), builds exactly that
  read's files (CLIENT half first, so a failed compile publishes nothing), builds, deploys and
  switches on the SERVER half (a CLIENT-only project rides a mod of its CLIENT module's name,
  deployed from the mod starter), attaches the CLIENT half and consents to it as its author.
  `CrowdyStudioRunResult` has one `CrowdyStudioRunTarget` per target: phase, module, mod, build id,
  compile status, build log (its last 64 KiB), `parseRustcDiagnostics`, digest, version, capability
  hash. Outcomes: `Running`, `CompileFailed`, `RevisionConflict`, `RateLimited`, `QueueFull`
  (`INTERNAL_SERVER_ERROR` with HTTP 503 on a build), `Refused` (`error->code`), `Cancelled`,
  `Failed`. `checkLiveModding` asks the live-modding check first. Callbacks arrive from `poll()`;
  build polls wait on one timer thread of the runner's.
- **The tier's Studio (`crowdy/studio_origin.hpp`, new).** `studioOriginFor(apiOrigin)` (`ck.<root>`
  and `ck-<label>.<root>` are served by `studio.<root>`; a local API by Studio on :3001),
  `defaultStudioOrigin()`, `kStudioWalletPath` (`/account/wallet`), `studioWalletUrl(origin)`, and
  `CrowdyClient::studioOrigin()` from the endpoint in use.
- **`parseRustcDiagnostics` without `std::regex`.** The four patterns are linear scanners with the
  same matches (every recorded CrowdyJS case still passes, three new ones included). MSVC's
  `std::regex` threw `error_stack` on long lines, and libstdc++'s overflows a 1 MiB stack on an
  8 KiB line; the scanners never recurse.
- **Unchanged:** CrowdyCPP still has no per-operation token plane. Every call on a client goes with
  that client's one bearer; `exec()`'s mod and CLIENT-half calls take the app token.
- **Shared crate rules.** `crowdyStudioIsModName(name)` and `crowdyStudioModCrate(name, files)` in
  `runtime.hpp` are what `CrowdyStudioModRuntime` and the runner build with.

## 0.85.0 A voxel's time is its chunk's whole-chunk write; responses and replies have limits

**Needs ck-api v2.70.0**: `chunks().get()` and `region()` select `Chunk.voxelsUpdatedAt`, which an
older Game API refuses. Pinned to CrowdyJS 18.32.0, which mirrors the floor.

- **The Game API's whole-chunk write wins (OI-2026-11-13-003).** ck-api v2.70.0 supersedes every
  voxel edit recorded at or before an `updateChunk` or a mod's `world.set_chunk`, at every voxel, so
  the chunk reads back as written, and reports the time as `voxelsUpdatedAt`. Chunk-state and LOD
  writes move only `updatedAt`. A client that writes a grid it read earlier now erases the edits
  made since that read, as `world.set_chunk` always did.
- **The ChunkStore floors by the voxels write.** `StoredChunk::voxelsUpdatedAtMs`
  (`std::optional`) is what the Game API's source fills: the time of every voxel the copy has no
  entry for, `0` for a chunk not written whole since v2.70.0 (then a copy and later changes are
  ordered by arrival, as the server shows a recorded edit of any age over such a chunk's grid).
  `ChunkData::storedAtMs` is that time, so a chunk-state or LOD write no longer drops a newer
  realtime change. **A source of your own** that leaves it unset keeps dating a copy by
  `updatedAtMs`, as before; set it when your source knows the voxels write.
- **`ChunkData::rowAtMs` (new) orders copies**: the row's `updatedAtMs`. A hydration skips a copy
  older than the one held, and a catch-up reads a chunk again when its row moved, a chunk-state
  write included.
- **Responses have a size limit.** `ClientConfig::maxResponseBytes` (and
  `GraphQLClientConfig::maxResponseBytes`, `HttpRequest::maxResponseBytes`), 128 MiB by default,
  counted after decompression. The curl transport stops reading past it and refuses a declared
  `Content-Length` over it; the client refuses a larger body from any transport before parsing it.
  Either way the outcome is `Errc::ResponseTooLarge` with `GraphQLErrorKind::Protocol`
  (`CrowdyProtocolError` from the throwing calls). `graphql::interpretResponse()` takes the same
  limit as an optional third argument. **New enumerator:** a `switch` over `Errc` without a
  `default` needs `ResponseTooLarge`.
- **The curl transport takes http and https only**, for requests and redirects; a redirect from
  https stays on https, and at most 5 are followed.
- **Stored-chunk replies are held to `ChunkReadLimits`** before anything is decoded: a grid is kept
  only when it decodes to `kChunkVolume` bytes, at most 65,536 voxel states a chunk and 262,144 a
  reply (the Game API's own limits; past them the chunk is marked `voxelStatesTruncated`), and a
  state larger than 64 KiB is dropped with its type kept. `ChunkStore::Options::readLimits` sets
  them for the store's own Game API source and for `IAsyncChunkSource` replies;
  `makeGameApiChunkSource()` takes them as a third argument. `Options::maxReplyBytes` (128 MiB)
  limits an `IAsyncChunkSource` reply body.

## 0.84.0 ChunkStore v3: merging by the server's time; the bound-control acknowledgement

The Unreal team's feedback on 0.82.0 (B1 to B10, and A4's follow-up). **Needs ck-api v2.69.0**:
`chunks().get()` and `region()` select each voxel state's `updatedAt`, which an older Game API
refuses. Realtime servers v0.46.0 send `CONTROL_BOUND_ACK` and date a realtime edit with the moment
they accepted it; with an older server the store still merges, by the database's write times.
Pinned to CrowdyJS 18.31.1, which mirrors B1 to B8.

**Breaking** for code that relied on the old merge: another client's edit no longer shows over
one of this client's unanswered edits of that voxel (it shows if that edit is refused or times
out), `EditOutcome::restored` is true whenever the voxel stopped showing the edit, `ingest()`
returns whether what the cache shows changed (an echo usually changes nothing), and an echo must
carry the edit's state.

- **Changes merge by the server's time (B1).** Each voxel keeps the value the server confirmed last
  and when: a stored row's write, an entry's `StoredVoxelState::updatedAtMs` (ck-api v2.69.0's
  `VoxelState.updatedAt`), a notification's `epochMillis`, a recorded edit's `createdAt`. A change
  older than the value held is dropped, whatever order changes arrive in.
  `ChunkStore::confirmedAtMs(coord, x, y, z)` reads it. A time more than
  `Options::maxFutureSkewMs` (5 min) past this machine's clock counts as that much ahead. A source
  without times (`updatedAtMs` 0) still merges: a change that arrived after its read was asked for
  wins.
- **A change that arrives while a chunk loads survives it (B2).** A stored copy, from a load, a
  hydration or a catch-up, merges under what the store merged meanwhile: a newer change stays, an
  older one gives way.
- **An echo matches by its value (B3)**: sender, sequence number, voxel, type and state. A change
  with this client's uuid and sequence number but another value is another change (a sequence
  number comes round every 256 sends).
- **A confirmed value under an unanswered edit is kept (B4).** The voxel shows this client's newest
  unanswered edit; another client's change, or a stored copy, becomes the confirmed value under it,
  and a refusal or a timeout shows the next unanswered edit or that value. It went back to what the
  voxel held before the edit.
- **`catchUp()` covers every chunk the store holds or knows was never stored (B5)**, in boxes of at
  most 17³; edits in a chunk never stored give it a slot. **`catchUp(since, boxes)` (B6)** reads the
  boxes you pass (cut to 17³; more than 64 boxes returns false). It read the last area
  `ensureAround()` covered.
- **`evict(coord)` and `pruneIf(predicate)` (B7)** prune a view that is not a cube. A dirty chunk
  stays until its write-back ends. A read of a chunk evicted while it was out is not applied.
- **`hydrateAsync(coord, done)` (B8)** calls `done(applied)` on the game thread once a read asked for
  after the call has ended; a call while a read is out waits for the next one.
- **`mergeEdits(edits)`** merges recorded edits a caller read over its own transport, by their
  times, as a catch-up does; a chunk the store does not hold gets a slot (CrowdyPy's facade uses it).
- **A store without a connection (B9)**: `ChunkStore(SendFn send, source, appId, options)`. Feed it
  notifications, errors and the connection's state yourself.
- **`IAsyncChunkSource` (B10)** carries the store's requests over an engine's own HTTP client: the
  store builds each GraphQL body (box reads paged by the limit applied, one-chunk reads, edits since
  a time, write-back) and parses each raw answer on its I/O thread. `graphql::interpretResponse()`
  and `graphql::requestBody()` are public for the same purpose.
- **`CONTROL_BOUND_ACK` (46)**: realtime servers v0.46.0 acknowledge a `CLIENT_CAPABILITIES` that
  carries `BOUND_CONTROL` and its nonce with `[46][8-byte nonce][HMAC-SHA256(token, the first 9
  bytes)]`. Once one verifies for the current assignment, every legacy `COMMAND_RECONNECT` (22) and
  `COMMAND_SESSION_RELEASED` (28) on it is dropped and counted in `Stats::legacyControlDropped`
  (`Stats::boundControlAcks` counts the acknowledgements).
- `ChunkData::memoryBytes()` includes the voxels' times: 16 bytes per voxel whose value is newer
  than its chunk's stored row.

## 0.83.0 Hardening: msgpack keys, NaN in dumps, idle input for many actors, paced legacy reconnects, lean edit reads

The Unreal team's feedback on 0.82.0 (A1 to A6). It needs nothing new on the tier and is still
pinned to CrowdyJS 18.30.0. **Breaking** only for code that decodes MessagePack maps with array,
map, binary or extension keys, which now fail.

- **`Json::fromMsgpack()` refuses a map key that is an array, a map, binary or an extension**, and the
  whole decode returns a null `Json` (`ok() == false`). A number, boolean or nil key still becomes
  its JSON text. A container key was written as escaped text, again at every level a key nests in a
  key, so about 130 bytes nested 60 deep asked for gigabytes: a peer's actor state or a mod's reply
  could freeze or crash the decoding thread. A pre-scan in front of `fromMsgpack` can go.
- **`Json::dump()` writes NaN and infinity as `null` in place**, as JSON.stringify does, so one NaN no
  longer turns the whole value into `"null"`. A value it still cannot write (a string that is not
  valid UTF-8, which `fromMsgpack` can produce) still comes back as `"null"`; **`tryDump()`** reports
  that as `Errc::Malformed` instead. `JVal::dump()` writes NaN and infinity as `null` too (it wrote
  `nan`, which no parser reads).
- **Unchanged keyframes of many actors are not gameplay input.** The idle guard kept the last
  payload of 8 actors, round-robin, so a client keeping more than 8 actors' unchanged keyframes
  going always looked active, and a genuine legacy idle release (28) reassigned instead of ending
  the session, at every idle timeout. It now keeps one hash per actor for the assignment (up to
  4,096 actors; past that, an untracked actor's keyframe is not input).
- **A legacy `COMMAND_RECONNECT` (22) is paced** (`Config::legacyReconnectWindowMs`, 30 s). A 22 signs
  fixed bytes, so one captured earlier verifies for the game token's life, and since 0.81.0 each
  verified one moves the player to another server. One is honoured per assignment, each at least a
  window after the last; the window doubles with each honoured one up to 10 minutes and goes back
  to 30 s after 10 minutes without one. The rest are dropped and counted in
  `Stats::legacyReconnectsSuppressed`. The bound form (44) is not limited. `0` restores the old
  behaviour. Realtime servers v0.45.0 send a client that advertised a control nonce only the bound
  forms; a release with the servers' acknowledgement of the nonce lets a client drop legacy frames
  outright.
- **`voxels().listInRegionCells()`** (operation `ListVoxelUpdatesByDistanceCells`) reads a region's
  recorded edits with only what rebuilds a cell: each chunk's `coordinates`, and each edit's
  `location`, `voxelType` and `state`. `listInRegionCellsTimed()` adds `createdAt`. The edit log keeps
  one row per position, its latest write, so a repainted chunk's answer is bounded by the positions
  ever edited in it, not by its history.
- `src/session/chunk_store.cpp` includes `<cstdio>` for `std::snprintf`.

## 0.82.0 ChunkStore v2: nothing blocks the game thread, refused edits are undone, compact storage

The Unreal team's C3-C6, and CrowdyJS 18.30.0's ChunkStore. **Breaking** for code that reads
`ChunkData`'s fields, keeps `setVoxel()`'s return value, or calls `flush()` and `pruneBeyond()` for
their outcomes; CrowdyPy rebinds it. Box reads and `since` need ck-api v2.67.0.

- **Threads.** The durable store's calls (`IChunkSource`) run on a thread the store owns
  (`Options::ioThread`, or call `runIo()` from your own worker with it off), never on the game
  thread; everything else, every callback included, runs on the thread that calls `tick()`.
  `ensureAroundAsync()` returns at once and `tick()` applies what arrived within
  `Options::adoptBudgetUs` (2 ms). `ensureAround()`, `hydrate()` and `flushAndWait()` still wait.
- **Loads read only what is missing.** A step at range 8 asks for the 289-chunk slab it uncovers,
  as boxes (`IChunkSource::chunksInBox`, new; the default reads the bounding cube with
  `chunksAround()`); the Game API's source pages each box by the limit the server applied, and a
  chunk two pages return is applied once (`duplicatePageChunks()`). A chunk the server does not
  have is not asked for again until it is pruned. Range 0 reads one chunk. A stored copy now
  **replaces** a chunk's states and overlay (a `world.set_chunk` drops the older edits), so a
  source must report `voxelStates`; this client's unanswered edits are put back over it. A dirty
  chunk is never overwritten.
- **Realtime edits are not written back.** `setVoxel()` no longer marks a chunk dirty: the server
  records realtime edits. Only `seed()`, `insertGenerated()` and `markDirty()` grids are written
  back.
- **`setVoxel()` returns an edit id and is paced.** At most `Options::maxEditsInFlight` (128) are
  unanswered and `maxEditsPerSecond` (250) go out a second; the rest wait in order, already shown.
  The optional callback (and `onEditRefused`) reports `EditOutcome`: `Echoed`, `Refused` (a
  `GENERIC_ERROR` for its sequence number, `errorCode`), `NotSent`, or `TimedOut`
  (`Options::editTimeoutMs`, 10 s). A refused, unsent or unanswered edit is undone (`restored`).
  `sequenceOf(editId)` gives the sequence number while it waits; `onEditSent` reports each send.
- **`flush()` queues and returns** (`persisted` is the number queued); `flushAndWait(timeoutMs)`
  waits for the outcomes, backoff included, without sleeping the store (`Options::sleep` is
  unused). **`pruneBeyond()` keeps a dirty chunk** until its write-back ends (queued by the prune);
  a later prune evicts it.
- **`ChunkData` is compact.** A chunk whose voxels have one type keeps the type alone
  (`uniform()`, `uniformType()`); states and overlay voxels live in one buffer per chunk. Read
  with `grid()` (no copy), `typeAt(index)`, `stateAt(index)`, `forEachState()`, `overlayAt()`,
  `forEachOverlay()`, `stateCount()`, `overlayCount()`, `memoryBytes()`; the `voxels`,
  `voxelStates` and `overlay` members are gone. `voxelStateAt()` returns
  `std::optional<VoxelStateView>` (its `state` points into the chunk: copy what you keep).
  `storedAtMs` is the stored row's `updatedAt`.
- **Changes once per tick.** `onChanges()` reports every chunk that changed since the last tick
  with `ChunkChangeFlag` bits (loaded, voxels, states, unloaded), and flags the face neighbours of
  a border edit (`kChunkNeighborEdge` with the face). `onChunkChanged()` still fires per change.
- **`chunkChanged` and reconnects.** The session hands chunk-changed notifications, errors and the
  connection state to the store: a replaced chunk it holds is read again
  (`Options::reloadReplacedChunks`), and after the connection comes back `catchUp()` reads the
  last area's edits and rewritten chunks from 30 s before it dropped (`catchUpOnReconnect`;
  `IChunkSource::editsInBox`, new).
- `makeGameApiChunkSource(chunks, voxels)` builds the Game API's source for a custom store.

Measured on the builder (`benchmarks/bench_chunk_store`): 125 chunks with 256 edits each (64-byte
states, 5.5 MB of JSON) parse in 26 ms on the I/O thread, and the longest tick applying them is
1.1 ms at the 2 ms budget (0.6 ms at 500 us); before, the whole load ran inside one call on the
game thread. Range 8 (4,913 chunks, 4,298 of them air) holds 2.8 MB, where a 4 KiB grid each is
20.1 MB.

## 0.81.0 Reconnect commands verify again; control frames bound to the assignment; chunkChanged

Nothing to change in a game that does not want the new event. Mirrors CrowdyJS 18.29.0's
`chunkChanged`.

- **A `COMMAND_RECONNECT` (22) from the server is honoured again.** The verifier computed the
  HMAC over the type byte followed by the game token, while the realtime servers and the Game
  API's UDP proxy sign the type byte alone (the documented scheme), so no reconnect command ever
  verified: each was dropped and counted in `Stats::hmacFailures`, and a client the server asked
  to move stayed until its watchdog or the next reassignment. It now verifies `[22]` alone, and
  the wire golden is the server's.
- **Control frames bound to this assignment (realtime servers v0.45.0).** Each assignment draws a
  random 8-byte control nonce and sends it after the flags in `CLIENT_CAPABILITIES`
  (`ClientCapability::kBoundControl`, bit 1). A server that reads it sends
  `COMMAND_RECONNECT_BOUND` (44) and `COMMAND_SESSION_RELEASED_BOUND` (45) instead of 22 and 28,
  with the nonce inside the HMAC. A bound frame carrying another nonce, one captured from an
  earlier assignment and sent again, is dropped and counted in the new
  `Stats::staleBoundControl`. A verified bound idle release is final at once:
  `Config::idleReleaseGuardMs` applies only to the legacy 28, which older servers and the Game
  API's relay still send. Because the client cannot tell an older server from a replay, it
  still accepts the legacy 22 and 28: a captured legacy reconnect still moves the session, and
  a captured legacy idle release still ends it when this client sent no gameplay input in the
  last minute.
- **`Handlers::chunkChanged` and `WorldSessionConfig::onChunkChanged`** fire for
  `CHUNK_CHANGED_NOTIFICATION` (146), which the realtime servers send when a hub's or mod's
  `world.set_chunk` (ck-api v2.68.0) replaced a chunk near the player. They carry the chunk and
  its new `updatedAt` in epoch milliseconds: read the chunk again (`chunks().get()`, or a region
  read with `since`). The change arrives as this one notification instead of a voxel update per
  voxel, so a game that ignores it sees the chunk change only on its next read.

## 0.80.0 Region reads: a box, a since and stable pages; your own keys on nearbyGrids

**It needs ck-api v2.67.0** (cks-game-api #652): `gameApps().nearbyGrids()` selects
`permissionKeys`, which an older Game API refuses as a whole query. Mirrors CrowdyJS 18.28.0.

- **`domains::ChunkRegion`** describes what a region read covers and which page of it:
  `ChunkRegion::cube(center, maxDistance)` or `ChunkRegion::box(low, high)` (both corners
  inclusive, in either order, at most 4,913 chunks), then `.limit(n)`, `.skip(n)` and
  `.since(isoTime)`. A box streams in only the slab a step uncovers: at range 8 a step along one
  axis reads 289 chunks instead of 4,913.
- **`chunks().region()`, `regionVoxels()` and `regionVoxelTypes()`** (with `Async` twins) read a
  region with `byDistance()`'s, `byDistanceVoxels()`'s and `byDistanceVoxelTypes()`'s selections.
  `byDistance()` and its two lean twins are unchanged: they read a cube.
- **`voxels().listInRegion()`** (and `listInRegionAsync`) reads the recorded edits of a region,
  grouped per chunk. It reads the edit log alone, so it returns edits in chunks whose grid was
  never stored; for a box the answer's `centerCoordinate` is its middle chunk.
- **Pages are stable.** A cube comes nearest first and then by x, y, z, a box by x, y, z, so each
  chunk is on exactly one page; the answer's `limit` and `skip` are the ones applied (1,000 and 0
  by default), never null.
- **`since` on a chunk read** keeps only chunks whose stored row was written at or after it
  (`updateChunk`, `updateChunkState`, `updateChunkLods`). A voxel edit does not move it: read
  edits with `listInRegion`'s `since`.
- **`voxels().list(input)` pages**: `limit` (1-65,536, the default) and `skip` in its input,
  ordered by position. It was newest first and unbounded. `chunks().voxelList()` is its first
  page.
- **`gameApps().nearbyGrids()` returns each grid's `permissionKeys` for the caller**, so a game
  can grey out a build tool or draw claim borders before an edit is refused. The grid that decides
  a voxel edit is the smallest one covering its chunk (the lower `gridId` on a tie), and the edit
  needs `update_voxel_data` there.

## 0.79.0 A replayed idle release, a stale reassignment, deep and long JSON, lean chunk reads, and a store that keeps what it loaded

**It needs nothing new on the tier.** Still pinned to CrowdyJS 18.27.0; nothing here changes the
portable surface. The Unreal SDK team's requests of 2026-11-11.

- **An idle release that arrives within a minute of this client's own gameplay input
  reassigns instead of ending the session** (`Config::idleReleaseGuardMs`, 60 s by default;
  `Stats::idleReleasesAfterInput` counts them). `COMMAND_SESSION_RELEASED` is signed over its
  two leading bytes only, so a frame captured from an earlier release verifies again for as long
  as the game token lives, and anyone who saw one go past could end a playing player's session
  with it whenever they liked. A genuine idle release cannot follow input the server counted
  within the platform's shortest idle timeout (60 s). Gameplay input is what the server counts:
  actor updates whose payload changed, voxel edits, text, events, generic spatial and
  single-actor messages, audio, video and channel publishes; heartbeats and capability notices
  never count. `0` makes every verified idle release final again. A replay can still end the
  session of a player who has sent nothing for a minute; frames bound to the session, in a later
  release, close that.
- **`connect()` no longer reassigns the session it has just assigned.** A reassignment asked for
  in the same pass as an idle release (a `COMMAND_RECONNECT`, a queued `TOKEN_EXPIRED`, the
  watchdog) stayed set and fired right after the next `connect()`: one more assignment, a flip
  back to `Reconnecting`, perhaps another server. The idle transition and `connect()` both
  clear it.
- **`graphql::Json::toMsgpack()` packs any depth without the call stack.** It called itself once
  per level, so a forged answer a few hundred KB of `[[[[` deep overflowed the calling thread's
  stack (the game thread). **`forEach()` and `forEachMember()` take one step per element.** They
  looked each element up by index, and an index into an array of objects walks from its first
  element, so iterating one chunk's 65,536 voxel states took about two billion steps. `at(i)` on
  an array of objects or arrays still walks from the start: iterate with `forEach`.
- **`chunks().byDistanceVoxels()` and `chunks().byDistanceVoxelTypes()`** (operations
  `GetChunksByDistanceVoxels` and `GetChunksByDistanceVoxelTypes`) take `byDistance`'s input and
  select only each chunk's `coordinates`, `voxels`, `voxelStates` and `voxelStatesTruncated`; the
  second leaves out the edits' `state` bytes. `byDistance()` and both take `limit` and `skip`
  (0: the server's default, 1,000 chunks from the first).
- **Breaking: `chunks().getLods()` takes `lodLevels` with no default.** The schema requires
  `[Int!]!`, so a call without levels never passed validation. Pass the levels to read.
- **`voxels().history(args)` sends `args` as the operation's variables** (`appId`, and optionally
  `userId`, `from`, `to`, `limit`, `offset`); so does `historyAsync`. They wrapped them in an
  `input` the operation does not take, so `$appId` was never set and every call was refused.
- **ChunkStore**:
  - The Game API's source asks for the whole cube (`limit` (2 x distance + 1)^3: 4,913 at range 8)
    and pages by the limit the answer echoes, keeping a chunk that comes back on two pages once.
    Without a limit the server returned 1,000 chunks and range 8 lost the rest without a word.
  - `ensureAround()` leaves a chunk already loaded from the store as the cache holds it, since
    realtime merges and local edits are newer than the stored copy. It copied the stored grid
    over every chunk the load returned, a chunk with unsaved local edits included. A chunk that
    only held realtime merges is still filled from the store. It returns the chunks it applied.
  - This client's edits the server has not echoed yet are put back over a stored copy when one
    is applied, so a copy read before the server recorded them does not undo them.
  - `hydrate(coord)` reads that one chunk (`getChunk`) and refreshes it unless it is dirty; it
    loaded the 27 around it. It returns 1 when it applied a stored copy, 0 otherwise.
  - `StoredChunk::voxelStatesTruncated` and `ChunkData::voxelStatesTruncated` say the server cut
    a chunk's recorded edits short; read the rest with `voxels().list`.
  - **`IChunkSource::chunkAt(appId, coord)`** is new, with a default that keeps `coord`'s chunk
    out of `chunksAround(coord, 1)`, so a source written for 0.78.0 compiles and works unchanged.

## 0.78.0 A new account confirms its email; re-pinned to CrowdyJS 18.27.0

**It needs nothing new on the tier**: it selects nothing ck-api v2.64.0 lacks. Mirrors CrowdyJS
18.27.0.

- **A password account made since 2026-11-11 gets no gameplay token until it confirms its
  email** (ck-api v2.65.0): `portal().mintAppToken`, the portal code and the refresh answer
  `EMAIL_CONFIRMATION_REQUIRED`, the player gate's last check. Accounts made before then, managed
  players, staff, and dev or test accounts made with a provisioning token are not asked.
- **`graphql::emailConfirmationRequiredOf(errors)`** and **`kEmailConfirmationRequiredCode`** are
  new. A client that signs players up with `auth().registerUser` checks it at the mint, tells
  the player to open the emailed link, offers `auth().resendConfirmationEmail(email)` (always
  `true`), then mints again.

## 0.77.0 A session released for idleness is final; re-pinned to CrowdyJS 18.26.0

**It needs ck-api v2.64.0 on the tier**: `admin().apps().get()` and `update()` select
`idleTimeoutSeconds` and `effectiveIdleTimeoutSeconds`, which an older API refuses. Mirrors
CrowdyJS 18.26.0.

- **The replication server ends a session that sends no gameplay input** (movement, edits,
  messages, voice, video; not heartbeats, and not keyframes repeating an unchanged state) for the
  app's idle timeout: 15 minutes unless the app sets its own with `update()`'s
  `idleTimeoutSeconds` (60 to 86400, `0` for never, null for the default). It says so with
  `COMMAND_SESSION_RELEASED` (28) reason 5 (`wire::ReleaseReason::Idle`, Buddy v0.44.0).
- **`ConnState::Inactive`** is new. A verified idle release closes the socket and moves the
  connection there; the watchdog, the token refresh and reassignment stop, so the player is not
  put back on a server by the SDK. Call `connect()` on the player's next input; it reassigns.
  An exhaustive `switch` over `ConnState` needs a case for it.
- `wire::verifySessionReleased` checks the release's HMAC (keyed on the game token over the two
  leading bytes) and returns the reason; an unverified one is counted in `stats().hmacFailures`
  and ignored. Other reasons keep their old handling.
- `e2e_self_echo`'s heartbeat window counts only notifications about its own actor: in a shared
  app another actor going stale delivers an `ACTOR_LEFT` (145) there, which is not the heartbeat's
  doing.

## 0.76.0 Appointed moderators, regions, and the consent refusal's reason; re-pinned to CrowdyJS 18.25.0

**It needs ck-api v2.61.0 on the tier**: `admin().apps().get()` and `update()` select
`hasSafetyModerator`, and `platform().territoryPolicies()` selects `regionCode`, which an older
API refuses. Mirrors CrowdyJS 18.25.0. Dev runs v2.61.0 with players from 13 admitted.

- **One change of type:** `graphql::parentalConsentUnavailableOf(errors)` returns
  `std::optional<graphql::ParentalConsentUnavailable>` instead of a `bool`. Its `reason` is
  `extensions.reason`: `not_configured` (the deployment has no consent service; retrying soon
  does not help), `provider_refused` or `provider_unavailable` (the service refused or did not
  answer), named by `graphql::kParentalConsentNotConfigured`, `kParentalConsentProviderRefused`
  and `kParentalConsentProviderUnavailable`; empty from an API that does not say, which is
  v2.61.0 and older (the Game API release after it sends it). `if
  (graphql::parentalConsentUnavailableOf(errors))` works as before; replace a comparison with
  `true` or an assignment to a `bool`.
- **Appointed moderators.** A player under 18 is refused `SAFETY_MODERATOR_REQUIRED`
  (`graphql::safetyModeratorRequiredOf`, `graphql::kSafetyModeratorRequiredCode`) in an app that
  admits players under 18 while its organization has appointed no safety moderator: a member
  whose own role grants `moderate_safety` (an admin alone does not count). The player cannot
  fix it; tell them the app cannot admit them yet. `hasSafetyModerator` on
  `admin().apps().get()` / `update()` says whether the organization has one, for its members
  (null for anyone else).
- **Regions.** A country Crowded Kingdoms checks by region (Ukraine today) needs the player's
  ISO 3166-2 region: an organization sends `region` with its server's `mintManagedPlayerToken`
  or as its assertion's claim; without it, or in a blocked region, the sign-in is refused
  `TERRITORY_NOT_SUPPORTED`. `TerritoryPolicy::regionCode` names a region's row (null on a
  country's own).
- **No refusal names an age** (`AGE_REQUIREMENT_NOT_MET` carries no `minimumAge` or
  `ageBracket`; `ageRequirementNotMetOf` never read them). After one, the
  same client (address and user agent) is refused at sign-up and `auth().recordPlayerAge()` for
  24 hours whatever it sends, as are the same Minecraft account and the same managed player; an
  account that answers `recordPlayerAge` under 13 is deleted, and so is an org-managed player
  said to be under 13.
- **A player's own records.** On an app with the safety log a player reads its own sessions
  with `inputLog().sessions(appId)` (no filter) and `messages()`. On an app that admits players
  under 18, `manage_apps` reads nothing more and moderators read the sessions a report covers.
- `childSafetyReports`, `eraseAccount` and `recordParentalConsentWithdrawal` are an operator's
  and are not wrapped (`tests/parity/sdk-audience.test.mjs`). The schema is ck-api's at
  `dev/v2.61.0`.
- `e2e_teen_safety` reads `CROWDY_E2E_PLAYER_EMAIL` / `_PASSWORD` (an existing player outside
  the app's organization), and registers its one CK account only with
  `CROWDY_E2E_TEEN_SIGNUPS=1`: a tier's sign-ups are limited and shared.

## 0.75.0 Teen safety, and a session from any app token; re-pinned to CrowdyJS 18.24.0

No breaking change, but **it needs ck-api v2.60.0 on the tier**: `users().me()` now selects
`ageBracket` and `country`, and `admin().apps().get()` / `update()` the app's safety-log and
age fields, which an older API refuses. Mirrors CrowdyJS 18.24.0 (the teen safety program);
the re-pin also brings CrowdyJS 18.23.0's Studio GitHub batch read and commit.

- **`crowdy::startGameSession(token, options)`** (`crowdy/game_session.hpp`) starts a game
  session from an app token the game already holds, whichever way it got one: `mintAppToken`,
  the portal's `exchangeCode`, an organization's `mintManagedPlayerToken` handed to the device,
  `exchangeManagedPlayerAssertion` or `signInWithMinecraft`. It builds the per-game client on
  the token's `gameApiUrl` / `gameApiWsUrl` / `discoveryUrl`, stores the token there, and opens
  the replication connection signed with it, waiting (by default up to 5 s) until it is
  connected. It returns `GameSession { client, connection, token, status }`; build a
  `WorldSession` over `session.connection` and `session.client.get()` as before. It refuses an
  org token, an empty or short token and ids that are not 64-bit integers with
  `Errc::InvalidArgument` before building anything, and it never calls `poll()`.
  `replicationTokenOf()` and `gameClientConfig()` are its two steps, for a caller that builds
  the session itself. Keep the client as long as anything uses the connection: the connection
  refreshes its token and moves through it.
- **Age and country.** `auth().registerUser(RegisterUserInput)` sends `birthDate`, `country`
  and `parentalConfirmation` with the documents' flags; `auth().recordPlayerAge(PlayerAgeInput)`
  records them for an account whose age is not known yet and returns `PlayerAge` (its
  `ageBracket` and `country`); `users().me()` selects both. `platform().territoryPolicies()` is
  the public list of the countries Crowded Kingdoms does not serve and those with a higher
  minimum age. An organization sends `ageYears` and `country` with its server's
  `mintManagedPlayerToken` or as its assertion's claims; neither SDK wraps the mint.
- **Documents per app.** `auth().recordPlayerConsents(PlayerConsents)` takes the app whose own
  documents the player also accepted and how (`LegalAcceptanceMethod::IN_GAME` on the game's
  own screen), and the attestation only while the platform still asks for it; the two-flag
  overload keeps the document every older API accepts. `auth().playerLegalAcceptance(appId)`,
  `playerLegalDocuments()` and `appRequiredDocuments(appId)` list what to show, and
  `admin().apps().setRequiredDocuments(appId, documents)` sets an app's own (`manage_apps`).
  The developer documents are `developerLegalDocuments()`, `developerLegalAcceptance()` and
  `recordDeveloperConsents()` (adults only).
- **`client.safety()`**, the player's own controls in an app, with its app token:
  `commSettings` / `setCommSettings` (who hears and sees the player, per medium and direction;
  a player can only lower them below what policy allows), `requestParentalConsent`,
  `contacts`, `contactRequests`, `requestContact`, `acceptContact`, `removeContact`, `blocks`,
  `block`, `unblock`, and `fileReport`. Every method has an `Async` twin. The realtime servers
  enforce the scopes, the minor cap and blocks.
- **`client.moderation()`** (also `admin().moderation()`): `reports`, `resolveReport` and
  `escalateReport`, for members of the app's organization holding `moderate_safety`.
- **The safety log.** `admin().apps().recording(appId)` is what the app records now
  (`AppRecording { enabled, voice, video }`), readable with the app token, for the notice and
  the indicator a game shows. App reads select `replayLoggingRecordsVoice`,
  `replayLoggingRecordsVideo`, `recording`, `minPlayerAge` and `effectiveMinPlayerAge`, and
  `update` passes them through. Turning the log off in an app that admits players under 18 is
  refused `SAFETY_LOG_REQUIRED`.
- **Minecraft sign-in**, for Crowded Kingdoms' own apps: `portal().minecraftChallenge(appId)`,
  then, after the game joins the challenge's server id through Mojang's session service,
  `portal().signInWithMinecraft(MinecraftSignInParams)`, which stores the app token like
  `exchangeManagedPlayerAssertion`. Start the session with `startGameSession`.
- **Refusals**, read with the `graphql::*Of` helpers (the same names as CrowdyJS's):
  `legalAcceptanceRequiredOf` (with `missingDocuments`), `ageRequiredOf`,
  `ageRequirementNotMetOf`, `territoryNotSupportedOf` (with `country`), `safetyLogRequiredOf`,
  `parentalConsentUnavailableOf`, `socialLimitReachedOf`, `minecraftVerificationFailedOf`
  (with `reason`) and `minecraftVerificationUnavailableOf`. `GraphQLErrorDetail` gains
  `country` and `missingDocuments`.
- **Crowdy Studio GitHub (CrowdyJS 18.23.0):** `crowdyStudioGitHub().getFiles()` reads up to
  100 files at one commit and `commitFiles()` writes up to 100 changes as one commit;
  `layout()` reads `kind` (`STUDIO_CRATES` or `CONSTRUCT_GAME`). The game editor itself stays
  browser-only.
- `setTerritoryPolicy` and `exportPlayerData` are an operator's and are not wrapped
  (`tests/parity/sdk-audience.test.mjs`). The schema's hosting fields read RETIRED
  (2026-10-29).

## 0.74.0 A deploy's dropped node types; re-pinned to CrowdyJS 18.22.0

No breaking change, but **it needs ck-api v2.58.0 on the tier**: `exec().instances` now selects
`orphaned`, which an older API refuses.

- **`exec().instances`** returns `orphaned` on each instance: true when its node type is not in
  the app's active version. ck-exec 0.19 stops, at once, the running instances of a type a
  deploy or a rollback drops (a hub with a pending timer used to run on while players were in
  the app), keeps their saved state for a version that deploys the type again, and drops the
  type from `disabledTypes`. It is null from a manager older than 0.19.
- The schema's descriptions of `execDeploy`, `execActivateVersion`, `execSetEnabled`,
  `execRestartType` and `ExecAppStatus.disabledTypes` say so; `exec.hpp`'s comments follow.

## 0.73.0 A send waiting across a reassignment; re-pinned to CrowdyJS 18.21.0

No breaking change. An actor or voxel update still waiting for its echo when the connection
was reassigned (`COMMAND_RECONNECT`, a drain move, the watchdog) had its echo sent to the
session it left, and waited out its whole timeout before anything happened.

- **`sendActorUpdateAndWait` and `sendVoxelUpdateAndWait`** now end that wait as soon as the
  new session is connected and resend once, with a fresh sequence. That is the send's one
  retry, as the first-send retry is. Text has no echo and is never resent.
- **`WaitOutcome::sessionChanged`** is new: set when the wait ended that way and the resend
  could not be sent. `waitForSequence` never sets it and still waits out its timeout.

## 0.72.0 A session's first awaited send; re-pinned to CrowdyJS 18.20.0

No breaking change. A realtime server older than v0.42.0 drops or refuses a session's first
message while the session's permissions load, so the first awaited send after a connect or a
reassignment (`COMMAND_RECONNECT`, a drain move, the watchdog) used to fail or time out.

- **`sendActorUpdateAndWait`, `sendVoxelUpdateAndWait` and `sendTextAndWait`** retry the
  first awaited send of a session once, with a fresh sequence, when it is refused
  `ErrorCode::Unauthorized` or, for the actor and voxel updates the server echoes, when the
  echo times out. Text has no echo and succeeds by timing out, so its timeout is never
  retried. A later failure in the same session is returned as before.
- **`Connection::sessionEpoch()`** counts the sessions the connection has started: the first
  connect and each reassignment.
- The wait was already timed from when the send left (CrowdyJS 18.20.0 now does the same).

A realtime server from v0.42.0 holds a session's first messages, and the first message into a
newly entered region, until their permissions load, so with it the retry does not fire.

## 0.71.0 The draining move; re-pinned to CrowdyJS 18.19.0

No API change. ck-api `v2.56.0` notices a drain within a second, tells every relay client
to reconnect to a named peer, never names itself in `gameClientBootstrap` while draining,
and answers with the balancer's affinity cookie (`cks_ga`) expired, so the client's next
request is placed on a live instance.

CrowdyCPP's part was already in place: `watchRealtimeControl` re-discovers on
`SERVER_DRAINING` and `moveToDatacenter` moves the HTTP origin and the subscription endpoint
at once. The affinity cookie lives in libcurl's shared jar, which drops an expired cookie
and never sends it; `lb_affinity_cookie_test` holds that. A game that keeps its own cookie
store for the Game API should honour `Max-Age=0` the same way.

## 0.70.0 Communication permissions; re-pinned to CrowdyJS 18.18.0

No API change. ck-api `v2.55.0` adds two app-level permission keys, and the realtime servers
enforce them:

- **`use_text_chat`** for proximity text (`Connection::sendText`, `WorldSession::sendText`)
  and for text on a channel (`sendChannelMessage`, `sendRangedChannelMessage`).
- **`use_direct_messages`** for `Connection::sendSingleActorMessage` and
  `WorldSession::sendToActor`.

Without the key the server answers `ErrorCode::Unauthorized`. Every access tier that grants
`access` has both keys: ck-api adds them when a tier is created or updated, unless
`applyCommunicationDefaults: false` is sent, and an operator backfilled the existing tiers. An
app that wants to turn chat off for some players removes a key from their tier.

Also from ck-api `v2.54.0` and `v2.55.0`:

- `admin().managedPlayers().remove()` now erases the player's player-side content within
  minutes. A legal hold on the player or its organization refuses the delete with `LEGAL_HOLD`.
- An app's `replayLoggingRecordsMedia` (default true) chooses whether input logging keeps
  voice and video. `apps().update(appId, input)` sends it in `UpdateAppInput`, as CrowdyJS's
  `apps.update` does; the app selections do not read it back.
- The operator fields for account erasure and legal holds are not wrapped: the SDK is for
  players, developers and org-admins.

The parity pin is CrowdyJS 18.18.0 (`dev/v18.18.0`), and `schema.gql` is that pin's (cks-game-api
`dev` at v2.55.0).

## 0.69.0 The Org-Managed Players Addendum; re-pinned to CrowdyJS 18.17.0

Additive. ck-api `v2.53.0` serves org-managed players on dev, test and prod, and refuses an
organization's managed sign-ins (both ways), refreshes and provisioning with
`ORG_LEGAL_ACCEPTANCE_REQUIRED` until an admin of the organization accepts the Org-Managed
Players Addendum in Studio:

- **`graphql::orgLegalAcceptanceRequiredOf(errors)`** reads that refusal
  (`kOrgLegalAcceptanceRequiredCode`). Neither the player nor the organization's server can fix
  it, so do not retry; tell the player sign-in is unavailable.
- **`admin().managedPlayers().settings(orgId)`** also returns `termsVersion`, `termsUrl`,
  `termsAccepted`, `termsAcceptedVersion`, `termsAcceptedAt`, `termsAcceptedByUserId` and
  `viewerMayAcceptTerms`.
- No wrapper for `acceptManagedPlayerTerms`, as in CrowdyJS: it binds the organization, so a
  person accepts it in Studio. The parity tool classifies it as a browser exclusion.

The parity pin is CrowdyJS 18.17.0 (`dev/v18.17.0`), and `schema.gql` is cks-game-api `dev`'s
after #560.

## 0.68.0 Org-managed players; re-pinned to CrowdyJS 18.16.0

Additive, and served by ck-api `v2.52.0` on the dev tier only at the time (every other tier
answered `FEATURE_DISABLED` until `v2.53.0`). An organization that runs its own accounts signs
its players in itself, and the player's device ends up with the player's own app token:

- **`portal().adoptAppToken(response)`** stores the `AppTokenResponse` the organization's
  server minted with its org token (`mintManagedPlayerToken`), so `refresh()` rotates it. It
  returns `Errc::InvalidArgument` and stores nothing for an empty token or an org token
  (`cko_...`): an org token signs in any of the organization's players, so a device must never
  hold one. This SDK has no wrapper for the org-token mint, on purpose.
- **`portal().exchangeManagedPlayerAssertion(appId, assertion)`** (and `...Async`) trades an
  assertion the organization's sign-in service signed; public, and each assertion works once.
  `graphql::assertionRejectedOf(errors)` reads the refusal's `reason`.
- **`admin().managedPlayers()`**: `list`, `get`, `provision` (up to 500 a call), `update`,
  `endSessions`, `remove` (CrowdyJS `delete`), `settings`, `signingKeys`, `registerSigningKey`
  (a JWK with private members is refused before any request; `publicJwk` may be an object),
  `revokeSigningKey`, `appModsEnabled` and `setAppMods`, each with its `Async` twin.
- `admin().organizations().revokeToken(id, endSessions)` and a `revokeTokenAsync(id,
  endSessions, cb)` overload also end the sessions a token signed in; existing calls are
  unchanged. `graphql::managedPlayerNotAllowedOf(errors)` reads `MANAGED_PLAYER_NOT_ALLOWED`.

The parity pin is CrowdyJS 18.16.0 (`dev/v18.16.0`), and `schema.gql` is cks-game-api `dev`'s
after #557. The operator's `setOrgManagedPlayerSettings` is on the platform-only list, and
`mintManagedPlayerToken` is classified as the organization's server call.

## 0.67.4 `setVoxel(..., optimistic)`; re-pinned to CrowdyJS 18.15.0; CI builds the Opus wrapper

Additive. **`ChunkStore::setVoxel` takes `bool optimistic = true`** as its last argument,
CrowdyJS's `setVoxel({ optimistic: false })`: with `false` nothing changes locally and nothing is
marked for write-back, and the edit is applied when the server's echo of it arrives (once, as
one `onChunkChanged`), so the cache shows only what the server accepted. Existing calls are
unchanged. CrowdyPy 0.15.0 binds it as `set_voxel(..., optimistic=False)`.

The parity pin is CrowdyJS 18.15.0 (`dev/v18.15.0`), which added
`udp.sendGenericSpatial`: CrowdyJS now sends opcode 140 on the binary relay as
`Connection::sendGenericSpatial` has since 0.60.0, and the parity matrix maps the one to the
other. CI gained an `opus-build-test` job: it configures with `-DCROWDY_WITH_OPUS=ON` against the
distribution's libopus, runs the unit tests with `opus_test`, and links two consumers against
the installed package, one of which fails to compile unless `crowdy::media::kOpusAvailable` is
true. Before it, no job built `crowdy_opus`.

## 0.67.3 CrowdyJS 18.14.0's schema; `charges()` deprecated

No breaking change. The schema snapshot and generated headers are CrowdyJS 18.14.0's
(cks-game-api `dev` after #550): the billing descriptions describe the lossless ledger.
`playerWallet().charges()` and `chargesAsync()` are deprecated, as the `playerUsageCharges`
field they wrap is: it reads the cents-era hourly rows, which the ledger does not write. Read
`transactions()`: each `usage_debit` entry is one usage charge, per app, markup included. The
deprecation is in the documentation only, so a `-Werror` build is unaffected.

## 0.67.2 Closing the kit drops what it held

Still mirrors CrowdyJS 18.13.0. Additive.

- **`KitRuntime::close()`** unsubscribes every topic the kit still holds, including one whose last unsubscribe was waiting on the call budget, and removes the reconnect and access-ended listeners it added to the connection. A connection the caller handed in stays open; one the kit opened is closed, as before. Every callback that was still waiting to be sent runs once, `Unavailable`, "the kit is closed". A call already on the wire still completes with the connection's reply. A later call or subscribe fails the same way.
- **`ExecConnection::onReconnect` and `onAccessEnded`** return an id. **`removeListener(id)`** stops that one listener.

## 0.67.1 The exec socket names pause and switch-off

Still mirrors CrowdyJS 18.13.2. Additive. A paused app, an app switched off, and a type switched off used to arrive as a bare denial. They are now `AppPaused`, `AppDisabled`, and `TypeDisabled`.

## 0.67.0 `updateGamertag` takes the disambiguation

Still mirrors CrowdyJS 18.13.0. Breaking: the rename methods take both halves of the handle.

- **`users().updateGamertag(gamertag, disambiguation)`** and **`updateGamertagAsync(gamertag, disambiguation, cb)`**. `gamertag` is at most 64 characters and `disambiguation` at most 128. The pair is the unique handle. An empty disambiguation is a handle with no discriminator, and it is still sent: `UpdateGamertagInput.disambiguation` is `String!`. Through 0.66.0 the methods took only the gamertag, so every rename was refused before it ran.

## 0.66.0 The economy

Mirrors CrowdyJS 18.13.0. Additive; the `player` and `market` starters need ckx-sdk 0.12.0 in
the tier's compute toolchain. The economy lives in hub state and is not a ledger (HS-52).

- **`player()`** (`PlayerKit`): the caller's own hub, keyed by `options.runtime.playerId` (set
  it; without one its calls answer `bad_request`). `watch(done, which)`, `me`, `rules`,
  `profileOf`, `onEvent`, and the stores `profile()`, `inventory()`, `wallet()`, `progress()`
  (`WritableKitStore<Json>`), filled as their mirrors read. The views over it:
  `inventory()` (`count`, `discard`, `takeMail`), `wallet()` (`balance`), `progression()`
  (`onLevel`, `profileOf`), `achievements()` (`list`, `onUnlock`), `quests()` (`list`,
  `accept`, `claim`, `step`), `crafting()` (`recipes`, `craft(recipe, times)`), `loot()`
  (`tables`, `open`), `production()` (`view`, `collect`).
- **Markets**: `shops().at(key)` (`vendors`, `buy(vendor, item, count)`, `sell`),
  `market().at(key)` (`book`, `order(MarketOrderRequest)`, `cancel`, `orders()` mirrored) and
  `trades().at(key)` (`open`, `offer(trade, bundle)`, `accept`, `decline`, `mine()` mirrored),
  one `MarketCore` per key behind them.
- **`codes::kUnavailable`**: a hub refuses a change it could not finish because another hub did
  not answer, and keeps no receipt; `KitRuntime` sends a call with an action id again.

## 0.65.0 The genre starters

Mirrors CrowdyJS 18.12.0. Additive: the kit gains a module per ck-exec genre starter
(ckx-sdk 0.11.0, which the tier's compute toolchain must carry; `topology()` lists, builds and
deploys them like the others). Against an app that does not run one, its calls answer
`NotFound` (the app has no such node type).

- **The modules** (`crowdy/kit/genres.hpp`, included by `kit.hpp`): `leaderboards().board(name)`
  (`view()`, `top(cb, LeaderboardPage)`, `around(cb, LeaderboardAround)`, `me`, `season`;
  `submit`, `configure` and `roll` for developers), `tables().table(key)` (`table()` mirrored,
  `hand()` private, `join`, `start`, `play(card, suit)`, `draw`, `pass`), `tactics().battle(key)`
  (`move(x, z)`, `attack`, `endTurn`, `myUnits()`), `encounters().encounter(key)` (`build(x, z)`,
  `hit`), `minigames().duel(key)` (`throwHand(hand)`: `throw` is a C++ keyword; `rematch`),
  `instances().run(key)` (`open(InstanceOpen)`, `invite`, `join`, `enter`, `descend`,
  `abandon`), `arenas().arena(key)` (`join(heroClass)`, `start`, `move(x, z)`,
  `cast(ability, x, z)`), `racing().race(key)` (`pos`, `ghost`) and `racing().ball(key)`
  (`claim`, `pass`, `shoot`), `territory().map(key)` (`join(faction)`, `reset`) and
  `territory().zone(key)`.
- **Node types** for an app that deploys a starter under another name: `GameKitNodeTypes`'
  `leaderboard`, `deck`, `tactics`, `director`, `minigame`, `instance`, `arena`, `race`, `ball`,
  `territory`, `zone`.
- **Positions the hub keeps.** `arena.move`, `race.pos` and `ball.pos` answer `[x, z]`, the
  position the hub's movement warden kept, and go without an action id (the next report replaces
  a lost one). Grid coordinates (`tactics`, `director`) are integers; arena and racing ones
  doubles.

## 0.64.0 The Game Kit on ck-exec

Mirrors CrowdyJS 18.11.0. The kit's typed clients drive the ck-exec starter hubs, whose server
half is `ckx_sdk::kit` (ckx-sdk 0.10.0): the tier's compute toolchain must carry it (dev's
v1.12.0 does) and the app must run the starters (`kit->topology().deploy(plan)`, or the game's
own build of them). Nothing new in the Game API.

- **`makeKit` returns a `std::unique_ptr<GameKitClient>`.** The kit owns its connection and a
  timer, so it is neither copied nor moved: `auto kit = makeKit(game, appId, &connection);
  kit->social().partyCreate("raid");` (was `kit.social()`). `GameKitClient`'s constructor takes
  `exec` and `dispatcher` after its options; `makeKit` passes the client's.
- **The modules.** `world()` (`conditions()` and `nodes()` mirrored; `state`, `harvest`,
  `schedule` and `cancel` for developers), `matchmaking().queue(name)` (`join(MatchJoin)`, `leave`,
  `accept`, `decline`, `status`, `configure`, `place()` / `onPlace`, `watch` / `unwatch`,
  `onMatched`), `sessions().open(key)` (`watch`, `join`, `ready`, `startGame`, `act`, `configure`,
  `currentTurn`, `isMyTurn`, `state()` mirrored), `npcs().area(key)` / `areaAt(x, z)` (`mobs`,
  `npcs`, `pets`, `attack`, `talk`, `adopt`, `rename`, `summon`, `dismiss`, `release`, `myPets`),
  `topology()` (`pack`, `types`, `plan(select, overrides)` with its `problems`, `deploy`, all
  blocking; `kitManifestProblems`), `spectate().observe(SpectateOptions)` (a heartbeat of actor
  updates over the replication connection), `emotes()` (`send`, `parse`: client event 101 with
  `{ emote, targetUuid }`) and `shards()`. Every call answers a `KitReply` through `poll()`:
  `ok()` and `value()` (the hub's reply, its fields snake_case as the hub sends them), or
  `code()` for a hub's `kit:<code>:` refusal (`cooldown`, `not_your_turn`, ...), or the
  platform's `status`.
- **The runtime.** `kit->runtime()` (`KitRuntime`) is one `ExecConnection` for every module,
  opened on first use (as the player with an app token; `options.runtime.developer` connects as
  a developer). It paces what it sends to `callBudget` (100) a `budgetWindowMs` (10 s), holds as
  long as a `Busy` "rate limited" reply says, sends a call again when it did not run (`Busy`,
  `RateLimited`) or when it carries an action id and its outcome is unknown (`DeadlineExceeded`,
  `Unavailable`, `Moved`), at most `retries` (2) times, and refuses a 257th subscription with code
  `limit`. `KitCallOptions{.action = true}` sends a fresh `action_id`. Its waits run on one timer
  thread, posted to the dispatcher.
- **Mirrors.** `HubState` (a topic of snapshots), `CollectionMirror` (a topic of deltas, `list` /
  `member`), `PrivateState` (read with a caller-scoped call, again on a `changed` naming the
  player) and `WritableKitStore<T>`. A mirror takes a new snapshot on another epoch, a gap in a
  collection's `seq`, and a reconnect.
- **Realtime.** `crowdy/kit/realtime.hpp`: `decodeKitActorState` for the actors hubs show,
  `kKitEventTypes`, `parseKitServerEvent`. `crowdy/kit/wire.hpp` adds events 99 (encounter), 100
  (possession) and 101 (emote) with their parsers, `encodeEmoteBody` and `kEventAppFirst` (1000);
  its comments name `ckx_sdk::kit::wire` as the registry's source. Event 98's `kind` is `hold`,
  `shrink` or `closed`, as ck-exec sends it.
- **`ExecConnection`.** `call` and `callRaw` take a per-call `timeoutMs` (0 keeps
  `callTimeoutMs`); each reconnect wait is half its backoff plus up to as much again at random, so
  the players of a host that went away do not all dial at once; `pinGateway` is public, for a
  connection you build over your own `ExecDial`.
- **Parity.** The gate scans CrowdyJS's `src/kit/modules/` too. `tools/parity/fixtures/kit-protocol.json`
  is ck-exec's golden record of the starters (copied by `parity:repin` from CrowdyJS, which copies
  it from ck-exec); `kit_runtime_test` replays it through a gateway that answers only the next
  recorded step, and `tests/parity/kit-protocol-fixture.test.mjs` refuses a copy that is not the
  pin's.

## 0.63.0 Bans, the access-ended close, and the block and ban refusals

Mirrors CrowdyJS 18.10.0: suspending or blocking a player cuts every access path in scope.
Additive. **The bans need the ck-api release after v2.43.1** (cks-game-api #514): an older Game
API refuses the four mutations. Nothing else selects a new field.

- **Channel and team bans.** `channels().ban(groupId, userId, reason)` / `unban(groupId, userId)`
  and `teams().ban` / `unban`, each with an `Async` twin (`banAsync(groupId, userId, reason, cb)`;
  an empty `reason` sends none). A ban turns the user's membership (or a new one, for someone not
  yet in it) into `banned` and drops its roles, and for a channel the replication server stops
  routing it to and from them. Joining, requesting to join and being added are then refused with
  `GROUP_MEMBER_BANNED` until `unban`; leaving or being removed does not lift it. `ban` returns
  the banned membership, `unban` `true` when there was a ban. Requires the group's
  `manage_members` permission (app admins bypass); never the owner, never yourself. `reason` is
  at most 500 characters, for the group's managers, and is not shown to the banned user.
- **The access-ended close.** A ck-exec 0.16 host closes a session with `kExecCloseAccessEnded`
  (4403, reason `access ended: <why>`) when the player's access ends: a suspension, a revoke, an
  expired grant, a sign-out or an account block. `ExecConnection` treats it as final: it neither
  asks the Game API for another host nor reconnects, calls in flight fail `Denied` with the
  reason (and `lastFailure()` says the same), later calls fail `Unavailable`, `connect` answers
  `Errc::Closed`, and each `onAccessEnded(listener)` hears the reason once, through the
  dispatcher. Tell the player, and call `exec().connect` again only once they hold access again:
  it mints a fresh connect token, while one minted before the cut is refused (HTTP 401, `Denied`)
  for 90 seconds, so do not reuse a saved token with `ExecConnection::open`. Against an older
  host nothing changes.
- **`ACCOUNT_BLOCKED` and `GROUP_MEMBER_BANNED`.** A platform operator's block refuses every
  sign-in and request of the account: `graphql::accountBlockedOf(errors)` returns it, with
  `blockedUntil` (ISO-8601, also on `GraphQLErrorDetail`) for a timed block and empty while it
  lasts until lifted. Retrying does not help; sign out and tell the player.
  `graphql::groupMemberBannedOf(errors)` is true for a channel's or team's ban. The codes are
  `kAccountBlockedCode` and `kGroupMemberBannedCode`.
- The account-block fields (`blockAccount`, `unblockAccount`, `accountBlock`) are super-admin
  only and not wrapped.

Nothing CrowdyPy binds changed.

## 0.62.0 The input log says what it lost, and when to retry; requests can be cancelled

Mirrors CrowdyJS 18.9.0. **Needs the ck-api release after v2.40.2**: every sessions read selects
`InputLogSession.missingRecords`, which an older Game API refuses. One source change: a `switch`
over `graphql::GraphQLErrorKind` or `crowdy::Errc` needs the new `Cancelled` case.

- **`missingRecords`** on every recorded session: inputs the replication server accepted that
  never reached the log (an overloaded server or a broker outage). 0 when the recording is
  complete as far as it is known; null on one recorded before the count existed. A lost end of
  the recording cannot be counted: that session closes as `unrecorded`. Recording is
  best-effort, and this is how a gap shows.
- **End reasons.** `endReason` may also be `logging_off` (replay logging was turned off during the
  session), `shutdown` (the replication server recording it stopped; the client reconnects to
  another, where the same session continues and its end is replaced), `paused` (recording paused
  while the app's logging setting could not be confirmed; a later record reopens the session)
  and `unrecorded` (no end was recorded; closed an hour after its last input).
- **Reads say when to retry.** `messages()` answers `INPUT_LOG_TEMPORARILY_UNAVAILABLE` when the
  log cannot be read right now, and `INPUT_LOG_RATE_LIMITED` when a read waited out its
  few-second deadline behind earlier ones (one per user, two per app and per org at a time).
  `graphql::inputLogReadRetryable(errors)` is true for those two unless the server sent
  `retryable: false`: retry with the same cursor after a short back-off, a bounded number of
  times (the `InputLogAPI` comment has the loop). A malformed cursor, or one from another
  session, is `BAD_USER_INPUT`.
- **Cancelling a request.** `graphql::CancelToken` (`crowdy/graphql/cancel.hpp`) is CrowdyJS's
  `signal`. `inputLog().sessions` / `messages` and their `Async` twins have overloads taking one;
  `GraphQLClient::request` / `requestOutcome` / `requestAsync` take it through
  `graphql::RequestOptions{cancel}`. `cancel()` from any thread: a token cancelled before the call
  sends nothing, and a request cancelled in flight is reported cancelled even if its response
  arrived. The blocking calls throw `CrowdyCancelledError` (code `CANCELLED`); the async ones
  deliver `GraphQLErrorKind::Cancelled` with `Errc::Cancelled`. The token runs beside the
  client's timeout and never replaces it. The libcurl transport ends the transfer within about a
  second, which closes the request on the server and frees the read's share; an injected engine
  transport sees the token on `HttpRequest::cancel` and may honor it the same way, or ignore it
  and let the request finish or time out.
- **`INPUT_LOG_FUNDS_NEEDED`.** `admin().apps().update(appId, {replayLoggingEnabled: true})` needs a
  spendable balance covering the projected cost of keeping one retention period of the app's
  recent traffic. `graphql::inputLogFundsNeededOf(errors)` returns the refusal's
  `requiredMicrousd` and `spendableMicrousd` (also on `GraphQLErrorDetail`). Recordings already
  kept go on billing after logging is turned off, until they age out.

CrowdyPy re-vendors at its next release; its own GraphQL client is Python's, so the cancel token
is CrowdyPy's task cancellation there.

## 0.61.0 Builds report their SDK version

Mirrors CrowdyJS 18.8.0. Additive, with one floor: the build documents select
`ExecBuild.sdkVersion`, so `exec().build`, `buildStatus`, `waitForBuild`, `modBuild`,
`modClientBuild` and `modBuildStatus` need ck-api v2.40.2 or later (an older API refuses the
selection).

- **`sdkVersion`** in every build's JSON: the version of `ckx-sdk` the platform compiled the build
  against (`crowdy-client-sdk` for a CLIENT half), from the toolchain of the API instance that ran
  it. The platform points a crate at its own SDK copy whatever version the crate names, so this
  says what your code was checked against. Null until the build starts. The build log's first
  line names the same toolchain.

## 0.60.0 Voice helpers, opcode 140 and voxel edits in WorldSession, wide voxels

Mirrors CrowdyJS 18.7.0. Channel audio and the voxel echo need Buddy v0.37.0, and the token
mutations select `runtimeGate`, so this needs the ck-api release after v2.39.0 (an older one
refuses the selection). Signatures change (`ChunkStore::voxelTypeAt`, `ChunkStore::setVoxel`'s
refusal, `ChunkStore::ingest` returns `bool`), so rebuild; CrowdyPy re-vendors and can bind the new
`WorldSessionConfig` callbacks and `ChunkData::overlay`.

- **Voice helpers** (`crowdy/media/voice_frames.hpp`, header-only): an optional convention for
  what an audio payload carries. A 10-byte header, little-endian, goes in front of each codec
  frame: version 1, codec (`VoiceCodec`: 0 raw, 1 Opus 48 kHz mono, 2 G.711 µ-law 8 kHz), `u16`
  seq, `u32` timestamp in codec samples (milliseconds for raw), the frame's duration in ms, and
  `VoiceFlag::kSpurtStart` / `kSpurtEnd`. `encodeVoiceHeader` / `encodeVoicePacket` write it
  (an oversized frame gives an empty vector); `decodeVoicePacket` returns nullopt for a packet
  shorter than 10 bytes or of another version. `VoicePacketizer` numbers one sender's frames
  across the seq and timestamp wraps and sets the flags (`packetize(frame, last)`, `skip()` for
  silence). `VoiceJitterBuffer` takes `push(key, packet, nowMs)` per sender key and returns the
  due `VoicePlayout`s from `pull(key, nowMs)` / `poll(nowMs)`: in seq order, `targetDelayMs` (60)
  after a talk spurt's first packet, `gap` for each frame that never came, late packets dropped,
  at most `maxFrames` (64) a sender, starting over on a talk spurt or `resetAfterMs` (200) of
  silence. Out-of-range options are clamped (CrowdyJS throws `RangeError` for them). Both SDKs
  replay CrowdyJS's `test/unit/fixtures/voice-frames.json` (copied to
  `tools/parity/fixtures/voice-frames.json`). Positioning a voice stays the game's.
- **Opus, optional.** `-DCROWDY_WITH_OPUS=ON` (default OFF) builds `crowdy/media/opus.hpp` as the
  target `crowdy_opus` (linked by `CrowdyCPP::crowdy` in such a build): `OpusVoiceEncoder`
  (48 kHz mono 16-bit PCM; 10/20/40/60 ms frames; bitrate; packet loss for in-band FEC) and
  `OpusVoiceDecoder` (`decode`, `conceal` for a gap). libopus is found through its CMake
  package, pkg-config or a plain search, at build time and again by the installed config.
  Without the option nothing changes, and the header declares only `kOpusAvailable = false`.
- **`WorldSessionConfig::onVoxel`** is called for every inbound voxel update after `chunks()` has
  merged it, with the notification (sender, chunk) and the `wire::VoxelPayloadView` (position,
  type, state): the patch the Minecraft mod carried, upstreamed. A wrapper that applied that
  patch drops it.
- **`WorldSessionConfig::onGenericSpatial`** forwards GENERIC_SPATIAL_1 (140). `Connection` always
  had `Handlers::genericSpatial`, but `WorldSession` owns the handlers and never set it, so a
  session user saw none. CrowdyJS receives 140 on its binary relay only.
- **`ChunkStore` keeps wide voxel types and other addresses.** Positions and types are the app's
  signed 16-bit values, which the platform does not check. An edit the one-byte 16³ grid cannot
  hold (a type outside 0-255, a position outside 0-15) — a realtime update, a hydrated
  `voxelStates` entry, or a `setVoxel` — is kept whole in `ChunkData::overlay` (`OverlayVoxel`:
  `x`, `y`, `z` and its `VoxelState`; keyed by `voxelKey(x, y, z)`), and the grid holds 0 under
  an in-grid one. What changes:
  - `voxelTypeAt` returns `std::int16_t` (was `std::uint8_t`) and reads the overlay first;
    `voxelStateAt` returns the overlay's state too.
  - A realtime update outside 0-15 is no longer written into `ChunkData::voxels` at its aliased
    index — `(16, 0, 0)` overwrote `(0, 1, 0)`, and one far enough out wrote past the end of the
    array — and a type outside 0-255 is no longer stored truncated (300 read as 44).
  - A stored `voxelStates` entry outside 0-15 is kept in the overlay instead of ignored.
  - `setVoxel` keeps a position outside 0-15 in the overlay and sends it, where it used to return
    `InvalidArgument`; only a position outside 16 bits is refused now.

  The store is a 16×16×16 helper; a game with other addressing reads `onVoxel` and
  `StoredChunk::voxelStates`.
- **Channel audio** (Buddy v0.37.0). `Connection::sendChannelAudio(channelId, uuid, payload)` sends
  opcode 35 (opcode 17's layout and signing; `wire::encodeChannelAudio`, both through
  `wire::encodeChannelRequest`), at most 1,024 payload bytes; without the channel's `send_voice`
  and the app's `use_voice_chat` the server answers `UNAUTHORIZED` (7). No echo to the sender.
  Opcode 36, standalone or bundled, parses like 18 (`parseChannelNotification` takes either) into
  `Handlers::channelAudio`, and `WorldSessionConfig::onChannelAudio` forwards it (the channel inbox
  does not get it). `grids().createChannel` takes `membersCanSpeak`; `channels().create`'s input
  passes it through. See the README's voice section.
- **`wire::ErrorCode::AppPaused` (33)**: the replication server refuses a paused app's sends.
- **Voxel state at most 1,024 bytes** (`wire::voxel::kMaxStateSize`): `Connection::sendVoxelUpdate`
  and `ChunkStore::setVoxel` return `InvalidArgument` above it (positions and types were already
  `std::int16_t`); the server answers `INVALID_REQUEST` (15).
- **The echo of your own voxel edit.** Buddy v0.37.0 delivers every accepted edit back to its
  sender. `ChunkStore::setVoxel` records each send (uuid, sequence, voxel) for
  `kPendingEditTtlMs` (10 s, clock in `Options::now`) and `ingest()` skips its echo, so a local
  edit fires `onChunkChanged` once; the echo is applied only when another client's edit of the
  voxel arrived in between and no newer local edit is pending. `ingest()` returns whether it
  changed the cache. `onVoxel` sees the echoes too: compare uuid and sequence with your send's.
- **Pause and access refusals.** `domains::AppRuntimeGate` / `isAppPaused(gate)` and
  `AppTokenResponse::runtimeGate` (mint, exchange and refresh select it; a paused app still
  mints). `GraphQLErrorDetail` reads `ownedByCaller`, `suspendedUntil` and `reason`;
  `graphql::actorExistsOf`, `accessRefusalOf`, `appPausedOf` and the `k*Code` constants.
- **New API wraps** (each with its `Async` twin): `users().playerProfile(userId)` and
  `playerProfiles(userIds)` (at most `kPlayerProfilesMax`, 100; more is `INVALID_ARGUMENT`);
  `admin().appAccess().suspend(appId, userId, until, idempotencyKey)`, `unsuspend`,
  `resyncTierGridPermissions` (`manage_access_tiers`), `suspendedUntil` on every access record;
  `exec().restartType(appId, nodeType)` (`manage_compute`) and the new `status` fields
  (`budgetPauseReason`, `maxInstances`, `maxReservedMb`, `instanceLimit`, `instances`,
  `reservedMb`); `claimOwnerKeys` on `apps().get` / `update`; `voxelStatesTruncated` on chunk
  reads; `runtimeGate` and `wildernessWritesOpen` on `gameClientBootstrap`.

Parity: `tools/parity/parity.mjs` classifies CrowdyJS 18.7.0's `media/voice-frames.ts` as a native
equivalent (every export mapped to `voice_frames.hpp`) and pins the behaviour changes above
(`chunk-store-voxel-overlay`, `world-session-voxel-hook`, `world-session-generic-spatial`,
`generic-spatial-relay-only`, `world-session-channel-audio`, `chunk-store-self-echo`,
`voxel-edit-limits`, `udp-error-app-paused`, `grid-host-call-voxel-bounds`) and classifies
`Mutation.sendChannelAudio` as native (`Connection::sendChannelAudio`). `parity:repin` copies the voice
fixture with the exec gateway cases. They need the pin moved to the CrowdyJS 18.7.0 commit.

## 0.59.0 The input log

Pinned to CrowdyJS 18.6.0 (`ca9fbb5`, which was not the commit 18.6.0 was released from:
`dev/v18.6.0` is `7662d0b0`, and CI now refuses a pin that is not a tagged release); needs ck-api
v2.39.0 or later, because every app read selects `replayLoggingEnabled`. Additive: nothing existing
changes shape, and CrowdyPy needs nothing beyond re-vendoring. The schema snapshot also carries
ck-api's dev/test staff-only gate; as in CrowdyJS, nothing wraps it (its operator fields are
platform-only).

- `client.inputLog().sessions(appId, first = 50, after = {}, filter = {})` lists an app's recorded
  sessions, newest first, as an `InputLogSessionConnection` (`edges[].node`, `pageInfo`,
  `totalCount`). A session is one game token's inputs; `filter` takes `userId`, `from`, `to` and
  `messageType`. Another user's sessions need `manage_apps` (`FORBIDDEN` otherwise).
- `client.inputLog().messages(appId, gameTokenId, first = 50, after = {}, filter = {})` reads one
  session's inputs, oldest first. `body` is the client message in standard base64, without its
  authentication tail (`crowdy::core::base64Decode` gives the bytes); `sizeBytes` is what stored
  input logs are billed on; spatial inputs carry
  their chunk and actor, channel inputs their channel. **Keep paging while `pageInfo.hasNextPage`
  is true**: a page can be short, or empty, when it reached the server's time or scan limit.
  Another user's session answers `NOT_FOUND` without `manage_apps`.
- Both are game plane (the app-scoped client), and both answer `INPUT_LOG_UNAVAILABLE` on a
  deployment without input logging; `messages` also answers it, retryable with the same cursor,
  when the log cannot be read right now. Inputs are kept for the published retention.
- Every app read selects `replayLoggingEnabled`. Turning it on with `admin().apps().update` is
  refused with `INPUT_LOG_FUNDS_NEEDED` unless the org's wallet has a spendable balance or the org
  is exempt from billing.

`schema.gql` is the game API branch's SDL with the input log; resync from docs.dev's SDL once
cks-docs publishes it.

## 0.58.0 Channel messages limited by distance

Pinned to CrowdyJS 18.5.0 (`ae249cb`); needs Buddy v0.35.0 on the server side. Additive: nothing
existing changes shape, and CrowdyPy needs nothing beyond re-vendoring.

- `Connection::sendRangedChannelMessage(channelId, uuid, payload, origin, maxDistance)` publishes to
  a channel like `sendChannelMessage`, but only members near `origin` receive it: a member gets it
  when one of its live actors is in this connection's app within `maxDistance` chunks of `origin`,
  measured as the straight-line distance between chunk coordinates, boundary included. A member
  with no live actor does not receive it. `maxDistance` runs from 0 (the origin chunk only) to
  `wire::channel_ranged::kMaxDistance` (2147483647); above it the call returns `InvalidArgument`
  before anything is sent. It is not the 0-8 Chebyshev ring count spatial sends take.
- Members receive the ordinary `ChannelNotification` through `Handlers::channelMessage`, so a
  receiver needs no change. A refusal (no send right: `UNAUTHORIZED`) arrives as a `GenericError`
  for the returned sequence; an older Buddy drops opcode 32 silently.
- `wire::encodeRangedChannelMessage` / `RangedChannelMessageParams` / `wire::channel_ranged` are the
  codec (`MessageType::ChannelMessageRangedRequest = 32`).

`schema.gql` is the game API branch's SDL with `sendRangedChannelMessage` (it also carries `dev`'s
rate-card bands); resync from docs.dev's SDL once cks-docs publishes it.

## 0.57.0 The terms and age gate

Pinned to CrowdyJS 18.4.0 (`4e7e595`); needs ck-api `v2.35.0` (cks-game-api #437) for the two new
calls. Additive: nothing existing changes shape, and CrowdyPy needs nothing beyond re-vendoring.

- Since `v2.35.0` no gameplay token is issued — `portal().mintAppToken`, the portal authorization
  code, `portal().refresh` — until the player has agreed to the current required legal documents (Game
  Terms, API Terms, SDK Developer Terms, Free Tier and Billing Basis, Overworld Privacy Policy) and
  attested that they are at least 18, or the age of majority where they live if that is higher.
  The refusal's GraphQL error code is `LEGAL_ACCEPTANCE_REQUIRED`.
- A native game shows its own two checkboxes, linking each document, then calls
  `auth().recordPlayerConsents(true, true)` (or `recordPlayerConsentsAsync`) with the session
  token. `auth().playerLegalAcceptance()` says whether that is still needed. Call it only for a
  player who ticked both boxes: it records their agreement.
- A refresh refused this way cannot succeed on retry: the player never stored the terms, or a
  document has a new version. Ask again, record them, and mint again.
- `auth().registerUser(email, password, gamertag, acceptLegal, attestAgeOfMajority)` sends both
  fields. A request with a browser origin must send both `true`; a native one may use the
  three-argument overload and record them later.

`schema.gql` is docs.dev's SDL after cks-docs `dev/v0.2.90` (the gate's fields only).

## 0.56.0 Chunk loads apply recorded voxel edits

Still pinned to CrowdyJS 18.1.0 (`806b141`); needs ck-api `dev/v2.33.0` (cks-game-api #445) for
the edits to arrive. Additive for callers; breaking only for an `IChunkSource` that should report
states and does not. (OI-2026-10-02-006)

- Every voxel write but a chunk write-back (`updateChunk`) lands only in the chunk's edit log: a
  hub's or mod's `world.set_voxels`, `updateVoxel`, and realtime voxel updates. Since #445,
  `getChunk` and `getChunksByDistance` return each recorded edit as a `voxelStates` entry
  (`getChunksByDistance` only when `voxelStates` is selected) with its type, over a stored
  `voxels` that holds none of them. `ChunkStore::ensureAround` read `voxels` alone, so a block a
  hub placed was gone after a reload.
- `GetChunksByDistance` selects `voxelStates` (as `GetChunk` does), so `chunks().byDistance` and
  `ensureAround` get them in the same round trip. `ensureAround` puts each entry over the grid:
  its `voxelType` at the voxel's index, its state into `voxelStates` (an entry without a state
  clears the cached one), an entry outside 0-15 ignored. A chunk stored with `voxels: null`
  starts from zeros, as before.
- `IChunkSource::chunksAround` reports them in the new `StoredChunk::voxelStates`
  (`StoredVoxelState{x, y, z, voxelType, state}`). A source that leaves them empty keeps the old
  behaviour, cached states included, and loses every edit the grid lacks. A binding that
  supplies its own source should select `voxelStates` and fill them: CrowdyPy's, at its next
  re-vendor.
- A chunk the server has never stored is returned by neither read, even when its edit log has
  entries (a mod writing into an empty chunk).

## 0.55.0 Parity with CrowdyJS 18.1.0 (open grids; where a connect token may go)

Pinned to CrowdyJS 18.1.0 (`806b141`). `schema.gql` is cks-game-api `dev`'s after #436
(`dev/v2.31.0`; `scripts/schema-sync.mjs --game <that schema.gql>`, then
`node scripts/codegen.mjs`). Breaking only for a connection that dialed a gateway the new check
refuses, and for code that reads the `connect` callback's `Errc` (below).

- `gameApps().setOpenPermissions({appId, gridId, permissionKeys})` and
  `openPermissions(appId, gridId)` (with `…Async` twins; also `admin().grids()`) wrap
  `setGridOpenPermissions` / `gridOpenPermissions` (`manage_apps`). The first replaces the keys a
  grid grants every player with active access to the app, within its limits, and players who
  gain access later get them too; an empty `permissionKeys` closes it. Since #436 the most
  specific grid covering a chunk decides who may build there, so a zone nested in the world grid
  that everyone may build in must grant `update_voxel_data` itself. `BAD_REQUEST` refuses the
  app's world grid, the four player-code keys, an inactive key and a 33rd open grid in one app.
  (OI-2026-09-30-007)
- `exec().connect`, `connectAsync`, `connectAsDeveloper` and `connectAsDeveloperAsync` send the
  connect token only to a gateway that `execGatewayRefusal(gameApiUrl, gatewayUrl)` passes:
  `ws:` or `wss:`, `wss:` whenever the Game API is `https:`, no credentials in the URL, on the
  estate of the Game API (the client's `endpoint()` at each dial) or of `kDefaultHttpOrigin`,
  as `graphql::isSameEstate` bounds a move, and two IP literals only when equal. A loopback Game
  API may name a loopback gateway (ck-exec's local cluster). Any other gateway is never dialed:
  calls waiting fail `Unavailable` ("refusing the gateway …"), the `connect` callback gets
  `Errc::NotConnected`, and a reconnect asks the Game API again. `ExecConnection::open` still
  dials what it is given. The cases are `tools/parity/fixtures/exec-gateway-cases.json`, a copy
  of CrowdyJS's, and `tests/parity/exec-gateway-fixture.test.mjs` holds the copy to the pinned
  commit's. (OI-2026-09-30-010)
- A gateway that refuses the connect token is `Denied` again. Since ck-exec 0.10.0 a gateway
  answers the upgrade `HTTP 401` with the reason as its body, before any WebSocket exists, which
  this SDK reported as `Unavailable`. `graphql::WebSocketError` gained `httpStatus` and
  `httpBody`: an injected transport sets both; the curl transport sets the status only, since
  libcurl ends a refused upgrade at its headers. A `401` is `Denied` with the message `the
  gateway refused the connection (HTTP 401: <reason>)` (no `: <reason>` without a body), and
  the first connection's `connect` callback gets `Errc::Rejected` where it got
  `Errc::NotConnected`. A `429` (a player past 16 sessions to one app through a gateway, or a
  gateway past its total) is `Unavailable` with its reason. A gateway before 0.10.0 closed with
  4401, which stays `Denied`; the calls queued on a first connection that never opened now fail
  with the attempt's status (they were always `Unavailable`). (OI-2026-09-29-002)
- `ExecConnection::lastFailure()`: why the last attempt to connect failed, or the open
  connection was lost (`ExecReply`: status and reason); nullopt again once a connection opens.
- Also in this release, merged on `dev` after 0.54.0 (#134): `ChunkStore::pruneBeyond` no longer
  names a local `far`, which `<windows.h>` defines as nothing, so a Windows consumer that
  includes `<windows.h>` before `chunk_store.hpp` compiles again; `windows_macros_test` compiles
  the session and replication headers after `far` and `near` are defined.

## 0.54.0 Seams for wrapping the native core (no wire or parity change)

Additive. Pinned to CrowdyJS 18.0.4, as 0.53.0. These are the hooks a language binding needs
to run the replication core and the session stores without a `CrowdyClient`: CrowdyPy (the
Python SDK) binds this release.

- `Config::onEventsReady`: called when notifications are waiting for `poll()`, at most once
  between two `poll()` calls, from the thread that queued the first of them (the net thread, or
  the `pump()` caller), and again from `poll()` when a `maxEvents` bound left events queued. An
  event loop writes to a wake descriptor there and sleeps until there is something to dispatch,
  instead of polling on a timer. It must not block, throw, or call back into the connection.
- `IChunkSource`: where a `ChunkStore` hydrates from (`chunksAround`) and writes back to
  (`writeChunk`, whose `GraphQLOutcome` is classified exactly as a `ChunksAPI` write is). New
  constructor `ChunkStore(Connection&, IChunkSource*, appId, Options)`; the `ChunksAPI*`
  constructor is unchanged and now builds an adapter over the same interface. A literal
  `nullptr` still means "no durable store".
- `IHostElection` and `WorldSessionServices{chunks, host}`: a `WorldSession` built over
  injected services instead of a `CrowdyClient` (new constructor). The `CrowdyClient*`
  constructor is unchanged and builds adapters over both interfaces; the host heartbeat
  behaves as before (best-effort; a failed beat keeps the cached host).
- `WorldSessionConfig::onText`: proximity text, which the session has no store for, is
  forwarded to the game like `onAudio` / `onVideo`. It used to be dropped once a session owned
  the connection's handlers.

## 0.53.0 Parity with CrowdyJS 18.0.4 (chunk write-backs the server refuses)

Breaking for callers of `ChunkStore::flush()`, whose return type changed. Pinned to CrowdyJS
18.0.4. `schema.gql` is cks-game-api `dev`'s after #434 (`dev/v2.30.0`): it adds
`App.wildernessWritesOpen` and `UpdateAppInput.wildernessWritesOpen`.

- `ChunkStore` no longer retries a write-back forever. 0.52.0 caught every failure and left the
  chunk dirty, and because `tick()` always tried the first dirty chunk, one chunk the server
  refused (a claimed plot, a safe zone, a closed wilderness) or one that kept failing stopped
  every other chunk from being written back. Now:
  - a refusal the server will not change is sent once and dropped: `extensions.code`
    FORBIDDEN, SCOPE_MISSING, NOT_ALLOWED, BAD_REQUEST, BAD_USER_INPUT, INVALID_REQUEST,
    GRAPHQL_VALIDATION_FAILED or NOT_FOUND, `extensions.retryable: false`, or HTTP / an
    `extensions.httpStatus` of 400, 403, 404, 413 or 422;
  - any other failure (PLATFORM_BUSY, UNAUTHENTICATED, network, a timeout, a 5xx) is tried
    again after 0.7, 1.4, 2.8 and 5.6 s (`Options::writeBackAttempts` 5,
    `writeBackBackoffMs` 700) and then dropped;
  - a chunk waiting out its backoff does not hold up the others: `tick()` persists the first
    dirty chunk that is due.

  A dropped chunk keeps its local voxels and is no longer dirty; the store does not undo the
  edit. `onWriteBackFailed(cb)` reports each drop as a `ChunkWriteBackFailure{coord, reason
  (ChunkWriteBackDrop::Refused | Exhausted), attempts, error}`, where `error` is the last
  attempt's `graphql::GraphQLOutcome` (its `kind`, `httpStatus` and GraphQL errors). Undo or flag
  the edit there.
- `ChunkStore::flush()` returns a `ChunkFlushResult{persisted, dropped}` instead of a count:
  `persisted` is the old count and `dropped` the write-backs it gave up on. It waits out the
  backoff of a chunk whose failure can clear (`Options::sleep` replaces the wait, for tests).
  Replace `flush() >= n` with `flush().persisted >= n`.
- `pruneBeyond` gives a dirty chunk one attempt, as before, and now evicts it when that attempt
  is refused (reporting it) instead of keeping it dirty forever; one whose failure can clear
  still stays for the next tick.
- `GraphQLClient::requestOutcome(document, variables, operationName)` is the blocking twin of
  `requestAsync`: it returns the `GraphQLOutcome` instead of throwing, in both builds, so a
  no-exceptions build can tell a refusal from a network failure too.
  `ChunksAPI::updateOutcome(input)` is `update` through it.
- `GraphQLErrorDetail::httpStatus` carries `extensions.httpStatus` when the server sends it.
- `App`, `AppBySlug`, `AppsForOrg`, `MyApps`, `CreateApp` and `UpdateApp` select
  `wildernessWritesOpen`: whether players may write the app's wilderness (chunks only the app's
  world grid covers). An org-admin closes it with `admin().apps().update(appId,
  {wildernessWritesOpen: false})` (manage_apps); every replica refuses those writes within
  15 seconds.

## 0.52.0 Parity with CrowdyJS 18.0.3 (the P3 W5 client security review)

Not breaking. Pinned to CrowdyJS 18.0.3. `schema.gql` is cks-game-api `dev`'s after #431
(`scripts/schema-sync.mjs --game <that schema.gql>`, then `node scripts/codegen.mjs`): it adds
the two revoke mutations.

- `exec().revokeClientModConsent(appId, modId)` takes back the player's consent to one CLIENT
  half, whatever hash they consented to (`true` when they had); while they trust its author on
  its grid it is still served to them. `exec().revokeAuthorTrust(appId, gridId, authorId)` stops
  trusting an author on a grid and takes back the consent to each of their CLIENT halves there.
  Both have `…Async` twins and need ck-api `dev/v2.28.0` (OI-2026-09-28-001). A native engine
  that runs CLIENT halves offers the player both beside each running half, and stops the half
  itself: CrowdyJS's `ExecClientHalves.revoke` / `forgetAuthor` are the browser's runner.
- `ExecConnection` percent-encodes the connect token in the gateway URL
  (`/v1/connect?token=…`), as CrowdyJS's `encodeURIComponent` does. Tokens today are base64url
  JWS, which needed no escaping; a token with `+`, `/`, `=` or `&` would have been mangled.
- `modClientArtifactBytes` already refused a capability summary whose `hostFunctions` are not
  all strings; CrowdyJS refuses it now too.
- CrowdyJS 18.0.2 holds a CLIENT half to rules of its own on the page: `grid_permission_check`
  answers only for `write_server_code`, `run_server_code`, `write_client_code` and
  `run_client_code` and refuses any other key; a half's `emit_spatial` / `emit_channel` go out
  as `clientHalfActorUuid(gridId, name)` (the first 16 bytes of SHA-256 over
  `crowdy/client-half-actor/v1`, NUL, the grid id, NUL and the uuid the half named, as 32 hex
  characters), never the uuid the half named; `voxel_set` takes voxels 0-15 of type 0-255; a
  call naming its chunk a second way (`chunk`, `chunk_x`, …) is refused; and the glue caps the
  host-call requests (257 KiB), state blobs (1 MiB) and invoke replies (256 KiB) it copies out
  of a module. This SDK runs no CLIENT half; a native engine that does answers its sandbox's host
  calls itself, and should apply the same rules.

## 0.51.0 The SDK is for normal clients

Breaking. The SDK serves players, developers and org-admins and is designed for the production
environment (operator decision, 2026-09-28). It carries org-admin features but nothing only a
super-admin or a platform operator can call; platform tooling and test helpers call those fields
directly. Pinned to CrowdyJS 18.0.1, which made the same cut. `schema.gql` is unchanged: every
field below is still in the API, and the replacement for each removed wrapper is **call the API
directly from your own tooling** (`graphqlClient().request(...)` with your own document, or any
GraphQL client) with a super-admin or operator session.

| 0.50 | Game API root field (guard) | 0.51 |
|---|---|---|
| `client.operator_()` (`domains/operator.hpp`, `OperatorAPI`): `creditOrgWallet` / `creditOrgWalletAsync` | `creditOrgWallet` (`@RequiresOperator`) | Your own tooling |
| `users().paginated`, `listConnection` | `usersPaginated`, `usersConnection` (`@RequiresSuperAdmin`) | Your own tooling |
| `users().setSuperAdmin`, `setOperator`, `setEarlyAccessOverride`, `updateType`, `forceLogout` | `setSuperAdmin`, `setOperator`, `setEarlyAccessOverride`, `updateUserType`, `forceLogoutUser` (`@RequiresSuperAdmin`) | Your own tooling. `users().me`, `get`, `updateState`, `updateGamertag`, `deleteMyAccount` stay |
| `admin().organizations().setStatus` | `setOrgStatus` (`@RequiresSuperAdmin`) | Your own tooling |
| `admin().apps().setVisibility` | `setAppVisibility` (`@RequiresSuperAdmin`, the platform-wide override) | An org-admin changes their own app's visibility with `admin().apps().update(appId, {visibility})` (`manage_apps`) |
| `admin().payments().checkouts`, `checkoutsConnection`, `paymentEvents`, `paymentEventsConnection` | `checkouts`, `checkoutsConnection`, `paymentEvents`, `paymentEventsConnection` (`@RequiresSuperAdmin`) | Your own checkouts: `myCheckouts` / `myCheckoutsConnection` (stay). Platform-wide: your own tooling |
| `crowdyStudioAgent().platformPolicy`, `setPlatformPolicy`, `setOperatorAppKill` | `cpCrowdyStudioAgentPlatformPolicy`, `cpSetCrowdyStudioAgentPlatformPolicy`, `cpSetCrowdyStudioAgentAppKill` (`@RequiresOperator`) | Your own tooling. `policy`, `effectivePolicy`, `usage`, `setPolicy`, provider consent and model usage stay |
| `gen::crowdyStudioAgent::kCpCrowdyStudioAgentCatalogDocument` (no wrapper) | `cpCrowdyStudioAgentCatalog` (`@RequiresOperator`) | Your own tooling |

Every `…Async` twin went with its method. The generated documents for these fields
(`gen::users::kUsersPaginatedDocument`, `gen::controlPlane`, and so on) are gone too.

`admin().quotas().set` / `setAsync` now refuse a rule that names neither an `appId` nor an
`orgId` before any request. That is a platform-global quota, which only a super-admin can set.
Blocking, the refusal is a `graphql::CrowdyError` with code `INVALID_ARGUMENT` (an empty result
in a `CROWDY_NO_EXCEPTIONS` build). Async, it is an outcome with status `Errc::InvalidArgument`,
kind `Protocol` and the reason in `errorMessage`. Scope the rule to an app or an org
(`tierId` may narrow either). `remove(quotaId)` is unchanged.

`tests/parity/sdk-audience.test.mjs` keeps it this way: CI fails when an SDK document selects a
root field that only a super-admin or an operator can call.

## 0.50.0 The legacy engines are gone

Breaking. Pinned to CrowdyJS 18.0.0 and to the Game API after its legacy deletion (ck-api
`v2.27.0`, on dev): `schema.gql` no longer has the legacy engines' fields, so neither does this
SDK.

ck-exec (`client.exec()`) replaced the game model and its automations, Studio compute, player
compute (both targets) and the player model. Their surface is removed:

| 0.49 | 0.50 |
|---|---|
| `client.gameModel()` (`domains/game_model.hpp`): containers, functions, sessions, automations, timers, the container and player-count feeds | ck-exec hubs: state lives in a hub, calls are `ExecConnection::call`, pushes are `subscribe` |
| `client.compute()` (`domains/compute.hpp`): compute modules, templates, runs | `exec().build` / `deploy` / `logs` / `versions` |
| `client.playerModel()` (`domains/player_model.hpp`) | A mod's own state (`exec().mod*`) |
| `client.playerCompute()` (`domains/player_compute.hpp`), SERVER target: `invoke`, `runs`, `logs`, `setEnabled`, `setRequires` | A mod: `modBuild`, `modDeploy`, `modSetEnabled`, `modLogs`, and a call on `connect(appId, {execModType(name), gridId})` |
| `client.playerCompute()`, CLIENT target: `deploy`, `versions`, `artifact` / `artifactBytes`, `usage`, `setSwitch`, `switches`, `myModules`, `remove` | A mod's CLIENT half: `exec().modClientBuild`, `modClientDeploy`, `modClientDelete`, `modClientArtifactBytes` (checked against its digest), the kill ladder `modSetSwitch` |
| `domains::ClientArtifactBytes`, `decodeClientArtifactBytes` | `domains::ExecModClientArtifactBytes` |
| `marketplace()` player-code listings, versions, acquisitions, installs, grid client mods, trust and consent, `clientArtifact` / `clientArtifactBytes` | The mod marketplace (`exec().modPublish`, `modListings`, `modUnpublish`, `modInstall`) and CLIENT halves (`gridClientMods`, `consentClientMod`, `trustAuthor`). The grid claims and the studio moderation methods stay |
| `playerWallet().policies`, `setPolicy`, `deletePolicy` (player WASM policies) | None: a mod's compute is billed to its owner's wallet; `setSpendCap` bounds it |
| `operator_().computePlatformCeilings` / `setComputePlatformCeilings` | None: ck-exec's limits are the manifest's, within platform bounds. `creditOrgWallet` stays |
| `crowdyStudio().createProjectFromModules` | Create a project and start its SERVER target from `exec().modStarter` |
| Tier features on the game model | `admin().appAccess()`: `defineFeature`, `features`, `grantTierFeature`, `revokeTierFeature`, `tierFeatures` (and `…Async`), the same Game API fields |
| Game Kit: the blueprints, `deploy()`, the engines and the model-backed kits (`kit/core.hpp`, `inventory`, `objects`, `npcs`, `plots`, `economy`, `progression`, `loot`, `quests`, `combat`, `matches`, `decks`, `worldsim`, `leaderboards`, `features`, `notifications`, `mobs`, `pets`, and the realtime and session engine headers) | Hubs. `makeKit(client, appId, connection, options)` keeps `social()` (parties, guilds, chat; the guild blueprint went); `kit/wire.hpp` and `kit/actions.hpp` are unchanged |
| `session::ContainerMirror` (`session/model_mirror.hpp`) | A hub subscription |
| `studio/model_lint.hpp`, `CrowdyStudioDiagnosticSource::ModelLint` | None |
| `GraphQLErrorDetail::quarantinedKind`, `quarantinedName`, `quarantineReason` | None: only game-model objects were quarantined |
| `CrowdyStudioPlayerComputeRuntime` | `CrowdyStudioModRuntime(exec, clientRuntime, pump)` |
| `CrowdyStudioUsageSnapshot`, `ICrowdyStudioRuntime::usage`, `CrowdyStudioState::usage` | None: there is no compile quota; the Usage surface reads the wallet |

Crowdy Studio:

- The SERVER target is the grid's ck-exec mod. A deploy builds the target's crate files
  (`Cargo.toml`, `README.md`, `src/**/*.rs`) with `modBuild`, as crate `mod-<name>` when the module
  name does not start with a letter; `versions()` polls `modBuildStatus` and deploys the first
  successful build with `modDeploy`; enabling is `modSetEnabled`. The module name must be a valid
  mod name (`[a-z0-9_-]{1,48}`).
- The CLIENT target is that mod's CLIENT half, one `crowdy-client-sdk` crate (`crowdy-client-sdk =
  "0.1.0"`): a deploy builds it with `modClientBuild`, and running it attaches the build to the
  project's mod (`modClientDeploy`), consents to it as its author (`consentClientMod`), fetches it
  with `modClientArtifactBytes` and hands `ICrowdyStudioClientRuntime::start` a
  `CrowdyStudioClientArtifact{versionId, modName, module}`. A CLIENT-only project's CLIENT half
  rides the mod named for its CLIENT module: the runtime deploys the mod starter under that name
  when the grid has none of the player's, and switches it on; Stop switches it off. A CLIENT crate
  that still depends on `crowdy-compute-sdk` fails to compile with CrowdyJS 18's explanation
  (`kCrowdyStudioLegacyClientCrate`). Previews need ck-api `v2.25.1`.
- `CrowdyStudioDeployTargetInput` carries `modName` and `clientOnly`; the controller fills them.
- Invoke calls one of the mod's endpoints (`state` by default) over an exec connection and
  returns `CrowdyStudioInvokeResult{resultJson, durationUs}`. The runtime waits up to 30 s for
  the reply and calls the `pump` while it waits; the integration passes one that drains the
  client's dispatcher, and a caller that drives `poll()` on another thread can pass none.
- Logs are the project's mod's `ctx.log` lines (`CrowdyStudioLogLine`), a CLIENT-only project's
  too; the Runs surface (`CrowdyStudioPolledSurface::Runs`, `CrowdyStudioRun`), `setRequires` and
  a mod's client pairing are gone.
- `ICrowdyStudioRuntime` drops `setRequires`, `runs` and `usage`; `CrowdyStudioDeployTargetInput`
  carries the target's `files`.

Generated operations: `gen::compute`, `gen::gameModel`, `gen::playerModel`, `gen::playerCompute`,
`gen::runAdmission` and `gen::userCodeFaults` are gone, with the enums only they used
(`PlayerComputeTarget`, `PlayerFaultCode`, `UserCodeFault*`, `GmLint*`, ...). `gen::computeUnits`
keeps the compute budget documents (`AppComputeBudget`, `SetAppComputeBudget`,
`ClearAppComputeBudget`); the usage and budget-status reads went with the Game API's fields.

The live suite `e2e_operator` is gone: the operator surface left to test is a wallet credit.

## 0.49.0 ck-exec CLIENT halves (dev-tier preview)

Pinned to CrowdyJS 17.14.0 (ck-api `v2.24.0`). Additive, except that builds and listings now need
ck-api `v2.24.0`: the build fragment selects `kind` and each module's capability fields and the
listing fragment the `client*` fields, so an older API refuses `build`, `buildStatus`, `modBuild`,
`modBuildStatus`, the two waits, `modPublish` and `modListings`.

- `client.exec()`: a mod's CLIENT half, browser WASM built from a `crowdy-client-sdk` crate that the
  mod's grid serves to visitors who consent, each call with an `…Async` twin:
  `modClientBuild(appId, ExecCrate)` (the build is `kind` `client`; wait with `waitForModBuild`),
  `modClientDeploy(appId, gridId, name, buildId)`, `modClientDelete(appId, gridId, name)`,
  `gridClientMods(appId, gridId)`, `consentClientMod(appId, modId, capabilityHash)`,
  `trustAuthor(appId, gridId, authorId, capabilityHash)` and `modClientArtifact(appId, modId)`.
- `modClientArtifactBytes(appId, modId)` / `modClientArtifactBytesAsync` decode the served module
  for a native sandbox as `ExecModClientArtifactBytes` (the bytes, their lowercase `digest`,
  `fuelPerDispatch` as decimal text, `tickIntervalMs`, the parsed `capabilitySummary`, ...). Bytes
  whose SHA-256 is not the digest, a CLIENT ABI other than `kExecClientAbiVersion` (0) and a
  capability summary without a list of `hostFunctions` are refused: blocking, as a
  `graphql::CrowdyProtocolError` (an empty result built without exceptions); async, as an outcome
  of kind `Protocol`. The SDK runs no WASM; let the module call only
  `capabilitySummary.hostFunctions`.
- `parseExecClientCapabilitySummary(json)` parses a `capabilitySummaryJson`,
  `authorCapabilitySummaryJson` or a listing's `clientCapabilitySummaryJson`.
- Builds carry `kind` (`exec` or `client`) and each module's `capabilitySummaryJson`,
  `capabilityHash` and `tickIntervalMs` (null for a ck-exec module). Listings carry the CLIENT half
  the mod had when published (`clientDigest`, `clientCapabilitySummaryJson`, `clientCapabilityHash`,
  `clientTickIntervalMs`), which `modInstall` attaches to the installer's mod.
- The legacy grid-attached client mods (`marketplace().gridClientMods`, `consentGridClientMod`,
  `trustGridAuthor`, `clientArtifact`, `clientArtifactBytes`) are superseded by these (removed in
  0.50.0).
- `LocalActorStore`: a send that fails, the loop's or a manual `refresh()` / `moveTo()`, is sent
  again on the next tick even when nothing changed; it used to wait for the next keyframe.
- `SaveStateStore::save` built with `CROWDY_NO_EXCEPTIONS`: a save the API refuses keeps the blob
  cached and `dirty()`, so the next `save()` retries it; it used to be marked saved.

## 0.48.0 ck-exec observability (dev-tier preview)

Additive. Pinned to CrowdyJS 17.13.0 (ck-api `v2.22.0`).

- `client.exec()`: `endpointStats(appId, nodeType, sinceMinutes)` / `endpointStatsAsync`
  (`execEndpointStats`): per endpoint `{ nodeType, method, calls, appErrors, busy, denied,
  deadlineExceeded, otherErrors, timedCalls, latencyMsAvg, latencyMsMax, firstMinute,
  lastMinute }` over the last `sinceMinutes` (default 60, at most 10080).
- `ExecLogsQuery::flow` keeps one flow's lines (`logs` only; mod logs take none), and every
  log line, also from `modLogs`, has `flow`: 32 lowercase hex digits, null outside a call.
- `versions` lines carry `manifestJson`, the deployed manifest (a spawn seed shown as
  `seed_bytes`), null when the version's row is gone.
- `ExecReply::rateLimited()` and `retryAfterMs()`. A call over a player's limit (120 per 10 s
  per app and host) is answered `Busy` with a message starting "rate limited" and ending
  "retry in N ms"; wait that long before calling again. The SDK retries only a lost connection
  and `Moved`, never `Busy`.

## 0.47.0 ck-exec mods (dev-tier preview)

Additive. Pinned to CrowdyJS 17.12.0.

- `client.exec()`: mods, players' code on grids they own, each call with an `…Async` twin:
  `modStarter`, `modBuild(appId, ExecCrate)`, `modBuildStatus`, `modDeploy(appId, gridId, name,
  buildId)`, `modSetEnabled`, `modDelete`, `mods(appId, gridId)`, `myMods`, `modLogs`,
  `modPublish`, `modListings`, `modUnpublish`, `modInstall`, `appMods`, `modSwitches` and
  `modSetSwitch(appId, gen::ExecModScope, off, target, reason)`. `waitForModBuild` polls
  `modBuildStatus` blocking and has no twin, like `waitForBuild`.
- `execModType(name)`: the node type players call a mod by (`mod:<name>`), keyed by its grid id.

## 0.46.0 ck-exec builds (dev-tier preview)

Additive. Pinned to CrowdyJS 17.11.0.

- `client.exec()`: `starters(appId)` (`execStarters`: the four starter crates and a manifest),
  `build(appId, std::vector<ExecCrate>)` (`execBuild`, returns the build queued) and
  `buildStatus(appId, buildId)` (`execBuildStatus`), each with an `…Async` twin, and
  `waitForBuild(appId, buildId, intervalMs, timeoutMs)`, which polls `buildStatus` blocking and
  has no twin (poll `buildStatusAsync` from an event loop).
- `deploy(appId, root, types, buildId)`: with a build's id, an `ExecNodeType` may leave `wasm`
  empty and set `crate`. The `deployAsync` overload without a build id is unchanged.

## 0.45.0 ck-exec operations (dev-tier preview)

Additive. Pinned to CrowdyJS 17.10.0.

- `client.exec()`: `connectAsDeveloper(appId, ExecConnectOptions)` / `connectAsDeveloperAsync`
  and `developerEndpoint` / `developerEndpointAsync` (`execConnectAsDeveloper`: your own session
  with the org's `manage_compute`; the session calls any node type as `Caller::Developer`).
- `logs(appId, ExecLogsQuery)`, `instances`, `versions`, `status` (`view_compute_diagnostics`),
  and `activateVersion(appId, version)` and `setEnabled(appId, enabled, nodeType)`
  (`manage_compute`), each with an `…Async` twin. They return the GraphQL JSON.

## 0.44.0 ck-exec (dev-tier preview)

Additive. Pinned to CrowdyJS 17.9.0.

- `client.exec()`: `connect(appId, ExecConnectOptions)` / `connectAsync`, `endpoint` /
  `endpointAsync` (`execConnect`), `deploy` / `deployAsync` (`execDeploy`, digests computed).
- `ExecConnection`: `call` (JVal args as MessagePack), `callRaw`, `subscribe` / `unsubscribe`,
  `ping`, `onReconnect`, `host`, `connected`, `close`; `ExecConnection::open(transport,
  dispatcher, endpoint)` for a known gateway and token. Replies are `ExecReply` (`status`,
  `value()`, `message()`), pushes `ExecPush`.
- `crowdy::domains::exec_wire` encodes and decodes the client protocol (golden frames in
  `tools/parity/fixtures/exec-client-frames.json`, a copy of ck-exec's).
- `graphql::Json::toMsgpack()` and `Json::fromMsgpack()`.
- The curl WebSocket transport sends no `Sec-WebSocket-Protocol` header when no subprotocol is
  requested (the ck-exec gateway speaks none).

## 0.43.1 Circuit open cause

Additive. Pinned to CrowdyJS 17.8.0.

- `GraphQLErrorDetail::cause` is filled from `extensions.cause`. `watchdog_timeout` means the circuit opened on watchdog kills.
- `PlayerFaultCode::CIRCUIT_OPEN` is distinct from `TEMPORARILY_DISABLED`.

## 0.43.0 Grids (DN-10)

Additive. Pinned to CrowdyJS 17.7.0.

- `client.grids()`: `mintToken(appId, gridId, ttlSeconds)` (a grid-scoped
  token: an app token narrowed to one grid, deny-by-default on the server and
  refused by the binary relay), `createChannel(appId, gridId, name)` (a grid
  channel; grid owner only) and `channels(appId, gridId)`, each with an
  `...Async` twin.
- `gameModel().sessions(..., gridId)`: only sessions hosted inside a grid.
  Session JSON carries `gridId`.
- `PlayerWasmPolicy` / `SetPlayerWasmPolicyInput` gain `channelEgress`,
  `spatialMaxDistance`, `gridEventEgress` (schema only; set them through the
  raw GraphQL client).
- The browser-only CrowdyJS additions (`GridScope`, `grid-program`,
  `startGridMod`, the crowdy-dsh bridge v4 grid requests) are classified
  browser exclusions in `docs/parity-matrix.md`.

## 0.42.1 CLIENT_CAPABILITIES is sent

Bugfix. No signature changes. Same CrowdyJS 17.6.0 pin as 0.42.0.

0.42.0 built `CLIENT_CAPABILITIES` (opcode 29) and then `encodeLongSpatial` rejected
it, because `isLongSpatialLayout` did not list 29. The send returned before
`transmit()`, `housekeeping()` discarded the error, and nothing reached the server,
so `MESSAGE_BUNDLE_SIGNED` was never requested. 0.42.1 sends it. A failed advertise
is logged at Warn; the next attempt is still one `advertiseIntervalMs` later.

## 0.42.0 one HMAC per downlink bundle

Additive. Tracks Buddy v0.30.0 and CrowdyJS 17.6.0 (parity pin). No signature changes.

- `Connection` now sends `CLIENT_CAPABILITIES` (opcode 29) once the session is
  `Connected` and every `Config::advertiseIntervalMs` (15 s). Set
  `Config::advertiseCapabilities = false` to behave as 0.41.
- A Buddy at v0.30.0+ answers with `MESSAGE_BUNDLE_SIGNED` (opcode 30): one HMAC over the
  datagram, members without their own. `wire::verifySignedBundle` checks it (always;
  mismatches count in `Stats::hmacFailures`), `wire::forEachMessage` walks past the tail,
  `Stats::signedBundlesReceived` counts them. Applications that consume `Event`s see the
  same spatial notifications as before, with `containsAuth = 0`.

## 0.41.0 bulk containers

Additive. Tracks cks-game-api v2.6.0 (PRs #346–#349) and CrowdyJS 17.5.0, which
this release's parity gate pins. Every existing method keeps its signature.

- New `GameModelAPI::containerStates(appId, containerIds)` and
  `containerStatesAsync` — the bulk twin of `containerState`: same selection,
  ids as a JSON array, up to 500 per call; ids the app does not hold are
  omitted, duplicates once, input order kept.
- `GmSessionFields` carries `seededContainerCount` (populated on the create
  response only; null on every other read). Container-type selections read
  `scope` (`session` | `app`).
- Generated inputs carry `SeedContainerInput.bindingKey`,
  `SeedContainerTypeInput.scope`, `UpsertContainerTypeInput.scope` and
  `CreateSessionInput.seedFromApp { typeNames, initialState }`; `seed()`,
  `upsertContainerType()` and `createSession()` accept them unchanged.
- Server contract to know: `containers` returns 200 rows when `limit` is
  omitted and refuses above 1,000 (`BAD_REQUEST`); a caller that relied on an
  unbounded list must page. On an `app`-scoped type, `ensureContainer` /
  `createContainer` with a `sessionId` refuse with `CONTAINER_TYPE_APP_SCOPED`.
  Seeded copies of an ended session are dropped by the server after the tier's
  retention window (7 days on every tier); hand-made rows are never purged.
- Parity re-pinned to CrowdyJS 17.5.0 (`81eea4af`); the 45 "covered — CrowdyJS
  17.3.0's snapshot predates it" waivers are gone. `GameModelAPI.sessionChanged`
  joins the async-twin waivers (a subscription handle).

## 0.40.0 the game-model session system

Additive. Tracks cks-game-api PR #319 on top of ck-api v2.3.0. Every existing
`GameModelAPI` session method keeps its signature; the SDK adds what the server
now knows about a session. Numbered 0.40.0 because #100 took 0.39.0 (schema
sync to v2.3.0, parity CrowdyJS 17.3.0) while this was open.

### What is new

- **Roster, admission, capacity, host on `GmSession`:** `admission`
  (`open | locked | closed`), `maxParticipants`, `participantCount`,
  `hostUserId`, `hostTerm`, `revision`, `endedAt`, `endReason`, `createdAt`.
  `createSession` accepts `maxParticipants`, `admission`, `emptyTimeoutSec`,
  `presence`, `idempotencyKey`; `sessions(appId, status, admission,
  hostUserId, limit)` filters and limits.
- **New methods (sync + `Async` twins):** `leaveSession`, `setSessionAdmission`,
  `transferSessionHost`, `endSession` (host or app admin; all accept
  `expectedHostTerm` and `idempotencyKey`), `sessionSnapshot`, `sessionEvents`,
  `sessionInspect` (`manage_apps`), and the typed GraphQL-WS stream
  `sessionChanged(appId, sessionId, afterRevision, callbacks)` delivering
  `GameModelSessionEvent` (`revision`, `kind`, `payloadJson`, ...) in the
  `containerChanged` shape. The contract is the player-count feed's: pull the
  snapshot, apply events above its revision, re-pull on a gap.
- **Reconnection is a rejoin.** `joinSession` on a session you are in returns
  your row with `incarnation + 1` and supersedes any older client of yours; the
  join result is the full roster row. **`leaveSession` requires that
  `incarnation`** -- there is no "leave regardless" -- so a stale client can
  never remove the one that took over (`SESSION_INCARNATION_STALE`).
- **Presence is your actor -- a behaviour change every consumer inherits from
  the server.** A joined participant with no fresh Buddy actor in the app after
  the join grace window (60 s by default) is marked `left` / `presence_expired`,
  and a session nobody has been joined to for longer than its `emptyTimeoutSec`
  (5 min by default; `0` disables) is ended as `abandoned`. A client that only
  speaks GraphQL therefore drops out of a session it never replicates in. Pass
  `actorUuid` on join to bind presence to one specific actor -- your own, in
  Buddy's 32-hex form (`core::toString(WorldSession::actorUuid())`). Do not
  pass the matches kit's channel-ping uuid; it never spawns in Buddy.
- **Opting out: `presence = "none"`.** A session created with
  `sessionInput["presence"] = "none"` is never judged by actor presence
  (`GmSession.presence` reports the mode; `sessionInspect` shows its rows as
  `presence: "none"`). Its roster's only exits are `leaveSession`,
  `endSession` and the empty timeout once everyone has left. Use it for
  turn-based play that talks GraphQL and channel pings and never replicates an
  actor. The mode is fixed at creation. A GraphQL-only session that does
  **not** opt out empties after the grace window and is abandoned after the
  timeout.
- **The `sessionChanged` push is per datacenter; the events table is the
  record.** A revision committed in one region wakes subscribers on that
  region's API replicas; `sessionEvents(appId, sessionId, afterRevision)` (and
  the replay the stream performs on connect) reads the durable rows, so a
  subscriber reconnecting anywhere catches up from the revision it last saw.
- **Error codes** (on `CrowdyGraphQLError::code()`): `SESSION_FULL`,
  `SESSION_LOCKED`, `SESSION_CLOSED`, `SESSION_ENDED`,
  `SESSION_NOT_PARTICIPANT` (the caller is not joined),
  `SESSION_TARGET_NOT_PARTICIPANT` (the user named to `transferSessionHost`
  is not joined), `SESSION_INCARNATION_STALE`, `SESSION_HOST_TERM_STALE`.
- **`kit::MatchesKit` creates its session with `presence = "none"`, and now
  leaves and ends it.** A kit match is GraphQL plus channel pings; its uuid is
  only the channel-message sender id and never spawns in Buddy, so under the
  default mode every player would be expired after the grace window. Because
  nothing expires anybody, the kit owns the roster's exits: new
  **`leave(match, incarnation = nullopt)`** calls `leaveSession` with the
  incarnation the kit remembered from `create()` / `join()` on this instance
  (or the one you pass; `std::invalid_argument` when neither is known) and
  leaves the match channel; **`finish()` now ends the backing session**
  (`endSession`, reason `completed`) after a successful `end_match`, so the
  roster is cleared and the session's events become eligible for retention.
  The result is a `KitMatchFinishResult` whose `sessionEnd` says what happened
  to the session: `"ended"`, `"already_ended"` (a replayed finish), or
  `"forbidden"` (`end_match` admitted the caller but the session did not -- the
  creator who already left, or the app's elected host who is not the session
  host -- so the match is finished, the session is not, and nothing is thrown;
  an app admin can `endSession` it); any other refusal propagates. An emptied
  session that was never finished is abandoned by the empty timeout.
  Otherwise the kit is unchanged: capacity still lives in `MatchMeta` and
  join does not bind an actor. Moving it onto session capacity / admission /
  host is a later, separate change.
- **Schema and parity.** `schema.gql` is synced from the cks-game-api PR #319
  branch rebased on `dev`: the v2.3.0 SDL plus the session delta. On `dev` the
  parity gate was pinned to CrowdyJS 17.3.0 with the session surface
  CrowdyCPP-ahead and classified `covered-extension`; the `test` / `prod`
  promotions re-pin to that tier's CrowdyJS 17.4.0 merge commit, at which point
  those entries went stale (as designed) and were removed, and
  `sessionChanged` joined the async-twin waivers beside `containerChanged`.

No removals.

## 0.38.0 a bound GitHub project saves as commits

`CrowdyStudioAPI::saveProject` now follows CrowdyJS 17.0: a `STUDIO` project
still writes through `crowdyStudioProjectSave`; a `GITHUB` project commits
each changed file through `crowdyStudioGitHubPutFile` / `DeleteFile` under
`github.sha` (`expectedCommitSha`) and sends metadata as a project save with
no file bodies. A stale commit or a caller holding an older revision than
the provider last returned is the same `CrowdyStudioRevisionConflictError`
the editor already recovers from. The controller does not know which path
ran.

### What changes for you

- **Nothing if your projects stay in Studio.** Unbound saves are unchanged.
- **A bound project can no longer be saved as Studio file bodies.** Against
  ck-api v2.0 those mutations refuse with `GITHUB_BOUND_USE_CONTENTS`. If you
  were constructing `SaveCrowdyStudioProjectInput` yourself for a project
  whose `source` is `GitHub`, keep doing that — `saveProject` now issues the
  commits. Refresh a bound project that has no `github.sha` before saving.
- **New surface.** `client.crowdyStudioGitHub()` is the typed transport
  (`status`, `layout`, `tree`, `getFile`, `putFile`, `deleteFile`,
  `refresh`, `bind`, `unbind`, `repos`, `connectUrl`). Status / layout /
  tree / file / put / delete / refresh work with an app token; connect /
  repos / bind / unbind need the identity session. Path arithmetic lives in
  `crowdy/studio/github_layout.hpp` (`studioFileToRepoPath` and friends);
  the SDK does not parse `crowdy.json`.
- **Still browser-only.** The hosted Studio settings card
  (`bindGitHubRepo`, `connectGitHub` opening a tab, card busy-state) is not
  on the native controller. A native host that wants bind/unbind calls
  `crowdyStudioGitHub()` itself.
- **`saveProjectAsync` on a bound project is still blocking.** The STUDIO
  path posts one save on the async transport and delivers the callback
  from `poll()`. A GITHUB project runs the same commit loop as
  `saveProject` on the caller's thread and fires the callback before
  returning. The controller uses the sync save. A host that chose
  `*Async` to keep a frame from stalling should treat a bound save like
  `saveProject` until that path is itself async.
- **Also.** `playerComputeSetSwitch` / `playerComputeSwitches` carry
  `listingRef` (LISTING-scope kill), matching CrowdyJS 17.1.0.

Tracks CrowdyJS `17.1.0` (the 17.0 bound-save contract plus 17.1 bundling).

## 0.37.0 outbound sends are bundled by default

`replication::Connection` now packs the messages you send within a short window
into one `MESSAGE_BUNDLE` datagram (`[2]{[u16 LE len][signed message]}...`), the
framing the server has always used for its notifications. Every member is still
a complete, individually HMAC-signed message; only the datagram boundary moved.

### What changes for you

- **Nothing in the send API.** `sendActorUpdate` and friends return the sequence
  number exactly as before. A send is now *accepted* rather than *transmitted*
  when it returns: the datagram leaves when `Config::bundleWindowMs` (default
  1 ms) has passed since the bundle opened, when the next message would not fit
  in 1232 bytes, on `Connection::flushSends()`, at the end of
  `WorldSession::tick()`, before any `*AndWait` starts waiting, and on
  `disconnect()` / reassignment. A lone message is sent unwrapped, so a client
  that sends one message per window puts the same bytes on the wire it always
  did.
- **Manual pump.** With `Config::manualPump` nothing flushes between your
  `pump()` calls except capacity, `flushSends()` and `WorldSession::tick()`.
  Call `flushSends()` at the end of your frame if you pump less often than you
  want datagrams out.
- **Stats.** `Stats::datagramsSent` can now be less than `Stats::messagesSent`;
  `Stats::bundlesSent` counts datagrams that were wrappers (two or more
  members). `messagesSent` advances when a message joins the bundle; the
  datagram/byte counters when the datagram is handed to the kernel. A
  `WouldBlock` on flush keeps the bundle pending for the next attempt and moves
  `sendsDeferred`; a genuine fault drops it and moves `sendsFailed` (once, for
  the datagram) and `Stats::messagesDropped` (once per member that was in it,
  since `messagesSent` had already counted them).
- **Server requirement.** The replication server must unpack client bundles
  (Buddy v0.27.0+). Against an older server, set `Config::bundleSends = false`;
  otherwise any two messages sent within a window are dropped together.
- **Opt out.** `Config::bundleSends = false` is exactly the 0.36 behaviour: one
  datagram per message, transmitted synchronously from the calling thread.

### Also new

- `wire::BundleWriter`, `wire::kBundleHeaderSize`, `wire::kBundleLengthPrefix`,
  `wire::kMaxBundleMembers`, `wire::kMaxBundleMemberSize` (header-only, the
  writer half of `wire::forEachMessage`).
- `UdpSocket::wake()` / `canWake()`: a blocked receive on the net thread can be
  interrupted so a bundle opened mid-wait still leaves within its window.
  (POSIX only; on Windows the net thread bounds its receive wait to one window
  instead.)

## 0.34.0 the Crowdy Agent orchestrator is retired

The Agentic Crowdy Studio agent no longer runs on the server. CrowdyJS 16 docks
the DeepSeek Harness inside the browser Studio pane; it edits the player's
project, runs draft tests and takes screenshots from the page, and spends model
tokens through `POST /v1/model/chat/completions` with the player's own app
token, billed to the player's wallet by default (or the app's org wallet).
The 21 GraphQL roots this SDK drove (`crowdyStudioAgentCreateSession`,
`...SendMessage`, `...Events`, leases, approvals, tool results, history,
budget, ...) are gone from the API, so a 0.33 client loses that surface the
moment the API deploys whether or not it upgrades. There is no native
counterpart: an engine has no Studio pane to dock the harness in.

### Removed

- `crowdy/agent/*` (`CrowdyStudioAgentController`, `CrowdyStudioAgentGraphQLTransport`,
  `AgentToolRegistry`, `NativeToolDispatcherV1`, `NativeBrowserToolDispatcherAdapter`,
  `CrowdyStudioAgentControllerRuntime`, agent schema/types/errors).
- `crowdy/studio/host_adapter.hpp` (`CrowdyStudioHostAdapter`,
  `CrowdyStudioControllerHostAdapter`, the 11 native Studio tools) and
  `crowdy/studio/agent_projection.hpp`.
- `crowdy/player_host/lease_manager.hpp` (`AgentControlLeaseManager`) and
  `crowdy/player_host/control_gate.hpp` (`NativePlayerControlGate`).
- `CrowdyClient::createCrowdyStudioAgentController`.
- `CrowdyStudioIntegrationOptions::{agent, nativeTools, studioHost, controlLeases,
  controlGate, leaseManager, autoInitializeAgent}`;
  `CrowdyStudioIntegration::{agentController, leaseManager, leaseSnapshot,
  controlGate, controlSnapshot, nativeTools, initializeAgent}`;
  `CrowdyStudioIntegration::create` no longer takes an agent runtime factory.
- On `domains::CrowdyStudioAgentAPI`: `session`, `sessions`, `history`,
  `toolDescriptors`, `budget`, `createSession`, `attachClient`, `setMode`,
  `acknowledgeEvents`, `heartbeat`, `sendMessage`, `approveTool`, `rejectTool`,
  `browserToolResult`, `grantLease`, `revokeLease`, `pause`, `resume`,
  `cancelRun`, `closeSession` and their async twins.
- The generated `gen::CrowdyStudioAgentPreemptionReason` enum.
- Parity fixtures `crowdyjs-agent-tools`, `crowdyjs-descriptor-digests`,
  `crowdyjs-preemption-reasons`, `crowdyjs-player-control-gate`,
  `crowdyjs-studio-host-tools`, `crowdy-studio-runtime-sync` and their
  generators; the `${CMAKE_INSTALL_DATADIR}/crowdy/agent` install tree.

### Added

- `CrowdyStudioAgentAPI::providerConsent(appId)`, `setProviderConsent(input)`,
  `modelUsage(appId, limit?)` and async twins
  (`operations/crowdyStudioAgent/CrowdyStudioModel.graphql`).
- `player_host::PreemptionReasonV1` is now a contract-owned enum with the same
  16 wire names in the same order, plus `preemptionReasonFromName`. It used to
  be an alias of the removed generated enum; code that switched over it
  compiles unchanged, code that called `gen::toString` on it should call
  `preemptionReasonName`.
- `CrowdyStudioIntegration::schedule(task)` queues work for the maintenance
  lane (what the removed `studioHost.schedule` did), and `playerHost()` hands
  back the observation-only adapter the engine passed in.

### What to do in a game

- Delete agent wiring. `CrowdyStudioIntegration` still owns the headless Studio
  controller, layout controller and editor bridge; `poll()` pumps the platform
  and `runStudioMaintenance()` is the blocking lane, unchanged.
- Keep `PlayerHostAdapterV1` if your tooling reads observations from it;
  nothing in this SDK dispatches to it any more. The interface keeps
  `dispatch` and `clearAgentIntent` for source compatibility.
- Read agent policy and usage with `client.crowdyStudioAgent()`; record the
  player's provider-data consent with `setProviderConsent` if you drive the
  REST model endpoint yourself.

This is a breaking change in a 0.x line, so it is a minor bump (the same rule
0.20.0 used for `managementUrl`). Requires the ck-api release that carries the
metered model endpoint (first dev release after `v1.98.0`); tracks CrowdyJS
`16.0.0`.


## 0.29.0 nothing runs for an app with no player in it

The schema snapshot moves from 2026-08-28 to the current published SDL, which
carries three platform changes the SDK was documenting incorrectly. Two are
source-compatible; the third refuses a value this SDK's own docs told you to
pass.

### `alwaysOn` is refused

`compute().upsertModule()` with `alwaysOn: true` now fails with `BAD_REQUEST`.
The field is deprecated server-side, always reads `false`, and is dropped from
the module fragment this SDK selects, so `ComputeModuleFields` no longer returns
it.

`compute.hpp` told you to "set alwaysOn=true for world simulation that must run
without connected players". That is now the one thing it cannot do. Delete the
argument.

### Modules and scheduled work require a player

A compute module ticks only while its app has at least one player connected
anywhere in the fleet, and stops when the last one leaves. Scheduled automations
and `gm_timers` follow the same rule, with one difference worth knowing:

- **Automations** due while the app is empty are **skipped** and rescheduled from
  the moment a player returns. Missed runs are never made up.
- **Timers** whose deadline passes while the app is empty **wait** and fire on
  return. Late, not lost.
- **`event` and `manual` triggers** are unaffected — something already asked.
- **Synchronous `compute().invoke()`** is unaffected — a request, not a tick.

**What to change in a game.** Make scheduled work idempotent in *elapsed time*
rather than assuming a cadence: advance the world by `now - lastTick`, and store
expiries as timestamps rather than remaining-tick counters. The Game Kit headers
for `worldsim`, `combat` and `economy` said their automations run "with no client
online"; that was true and is not, and all three now say so along with how to
write against it. A blueprint that assumes a cadence stalls silently while nobody
is playing, which is the failure mode to design out.

### Reservations split, and mean something different

`App` gains `reservedUdpBytesPerSec` and `reservedGraphqlOpsPerSec`, and the app
query now selects both. `reservedEgressBytesPerSec` is deprecated and returns the
UDP value for one release. Reserving one dimension does not reserve the other.

`admin().setAppReservedThroughput()` is unchanged in shape and changed in
meaning. Three things a reservation is **not**, all of which it either was or
appeared to be before:

1. **Not a ceiling.** It obliges the platform to keep that much capacity
   provisioned for you and does not cap what you may send. Traffic above the
   reserved rate is metered, not refused.
2. **Not a data allowance.** The monthly fee buys capacity, not volume, and is
   charged *in addition to* metered usage. Reserving 5 MB/s does not make the
   first 5 MB/s free.
3. **Not the way to lift the free-tier cap.** When this release shipped,
   unfunded free apps were shaped at roughly 1 MB/s, and funding the org wallet
   or enabling auto-billing lifted that. Until 2026-09-01 a reservation did double
   duty as the bypass, which is why the old schema description said "bypasses
   the ~1 MB/s rate limit". Since 2026-11-09 CK shapes no app. Instead, it denies
   an unfunded app that uses more of a meter than its organization's free
   allowance has left (`insufficient_funds`), within about a minute; see
   [What "access denied" means](https://docs.crowdedkingdoms.com/management-api/shared-environment#what-access-denied-means).

### `Connection::Stats` byte counters are not your bill

No behaviour change; a documentation one worth reading if you have ever compared
the two. `bytesSent` and `bytesReceived` are a local diagnostic and will not
reconcile against an invoice:

- Billing counts **egress only**. `bytesSent` is traffic leaving the CLIENT,
  which is ingress to the platform and is not counted toward Aggregate Data
  Volume at all.
- The platform measures at **its** network interface, including IP and UDP
  headers. These counters count the datagram payload.

Use them for backpressure and diagnosis; use `admin().appUsageSummary()` for what
you are charged.

### Also

The rate-card field docs carried a stale worked example of 15c per GiB; the
published SDL now says 19c, matching the shipped card.


## 0.25.0 rate-limit refusals carry how long to wait

The server sends `extensions.retryAfterMs` on a `RATE_LIMITED` refusal.
`GraphQLErrorDetail` parsed a fixed set of extension keys and kept no raw
`extensions` handle, so that one was unreachable: a caller could tell that it had
been refused for asking too often and could not tell for how long. CrowdyJS
callers read `error.extensions` directly and never had this gap.

### Added

- **`GraphQLErrorDetail::retryAfterMs`** — `std::optional<std::int64_t>`,
  populated from `extensions.retryAfterMs` when it is a JSON number.

It is optional deliberately, and the `retryable` field beside it is the wrong
model to copy. `retryable` defaults to `true` because the server contract says an
absent value means "trying again is reasonable". There is no such default for a
duration: **`0` means retry now and absent means the server named no wait**, and
collapsing the two would turn silence into a busy loop. A value that is present
but not a number reads as absent.

```cpp
if (const auto& wait = error.retryAfterMs) {
  scheduleRetryIn(std::chrono::milliseconds(*wait));
} else {
  scheduleRetryWithLocalBackoff();
}
```

**Read it as a deadline, not as an interval to reuse.** On the invoke rate limit
the server computes what REMAINS of a fixed window rather than a fixed backoff,
so a second refusal inside the same window carries a smaller number, and a value
cached from an earlier refusal will be too long.

### Fixed

Subscriptions and HTTP requests were parsing the GraphQL `errors` array through
two independent copies of the same code, and they had drifted: the subscription
copy never read `blame`, so the same refusal arriving over the websocket lost its
attribution. Both call one internal `readGraphQLError` now.

**If you branched on `blame` and treated its absence on a subscription error as
"unattributed", that branch will now see the real value** — which is the
documented contract, but it is a behaviour change on the websocket path.

No wire change, and no other public type moved.

## 0.24.0 sign and verify with a pre-keyed MAC

Every datagram was signed with OpenSSL's one-shot `HMAC()`, which builds a
context and re-imports the 64-octet token for each call. The token changes only
on refresh, so that setup was repeated needlessly on every send and on every
inbound notification, and it was not a small part of the cost: it was
essentially all of it. Encoding a datagram takes 4 ns; signing it took 1225.

Measured on the builder, with the numbers and the method in
[benchmarks/README.md](benchmarks/README.md):

- encode + sign: 1225 ns -> **319 ns**
- verify a notification: 1276 ns -> **337 ns**
- a 200-entity frame through `Connection::sendActorUpdate`: about
  **1.5x** less CPU

No wire change. Same key, same message, same tag — the golden vectors are
unmoved and a test signs against them through the new path, including from
several threads at once.

### Added

- **`crowdy::core::IMac`** — a MAC bound to one key, reusable across messages,
  computing over parts without concatenating them.
- **`ICrypto::makeHmacSha256(key)`** — returns a pre-keyed `IMac`, or nullptr.

**Implementing it is optional.** The base class returns nullptr and every
caller falls back to `hmacSha256`, so an engine-injected `ICrypto` written
before this release keeps compiling and behaving identically; it simply does
not get the speedup. Engines that bind their own crypto should implement
`makeHmacSha256` to pick it up — it is the single largest CPU win available on
the replication path.

- **`spatialHmac`, `encodeLongSpatial`, `encodeChannelMessage` and
  `verifyLongSpatial`** take an optional trailing `const IMac*`. Existing calls
  compile and behave exactly as before.

### Changed

- `Connection` builds the pre-keyed MAC once per token, rebuilds it on
  rotation, and reads the token id, key and MAC under a single lock where it
  previously took the same mutex twice per send.

### Considered and rejected

Batching writes with `sendmmsg` measured between 1.00x and 1.04x, including
with loopback delivery removed from the measurement, because the kernel does
the same per-datagram work either way and only the syscall boundary is
amortised. No batch API was added. The evidence is in
[benchmarks/README.md](benchmarks/README.md) so the decision can be revisited
on hardware where syscalls cost more.

## 0.23.0 send backpressure is not a socket failure

The UDP send path treated every short write as `Errc::SocketError` and threw
the OS error code away. On a non-blocking socket a full kernel send buffer is
`WSAEWOULDBLOCK`/`EAGAIN` — ordinary backpressure — so a client emitting a large
population in one frame silently lost outbound updates and logged them as
socket faults. It was reported from a 200-entity, 10 Hz Unreal harness: several
hundred sends "failing" inside three milliseconds, which no broken socket does.

Nothing about the wire changed. No datagram, framing, or HMAC behavior is
affected.

### Added

- **`Errc::WouldBlock`** — transient: nothing was sent, the socket is healthy,
  retry shortly. Appended to the enum, so every existing value is unmoved.
- **`ReplicationConfig::socketSendBufferBytes`** (default `1 << 20`) — the
  `SO_SNDBUF` hint, matching the `socketRecvBufferBytes` that already existed.
  The send side previously ran on whatever the OS default happened to be.
- **`Connection::Stats::sendsDeferred`** and **`sendsFailed`** — saturation and
  faults counted apart. `sendsDeferred` rising under load is expected;
  `sendsFailed` rising is not.
- **`UdpSocket::nativeHandle()`** — the underlying descriptor, for diagnostics
  and reading socket options back. The socket still owns it.

### Changed

- **`UdpSocket::send` returns `Errc::WouldBlock` for a full send buffer.**
  Callers treating any non-`Ok` as fatal will now see it. Requeue and retry
  instead of dropping; a permanently full socket needs a bounded queue.
- **An exhaustive `switch` over `Errc` needs a `WouldBlock` case.** `errcName`
  handles it, and unmatched values still fall through to `"Unknown"`.
- **The POSIX send is now non-blocking** (`MSG_DONTWAIT`), matching Winsock and
  the receive path in the same file. Previously a saturated buffer blocked the
  calling thread on POSIX — a frame hitch in a game loop — where it now returns
  `WouldBlock` promptly. Portable callers must handle that return.
- **`UdpSocket::open` takes a fourth argument**, `sendBufferBytes`. Direct
  callers of the socket (rather than `Connection`) need updating; `<= 0` keeps
  the OS default.
- **`LocalActorStore` no longer records a deferred send as an error.**
  `status()` stays out of `Error` for a merely busy socket, and the update
  remains dirty so the next tick retries it.
- **A heartbeat that failed to send is no longer recorded as sent.** It
  previously advanced the heartbeat timestamp regardless of the result, so a
  heartbeat that never left the box banked the whole interval and presence
  could lapse while every counter still read healthy. This applies to any
  failure, not only backpressure.

## 0.20.0 one origin, and endpoints that can move (breaking)

Tracks CrowdyJS 14.1.0. 0.17.0 unified the two APIs behind one server but kept
the two-endpoint shape in the client; this release removes it, and adds the
machinery a client needs when the one endpoint it holds stops answering.

### Removed

- **`ClientConfig::managementUrl`** and **`ClientConfig::managementGraphqlEndpoint`**.
  Pass `httpUrl` (and `wsUrl`). For a per-game client that is the app's OWN
  datacenter endpoint from `mintAppToken`, because that is where its shards live.
- **`CrowdyClient::managementClient()`** and **`CrowdyClient::managementSubscriptions()`**.
  Use `graphqlClient()` and `subscriptions()`.
- **`MarketplaceAPI`** and **`CrowdyStudioAgentAPI`** take one GraphQL client.
  Studio moderation, policy, usage and operator roots are separated from player
  operations by the permissions they require, not by endpoint.
- **`gen::GraphQLEndpoint`** and the per-domain **`endpointFor()`**, along with
  the `schema.management.gql` / `schema.game.gql` snapshots that produced them.

CrowdyJS throws a `TypeError` when a caller passes a removed option. C++ gets
the stronger version for free: a removed struct field is a compile error, so
there is no build in which the old spelling is silently ignored.

### Added

- **`ClientConfig::discoveryUrl`** — the shared origin (multivalue DNS over
  every datacenter's balancer), returned as `discoveryUrl` by `mintAppToken`,
  `refreshAppToken`, `exchangePortalCode` and `gameClientBootstrap`. Set it and
  a client whose endpoint dies can ask where to go next.
- **`ClientConfig::rediscover`** / **`rediscoverAfterFailures`** (default 3) —
  the re-discovery hook, coalesced and never fatal.
- **`discovery()`** — `appDiscovery`, answering where an app is served BEFORE
  login, so a client can start on the shared origin and move before it
  authenticates.
- **Datacenter redirect** — `WRONG_DATACENTER` moves the client (HTTP, WS and
  UDP together) and retries once; `APP_UNAVAILABLE` raises
  `CrowdyAppUnavailableError` and carries no endpoint, on purpose.
- **`SERVER_DRAINING`** — a control-only `udpNotifications` subscription, so a
  native client gets the same advance warning a browser client already had.

### Environment variables

`CROWDY_E2E_API_URL` replaces `CROWDY_E2E_MANAGEMENT_URL` in the e2e harness.
The old name is still read: it names the same origin now, and a harness still
setting only the old name would have made every suite exit 77 — a skip, which
reads as a pass rather than as a failure.

## 0.17.0 unified API (breaking)

Tracks CrowdyJS 13.0.0: the platform merged the Management and Game APIs into
ONE server on the shared database (galaxy then; PostgreSQL + Citus since
2026-08-04). The committed schema snapshots were resynced from the unified SDL,
and the surfaces the platform retired are removed. (The two snapshots this
release kept, `schema.management.gql` and `schema.game.gql`, were themselves
retired in 0.20.0 — see below.)

- **`client.admin().environments()` removed.** Dedicated customer
  environments no longer exist; every app runs on the shared platform, and
  infrastructure provisioning moved to the separate infra-control-plane
  service. The `EnvironmentsAPI` class, its accessor, and the
  `operations/environments/` documents are gone.
- **`client.operator_()` reduced to the platform compute ceilings**
  (`computePlatformCeilings` / `setComputePlatformCeilings`). Environments,
  change orders, secrets, releases, audit, and operator-user listing moved to
  the infra-control-plane service.
- **`client.admin().usage()`**: the per-environment rollups
  (`environmentSummary` / `environmentByApp` / `orgByEnvironment`) are gone;
  `appSummary`, `appGraphqlOperations`, `playerPulse`, and the org/app
  projections stay.
- **`client.admin().billing()`**: the per-environment capacity tier catalogs
  (`buddyBillingTiers` / `graphqlBillingTiers` / `postgresBillingTiers`) are
  gone; wallets, budgets, and transactions stay.
- **Endpoints**: `managementUrl` and `httpUrl` may be the same origin;
  configuring both remains supported here, and the two-token model is
  unchanged. (0.20.0 removed `managementUrl` outright.)

Everything game-client, replication, kit, session, Crowdy Studio, agent, and
player-host is unchanged — the merged schema is a superset for those surfaces.

## 0.16.0 native Crowdy Studio integration

0.16.0 changes the public source and installed-library ABI. CrowdyCPP remains
pre-1.0: rebuild consumers and engine wrappers, and do not load 0.16 libraries
behind binaries compiled against 0.15 headers.

- Prefer `CrowdyClient::createCrowdyStudioIntegration(options)` for an
  engine-owned Studio. The returned non-copyable `CrowdyStudioIntegration`
  owns the project/runtime adapters, controller, editor bridge, concrete Studio
  host, native dispatcher, optional Agent runtime, layout controller, lease
  manager, control gate, and wallet adapter in destruction-safe order.
- Implement `ICrowdyStudioEditorAdapter` over in-memory buffers. Its callbacks
  intentionally provide no `CrowdyClient`, filesystem, shell, DOM, transport,
  or raw GraphQL authority. Existing direct-controller integrations can remain,
  but must own every borrowed provider for the controller's full lifetime.
- Persist pane state through `ICrowdyStudioLayoutStorage`, or retain
  `InMemoryCrowdyStudioLayoutStorage` for session-only state. CrowdyCPP does not
  choose a filesystem, registry, browser local storage, or process-global
  settings service. `crowdy/studio/layout.hpp` remains available in the reduced
  no-exception install.
- Replace opaque diagnostic views with `CrowdyStudioDiagnostic`. Diagnostics
  now carry target-relative path/range, severity, source, message, and optional
  rustc code. The string setter and `*DiagnosticTexts()` accessors remain
  compatibility helpers.
- Wallet state is optional read-only observation. The client integration
  installs `CrowdyStudioPlayerWalletProvider` by default; set
  `observePlayerWallet = false` or inject `walletProvider` to override it.
  Wallet failures clear the snapshot and never block editing, saving, testing,
  or deployment.
- `CrowdyStudioControllerHostAdapter` is the closed 11-tool Studio host.
  Potentially effectful calls validate session, epoch, context, lease,
  cancellation, and approval at the final boundary. Do not replace it with a
  generic host call, raw operation executor, or transport callback.
- Supply `playerHost` to let the integration own one exact
  `AgentControlLeaseManager` shared by native dispatch and
  `NativePlayerControlGate`. Forward existing keyboard, pointer, movement,
  background, death, permission, admission, context, and controlled-entity
  events through the gate. It observes takeover intent; it does not synthesize
  or consume engine input.
- `CrowdyStudioIntegration::poll()` (and compatibility spelling `tick()`) is
  nonblocking. It drains platform/Agent callbacks and native deadlines only.
  Autosave, monitoring HTTP, compile polling/sleep, and scheduled Studio host
  effects run from `runStudioMaintenance()`. Serialize that potentially
  blocking lane with all controller/editor access; never call it concurrently.
- DOM, Monaco, CSS, splitters, browser workers/VFS, renderer chrome, and
  browser input plumbing remain intentional browser exclusions. Engines own
  equivalent presentation and sandbox implementations; 0.16 adds no hidden
  DOM/filesystem authority.

Approved checkpoint restore is not implied by project-save access. It remains
available only when an independently authorized
`ICrowdyStudioSynchronizationProvider` and exact
`ICrowdyStudioApprovalGate` are both injected. The published GraphQL schema
does not expose a generic synchronization or restore root.

## 0.15.1 installed-package compatibility patch

0.15.1 changes no runtime API. It updates external-consumer verification to
request the current `0.15` CMake compatibility line.

## 0.15.0 app-scoped player counts

0.15.0 is additive. Native clients can query
`gameModel().activePlayerCount(appId)` and subscribe with
`activePlayerCountChanged(appId, callbacks)`. Only `FRESH` snapshots are
complete; deduplicate transition events by their decimal-string revision and
requery after reconnects or gaps. These methods require the matching
2026-07-24 Game API generation.

## 0.14.1 Windows replication fix

0.14.1 is a drop-in patch for 0.14.0. Winsock UDP connections are now
configured nonblocking, so `Connection::pump(0)` and manual-pump clients return
immediately when no datagram is available instead of blocking the caller.

## 0.14.0 strict portable-parity release

0.14.0 is not purely additive. It closes every portable gap against the pinned
CrowdyJS 12.0.0 target and adds typed wrappers for current platform SDL
extensions, but it also changes `SaveStateStore::patch` persistence timing and
introduces non-copyable owning runtime types.

- Prefer `client.createCrowdyStudioAgentController(options)` for production
  agent construction. It owns `CrowdyStudioAgentGraphQLTransport`, the
  GraphQL-WS event adapter, and the controller in a safe lifetime order.
- Replace custom local-tool glue with
  `NativeBrowserToolDispatcherAdapter`. It maps controller invocations to
  `NativeToolDispatcherV1`, pumps native deadlines from `controller.poll()`,
  and propagates cancellation, context, timing, output, and typed errors.
- `AgentControlLeaseManager::revoke(reason)` is an exact alias of the
  synchronous intent-first `preempt(reason)` path.
- Use `gameModel().containerChanged(...)` instead of a raw subscription for
  the typed metadata feed. The returned `SubscriptionHandle` cancels on
  destruction.
- `gameModel().ensureContainer(input)` and the `bindingKey` list filter require
  Game API 2026-07-24 or newer.
  `marketplace().appListingVersions(vars)` requires Management API 2026-07-24
  or newer. Both operations are validated against their exact published
  endpoint SDL, not the merged schema snapshot.
- Native CLIENT runtimes can use `playerCompute().artifactBytes(...)` and
  `marketplace().clientArtifactBytes(...)` for validated base64 decoding plus
  artifact hash, decimal-string fuel, nullable contract, and version metadata.
- `SaveStateStore::patch` no longer performs a network write. It updates the
  local cache and marks it dirty; code that relied on the old immediate
  persistence must call `save()` explicitly. The new `set` method has the same
  local-only behavior. `dirty()` and `lastSavedAt()` expose the save lifecycle,
  and persistence failures now occur at `save()`, not at `patch()`.
- Store revision, queue, error, local-actor, and private-avatar observability
  are real bounded snapshots/counters; lifetime totals are not reset by
  clearing retained rings.
- `AppTokenResponse::gameTokenId` and `AuthResponse::gameTokenId` are decimal
  strings. Use the checked `gameTokenIdInt64()` helper only at the native UDP
  wire boundary. Token route URLs and nullable profile fields now use
  `NullableString`, preserving GraphQL null separately from `""`.
- Native replication startup requires complete `Config::token` metadata.
  Prefer `ReplicationClient::connectWithStatus()` so assignment/socket
  failures are not discarded; the old `connect()` convenience remains.
- `ClientConfig::crypto` is the injection point for non-OpenSSL builds.
  Direct `Connection` construction still requires an `ICrypto`; with OpenSSL
  disabled, omitted crypto fails with `CryptoUnavailable` rather than leaving
  an unresolved symbol.
- `CROWDY_NO_EXCEPTIONS=ON` is a reduced package profile. It does not install
  Compute authoring, Crowdy Studio project API/models/controller,
  Agent/controller, player-host, Game Kit, or `ContainerMirror` headers; use
  the normal package for those layers.

### Runtime ownership and copyability

The new runtime objects own callbacks, protocol state, or host authority and
must not be copied:

- `graphql::SubscriptionHandle`, `graphql::GraphQLSubscriptionClient`,
  `player_host::AgentControlLeaseManager`, and
  `agent::NativeToolDispatcherV1` are move-only.
- `agent::CrowdyStudioAgentController` and
  `agent::CrowdyStudioAgentControllerRuntime` are non-copyable and
  non-movable. Keep the factory result in its returned `std::unique_ptr`
  rather than storing either object in a container that relocates values.

No provider API key or provider client was added. Agent providers remain a
server-side platform concern. See
[`docs/compatibility.md`](docs/compatibility.md) for server requirements.

## Crowdy Studio portable parity

The Crowdy Studio API surface adds
`client.crowdyStudio()` for the current CrowdyJS v12 project, personal-library,
and common-file GraphQL surface, and
`crowdy::studio::CrowdyStudioController` for the portable headless state
machine.

Key integration points:

- Keep GraphQL `BigInt` ids, revisions, sizes, and fuel values as decimal
  strings.
- Use `CrowdyStudioPatchField<T>::omitted()`, `::null()`, or `::value(...)`
  when updating nullable metadata. `std::optional` alone cannot preserve this
  wire distinction.
- Call `CrowdyClient::poll()` to deliver `*Async` API callbacks on the
  configured dispatcher/game thread.
- Call `CrowdyStudioController::tick()` from the engine loop for autosave,
  offline retry, and visible monitoring refreshes.
- Consume `CrowdyStudioDiagnostic` from the authoritative/local state vectors.
  Existing string producers can keep using the
  `setLocalDiagnostics(std::vector<std::string>)` overload; existing text-only
  views can use
  `localDiagnosticTexts()` or `authoritativeDiagnosticTexts()`.
- Inject `ICrowdyStudioSynchronizationProvider` only when the host has an
  independently authorized durable atomic-patch/checkpoint service,
  `ICrowdyStudioRuntime` (or
  `CrowdyStudioPlayerComputeRuntime`) for playerCompute execution, and
  `ICrowdyStudioApprovalGate` for exact live/restore approval.
- Optionally inject `ICrowdyStudioWalletProvider` as the last controller
  argument. `CrowdyStudioPlayerWalletProvider` adapts only the viewer-scoped
  `PlayerWalletAPI::balance()` read; failures leave authoring operational.
- Live deployment no longer has an unapproved convenience overload. Pass the
  exact plan from `makeDeploymentPlan()` plus an opaque grant issued and
  checked by the agent layer.

There are no generic checkpoint-list, atomic-patch, or approved-restore roots
in the published GraphQL SDL. Without an injected bridge those calls now fail
with `CrowdyStudioCapabilityUnavailableError` instead of suggesting that
ordinary project-save GraphQL authority is sufficient. Durable
`AgentCheckpoint` event metadata can be mapped with
`crowdyStudioCheckpointEventFromAgentV1()` and scope-checked by
`ingestCheckpointEvent()`; restore still requires a separate exact approval
grant and bridge.

The native phase intentionally excludes DOM, Monaco, CSS, browser Rust workers,
and engine rendering. It also does not add a generic GraphQL executor or any
owner/grid/source authority override. Servers must expose the current
`crowdyStudio*` Game API roots; older deployments reject only these new
operations.
