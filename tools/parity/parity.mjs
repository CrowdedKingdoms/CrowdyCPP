#!/usr/bin/env node
/**
 * Bidirectional CrowdyJS/CrowdyCPP parity gate.
 *
 * The baseline gate accepts only named, reviewed differences:
 *   - portable gap: real parity work that remains for a later plan phase;
 *   - native equivalent: C++ implements the contract through its native path;
 *   - browser exclusion: the surface is inherently browser/UI specific.
 *
 * Any new, changed, or stale classification fails. `--strict` additionally
 * fails while a portable gap remains, for the final parity/release gate.
 *
 * Usage:
 *   node tools/parity/parity.mjs [--crowdyjs <checkout>]
 *     [--write docs/parity-matrix.md | --check docs/parity-matrix.md]
 *     [--strict]
 */
import {
  existsSync,
  readFileSync,
  readdirSync,
  statSync,
  writeFileSync,
} from 'node:fs';
import { execFileSync } from 'node:child_process';
import { basename, dirname, isAbsolute, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildSchema, Kind, parse, validate } from 'graphql';
import {
  compareSchemaSurfaces,
  parseSchemaSurface,
  rootFieldEntries,
} from './schema-surface.mjs';
import {
  assertCrowdyJsParityTarget,
  resolveCrowdyJsPath,
} from './crowdyjs-path.mjs';

const root = resolve(dirname(fileURLToPath(import.meta.url)), '..', '..');
const options = parseArgs(process.argv.slice(2));
const crowdyjsPath = resolveCrowdyJsPath(root, options.crowdyjs);
assertCrowdyJsParityTarget(root, crowdyjsPath);

const CATEGORY = Object.freeze({
  PORTABLE: 'portable-gap',
  NATIVE: 'native-equivalent',
  BROWSER: 'browser-exclusion',
  COVERED: 'covered-extension',
});

// CrowdyCPP syncs schema.gql from the published SDL, so it currently runs ahead
// of CrowdyJS's committed snapshot rather than matching it.
// Add reviewed extension classifications here only when one SDK intentionally
// advances ahead of the other.
// CrowdyCPP syncs schema.gql from the PUBLISHED SDL, which carries the
// capacity-routing fields; CrowdyJS's committed snapshot predates them. So this
// is CrowdyJS trailing the server, not CrowdyCPP inventing fields — and it
// disappears the next time CrowdyJS regenerates, at which point these two
// entries go stale and the gate says so rather than letting them linger.
//
// The kind and side are part of the key on purpose: a waiver written for "exists
// only in CrowdyCPP" must not silently cover the opposite direction.
const SCHEMA_BASELINE = {
  // The 0.21.0 schema sync advanced the published SDL by several server
  // releases, so the groups below are all the situation described above: server
  // surface CrowdyJS's pinned snapshot has not regenerated against yet. Each
  // group goes stale, and the gate says so, the moment it does.
  // The one difference here that is not a missing field. Both sides declare
  // errorMessage, but the published SDL now deprecates it and redefines its
  // contents as a player-safe sentence carrying no engine detail, with fault as
  // the field a caller branches on. CrowdyJS's snapshot still documents it as
  // the engine's error text, so the signatures disagree in both directions.

  // The session-system waivers that lived here (CrowdyCPP 0.40.0, cks-game-api
  // PR #319) were removed with the 17.4.0 re-pin on 2026-09-16: that CrowdyJS
  // carries the same operations, so every one of them went stale, exactly as
  // the block said it would. A future server release that lands here before it
  // lands in the pinned CrowdyJS gets a new, dated group in their place.

  // The fleet session group that lived here (CrowdyCPP 0.94.0: the pinned CrowdyJS 18.40.0
  // copied the Application API's dev schema, v2.89.1, while this snapshot was the published
  // SDL at v2.88.0) went stale the same day, when the published SDL caught up, and refused
  // the promotion to test. 0.94.1 synced the snapshot and removed it. A dated group written
  // because the published SDL trails is checked against the SDL again before a promotion.

  // The group of 2026-12-01 that lived here (CrowdyCPP 0.96.0, the pin at CrowdyJS 18.42.0:
  // the open fleet sessions, the count and removal of recorded voxel edits and
  // OrgManagedPlayerSettings.fleetSessionsOpen, which Application API v2.95.0 added and the
  // published SDL did not carry) went stale on 2026-12-02 when the docs reached production,
  // and refused 0.96.0's promotion to test. 0.96.1 synced the snapshot, moved the four
  // documents from the headers to operations/, and removed it. The same thing twice (0.94.0,
  // 0.96.0): a release that carries a dated group like these stays on dev, and the patch
  // release that removes it is the one that is promoted.

  // The group of 2026-12-02 that lived here (CrowdyCPP 0.98.0, the pin at CrowdyJS 18.44.0:
  // playerChanges, orgTokenOperations, the held-back instances, `completeThrough`,
  // `newestCreatedAt`, and `to` and `calls` on appGraphqlOperations, 23 entries, which
  // Application API v2.97.0 added and the published SDL did not carry) went stale when the
  // docs reached production with the schema of v2.100.0. 0.98.1 synced the snapshot, moved
  // the nine documents from the headers to operations/, and removed it. The third time
  // (0.94.0, 0.96.0, 0.98.0), with one thing new: the pinned CrowdyJS 18.44.0 carried
  // v2.97.0's schema on dev and would have carried v2.100.0's on test and prod, where a
  // promotion resyncs it, so no tree could have been green against both. CrowdyJS 18.44.1
  // carries v2.100.0's on every tier. BEFORE A PIN, CHECK THAT THE PINNED CrowdyJS's
  // schema.gql IS THE ONE test AND prod SERVE (`git diff <tag>:schema.gql` against the
  // Application API's schema on each tier, in canonical form: `scripts/schema-sync.mjs
  // --game <file>` on each and compare).
};

const ROOT_CLASSIFICATIONS = {
  // CrowdyJS 17.2.0 / ck-api v2.1.0: third-party game hosting on Crowdy Games,
  // retired on 2026-10-29. A publish uploaded a BROWSER game bundle (a Vite
  // build served under the Crowdy Games web host) with an identity session
  // holding manage_apps; the catalog reads described those hosted web games.
  // Every tier now answers a claim or a publish with CONTENT_HOSTING_DISABLED
  // and the catalog reads come back empty; developers host their games on
  // their own origins. The surface was browser-only, so it stays a browser
  // exclusion rather than a portable gap, and no C++ wrapper is planned.
  // Classified during the 17.3.0 re-pin (2026-09-14); these entries go stale,
  // and the gate says so, once the schema and the pinned CrowdyJS drop them.
  ...classifyNames(
    'Mutation',
    [
      'abandonGamePublish',
      'beginGamePublish',
      'claimGameHosting',
      'completeGamePublish',
      'setHostedGameEnabled',
      'setHostedGameListing',
      'takeDownHostedGame',
    ],
    CATEGORY.BROWSER,
    'Crowdy Games hosting, retired 2026-10-29; it published browser game bundles only, no C++ wrapper is planned, and developers host their own games',
  ),
  ...classifyNames(
    'Query',
    ['allHostedGames', 'hostedGame', 'hostedGamePublishes', 'hostedGames', 'myHostedGames'],
    CATEGORY.BROWSER,
    'Crowdy Games catalog, retired 2026-10-29; it listed browser games only, no C++ wrapper is planned, and developers host their own games',
  ),
  // The operator-only billing surface, added to the API across cycles eighteen
  // to twenty and picked up here when the pin moved to CrowdyJS 15.0.0.
  //
  // Deliberately unwrapped rather than not-yet-wrapped. Every one of these is
  // @RequiresOperator or org-admin: setting a price, exempting an org from
  // billing, or driving the usage tick. CrowdyCPP is a GAME CLIENT SDK shipped
  // to players' machines, and a wrapper there would be a method no holder of a
  // player's app-scoped token could ever call. Studio and the operator scripts
  // are where this surface belongs.
  ...classifyNames(
    'Mutation',
    ['runSharedUsageBillingTick', 'setBillingRate', 'setOrgBillingExempt'],
    CATEGORY.BROWSER,
    'operator-only billing control; not a game-client surface',
  ),
  ...classifyNames(
    'Query',
    ['billingExemptOrgs', 'billingRateCard', 'agentRateCards'],
    CATEGORY.BROWSER,
    'operator-only billing reads; not a game-client surface',
  ),
  // The organization allowance pool, the smallest top-ups and the free-tier card requirement
  // (ck-api v2.74.0 to v2.77.0, picked up when the pin moved to CrowdyJS 18.34.0). The setters
  // are operator-only; the reads are pricing facts and an organization's billing standing that
  // Studio shows (orgCardRequirement needs the org's view_billing). CrowdyJS wraps none of them.
  ...classifyNames(
    'Mutation',
    ['setAllowancePool', 'setFreeTierCardRequirement', 'setOrgCardRequirementExempt'],
    CATEGORY.BROWSER,
    'operator-only billing control; not a game-client surface',
  ),
  ...classifyNames(
    'Query',
    ['allowancePool', 'cardRequirementExemptions', 'freeTierCardRequirement', 'orgCardRequirement', 'walletTopUpMinimums'],
    CATEGORY.BROWSER,
    "billing policy and an organization's billing standing, read by Studio; not a game-client surface",
  ),
  // Free data tiers, the CRM sync, the app cap and the player trial pool (ck-api v2.78.0 to
  // v2.80.0, picked up when the pin moved to CrowdyJS 18.35.0). The setters and the CRM roots are
  // operator-only; the reads are an organization's standing (its free tier, profile and app cap)
  // and pricing facts (the tier levels, the trial) that Studio shows. CrowdyJS wraps none of them.
  ...classifyNames(
    'Mutation',
    [
      'runCrmBackfill',
      'runFreeTierCheck',
      'setCrmSync',
      'setFreeTierLevels',
      'setOrgFreeTierAgreement',
      'setOrgOwnDomain',
      'setOrgProjectProfile',
      'setPlayerTrialPool',
    ],
    CATEGORY.BROWSER,
    "operator-only billing and CRM control, or an organization admin's own free-tier profile in Studio; not a game-client surface",
  ),
  ...classifyNames(
    'Query',
    ['crmBackfillPreview', 'crmSyncStatus', 'freeTierLevels', 'orgAppLimit', 'orgFreeTier', 'orgProjectProfile', 'playerTrialPool'],
    CATEGORY.BROWSER,
    "an organization's free tier, profile and app cap, the tier levels and the player trial, read by Studio, or the operator's CRM reads; not a game-client surface",
  ),
  // The lossless billing ledger's read-back surface (ck-api v1.100.x, picked up
  // when the pin moved to CrowdyJS 16.1.0). `billingCharges` / `billingWriteOffs`
  // require `view_billing` on the org -- a studio dashboard read for the org's
  // admins, which no player's app-scoped token holds; the `cpBilling*` reads and
  // `cpBillingCreditOverbill` are `is_operator`. Same reasoning as the rest of
  // the billing surface above: deliberately unwrapped in a game-client SDK.
  ...classifyNames(
    'Query',
    ['billingCharges', 'billingWriteOffs'],
    CATEGORY.BROWSER,
    'org-admin ledger reads (view_billing) for the studio dashboard; not a game-client surface',
  ),
  ...classifyNames(
    'Query',
    ['cpBillingInvariantRuns', 'cpBillingReconciliations', 'cpBillingWriteOffs'],
    CATEGORY.BROWSER,
    'operator-only ledger reads; not a game-client surface',
  ),
  ...classifyNames(
    'Mutation',
    ['cpBillingCreditOverbill'],
    CATEGORY.BROWSER,
    'operator-only ledger control (credit an over-billed charge); not a game-client surface',
  ),
  // `meteredRateCard` is the one billing read that is PUBLIC -- it exists so a
  // visitor deciding whether to sign up can see prices without a login, which
  // API ToS 4.1 obliges us to publish. It is still not a game-client surface: a
  // player's app-scoped token has no use for a price list, and the audience is
  // the pricing page and the studio dashboard. Waived on audience rather than on
  // permission, which is why it is its own entry with its own reason.
  ...classifyNames(
    'Query',
    ['meteredRateCard'],
    CATEGORY.BROWSER,
    'public price list for the pricing page and dashboard; a game client has no use for it',
  ),
  // The operator-only email deliverability surface, from the SES cycle. Same
  // reasoning as billing above: all four carry @RequiresOperator, so a wrapper
  // here would be a method no holder of a player's app-scoped token could call.
  // `sendTestEmail` drives a tier verification harness, not a game.
  ...classifyNames(
    'Mutation',
    ['sendTestEmail', 'forgetEmailDeliverability'],
    CATEGORY.BROWSER,
    'operator-only email deliverability control; not a game-client surface',
  ),
  ...classifyNames(
    'Query',
    ['emailDeliverability', 'emailDeliveryConfig'],
    CATEGORY.BROWSER,
    'operator-only email deliverability reads; not a game-client surface',
  ),
  // The organization-retirement surface, picked up here when the pin moved to CrowdyJS
  // 15.3.0 -- it had been in ck-api for a while and became visible to this gate only when
  // the schema snapshot advanced. Same reasoning as billing and email above, and the SDL
  // states it outright: `retireOrganization` is `is_super_admin`, the other two are
  // `is_operator`, and both mutations open their own descriptions with "OPERATOR ONLY".
  // A wrapper here would be a method no holder of a player's app-scoped token could ever
  // call. Retiring a tenant is a console act.
  ...classifyNames(
    'Mutation',
    ['retireOrganization', 'reinstateOrganization'],
    CATEGORY.BROWSER,
    'operator-only organization lifecycle; not a game-client surface',
  ),
  ...classifyNames(
    'Query',
    ['retiredOrganizations'],
    CATEGORY.BROWSER,
    'operator-only organization lifecycle reads; not a game-client surface',
  ),
  ...classifyNames(
    'Mutation',
    [
      'connectUdpProxy',
      'disconnectUdpProxy',
      'sendActorUpdate',
      'sendVoxelUpdate',
      'sendAudioPacket',
      // 15.5.0 / 0.30.0: webcam video rides the same native path (Connection::sendVideo / sendVideoFrame).
      'sendVideoPacket',
      'sendTextPacket',
      'sendClientEvent',
      'sendSingleActorMessage',
      'sendChannelMessage',
      // 18.5.0 / 0.58.0: the distance-limited channel publish (Connection::sendRangedChannelMessage).
      'sendRangedChannelMessage',
      // 18.7.0 / 0.60.0: channel audio, opcode 35 (Connection::sendChannelAudio).
      'sendChannelAudio',
    ],
    CATEGORY.NATIVE,
    'browser GraphQL UDP proxy maps to CrowdyCPP native signed UDP',
  ),
  'Query.udpProxyConnectionStatus': classification(
    CATEGORY.NATIVE,
    'native replication Connection exposes transport state directly',
  ),
  // CrowdyJS 17 Studio GitHub working tree (ck-api v2.0.0). The GraphQL
  // transport and bound-project save path are portable (0.38.0). The
  // controller methods that drive the hosted Studio settings card stay
  // browser exclusions: a native host does not mount that card, and
  // connectGitHub opens a browser tab. SetAutosave / Pull / Push left with
  // 17.0.0.
  // Root fields only a super-admin or a platform operator can call, removed from both SDKs
  // (CrowdyJS 18.0.1, CrowdyCPP 0.51.0; operator decision 2026-09-28): the SDKs are for
  // players, developers and org-admins, and platform tooling calls these fields directly.
  // tests/parity/sdk-audience.test.mjs keeps them unwrapped. checkouts / paymentEvents
  // are deprecated waivers already, and the hosting / billing / email / retirement roots
  // above were never wrapped here.
  ...classifyNames(
    'Mutation',
    [
      'creditOrgWallet',
      'cpSetCrowdyStudioAgentAppKill',
      'cpSetCrowdyStudioAgentPlatformPolicy',
      'forceLogoutUser',
      'setAppVisibility',
      'setEarlyAccessOverride',
      'setOperator',
      'setOrgStatus',
      'setSuperAdmin',
      'updateUserType',
    ],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Query',
    [
      'checkoutsConnection',
      'cpCrowdyStudioAgentCatalog',
      'cpCrowdyStudioAgentPlatformPolicy',
      'paymentEventsConnection',
      'usersConnection',
      'usersPaginated',
    ],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // ck-api v2.39.0: the dev/test staff-only gate (cks-game-api #482). Its operator
  // surface (rules, grants, provisioning tokens, inventory; the mode is super-admin) is
  // on tests/parity/sdk-audience.test.mjs's platform-only list, as on CrowdyJS's.
  ...classifyNames(
    'Mutation',
    [
      'addTierAccessRule',
      'createTierAccessProvisioningToken',
      'endTierAccessSessions',
      'grantTierAccessByPattern',
      'revokeTierAccessProvisioningToken',
      'revokeTierAccessRule',
      'setTierAccessMode',
      'setUserTierAccess',
    ],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Query',
    [
      'tierAccessInventory',
      'tierAccessProvisioningTokens',
      'tierAccessRules',
      'tierAccessSettings',
      'userTierAccess',
    ],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // Its two ordinary fields are read by the sign-in pages (Studio, the hosted
  // /authorize) and CrowdyJS 18.6.0 wraps neither, so there is nothing to port.
  // Classified during the 0.59.0 re-pin (2026-10-09), because the tier-access train
  // left CrowdyCPP's schema behind; the tier-access owner may overrule.
  ...classifyNames(
    'Query',
    ['myTierAccess', 'tierAccessPolicy'],
    CATEGORY.BROWSER,
    'the dev/test staff-only gate as sign-in pages show it; CrowdyJS wraps neither',
  ),
  // cks-game-api #514: a platform-wide account block is @RequiresSuperAdmin, so neither SDK
  // wraps it (CrowdyJS 18.10.0, CrowdyCPP 0.63.0); both read the ACCOUNT_BLOCKED refusal it
  // causes. On tests/parity/sdk-audience.test.mjs's platform-only list, as on CrowdyJS's.
  ...classifyNames(
    'Mutation',
    ['blockAccount', 'unblockAccount'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Query',
    ['accountBlock'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // cks-game-api #557 (org-managed players; CrowdyJS 18.16.0, CrowdyCPP 0.68.0).
  // An operator turns the feature on for an org: on tests/parity/sdk-audience.test.mjs's
  // platform-only list, as on CrowdyJS's.
  ...classifyNames(
    'Mutation',
    ['setOrgManagedPlayerSettings'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // The org-token mint is the organization's SERVER call: an org token signs in any of its
  // players and the API refuses one sent with an Origin header. Neither SDK wraps it; a device
  // stores the result with portal().adoptAppToken().
  ...classifyNames(
    'Mutation',
    ['mintManagedPlayerToken'],
    CATEGORY.BROWSER,
    "an organization's server call with its org token; neither SDK wraps it, and a device adopts the token it returns",
  ),
  // cks-game-api #560 (CrowdyJS 18.17.0, CrowdyCPP 0.69.0): the Org-Managed Players Addendum
  // binds the organization, so an admin of it accepts in Studio. Neither SDK wraps it.
  ...classifyNames(
    'Mutation',
    ['acceptManagedPlayerTerms'],
    CATEGORY.BROWSER,
    "an organization admin's acceptance of the Org-Managed Players Addendum, a clickwrap made in Studio; neither SDK wraps it",
  ),
  // ck-api v2.54.0 (CrowdyJS 18.18.0, CrowdyCPP 0.70.0): account erasure status and retry,
  // and legal holds, are operator controls. On tests/parity/sdk-audience.test.mjs's
  // platform-only list, as on CrowdyJS's.
  ...classifyNames(
    'Mutation',
    ['releaseLegalHold', 'requestAccountErasure', 'setLegalHold'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Query',
    ['accountErasure', 'legalHolds'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // ck-api v2.60.0, the teen safety program (CrowdyJS 18.24.0, CrowdyCPP 0.75.0): an operator
  // sets a country's policy and exports a player's data. On tests/parity/sdk-audience.test.mjs's
  // platform-only list, as on CrowdyJS's. territoryPolicies, the safety reports (moderate_safety,
  // an org role) and the player calls are wrapped.
  ...classifyNames(
    'Mutation',
    ['setTerritoryPolicy'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Query',
    ['exportPlayerData'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // ck-api v2.61.0 (CrowdyJS 18.25.0, CrowdyCPP 0.76.0): CK's child-safety queue across apps, an
  // operator's account erasure (a parent's request) and a parent's emailed withdrawal of consent.
  // On tests/parity/sdk-audience.test.mjs's platform-only list, as on CrowdyJS's.
  ...classifyNames(
    'Query',
    ['childSafetyReports'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Mutation',
    ['eraseAccount', 'recordParentalConsentWithdrawal'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // Application API v2.87.1 and v2.88.0, picked up when the pin moved to CrowdyJS 18.40.0 and
  // the snapshot to the published SDL of 2026-11-25 (CrowdyCPP 0.94.0). An operator records
  // Crowded Kingdoms' decision on a project profile and sets an organization's compute
  // ceiling: on tests/parity/sdk-audience.test.mjs's platform-only list, as on CrowdyJS's.
  ...classifyNames(
    'Mutation',
    ['setOrgComputeCeiling', 'setOrgProjectProfileReview'],
    CATEGORY.BROWSER,
    'super-admin or operator only; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // A read that came with them: portalReturnAllowed is asked by Studio's hosted sign-in when
  // a player cancels, and CrowdyJS does not wrap it. (orgComputeCeiling was listed here
  // until CrowdyJS 18.41.0 wrapped it: ExecAPI::orgComputeCeiling since 0.95.0.)
  ...classifyNames(
    'Query',
    ['portalReturnAllowed'],
    CATEGORY.BROWSER,
    "asked by Studio's hosted sign-in page when a player cancels; CrowdyJS does not wrap it",
  ),
  // Application API v2.98.0 to v2.100.0 (CrowdyCPP 0.98.1, the pin at CrowdyJS 18.44.1,
  // whose schema.gql is v2.100.0's): seat plans, and the sign-in line. CrowdyJS 18.44.1
  // wraps none of them, so the matrix has no method to hold this SDK to. Three kinds.
  //
  // The operator's switches and reads, each "Operator only" in its own description. On
  // tests/parity/sdk-audience.test.mjs's platform-only list.
  ...classifyNames(
    'Mutation',
    ['reprocessTebexEvent', 'setSignInQueue', 'setTebexSeatPackage', 'setTebexSeats'],
    CATEGORY.BROWSER,
    'operator only: the switch of the sign-in line, and the seat seller\'s webhook and packages; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  ...classifyNames(
    'Query',
    ['signInQueueState', 'tebexSeatsStatus', 'tebexWebhookEvents'],
    CATEGORY.BROWSER,
    'operator only: the state of the sign-in line, and of the seat seller\'s webhook; the SDK wraps nothing for platform roles (tooling calls it directly)',
  ),
  // Support's calls on a seat plan: an admin of the app's organization with manage_players,
  // or an operator, each recorded with its reason. A person's tool, made in Studio or by
  // hand. CrowdyJS wraps none of them.
  ...classifyNames(
    'Mutation',
    ['assignSeat', 'grantSeatPlan', 'setSeatPlanRevoked'],
    CATEGORY.BROWSER,
    "support's changes to a seat plan (an organization admin with manage_players, or an operator); a person's tool, and CrowdyJS wraps none of them",
  ),
  ...classifyNames(
    'Query',
    ['seatPlanRecords'],
    CATEGORY.BROWSER,
    "support's read of seat plans in full, with their payments and audit trail (an organization admin with manage_players, or an operator); a person's tool, and CrowdyJS does not wrap it",
  ),
  // What a game server, or a signed-in player's join page, calls: the seat check and a
  // plan holder's calls (an org token with the scope seats:manage, or the player's own
  // token). THESE ARE CALLS A NATIVE GAME SERVER MAKES, and neither SDK wraps them yet: a
  // caller sends its own document. They are listed here, and not as portable gaps, because
  // the matrix reads from CrowdyJS toward this SDK and CrowdyJS has no method for them. When
  // CrowdyJS wraps one of these the class scan lists the method, and its entry here is
  // deleted with the wrapper, as signInQueue's was with the sign-in line (0.99.0, CrowdyJS
  // 18.45.0).
  ...classifyNames(
    'Mutation',
    ['beginSeatCheckout', 'issueSeatCode', 'redeemSeatCode', 'releaseSeat'],
    CATEGORY.BROWSER,
    "seat plans (Application API v2.98.0): a game server's or a plan holder's calls; neither SDK wraps them yet, and a caller sends its own document",
  ),
  // Studio / operator / Tebex management fields added after 0.99.0's published SDL snapshot:
  // none are wrapped by CrowdyJS or CrowdyCPP.
  ...classifyNames(
    'Query',
    ['apiCallLimit', 'apiUsageMeasure', 'orgApiCallLimit'],
    CATEGORY.BROWSER,
    'operator/Studio billing and API-call-limit policy reads; neither SDK wraps them',
  ),
  ...classifyNames(
    'Mutation',
    ['setApiCallLimit', 'setApiUsageMeasure', 'setOrgApiCallLimit', 'setServerCallBilling'],
    CATEGORY.BROWSER,
    'operator-only billing and API-call-limit policy mutations; the SDK wraps nothing for platform roles',
  ),
  ...classifyNames(
    'Query',
    ['appMemberRoles', 'appModerationActions', 'appPlayerModerationLookup', 'appTebexSeats', 'appTebexWebhookEvents'],
    CATEGORY.BROWSER,
    'Studio moderation and Tebex store management reads; neither SDK wraps them',
  ),
  ...classifyNames(
    'Mutation',
    ['setAppMemberRoles', 'unrevokeAppAccess'],
    CATEGORY.BROWSER,
    'Studio app-moderator role and access restoration mutations; neither SDK wraps them',
  ),
  ...classifyNames(
    'Query',
    ['playerSeats', 'seatPlans'],
    CATEGORY.BROWSER,
    "seat plans (Application API v2.98.0): the seat check and a holder's plans; neither SDK wraps them yet, and a caller sends its own document",
  ),
  // Subscription.udpNotifications is deliberately NOT classified. It used to be
  // a native waiver — the native Connection receives the gameplay notifications
  // directly — but CrowdyCPP subscribes to it for real since 0.20.0, selecting
  // only RealtimeConnectionEvent, because SERVER_DRAINING is delivered there and
  // nowhere else. A waiver on an implemented root field is a stale
  // classification, and the gate says so.
};


const METHOD_CLASSIFICATIONS = {
  // CrowdyJS 17.2.0 hosting + shell bridge, retired with Crowdy Games on
  // 2026-10-29 (see the root classifications).
  ...classifyNames(
    'HostingAPI',
    [
      'abandonPublish',
      'beginPublish',
      'claim',
      'completePublish',
      'game',
      'listed',
      'mine',
      'publishes',
      'setEnabled',
    ],
    CATEGORY.BROWSER,
    'wrapper over the Crowdy Games hosting roots, retired 2026-10-29; browser bundles only, no C++ wrapper is planned, and developers host their own games',
  ),
  ...classifyNames(
    'EmbeddedHost',
    ['close', 'current', 'hello', 'isFramed', 'navigate'],
    CATEGORY.BROWSER,
    'iframe/postMessage bridge to the Crowdy Games shell page, retired 2026-10-29; there was never a frame around a native client, and no C++ wrapper is planned',
  ),
  'PortalAPI.embeddedHostInfo': classification(
    CATEGORY.BROWSER,
    'answers whether the page runs inside the Crowdy Games shell iframe, retired 2026-10-29; a native client never did',
  ),
  // CrowdyJS 17.3.0: the GitHub card's "Create repository on GitHub" opens a
  // browser tab on github.com/new prefilled; same card, same exclusion.
  'CrowdyStudioController.createGitHubRepository': classification(
    CATEGORY.BROWSER,
    'Studio GitHub settings-pane card; opens a browser tab on GitHub, which no native host mounts',
  ),
  'CrowdyStudioController.bindGitHubRepo': classification(
    CATEGORY.BROWSER,
    'Studio GitHub settings-pane card; native host does not mount that card',
  ),
  'CrowdyStudioController.connectGitHub': classification(
    CATEGORY.BROWSER,
    'Studio GitHub settings-pane card; native host does not mount that card',
  ),
  'CrowdyStudioController.refreshFromGitHub': classification(
    CATEGORY.BROWSER,
    'Studio GitHub settings-pane card; native host does not mount that card',
  ),
  'CrowdyStudioController.refreshGitHubStatus': classification(
    CATEGORY.BROWSER,
    'Studio GitHub settings-pane card; native host does not mount that card',
  ),
  'CrowdyStudioController.unbindGitHub': classification(
    CATEGORY.BROWSER,
    'Studio GitHub settings-pane card; native host does not mount that card',
  ),
  // CrowdyJS added this wrapper in 15.4.0; CrowdyCPP has had the same mutation
  // since before the split, as `admin().setAppReservedThroughput`, named for the
  // schema field rather than shortened. Same mutation, same arguments, different
  // domain -- a native equivalent, not missing work. Reserving capacity is an
  // org-admin action either way and is not reachable with a player's token.
  'SharedEnvironmentAPI.setReservedThroughput': classification(
    CATEGORY.NATIVE,
    'admin().setAppReservedThroughput wraps the same mutation under the schema field name',
  ),
  'WorldClient.subscribe': classification(
    CATEGORY.NATIVE,
    'Connection handlers and WorldSession receive native UDP events',
  ),
  'PortalAPI.handleAuthorizeRequest': classification(
    CATEGORY.BROWSER,
    'Studio /authorize browser-page redirect handler; native uses authorization-code APIs',
  ),
  'PortalAPI.signIn': classification(
    CATEGORY.BROWSER,
    'hosted sign-in navigates the browser to Studio /authorize (ck-api v1.88.0); a native client sends no Origin header, signs in with auth().login and mints directly',
  ),
  'PortalAPI.handleSignInCallback': classification(
    CATEGORY.BROWSER,
    'the browser return leg of hosted sign-in (reads location.search, rewrites history); native uses exchangeCode with the code it received',
  ),
  'WorldSessionCore.on': classification(
    CATEGORY.NATIVE,
    'tick-driven WorldSession installs typed Connection handlers',
  ),
  'WorldSessionCore.onDispose': classification(
    CATEGORY.NATIVE,
    'RAII destruction replaces browser disposal callbacks',
  ),
  'WorldSessionCore.setSendTracker': classification(
    CATEGORY.NATIVE,
    'internal native WorldSession/ErrorStore wiring',
  ),
  'WorldSessionCore.trackSend': classification(
    CATEGORY.NATIVE,
    'internal native WorldSession/ErrorStore wiring',
  ),
  'HostTracker.beat': classification(
    CATEGORY.NATIVE,
    'WorldSession::tick performs the configured heartbeat',
  ),
  'LocalActorStore.patchState': classification(
    CATEGORY.NATIVE,
    'mutate the native state struct and call setState',
  ),
  'ActorInbox.decodeFailures': classification(
    CATEGORY.NATIVE,
    'native inbox retains bytes and leaves typed decoding to the caller',
  ),
  'ChannelInbox.decodeFailures': classification(
    CATEGORY.NATIVE,
    'native inbox retains bytes and leaves typed decoding to the caller',
  ),
  'EventRouter.decodeFailures': classification(
    CATEGORY.NATIVE,
    'native event router retains bytes and leaves typed decoding to the caller',
  ),
  'SocialKit.chat.onMessage': classification(
    CATEGORY.NATIVE,
    'WorldSession channel inbox / Connection channel handler',
  ),
  'RemoteActorStore.decodeFailures': classification(
    CATEGORY.NATIVE,
    'native actor stores retain bytes and leave typed decoding to the caller',
  ),
  // CrowdyJS 18.15.0: opcode 140 goes out too, on the binary relay only (no GraphQL mutation).
  'UdpAPI.sendGenericSpatial': classification(
    CATEGORY.NATIVE,
    'Connection::sendGenericSpatial sends GENERIC_SPATIAL_1 (140) natively (0.60.0); CrowdyJS sends it on the binary relay only, because the GraphQL API has no mutation for it',
  ),
  'KitError.from': classification(
    CATEGORY.NATIVE,
    'the SDK reports failures as replies, not exceptions: KitReply::from reads a hub\'s kit:<code>: refusal out of an ExecReply',
  ),
  'CrowdyStudioController.reloadProject': classification(
    CATEGORY.BROWSER,
    'the in-browser DSH agent edits project files out of band and the page reloads them into Monaco; a native editor owns its buffers',
  ),
  // CrowdyJS 18.23.0: the game editor for a Construct game's repository (CrowdyCPP 0.75.0
  // re-pin). Its draft lives in the page (IndexedDB overlay) and previews through the page's
  // content layer, and the agent harness that edits it runs in a browser worker. The batch read
  // and the atomic commit under it are portable and wrapped (CrowdyStudioGitHubAPI::getFiles and
  // commitFiles, and the layout's kind).
  ...classifyNames(
    'CrowdyStudioController',
    [
      'commitRepository',
      'discardRepositoryFiles',
      'draftStore',
      'openRepositoryFile',
      'refreshRepositoryMode',
      'reloadRepository',
      'resolveRepositoryConflict',
      'updateRepositoryFile',
      'whenEditorKnown',
    ],
    CATEGORY.BROWSER,
    "the game editor's browser draft (an IndexedDB overlay previewed through the page's content layer, edited by the in-browser agent); the native host has no such editor",
  ),
};

const CLASS_CLASSIFICATIONS = {
  UdpAPI: classification(
    CATEGORY.NATIVE,
    'browser GraphQL UDP proxy maps to the native replication client',
  ),
  BrowserSessionPkceStore: classification(
    CATEGORY.BROWSER,
    'browser sessionStorage helper; native applications own verifier persistence',
  ),
  CrowdyStudioDomShell: classification(
    CATEGORY.BROWSER,
    'Studio workspace shell owns DOM elements, browser events, and CSS layout',
  ),
  VirtualFileSystem: classification(
    CATEGORY.BROWSER,
    'bounded VFS is the Monaco/browser-language-worker workspace; native editors own their document model',
  ),
  VfsLimitError: classification(
    CATEGORY.BROWSER,
    'VFS limit errors belong to the Monaco/browser-language-worker workspace',
  ),
  WorkerMessageReader: classification(
    CATEGORY.BROWSER,
    'vscode-jsonrpc adapter transports messages through a browser Web Worker',
  ),
  WorkerMessageWriter: classification(
    CATEGORY.BROWSER,
    'vscode-jsonrpc adapter transports messages through a browser Web Worker',
  ),
  WorkerLanguageClient: classification(
    CATEGORY.BROWSER,
    'browser Rust LSP client owns Web Worker lifecycle and browser timers',
  ),
  CrowdyStudioEmbedDock: classification(
    CATEGORY.BROWSER,
    'embed dock owns window geometry, PointerEvent capture, ARIA, and localStorage',
  ),
  CrowdyStudioTextHud: classification(
    CATEGORY.BROWSER,
    'text HUD renders untrusted presentation output into game-owned DOM',
  ),
  CrowdyStudioEmbed: classification(
    CATEGORY.BROWSER,
    'embed panel owns responsive DOM chrome, focus trapping, and browser input suppression',
  ),
};

const METHOD_ALIASES = {
  // CrowdyJS 18.44.0 gives ExecConnection a toJSON (and Node's inspect hook) so that a
  // logged connection never shows its connect token. C++ prints nothing by itself;
  // describe() is the same line for a log: host, server, open, closed, subscriptions.
  'ExecConnection.toJSON': 'describe',
  // CrowdyJS 15.0.0 calls it `register`; C++ cannot, because `register` was a
  // reserved keyword until C++17 and reads badly beside `registerUser`'s async
  // twin. The pair became load-bearing when the dev-auth bypass was deleted and
  // password sign-in became the path an automated client uses.
  'AuthAPI.register': 'registerUser',
  // `throw` is a C++ keyword.
  'Duel.throw': 'throwHand',
  'ActorsAPI.delete': 'remove',
  'AvatarsAPI.delete': 'remove',
  'TeamsAPI.remove': 'remove',
  'ChannelsAPI.remove': 'remove',
  'StateAPI.delete': 'remove',
  'AppsAPI.app': 'get',
  'AppsAPI.appBySlug': 'getBySlug',
  'AppsAPI.myApps': 'mine',
  'AppAccessAPI.usersByApp': 'userAccessByApp',
  'AppAccessAPI.usersByAppConnection': 'userAccessConnection',
  'OrganizationsAPI.bySlug': 'getBySlug',
  // `delete` is a C++ keyword.
  'AgentsAPI.delete': 'remove',
  'ManagedPlayersAPI.delete': 'remove',
  'ManagedPlayersAPI.deleteMany': 'removeMany',
  'VoxelsAPI.delete': 'remove',
  'VoxelsAPI.deleteUntilComplete': 'removeUntilComplete',
  'OrganizationsAPI.setMemberRoles': 'updateMemberRoles',
  'PaymentsAPI.capturePaypal': 'capturePaypalCheckout',
  'PaymentsAPI.create': 'createCheckout',
  'PaymentsAPI.mine': 'myCheckouts',
  'PaymentsAPI.mineConnection': 'myCheckoutsConnection',
  'SharedEnvironmentAPI.autoBilling': 'orgAutoBilling',
  'SharedEnvironmentAPI.freeAppQuota': 'orgFreeAppQuota',
  'SharedEnvironmentAPI.paymentMethods': 'orgPaymentMethods',
  'AvatarStateStore.publicState': 'identityState',
  'ChunkStore.confirmedAt': 'confirmedAtMs',
  'ChunkStore.get': 'find',
  'HostTracker.isHost': 'amIHost',
  'RemoteActorLane.count': 'size',
  'RemoteActorLane.get': 'find',
  'RemoteActorStore.count': 'size',
  'RemoteActorStore.get': 'find',
};

const ASYNC_TWIN_WAIVERS = {
  'AuthAPI.getToken':
    'local AuthState read completes synchronously without transport work',
  'AuthAPI.setToken':
    'local AuthState write completes synchronously without transport work',
  'PortalAPI.adoptAppToken':
    'local AuthState write completes synchronously without transport work',
  'PortalAPI.beginEntry':
    'native PKCE generation and URL construction are synchronous local work',
  'ExecAPI.waitForBuild':
    'a blocking poll over buildStatus; an event loop polls buildStatusAsync on its own timer',
  'ExecAPI.waitForModBuild':
    'a blocking poll over modBuildStatus; an event loop polls modBuildStatusAsync on its own timer',
  'VoxelsAPI.deleteUntilComplete':
    'a blocking loop over remove(); an event loop calls removeAsync again until the answer is complete',
};

const CLASS_MAP = {
  AuthAPI: 'AuthAPI',
  DiscoveryDomain: 'DiscoveryAPI',
  UsersAPI: 'UsersAPI',
  PortalAPI: 'PortalAPI',
  ServerStatusAPI: 'ServerStatusAPI',
  ChunksAPI: 'ChunksAPI',
  VoxelsAPI: 'VoxelsAPI',
  ActorsAPI: 'ActorsAPI',
  AvatarsAPI: 'AvatarsAPI',
  StateAPI: 'StateAPI',
  HostAPI: 'HostAPI',
  TeleportAPI: 'TeleportAPI',
  InputLogAPI: 'InputLogAPI',
  TeamsAPI: 'TeamsAPI',
  ChannelsAPI: 'ChannelsAPI',
  GameAppsAPI: 'GameAppsAPI',
  MarketplaceAPI: 'MarketplaceAPI',
  PlayerWalletAPI: 'PlayerWalletAPI',
  PlatformAPI: 'PlatformAPI',
  OrganizationsAPI: 'OrganizationsAPI',
  ManagedPlayersAPI: 'ManagedPlayersAPI',
  AppsAPI: 'AppsAPI',
  AppAccessAPI: 'AppAccessAPI',
  BillingAPI: 'BillingAPI',
  PaymentsAPI: 'PaymentsAPI',
  QuotasAPI: 'QuotasAPI',
  UsageAPI: 'UsageAPI',
  SharedEnvironmentAPI: 'SharedEnvironmentAPI',
  WorldClient: 'WorldClient',
  ActorClient: 'ActorClient',
  SocialKit: 'SocialKit',
  LocalActorStore: 'LocalActorStore',
  RemoteActorStore: 'RemoteActorStore',
  ChannelInbox: 'Inbox',
  ActorInbox: 'Inbox',
  EventRouter: 'EventRouter',
  HostTracker: 'WorldSession',
  SaveStateStore: 'SaveStateStore',
  AvatarStateStore: 'AvatarStateStore',
  WorldSessionCore: 'WorldSession',
  ChunkStore: 'ChunkStore',
  ErrorStore: 'ErrorStore',
  RemoteActorLane: 'RemoteActorLane',
  CrowdyStudioAPI: 'CrowdyStudioAPI',
  CrowdyStudioGitHubTransport: 'CrowdyStudioGitHubAPI',
  CrowdyStudioController: 'CrowdyStudioController',
  StudioLayoutController: 'StudioLayoutController',
};

// The strict class map used to pin PlayerControlGate -> NativePlayerControlGate;
// both went with the Crowdy Agent orchestrator (CrowdyJS 16 / CrowdyCPP 0.34.0).
const STRICT_CLASS_MAPS = Object.freeze({});

const CROSS_CUTTING_EXPORT_MODULES = {
  // The connection-machinery modules CrowdyJS 14 added. Listing them is the
  // point: this audit only inspects modules named here, so until they were
  // added, a new export in any of them was invisible to the gate — and these
  // four are exactly where endpoint mobility lives.
  'src/datacenter-redirect.ts': exportModule(
    ['DatacenterMove', 'moveFromError', 'moveFromErrors'],
    CATEGORY.NATIVE,
    'redirect parsing has a header equivalent with the same decision order',
    {
      DatacenterMove: 'DatacenterMove',
      moveFromError: 'moveFromError',
      moveFromErrors: 'moveFromErrors',
    },
    'include/crowdy/graphql/datacenter_redirect.hpp',
  ),
  'src/bootstrap-rediscover.ts': exportModule(
    ['BootstrapRediscoverOptions', 'REDISCOVER_PROBE_TIMEOUT_MS', 'createBootstrapRediscover'],
    CATEGORY.NATIVE,
    'bootstrap re-discovery is built into the client from ClientConfig::discoveryUrl; its question waits graphql::kRediscoverProbeTimeoutMs at most (10 s, 0.96.0)',
    {
      BootstrapRediscoverOptions: 'RediscoveredEndpoint',
      REDISCOVER_PROBE_TIMEOUT_MS: 'kRediscoverProbeTimeoutMs',
      createBootstrapRediscover: 'RediscoverCoordinator',
    },
    'include/crowdy/graphql/rediscover.hpp',
  ),
  // CrowdyJS 18.42.0: the one rule for an address a server names, and the addresses a
  // client could not reach. Neither is exported from the package root; both are the same
  // rule here, phrase for phrase and number for number.
  'src/estate.ts': exportModule(
    ['isSameEstate', 'mayFollow', 'whyNotFollow'],
    CATEGORY.NATIVE,
    'graphql::isSameEstate, whyNotFollow and mayFollow in crowdy/graphql/estate.hpp: the same estate, an IP literal only to itself, never from https or wss to http or ws (0.96.0). This SDK also refuses userinfo, a backslash, a space, a control character and a host with an empty label, which CrowdyJS leaves to new URL()',
    {
      isSameEstate: 'isSameEstate',
      mayFollow: 'mayFollow',
      whyNotFollow: 'whyNotFollow',
    },
    'include/crowdy/graphql/estate.hpp',
  ),
  'src/unreachable-addresses.ts': exportModule(
    ['UNREACHABLE_ADDRESSES_MAX', 'UNREACHABLE_ADDRESS_FORGET_MS', 'UnreachableAddresses', 'addressKey'],
    CATEGORY.NATIVE,
    'graphql::UnreachableAddresses and addressKey in crowdy/graphql/rediscover.hpp: at most kMaxAddresses (8) addresses, each forgotten kForgetAfterMs (5 minutes) after it was last reported, keyed by host and the port when it is not the scheme\'s own (0.96.0)',
    {
      UNREACHABLE_ADDRESSES_MAX: 'kMaxAddresses',
      UNREACHABLE_ADDRESS_FORGET_MS: 'kForgetAfterMs',
      UnreachableAddresses: 'UnreachableAddresses',
      addressKey: 'addressKey',
    },
    'include/crowdy/graphql/rediscover.hpp',
  ),
  'src/rediscover.ts': exportModule(
    ['MintCapablePortal', 'createMintRediscover'],
    CATEGORY.NATIVE,
    'mint-based re-discovery is any RediscoverFn calling portal().mintAppToken',
    {
      MintCapablePortal: 'PortalAPI',
      createMintRediscover: 'RediscoverFn',
    },
    {
      MintCapablePortal: 'include/crowdy/domains/portal.hpp',
      createMintRediscover: 'include/crowdy/graphql/rediscover.hpp',
    },
  ),
  'src/session.ts': exportModule(
    [
      'SessionListener',
      'SessionStore',
      'TokenStore',
      'BrowserLocalStorageTokenStore',
    ],
    CATEGORY.NATIVE,
    'token persistence maps to ITokenStore/AuthState; the localStorage backing is browser-only but its KEY SPLIT is mirrored by FileTokenStore',
    {
      SessionListener: 'onChange',
      SessionStore: 'AuthState',
      TokenStore: 'ITokenStore',
      BrowserLocalStorageTokenStore: 'FileTokenStore',
    },
    'include/crowdy/graphql/auth_state.hpp',
  ),
  'src/crowdy-studio/layout.ts': exportModule(
    [
      'STUDIO_LAYOUT_STORAGE_KEY',
      'STUDIO_PANE_IDS',
      'StudioLayoutController',
      'StudioLayoutControllerOptions',
      'StudioLayoutListener',
      'StudioLayoutState',
      'StudioLayoutStorage',
      'StudioPaneId',
      'StudioPaneSizeRange',
      'clampStudioPaneSize',
      'studioPaneSizeRange',
    ],
    CATEGORY.NATIVE,
    'headless pane state has an installed crowdy/studio/layout.hpp equivalent',
    {
      STUDIO_LAYOUT_STORAGE_KEY: 'STUDIO_LAYOUT_STORAGE_KEY',
      STUDIO_PANE_IDS: 'STUDIO_PANE_IDS',
      StudioLayoutController: 'StudioLayoutController',
      StudioLayoutControllerOptions: 'StudioLayoutControllerOptions',
      StudioLayoutListener: 'StudioLayoutListener',
      StudioLayoutState: 'StudioLayoutState',
      StudioLayoutStorage: 'ICrowdyStudioLayoutStorage',
      StudioPaneId: 'StudioPaneId',
      StudioPaneSizeRange: 'StudioPaneSizeRange',
      clampStudioPaneSize: 'clampStudioPaneSize',
      studioPaneSizeRange: 'studioPaneSizeRange',
    },
    'include/crowdy/studio/layout.hpp',
  ),
  'src/crowdy-studio/github/layout.ts': exportModule(
    [
      'trimSlash',
      'joinRepo',
      'underRoot',
      'studioFileToRepoPath',
      'repoPathToStudioFile',
      'isRustAuthoringPath',
    ],
    CATEGORY.NATIVE,
    'repository path arithmetic has an installed crowdy/studio/github_layout.hpp equivalent',
    {
      trimSlash: 'trimSlash',
      joinRepo: 'joinRepo',
      underRoot: 'underRoot',
      studioFileToRepoPath: 'studioFileToRepoPath',
      repoPathToStudioFile: 'repoPathToStudioFile',
      isRustAuthoringPath: 'isRustAuthoringPath',
    },
    'include/crowdy/studio/github_layout.hpp',
  ),
  'src/crowdy-studio/editor.ts': exportModule(
    [
      'CrowdyStudioEditorAdapter',
      'CrowdyStudioEditorCallbacks',
      'CrowdyStudioEditorMode',
    ],
    CATEGORY.NATIVE,
    'portable editor adapter contract maps to the native editor bridge seam',
    {
      CrowdyStudioEditorAdapter: 'ICrowdyStudioEditorAdapter',
      CrowdyStudioEditorCallbacks: 'CrowdyStudioEditorCallbacks',
      CrowdyStudioEditorMode: 'CrowdyStudioEditorMode',
    },
    'include/crowdy/studio/editor.hpp',
  ),
  'src/crowdy-studio/mount.ts': exportModule(
    [
      'CrowdyStudioHandle',
      'MountCrowdyStudioDshOptions',
      'MountCrowdyStudioOptions',
      'mountCrowdyStudio',
      'observeCrowdyStudioEditorLayout',
    ],
    CATEGORY.BROWSER,
    'mount surface owns DOM hosts, ResizeObserver, Monaco, the textarea fallback and the in-browser DSH agent pane',
  ),
  'src/crowdy-studio/monaco-editor.ts': exportModule(
    [
      'MonacoCrowdyStudioEditorOptions',
      'createMonacoCrowdyStudioEditor',
      'isCurrentDiagnosticVersion',
    ],
    CATEGORY.BROWSER,
    'Monaco adapter and its VFS/LSP worker are browser editor infrastructure',
  ),
  'src/crowdy-studio/dom-shell.ts': exportModule(
    ['CrowdyStudioDomShell', 'CrowdyStudioDomShellOptions', 'StudioDockPane'],
    CATEGORY.BROWSER,
    'workspace rendering, menus, panes, the dock pane slot and browser events belong to the DOM shell',
  ),
  'src/crowdy-studio/splitter.ts': exportModule(
    [
      'PaneSplitterHandle',
      'PaneSplitterOptions',
      'PaneSplitterRange',
      'createPaneSplitter',
    ],
    CATEGORY.BROWSER,
    'splitter is PointerEvent, keyboard, ARIA, and HTMLElement behavior',
  ),
  'src/crowdy-studio/textarea-editor.ts': exportModule(
    ['createTextareaCrowdyStudioEditor'],
    CATEGORY.BROWSER,
    'fallback editor creates and drives browser textarea elements',
  ),
  'src/crowdy-studio/styles.ts': exportModule(
    ['CROWDY_STUDIO_STYLES'],
    CATEGORY.BROWSER,
    'workspace presentation is CSS text injected into a browser document',
  ),
  'src/live-coding/vfs.ts': exportModule(
    [
      'DEFAULT_VFS_LIMITS',
      'VfsLimitError',
      'VirtualDocument',
      'VirtualFileSystem',
      'VirtualFileSystemLimits',
      'offsetAt',
    ],
    CATEGORY.BROWSER,
    'VFS is the bounded Monaco/browser-language-worker document workspace',
  ),
  'src/live-coding/worker-transport.ts': exportModule(
    [
      'Disposable',
      'LanguageWorkerLike',
      'WorkerLanguageClient',
      'WorkerLanguageClientOptions',
      'WorkerMessageReader',
      'WorkerMessageWriter',
      'createDefaultRustLanguageWorker',
      'isWorkerLspMessage',
    ],
    CATEGORY.BROWSER,
    'worker transport binds vscode-jsonrpc to browser Web Worker messaging',
  ),
  'src/crowdy-studio/embed/dock.ts': exportModule(
    [
      'CROWDY_STUDIO_EMBED_DEFAULT_DOCK_RATIO',
      'CROWDY_STUDIO_EMBED_DOCK_WIDTH_STORAGE_KEY',
      'CROWDY_STUDIO_EMBED_MIN_DOCK_WIDTH_PX',
      'CROWDY_STUDIO_EMBED_MIN_GAME_WIDTH_PX',
      'CROWDY_STUDIO_EMBED_NARROW_BREAKPOINT_PX',
      'CROWDY_STUDIO_EMBED_SPLITTER_WIDTH_PX',
      'CrowdyStudioEmbedDock',
      'CrowdyStudioEmbedDockStorage',
      'CrowdyStudioEmbedDockWidthRange',
      'addBodyClass',
      'clampCrowdyStudioEmbedDockWidth',
      'crowdyStudioEmbedDockWidthRange',
      'removeBodyClass',
    ],
    CATEGORY.BROWSER,
    'embed dock owns viewport geometry, DOM classes, pointer capture, ARIA, and localStorage',
  ),
  'src/crowdy-studio/embed/embed-styles.ts': exportModule(
    ['CROWDY_STUDIO_EMBED_STYLES', 'ensureCrowdyStudioEmbedStyles'],
    CATEGORY.BROWSER,
    'embed presentation is CSS text injected into a browser document',
  ),
  'src/crowdy-studio/embed/hud-layer.ts': exportModule(
    ['CrowdyStudioHudEntry', 'CrowdyStudioTextHud'],
    CATEGORY.BROWSER,
    'HUD layer renders text-only player presentation into game-owned DOM',
  ),
  // CrowdyJS 16: the Studio agent pane. Everything here is a same-origin
  // iframe, a BroadcastChannel and DOM chrome around the in-browser DeepSeek
  // Harness; a native engine has no counterpart (see docs/native-agent-api.md).
  'src/crowdy-dsh/pane.ts': exportModule(
    ['CROWDY_STUDIO_DSH_STYLES', 'CrowdyStudioDshPane', 'CrowdyStudioDshPaneOptions'],
    CATEGORY.BROWSER,
    'agent pane is an iframe hosting the harness web UI plus DOM chrome (notice, capture button, spend line)',
  ),
  'src/crowdy-dsh/bridge.ts': exportModule(
    [
      'CrowdyStudioDshGridHost',
      'CrowdyStudioDshHost',
      'StudioDshBridge',
      'StudioDshBridgeOptions',
      'StudioDshBridgeStatus',
      'renderSettingsYaml',
    ],
    CATEGORY.BROWSER,
    'page half of the page/worker BroadcastChannel bridge; runs Studio actions for the harness with the player\'s browser authority',
  ),
  'src/crowdy-dsh/protocol.ts': exportModule(
    [
      'CROWDY_DSH_PROTOCOL_VERSION',
      'DshBootMessage',
      'DshBridgeFrame',
      'DshBridgeMethod',
      'DshBridgeRequestMap',
      'DshBridgeSide',
      'DshBuildResult',
      'DshDiagnostic',
      // 18.23.0: the game editor's draft over bridge protocol v5.
      'DSH_DRAFT_ERROR_CODES',
      'DshDraftCommitResult',
      'DshDraftEntry',
      'DshDraftFileText',
      'DshDraftPrecondition',
      'DshDraftTree',
      'DshDraftWriteResult',
      'DshPreviewStatus',
      'DshSkillSummary',
      'DshStudioMode',
      'DshFrameMessage',
      'DshGridContext',
      'DshGridProgramStatus',
      'DshPageEventMap',
      'DshProjectSource',
      'DshProjectSummary',
      'DshRuntimeStatus',
      'DshScreenshotResult',
      'DshWorkerEventMap',
      'isDshBridgeFrame',
      'isDshFrameMessage',
    ],
    CATEGORY.BROWSER,
    'wire protocol between a browser page and a Web Worker; no native transport carries it',
  ),
  'src/crowdy-dsh/transport.ts': exportModule(
    [
      'CrowdyStudioDshTransport',
      'CrowdyStudioModelCatalogEntry',
      'CrowdyStudioModelUsage',
      'CrowdyStudioModelUsageEntry',
      'CrowdyStudioProviderConsent',
    ],
    CATEGORY.BROWSER,
    'pane-side reads of consent, catalog and usage; natively they are CrowdyStudioAgentAPI::providerConsent, modelUsage and, since 0.86.0, models (the catalog)',
  ),
  'src/crowdy-studio/embed/panel.ts': exportModule(
    [
      'CrowdyStudioEmbed',
      'CrowdyStudioEmbedContext',
      'CrowdyStudioEmbedDshOptions',
      'CrowdyStudioEmbedDisplayMode',
      'CrowdyStudioEmbedHandle',
      'CrowdyStudioEmbedOptions',
      'CrowdyStudioEmbedServices',
      'CrowdyStudioEmbedTargetPermission',
      'CrowdyStudioEmbedTargetPermissions',
      'createCrowdyStudioEmbed',
    ],
    CATEGORY.BROWSER,
    'embed panel owns responsive DOM docking, modal focus, and gameplay-input suppression',
  ),
  // CrowdyJS 17.14.0: ck-exec mods' CLIENT halves. The ExecAPI operations are
  // portable and wrapped (0.49.0, with modClientArtifactBytes' digest, ABI and
  // summary checks). What runs the module is not: these three modules host
  // player WASM in the page's glue Web Worker, and CrowdyCPP has no WASM runtime.
  'src/grid-mods/exec-client-halves.ts': exportModule(
    [
      'ExecClientHalfBroker',
      'ExecClientHalfError',
      'ExecClientHalfPrompt',
      'ExecClientHalfStopReason',
      'ExecClientHalves',
      'ExecClientHalvesGrid',
      'ExecClientHalvesOptions',
    ],
    CATEGORY.BROWSER,
    'runs the CLIENT halves a grid serves in browser Web Workers through PlayerCodeBroker; a native engine drives exec().gridClientMods, consentClientMod / trustAuthor and modClientArtifactBytes into its own sandbox',
  ),
  'src/player-runtime/player-code-broker.ts': exportModule(
    [
      'EXEC_CLIENT_HOST_CALLS',
      'PLAYER_CODE_INVOKE_MAX_BYTES',
      'PLAYER_CODE_LOG_LINES_PER_SECOND',
      'PLAYER_CODE_LOG_MAX_CHARS',
      'PlayerCodeBroker',
      'PlayerCodeBrokerOptions',
      'PlayerCodeEngine',
      'PlayerCodeGridBounds',
      'PlayerCodeHostCall',
      'PlayerCodeLogLevel',
      'PlayerCodeLogLine',
      'PlayerCodePresentation',
      'PlayerCodeWorkerLike',
    ],
    CATEGORY.BROWSER,
    'page-side broker for player WASM in the browser glue Web Worker (worker lifecycle, host-call allowlists, rate caps, watchdogs, the bounded crowdy::log lines and handle_invoke calls); a native sandbox bounds a CLIENT half by the consented summary in ExecModClientArtifactBytes',
  ),
  // CrowdyJS 18.0.0 moved the broker's allowlist into its own module.
  'src/player-runtime/client-host-calls.ts': exportModule(
    ['EXEC_CLIENT_HOST_CALLS'],
    CATEGORY.BROWSER,
    'the browser broker\'s deny-by-default host-call allowlist, from the generated host catalog; a native sandbox lets a CLIENT half call only the consented summary\'s hostFunctions',
  ),
  // CrowdyJS 18.7.0 / CrowdyCPP 0.60.0: the voice payload convention (a 10-byte header in the
  // audio payload, a packetizer and a jitter buffer). Both SDKs implement it byte for byte and
  // replay CrowdyJS's test/unit/fixtures/voice-frames.json (copied to
  // tools/parity/fixtures/voice-frames.json; tests/parity/voice-frames-fixture.test.mjs holds the
  // copy to the pin), so every export has its native name in one header.
  'src/media/voice-frames.ts': exportModule(
    [
      'MAX_VOICE_FRAME_BYTES',
      'VOICE_HEADER_BYTES',
      'VOICE_HEADER_VERSION',
      'VOICE_JITTER_MAX_FRAMES',
      'VOICE_RESET_AFTER_MS',
      'VOICE_TARGET_DELAY_MS',
      'VoiceCodec',
      'VoiceFlag',
      'VoiceHeader',
      'VoiceJitterBuffer',
      'VoiceJitterBufferOptions',
      'VoicePacket',
      'VoicePacketizer',
      'VoicePacketizerOptions',
      'VoicePlayout',
      'VoicePushResult',
      'decodeVoicePacket',
      'encodeVoiceHeader',
      'encodeVoicePacket',
      'voiceClockRate',
      'voiceSamplesPerFrame',
      'voiceSeqDiff',
    ],
    CATEGORY.NATIVE,
    'the voice payload convention has an installed crowdy/media/voice_frames.hpp equivalent that replays the same fixture (out-of-range jitter options are clamped where CrowdyJS throws RangeError)',
    {
      MAX_VOICE_FRAME_BYTES: 'kMaxVoiceFrameBytes',
      VOICE_HEADER_BYTES: 'kVoiceHeaderBytes',
      VOICE_HEADER_VERSION: 'kVoiceHeaderVersion',
      VOICE_JITTER_MAX_FRAMES: 'kVoiceJitterMaxFrames',
      VOICE_RESET_AFTER_MS: 'kVoiceResetAfterMs',
      VOICE_TARGET_DELAY_MS: 'kVoiceTargetDelayMs',
      VoiceCodec: 'VoiceCodec',
      VoiceFlag: 'VoiceFlag',
      VoiceHeader: 'VoiceHeader',
      VoiceJitterBuffer: 'VoiceJitterBuffer',
      VoiceJitterBufferOptions: 'VoiceJitterBufferOptions',
      VoicePacket: 'VoicePacket',
      VoicePacketizer: 'VoicePacketizer',
      VoicePacketizerOptions: 'VoicePacketizerOptions',
      VoicePlayout: 'VoicePlayout',
      VoicePushResult: 'VoicePushResult',
      decodeVoicePacket: 'decodeVoicePacket',
      encodeVoiceHeader: 'encodeVoiceHeader',
      encodeVoicePacket: 'encodeVoicePacket',
      voiceClockRate: 'voiceClockRate',
      voiceSamplesPerFrame: 'voiceSamplesPerFrame',
      voiceSeqDiff: 'voiceSeqDiff',
    },
    'include/crowdy/media/voice_frames.hpp',
  ),
  // CrowdyJS 18.0.2 bounds what the glue copies out of a module (host-call requests, state
  // blobs, invoke replies); a native sandbox bounds its own copies.
  'src/player-runtime/glue-runtime.ts': exportModule(
    [
      'EXEC_CLIENT_ABI_IMPORTS',
      'GLUE_HOST_CALL_REQUEST_MAX_BYTES',
      'GLUE_HOST_FUNCTIONS',
      'GLUE_INVOKE_REPLY_MAX_BYTES',
      'GLUE_LOG_MAX_BYTES',
      'GLUE_STATE_MAX_BYTES',
      'GlueDispatchResult',
      'GlueInitMessage',
      'GlueRuntime',
      'GlueRuntimeOptions',
      'GuestExports',
      'parseFuelBudget',
      'runWithWatchdog',
    ],
    CATEGORY.BROWSER,
    'glue that instantiates player WASM inside the browser Web Worker (CLIENT ABI imports, ck_fuel, watchdog); a native sandbox implements CLIENT ABI kExecClientAbiVersion itself',
  ),
  // CrowdyJS 18.40.0 / CrowdyCPP 0.94.0: fleet sessions, for an organization's own game
  // servers. CrowdyJS keeps them in three modules outside the class scan (the wire codecs in
  // the root entry, the session and its socket in the Node entry `/fleet`); here they are
  // one class over Connection. FleetSessionsAPI and the ExecAPI / ExecConnection server
  // calls are in src/domains, so the class scan lists them.
  'src/fleet-wire.ts': exportModule(
    [
      'FLEET_CARRY_CLOCK_TOLERANCE_MS',
      'FLEET_CARRY_PAYLOAD_BYTES',
      'FLEET_CARRY_PROOF_LABEL',
      'FLEET_CARRY_RESULT_BYTES',
      'FLEET_MAX_DATAGRAM_BYTES',
      'FLEET_MAX_DELIVERY_PLAYERS',
      'FLEET_NAMED_REFUSAL_BYTES',
      'FLEET_PLAYER_CHANGED_BYTES',
      'FLEET_REFUSAL_BYTES',
      'FLEET_RELEASED_BYTES',
      'FLEET_TOKEN_CHARS',
      'FleetCarryInput',
      'FleetCarryResultFrame',
      'FleetCarryStatus',
      'FleetDatagram',
      'FleetDeliveryFrame',
      'FleetId',
      'FleetInbound',
      'FleetParseOptions',
      'FleetPlayerChange',
      'FleetPlayerChangedFrame',
      'FleetRefusalFrame',
      'FleetReleaseReason',
      'FleetReleasedFrame',
      'SessionReleaseReason',
      'carriedPlayerContext',
      'createFleetSignContext',
      'fleetCarryProof',
      'parseFleetCarryResult',
      'parseFleetDatagram',
      'parseFleetDelivery',
      'parseFleetPlayerChanged',
      'parseFleetRefusal',
      'parseFleetReleased',
      'serializeFleetCarry',
      'serializeFleetRelease',
    ],
    CATEGORY.NATIVE,
    'the wire of messages 49 to 53 is namespace wire::fleet in crowdy/wire/protocol.hpp and the fleet codecs in crowdy/wire/codec.hpp (golden bytes in wire_test); a sign context is the game token id and the Token64 every encoder takes, and a whole datagram is read by FleetSession, which verifies it (verifySignedBundle, verifyFleetFrame, verifyBoundControl) and hands it to FleetHandlers',
    {
      FLEET_CARRY_CLOCK_TOLERANCE_MS: 'kCarryClockToleranceMs',
      FLEET_CARRY_PAYLOAD_BYTES: 'kCarryPayloadSize',
      FLEET_CARRY_PROOF_LABEL: 'kCarryProofLabel',
      FLEET_CARRY_RESULT_BYTES: 'kCarryResultSize',
      FLEET_MAX_DATAGRAM_BYTES: 'kMaxReceiveDatagramSize',
      FLEET_MAX_DELIVERY_PLAYERS: 'kMaxDeliveryRecipients',
      FLEET_NAMED_REFUSAL_BYTES: 'kNamedGenericErrorSize',
      FLEET_PLAYER_CHANGED_BYTES: 'kPlayerChangedSize',
      FLEET_REFUSAL_BYTES: 'kGenericErrorSize',
      FLEET_RELEASED_BYTES: 'kReleasedSize',
      FLEET_TOKEN_CHARS: 'kTokenOctets',
      FleetCarryInput: 'encodeFleetCarryPayload',
      FleetCarryResultFrame: 'FleetCarryResultView',
      FleetCarryStatus: 'FleetCarryStatus',
      FleetDatagram: 'Stats',
      FleetDeliveryFrame: 'FleetDeliveryView',
      FleetId: 'int64_t',
      FleetInbound: 'FleetHandlers',
      FleetParseOptions: 'verifyBoundControl',
      FleetPlayerChange: 'FleetPlayerChange',
      FleetPlayerChangedFrame: 'FleetPlayerChangedView',
      FleetRefusalFrame: 'FleetRefusalView',
      FleetReleaseReason: 'FleetReleaseReason',
      FleetReleasedFrame: 'FleetReleasedView',
      SessionReleaseReason: 'ReleaseReason',
      carriedPlayerContext: 'encodeLongSpatial',
      createFleetSignContext: 'Token64',
      fleetCarryProof: 'fleetCarryProof',
      parseFleetCarryResult: 'parseFleetCarryResult',
      parseFleetDatagram: 'verifyFleetFrame',
      parseFleetDelivery: 'parseFleetDelivery',
      parseFleetPlayerChanged: 'parseFleetPlayerChanged',
      parseFleetRefusal: 'parseFleetRefusal',
      parseFleetReleased: 'parseFleetReleased',
      serializeFleetCarry: 'encodeFleetCarryPayload',
      serializeFleetRelease: 'encodeFleetReleasePayload',
    },
    {
      FLEET_CARRY_CLOCK_TOLERANCE_MS: 'include/crowdy/wire/protocol.hpp',
      FLEET_CARRY_PAYLOAD_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_CARRY_PROOF_LABEL: 'include/crowdy/wire/protocol.hpp',
      FLEET_CARRY_RESULT_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_MAX_DATAGRAM_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_MAX_DELIVERY_PLAYERS: 'include/crowdy/wire/protocol.hpp',
      FLEET_NAMED_REFUSAL_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_PLAYER_CHANGED_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_REFUSAL_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_RELEASED_BYTES: 'include/crowdy/wire/protocol.hpp',
      FLEET_TOKEN_CHARS: 'include/crowdy/wire/protocol.hpp',
      FleetCarryInput: 'include/crowdy/wire/codec.hpp',
      FleetCarryResultFrame: 'include/crowdy/wire/codec.hpp',
      FleetCarryStatus: 'include/crowdy/replication/fleet_session.hpp',
      FleetDatagram: 'include/crowdy/replication/fleet_session.hpp',
      FleetDeliveryFrame: 'include/crowdy/wire/codec.hpp',
      FleetId: 'include/crowdy/replication/fleet_session.hpp',
      FleetInbound: 'include/crowdy/replication/fleet_session.hpp',
      FleetParseOptions: 'include/crowdy/wire/codec.hpp',
      FleetPlayerChange: 'include/crowdy/wire/protocol.hpp',
      FleetPlayerChangedFrame: 'include/crowdy/wire/codec.hpp',
      FleetRefusalFrame: 'include/crowdy/wire/codec.hpp',
      FleetReleaseReason: 'include/crowdy/replication/fleet_session.hpp',
      FleetReleasedFrame: 'include/crowdy/wire/codec.hpp',
      SessionReleaseReason: 'include/crowdy/wire/protocol.hpp',
      carriedPlayerContext: 'include/crowdy/wire/codec.hpp',
      createFleetSignContext: 'include/crowdy/wire/codec.hpp',
      fleetCarryProof: 'include/crowdy/wire/codec.hpp',
      parseFleetCarryResult: 'include/crowdy/wire/codec.hpp',
      parseFleetDatagram: 'include/crowdy/wire/codec.hpp',
      parseFleetDelivery: 'include/crowdy/wire/codec.hpp',
      parseFleetPlayerChanged: 'include/crowdy/wire/codec.hpp',
      parseFleetRefusal: 'include/crowdy/wire/codec.hpp',
      parseFleetReleased: 'include/crowdy/wire/codec.hpp',
      serializeFleetCarry: 'include/crowdy/wire/codec.hpp',
      serializeFleetRelease: 'include/crowdy/wire/codec.hpp',
    },
  ),
  'src/fleet/session.ts': exportModule(
    [
      'ActorNotPresent',
      'FLEET_TABLE_MARGIN',
      'FleetCarryOutcome',
      'FleetCarryResult',
      'FleetHandlers',
      'FleetNotCarriedError',
      'FleetPlayer',
      'FleetPlayerChanged',
      'FleetPlayerToken',
      'FleetPlayers',
      'FleetReleased',
      'FleetSendRefused',
      'FleetSession',
      'FleetSessionConfig',
      'FleetSessionGrant',
      'FleetSessionStats',
      'FleetSessionStatus',
      'FleetSpeakerChange',
      'KEEPALIVE_ANSWER_WAIT_MS',
      'NOT_PRESENT_IDLE_MS',
      'NotPresentEnd',
    ],
    CATEGORY.NATIVE,
    'replication::FleetSession (crowdy/replication/fleet_session.hpp) is the same session over Connection: carry, release, every send for a carried player, refreshDue and applyRefresh, with results and notifications delivered from poll(). A send for a player who is not carried returns Errc::NotCarried, and the table has CrowdyJS\'s cap (fleet-session-table-cap below)',
    {
      ActorNotPresent: 'ActorNotPresent',
      KEEPALIVE_ANSWER_WAIT_MS: 'kKeepaliveAnswerWaitMs',
      NOT_PRESENT_IDLE_MS: 'kNotPresentIdleMs',
      NotPresentEnd: 'NotPresentEnd',
      FLEET_TABLE_MARGIN: 'kFleetTableMargin',
      FleetCarryOutcome: 'FleetCarryStatus',
      FleetCarryResult: 'FleetCarryResult',
      FleetHandlers: 'FleetHandlers',
      FleetNotCarriedError: 'NotCarried',
      FleetPlayer: 'FleetPlayer',
      FleetPlayerChanged: 'FleetPlayerChanged',
      FleetSendRefused: 'FleetSendRefused',
      FleetPlayerToken: 'PlayerToken',
      FleetPlayers: 'FleetRecipients',
      FleetReleased: 'FleetReleased',
      FleetSession: 'FleetSession',
      FleetSessionConfig: 'FleetConfig',
      FleetSessionGrant: 'FleetSessionResponse',
      FleetSessionStats: 'Stats',
      FleetSessionStatus: 'ConnState',
      FleetSpeakerChange: 'SpeakerList',
    },
    {
      ActorNotPresent: 'include/crowdy/replication/types.hpp',
      KEEPALIVE_ANSWER_WAIT_MS: 'include/crowdy/replication/types.hpp',
      NOT_PRESENT_IDLE_MS: 'include/crowdy/replication/types.hpp',
      NotPresentEnd: 'include/crowdy/replication/types.hpp',
      FLEET_TABLE_MARGIN: 'include/crowdy/replication/fleet_session.hpp',
      FleetCarryOutcome: 'include/crowdy/replication/fleet_session.hpp',
      FleetCarryResult: 'include/crowdy/replication/fleet_session.hpp',
      FleetHandlers: 'include/crowdy/replication/fleet_session.hpp',
      FleetNotCarriedError: 'include/crowdy/core/result.hpp',
      FleetPlayer: 'include/crowdy/replication/fleet_session.hpp',
      FleetPlayerChanged: 'include/crowdy/replication/fleet_session.hpp',
      FleetSendRefused: 'include/crowdy/replication/fleet_session.hpp',
      FleetPlayerToken: 'include/crowdy/replication/fleet_session.hpp',
      FleetPlayers: 'include/crowdy/replication/fleet_session.hpp',
      FleetReleased: 'include/crowdy/replication/fleet_session.hpp',
      FleetSession: 'include/crowdy/replication/fleet_session.hpp',
      FleetSessionConfig: 'include/crowdy/replication/fleet_session.hpp',
      FleetSessionGrant: 'include/crowdy/domains/types.hpp',
      FleetSessionStats: 'include/crowdy/replication/fleet_session.hpp',
      FleetSessionStatus: 'include/crowdy/replication/types.hpp',
      FleetSpeakerChange: 'include/crowdy/replication/types.hpp',
    },
  ),
  'src/fleet/socket.ts': exportModule(
    [
      'FleetServer',
      'FleetSocket',
      'FleetSocketEvents',
      'FleetSocketFactory',
      'NodeFleetSocketOptions',
      'assertFleetRuntime',
      'fleetServerAddress',
      'nodeFleetSocket',
    ],
    CATEGORY.NATIVE,
    "a fleet session's UDP socket is Connection's UdpSocket (crowdy/replication/udp_socket.hpp), connected to the Assignment's address with the buffer sizes in FleetConfig::transport; every native build has UDP, so there is no runtime to assert and no socket to inject (fleet_session_test talks to a loopback server)",
    {
      FleetServer: 'Assignment',
      FleetSocket: 'UdpSocket',
      FleetSocketEvents: 'UdpSocket',
      FleetSocketFactory: 'UdpSocket',
      NodeFleetSocketOptions: 'socketRecvBufferBytes',
      assertFleetRuntime: 'UdpSocket',
      fleetServerAddress: 'Assignment',
      nodeFleetSocket: 'UdpSocket',
    },
    {
      FleetServer: 'include/crowdy/replication/types.hpp',
      FleetSocket: 'include/crowdy/replication/udp_socket.hpp',
      FleetSocketEvents: 'include/crowdy/replication/udp_socket.hpp',
      FleetSocketFactory: 'include/crowdy/replication/udp_socket.hpp',
      NodeFleetSocketOptions: 'include/crowdy/replication/types.hpp',
      assertFleetRuntime: 'include/crowdy/replication/udp_socket.hpp',
      fleetServerAddress: 'include/crowdy/replication/types.hpp',
      nodeFleetSocket: 'include/crowdy/replication/udp_socket.hpp',
    },
  ),
  // The guard CrowdyJS puts in front of every org-token call: it refuses in a browser page
  // or a page's worker. A native program is neither, and the Application API refuses an org
  // token sent with an Origin header whatever the client says about itself.
  'src/server-only.ts': exportModule(
    ['RuntimeScope', 'assertOrganizationServer', 'assertOrganizationServerForOrgToken', 'organizationServerRefusal'],
    CATEGORY.BROWSER,
    "refuses an org-token call made from a browser page or a page's worker by reading the JavaScript runtime's globals (for fleetSessions.list and close, only when the bearer is an org token: an admin's session may call them from a page, 18.42.0); a native program has no page to be in, and admin().fleetSessions() says where the org token belongs and that an admin's session may list and close",
  ),
};

const STRICT_NATIVE_EXPORT_MODULES = new Set([
  'src/crowdy-studio/editor.ts',
  'src/crowdy-studio/layout.ts',
  'src/media/voice-frames.ts',
]);

const CROSS_CUTTING_BEHAVIORS = {
  'embed-focus-trap': {
    path: 'src/crowdy-studio/embed/panel.ts',
    markers: ['private trapTab(', 'function focusableElements('],
    classification: classification(
      CATEGORY.BROWSER,
      'modal focus trap enumerates and redirects browser DOM focus',
    ),
  },
  'player-glue-worker-package': {
    path: 'package.json',
    packageExport: './player-glue-worker',
    classification: classification(
      CATEGORY.BROWSER,
      'published subpath is the browser Web Worker entry; native CLIENT runtimes use injected engine sandboxes',
    ),
  },
  // CrowdyJS 18.20.0: a session's first awaited send. CrowdyJS times the echo from the
  // send's acceptance and retries the first awaited send of a session once; the
  // markers go stale when that source changes.
  'awaited-send-first-of-session-retry': {
    path: 'src/domains/udp.ts',
    markers: [
      'private async sendAndWait<T extends { sequenceNumber?: number | null }>(',
      'function isFirstSendFailure(error: unknown, echoed: boolean): boolean {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'Connection::sendAndWait behind every *AndWait retries the first awaited send of a session (sessionEpoch(), one per assignment) once on Unauthorized or, for echoed actor and voxel updates, a timeout; text never on a timeout (replication_test runFirstSendRetry, 0.72.0)',
    ),
  },
  // CrowdyJS 18.21.0: an echoed send still waiting when a new session connects is resent
  // then, not at its timeout.
  'awaited-send-retry-on-new-session': {
    path: 'src/domains/udp.ts',
    markers: [
      'class SessionChanged extends Error {}',
      'if (error instanceof SessionChanged) return again();',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "Connection::sendAndWait waits through awaitSequence(..., endOnNewSession): an actor or voxel update still waiting when a reassignment's session is Connected (sessionEpoch() moved) ends with WaitOutcome::sessionChanged and is resent once with a fresh sequence; text is never resent (replication_test runFirstSendRetry, 0.73.0)",
    ),
  },
  'awaited-send-window-from-acceptance': {
    path: 'src/realtime.ts',
    markers: ['expectSequence(', 'sessionEpoch(): number {'],
    classification: classification(
      CATEGORY.NATIVE,
      'waitForSequence sets its deadline after the send returned and flushed, and an echo that arrives earlier waits in the event ring for the polling thread, so the window already counts from acceptance; Connection::sessionEpoch() is the epoch (0.72.0)',
    ),
  },
  // CrowdyJS 18.19.0: a draining instance's move. CrowdyJS clears its own affinity
  // store and moves HTTP and the GraphQL socket together; it also honours an expired
  // cks_ga. Its store is the browser's stand-in for a cookie jar.
  'drain-move-clears-affinity': {
    path: 'src/realtime.ts',
    markers: [
      'this.lbCookieStore?.clear();',
      "void this.rediscoverEndpoint('server draining', { moveNow: true });",
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'SERVER_DRAINING re-discovers and moveToDatacenter() moves the HTTP origin and the subscription endpoint at once; the affinity cookie lives in libcurl\'s shared jar, which drops the expired cks_ga a draining ck-api answers with (lb_affinity_cookie_test, 0.71.0)',
    ),
  },
  'lb-cookie-expiry': {
    path: 'src/lb-cookie-store.ts',
    markers: ['clear(): void {', 'function isExpired(setCookie: string'],
    classification: classification(
      CATEGORY.NATIVE,
      'libcurl\'s cookie engine applies Max-Age and Expires itself and never sends an expired cookie (lb_affinity_cookie_test, 0.71.0)',
    ),
  },
  // CrowdyJS 17.14.0 changed three World Stores without adding a method, so no
  // method row moves; these pin what each change means here, and go stale when
  // the CrowdyJS source they describe changes.
  'local-actor-send-retry': {
    path: 'src/stores/actors.ts',
    markers: ['private resendDue = false;'],
    classification: classification(
      CATEGORY.NATIVE,
      'LocalActorStore sends synchronously and returns the Status: a send that fails lands on lastError() and the next tick sends again, changed or not (0.49.0)',
    ),
  },
  'save-state-autosave-retry': {
    path: 'src/stores/durable.ts',
    markers: ['this.save().catch(() => {})'],
    classification: classification(
      CATEGORY.NATIVE,
      'SaveStateStore has no autosave timer: the game calls save() from its own loop, and a save that fails stays dirty() for the next one (0.49.0 made that hold without exceptions)',
    ),
  },
  // CrowdyJS 18.0.0: the runner reaches a running CLIENT half (invoke) and hears its
  // crowdy::log lines (onLog), and the page answers two more host calls. All of it is the
  // browser runtime around a module this SDK does not run.
  'exec-client-halves-invoke-and-logs': {
    path: 'src/grid-mods/exec-client-halves.ts',
    markers: [
      'invoke(modId: string, payload: Uint8Array',
      'onLog?: (line: PlayerCodeLogLine, mod: ExecGridClientMod) => void;',
    ],
    classification: classification(
      CATEGORY.BROWSER,
      'the browser runner calls a running CLIENT half\'s handle_invoke and forwards its crowdy::log lines through PlayerCodeBroker; a native engine calls and logs its own sandbox',
    ),
  },
  'grid-host-call-answers': {
    path: 'src/grid-mods/grid-host-calls.ts',
    markers: ["case 'avatar_state_get': {", "case 'grid_permission_check': {"],
    classification: classification(
      CATEGORY.BROWSER,
      'the page answers a CLIENT half\'s avatar_state_get and grid_permission_check from the game\'s own knowledge (the latter for the four code-permission keys only, since 18.0.2, which also derives the uuid of a half\'s spatial and channel sends); a native engine answers its sandbox\'s host calls itself, by the same rules',
    ),
  },
  'chunk-store-bounded-hydration': {
    path: 'src/stores/chunks.ts',
    markers: ['const HYDRATE_CONCURRENCY = 8;', 'async function whenNotBusy<T>('],
    classification: classification(
      CATEGORY.NATIVE,
      'ChunkStore::ensureAround is one blocking byDistance request that selects voxelStates, so the states and every recorded voxel edit (ck-api v2.33.0) arrive with the bulk load and there is no per-chunk hydration to bound or keep (0.56.0); a refused load, PLATFORM_BUSY included, throws to the caller, and the next call requests every chunk again',
    ),
  },
  // CrowdyJS 18.7.0 changed World Stores and the realtime layer without adding a method a class
  // scan sees (the Minecraft mod's platform asks); these pin what each change means here.
  'chunk-store-voxel-overlay': {
    path: 'src/stores/chunks.ts',
    markers: ['overlay: new Map(),', 'function fitsDenseGrid('],
    classification: classification(
      CATEGORY.NATIVE,
      'ChunkData::overlay keeps the same edits (OverlayVoxel keyed by voxelKey(x, y, z)): a realtime update, a voxelStates entry or a setVoxel with a type outside 0-255 or a position outside 0-15 is kept whole instead of truncated into the one-byte grid or written at an aliased index, and voxelTypeAt (std::int16_t) / voxelStateAt read it first (0.60.0)',
    ),
  },
  'world-session-voxel-hook': {
    path: 'src/stores/session.ts',
    markers: ["'voxelUpdate',"],
    classification: classification(
      CATEGORY.NATIVE,
      'the CrowdyJS session bus hands every voxel update to any listener; WorldSessionConfig::onVoxel is called for each one after chunks() has merged it, with the notification and the voxel payload (0.60.0)',
    ),
  },
  'world-session-generic-spatial': {
    path: 'src/stores/session.ts',
    markers: ["'genericSpatial',"],
    classification: classification(
      CATEGORY.NATIVE,
      'WorldSessionConfig::onGenericSpatial forwards Handlers::genericSpatial, opcode 140 (0.60.0); the CrowdyJS bus key carries it from the binary relay',
    ),
  },
  'generic-spatial-relay-only': {
    path: 'src/binary-wire.ts',
    markers: ['case WireMessageType.GENERIC_SPATIAL_1:'],
    classification: classification(
      CATEGORY.NATIVE,
      'Connection parses GENERIC_SPATIAL_1 (140) from the replication server natively and sends it with sendGenericSpatial; CrowdyJS reads it, and since 18.15.0 sends it, on the binary relay only, because the GraphQL API has no union member and no mutation for it',
    ),
  },
  'world-session-channel-audio': {
    path: 'src/stores/session.ts',
    markers: ["'channelAudio',"],
    classification: classification(
      CATEGORY.NATIVE,
      'Connection parses CHANNEL_AUDIO_NOTIFICATION (36), standalone or bundled, into Handlers::channelAudio, WorldSessionConfig::onChannelAudio forwards it, and Connection::sendChannelAudio sends opcode 35 (0.60.0); CrowdyJS receives it on its binary relay or as the udpNotifications union\'s ChannelAudioNotification through the browser UDP proxy, which a native client does not open',
    ),
  },
  'chunk-store-self-echo': {
    path: 'src/stores/chunks.ts',
    markers: ['const EDIT_TIMEOUT_MS = 10_000;'],
    classification: classification(
      CATEGORY.NATIVE,
      'ChunkStore::setVoxel records each edit (uuid, sequence, voxel, type, state) until it is echoed, refused or times out (Options::editTimeoutMs) and ingest() matches its echo by all of them (Buddy v0.37.0 echoes every accepted edit to its sender); since 0.84.0 another client\'s edit in between becomes the voxel\'s confirmed value under the unanswered one (0.60.0, 0.84.0)',
    ),
  },
  // CrowdyJS 18.30.0 and CrowdyCPP 0.82.0: the ChunkStore rework (the Unreal team's C3-C5).
  'chunk-store-paced-edits': {
    path: 'src/stores/chunks.ts',
    markers: [
      'const MAX_EDITS_IN_FLIGHT = 128;',
      'onEditRefused(listener: (refusal: VoxelEditRefusal<TVoxelState>) => void): () => void {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'ChunkStore::setVoxel paces sends (Options::maxEditsInFlight 128, maxEditsPerSecond 250) and undoes an edit the server refuses (ingestError), the connection does not take, or whose echo does not come back in time; onEditRefused(EditOutcome) and the edit\'s own callback report it on the game thread (0.82.0)',
    ),
  },
  'chunk-store-region-loads': {
    path: 'src/stores/chunks.ts',
    markers: [
      'function coverWithBoxes(coords: readonly ChunkCoord[]): ChunkBox[] {',
      'function tileBoxes(coords: readonly ChunkCoord[]): ChunkBox[] {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'ChunkStore::ensureAroundAsync reads only the chunks the store does not hold, as boxes cut the same way, paged by the limit the server applied, on the store\'s I/O thread, and tick() applies them within adoptBudgetUs; catchUp(sinceIso) over every chunk held or known never stored, in boxes of at most 17^3 (or catchUp(sinceIso, boxes)), after a reconnect (connectionState), and ingestChunkChanged re-read what changed (0.82.0, 0.84.0)',
    ),
  },
  // CrowdyJS 18.31.0 and CrowdyCPP 0.84.0: merging by the server's time (the Unreal team's B1-B8).
  'chunk-store-merge': {
    path: 'src/stores/chunks.ts',
    markers: ['const MAX_FUTURE_SKEW_MS = 5 * 60_000;'],
    classification: classification(
      CATEGORY.NATIVE,
      'ChunkStore keeps each voxel\'s confirmed value with the server\'s time (ChunkData::times_, confirmedAtMs; Options::maxFutureSkewMs clamps a time past this machine\'s clock), drops an older change, merges a stored copy under newer changes made during its read, keeps a confirmed value under unanswered edits (PendingCell), and hydrateAsync(coord, done) reports a fresh read; evict and pruneIf mirror CrowdyJS by name (0.84.0)',
    ),
  },
  'voxel-edit-limits': {
    path: 'src/binary-wire.ts',
    markers: ['export function assertVoxelEdit(input: {'],
    classification: classification(
      CATEGORY.NATIVE,
      'Connection::sendVoxelUpdate and ChunkStore::setVoxel take int16 positions and types and refuse a state over wire::voxel::kMaxStateSize (1,024 bytes) with InvalidArgument; the app defines what the values mean (0.60.0)',
    ),
  },
  'udp-error-app-paused': {
    path: 'src/binary-wire.ts',
    markers: ["33: 'APP_PAUSED',"],
    classification: classification(
      CATEGORY.NATIVE,
      'wire::ErrorCode::AppPaused (33) arrives in GenericError like every UDP refusal; pair it with isAppPaused(AppTokenResponse::runtimeGate) (0.60.0)',
    ),
  },
  // CrowdyJS 18.40.0 / CrowdyCPP 0.94.0: what of fleet sessions sits outside the class scan
  // and the three modules in CROSS_CUTTING_EXPORT_MODULES.
  'fleet-message-types': {
    path: 'src/binary-wire.ts',
    markers: [
      'FLEET_CARRY: 49,',
      'FLEET_RELEASE: 50,',
      'FLEET_CARRY_RESULT: 51,',
      'FLEET_RELEASED: 52,',
      'FLEET_DELIVERY: 53,',
      'FLEET_OWN_STATE: 8,',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'wire::MessageType::FleetCarry (49), FleetRelease (50), FleetCarryResult (51), FleetReleased (52) and FleetDelivery (53), and wire::ClientCapability::kFleetOwnState (bit 3), in crowdy/wire/protocol.hpp (0.94.0)',
    ),
  },
  'fleet-wire-building-blocks': {
    path: 'src/binary-wire.ts',
    markers: [
      'export async function signWithToken(',
      'export async function verifyWithToken(',
      'export async function verifyControlHmac(',
      'export async function serializeLongSpatial(',
      'export function serializeActorHeartbeat(',
      'export function parseNotification(bytes: Uint8Array): UdpNotification | null {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'CrowdyJS 18.40.0 exports the signing and parsing a fleet session is built from; crowdy/wire/codec.hpp has always been an installed header: spatialHmac, encodeLongSpatial (heartbeats and capabilities use its layout), verifyLongSpatial, verifySignedBundle, verifyBoundControl, parseLongSpatial, parseChannelNotification and parseGenericError',
    ),
  },
  'fleet-node-entry-package': {
    path: 'package.json',
    packageExport: './fleet',
    classification: classification(
      CATEGORY.NATIVE,
      'CrowdyJS keeps the session in a Node entry of its own because it opens a UDP socket (node:dgram); here it is in the one library, crowdy/replication/fleet_session.hpp, which crowdy/crowdy.hpp includes',
    ),
  },
  'fleet-sessions-client-accessor': {
    path: 'src/crowdy-client.ts',
    markers: ['readonly fleetSessions: FleetSessionsAPI;'],
    classification: classification(
      CATEGORY.NATIVE,
      'CrowdyClient::fleetSessions() is the same FleetSessionsAPI as admin().fleetSessions(), as client.fleetSessions is client.admin.fleetSessions in CrowdyJS (0.94.0)',
    ),
  },
  'fleet-session-refusal-readers': {
    path: 'src/errors.ts',
    markers: [
      "export const ORG_TOKEN_REQUIRED_CODE = 'ORG_TOKEN_REQUIRED';",
      "export const FLEET_SESSION_LIMIT_CODE = 'FLEET_SESSION_LIMIT';",
      "export const NOT_FOUND_CODE = 'NOT_FOUND';",
      "export const PLATFORM_BUSY_CODE = 'PLATFORM_BUSY';",
      'export function orgTokenRequiredOf(value: unknown): boolean {',
      'export function fleetSessionLimitOf(value: unknown): boolean {',
      'export function fleetSessionNotFoundOf(value: unknown): boolean {',
      'export function platformBusyOf(value: unknown): { retryAfterMs: number } | null {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'graphql::orgTokenRequiredOf, fleetSessionLimitOf, fleetSessionNotFoundOf and platformBusyOf (PlatformBusy::retryAfterMs), with kOrgTokenRequiredCode, kFleetSessionLimitCode, kNotFoundCode and kPlatformBusyCode, in crowdy/graphql/errors.hpp (0.94.0)',
    ),
  },
  // CrowdyJS 18.41.0 / CrowdyCPP 0.95.0: what of that release sits outside the class scan.
  'retry-wait-ceiling': {
    path: 'src/errors.ts',
    markers: [
      'export const MAX_RETRY_AFTER_WAIT_MS = 30_000;',
      'export function retryWaitMs(hintMs: number | null | undefined): number {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "crowdy::kMaxRetryAfterWaitMs (30,000) and crowdy::retryWaitMs() in crowdy/core/result.hpp: 0 for a hint of 0 or below, the hint up to the ceiling, the ceiling for anything longer. Every wait the SDK makes on a server's retryAfterMs goes through it (startGameSession, the Studio runner and runtime, exec().waitForModBuild, the kit runtime's hold), and ApiFailure::retryAfterMs and ExecReply::retryAfterMs() are bounded by it; graphql::platformBusyOf still returns what the API sent, as CrowdyJS's does (0.95.0)",
    ),
  },
  'managed-players-delete-many-limit': {
    path: 'src/domains/managedPlayers.ts',
    markers: [
      'export const MANAGED_PLAYERS_DELETE_MAX = 100;',
      'export type ManagedPlayersDeletion = Omit<',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "ManagedPlayersAPI::kRemoveManyMax (100) is the limit removeMany() refuses past, before any request, with a message that says how many ids it was given and names none; the answer is the graphql::Json of deleteManagedPlayers ({ deleted, notFound, held, players: [{ externalId, outcome }] }), as every ManagedPlayersAPI answer is, with gen::ManagedPlayerDeletion for the outcomes (0.95.0)",
    ),
  },
  'fleet-current-server-one-address': {
    path: 'src/domains/fleetSessions.ts',
    markers: [
      'export type FleetCurrentServer = { ip4: string; clientPort: number } | { ip6: string; clientPort: number };',
      'export function fleetCurrentServer(server: {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "replication::FleetCurrentServer and replication::fleetCurrentServer(server, preferIpv6) in crowdy/replication/fleet_session.hpp name the one address a session connects to (the ip4 when there is one, the ip6 otherwise, or the ip6 first with Config::preferIpv6, which CrowdyJS has no equivalent of); FleetSession::refreshInput() returns the input, FleetSessionsAPI::refresh(session) sends it, and refresh(appId, gameTokenId, currentServer) refuses both addresses or neither before any request (0.95.0)",
    ),
  },
  'app-token-user-id': {
    path: 'src/domains/portal.ts',
    markers: ["'token gameTokenId userId appId expiresAt applicationApiUrl applicationApiWsUrl"],
    classification: classification(
      CATEGORY.NATIVE,
      "AppTokenResponse::userId (and userIdInt64()) in crowdy/domains/types.hpp, selected by every call that answers an app token: mintAppToken, refresh, exchangeCode, completeEntry, exchangeManagedPlayerAssertion and signInWithMinecraft, so those calls need Application API v2.90.0 as CrowdyJS's do; tests/parity/app-token-fields.test.mjs holds the selection to CrowdyJS's field for field (0.95.0)",
    ),
  },
  'fleet-not-present-report': {
    path: 'src/fleet/session.ts',
    markers: [
      'notPresent?(report: ActorNotPresent): void;',
      'notPresentEnded?(report: ActorNotPresent, end: NotPresentEnd): void;',
      'notPresent(player: FleetId, uuid: string): ActorNotPresent | null {',
      'keepalivesRefused: number;',
      'notPresentReports: number;',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "FleetHandlers::notPresent and notPresentEnded, GenericError::keepalive (a member where CrowdyJS passes a third argument), FleetSession::notPresent(player, uuid), and Stats::keepalivesRefused and notPresentReports: one report for a carried player's actor and place when realtime servers v0.51.0 refuse its keepalive, ended once as Accepted, Moved or Stopped. From realtime servers v0.52.0 the refusal names its player, so the report is made whatever the session's send rate (0.98.0; fleet-named-refusals). A player's own Connection and WorldSession make the same report (Handlers::notPresent, Connection::notPresent, WorldSessionConfig::onNotPresent), where CrowdyJS's player client sends no keepalive message of its own (0.95.0)",
    ),
  },
  // CrowdyJS 18.44.0 (CrowdyCPP 0.98.0): realtime servers v0.52.0. The markers go stale
  // when that source changes, and the notes say where the two SDKs differ on purpose.
  'fleet-named-refusals': {
    path: 'src/fleet/session.ts',
    markers: [
      'namedRefusals?: boolean;',
      'async setNamedRefusals(on: boolean): Promise<void> {',
      '    player?: string | null,',
      'sendRefused?(refused: FleetSendRefused): void;',
      'namedRefusalsReceived: number;',
      'sendRefusalsNotCarried: number;',
      'ownSendsRefused: number;',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "FleetConfig::namedRefusals (true) and FleetSession::setNamedRefusals / namedRefusals() ask for FLEET_NAMED_REFUSAL (capability bit 16); a fleet session reads a refusal of 3 or 11 bytes (wire::parseFleetRefusal) and takes the player from an 11-byte one only when the frame verified. GenericError::named and playerGameTokenId are members where CrowdyJS passes a fourth argument (namesPlayer(), sessionsOwn()); FleetHandlers::sendRefused is called for every verified named refusal with FleetSendRefused (named, carried, heartbeat, messageType, unauthorized(), actorUpdate()), and for a three-byte one only when the sequence number names one carried player, as before; Stats::namedRefusalsReceived, sendRefusalsNamed, sendRefusalsNotCarried and ownSendsRefused. The fixture is CrowdyJS's, byte for byte (tools/parity/fixtures/fleet-v0.52-frames.json, fleet_v052_test)",
    ),
  },
  'fleet-player-notices': {
    path: 'src/fleet/session.ts',
    markers: [
      'playerNotices?: boolean;',
      'async setPlayerNotices(on: boolean): Promise<void> {',
      'playerChanged?(change: FleetPlayerChanged): void;',
      'playerNoticesReceived: number;',
      'playerNoticesIgnored: number;',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "FleetConfig::playerNotices (true) and FleetSession::setPlayerNotices / playerNotices() ask for FLEET_PLAYER_NOTICES (capability bit 32); FLEET_PLAYER_CHANGED (61; wire::parseFleetPlayerChanged, 10 bytes, or 42 with its own HMAC) is delivered to FleetHandlers::playerChanged as FleetPlayerChanged (playerGameTokenId, userId, what.groups / contacts / comm / appState and what.raw) only when it verified and names a player the table holds; Stats::playerNoticesReceived and playerNoticesIgnored. FleetPlayerChanged::What converts to domains::FleetPlayerReadSelection, so fleetSessions().readPlayer(appId, token, change.what) reads what changed",
    ),
  },
  'fleet-send-record-bound': {
    path: 'src/fleet/session.ts',
    markers: ['const OWN_SEND_RECORDS = 4;', 'private get sendRecordsPerSequence(): number {', 'sendRecordsDropped: number;'],
    classification: classification(
      CATEGORY.NATIVE,
      'FleetSession keeps, for each of the 256 sequence numbers, at most ceil(players x 2,500 / 256) + 4 records of what it sent in the last 5 seconds (players is FleetConfig::maxPlayers, 1,024 at most), drops the oldest past that and counts it in Stats::sendRecordsDropped: the same bound and the same numbers, so a three-byte refusal is matched by sequence number exactly as CrowdyJS matches it',
    ),
  },
  'exec-start-failed': {
    path: 'src/domains/exec.ts',
    markers: [
      'readonly startFailed: boolean;',
      "this.startFailed = status === 'Unavailable' && message.startsWith(`${EXEC_START_FAILED}: `);",
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'domains::kExecStartFailedCode and ExecReply::startFailed() (kit::KitReply::startFailed() too) where CrowdyJS has it on CrowdyExecError: true only for an Unavailable reply whose message starts `START_FAILED: `. ExecConnection never sends a replied call again, and the kit runtime, which does re-send on Unavailable with an action id, does not for this one (kit_runtime_test)',
    ),
  },
  'kit-runtime-start-failed': {
    path: 'src/kit/runtime.ts',
    markers: ['            !err.startFailed &&'],
    classification: classification(
      CATEGORY.NATIVE,
      'kit::KitRuntime tells the caller at once of a hub whose own start failed and never re-sends that call, action id or not (src/kit/runtime.cpp)',
    ),
  },
  'stored-edits-complete-through': {
    path: 'src/domains/voxels.ts',
    markers: [
      'private completeThroughServed = true;',
      "if (!refusedOnlyForUnknownField(error, 'VoxelUpdatesByDistanceResponse', 'completeThrough')) {",
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'VoxelsAPI::listByDistance, listInRegionCells and listInRegionCellsTimed (and their async twins) ask with `completeThrough`; on the one refusal that says the API has no such field (graphql::refusedOnlyForUnknownField: every error GRAPHQL_VALIDATION_FAILED with graphql\'s own sentence, on HTTP 400 or 200) they ask once more with the generated document, the same operation and input, and remember it for the client\'s lifetime (VoxelsAPI::completeThroughServed()); any other refusal is the caller\'s, sent once, nothing remembered. An absent member reads as null here (graphql::Json), and VoxelsAPI::completeThroughOf(page) is the typed reader. session::ChunkStore still reads with the generated document, without the field',
    ),
  },
  'schema-floor-reader': {
    path: 'src/schema-floor.ts',
    markers: ['export function refusedOnlyForUnknownField(error: unknown, type: string, field: string): boolean {'],
    classification: classification(
      CATEGORY.NATIVE,
      'graphql::refusedOnlyForUnknownField(outcome, type, field) in crowdy/graphql/schema_floor.hpp: the same rule on a GraphQLOutcome. CrowdyJS rewrites the document to drop the field (withoutField); this SDK holds both documents, the header-written one and the generated one, and a test holds them to differ by that field alone',
    ),
  },
  'request-bearer-option': {
    path: 'src/client.ts',
    markers: ['  bearer?: string;', 'const token = options.bearer ?? this.session.getToken();'],
    classification: classification(
      CATEGORY.NATIVE,
      'graphql::RequestOptions::bearer sends one request with another Bearer token than the client\'s own, which is neither read nor changed; a WRONG_DATACENTER retry keeps it. An empty string means the client\'s own (CrowdyJS: undefined)',
    ),
  },
  'fleet-player-changes-and-read': {
    path: 'src/domains/fleetSessions.ts',
    markers: ['export const PLAYER_CHANGES_MAX_USER_IDS = 1_000;', '  async readPlayer('],
    classification: classification(
      CATEGORY.NATIVE,
      'domains::kPlayerChangesMaxUserIds (1,000), FleetSessionsAPI::playerChanges(appId, userIds, since) answering a typed PlayerChanges and refusing more ids before any request with the count and no id (INVALID_ARGUMENT; Errc::InvalidArgument async), and FleetSessionsAPI::readPlayer(appId, playerToken, FleetPlayerReadSelection) answering a FleetPlayerRead from ONE request sent with the player\'s token (operations/fleetSessions/FleetPlayerRead.graphql, the same query with its fragments written inline). This SDK takes the arguments in order where CrowdyJS takes an object, and names the answer\'s members teams, channels, contactList, blocks, commSettings and state',
    ),
  },
  'no-redirect-followed': {
    path: 'src/no-redirect.ts',
    markers: [
      "export const NO_REDIRECT = { redirect: 'manual' } as const;",
      'export function answeredWithRedirect(response: { status: number; type?: string }): boolean {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'no transport follows a redirect: the libcurl HTTP transport and the libcurl WebSocket transport set CURLOPT_FOLLOWLOCATION 0, IHttpTransport and IWebSocketTransport say a supplied transport must hand the 3xx back, and GraphQLClient reads a 3xx from any transport as a failure of kind Http whose body and message are graphql::kRedirectNotFollowed (CrowdyJS REDIRECT_NOT_FOLLOWED, the same words), without reading what the redirect carried. A browser\'s opaque redirect has no counterpart here',
    ),
  },
  'fleet-refresh-input': {
    path: 'src/fleet/session.ts',
    markers: ['refreshInput(): {'],
    classification: classification(
      CATEGORY.NATIVE,
      "FleetSession::refreshInput() returns a replication::FleetRefreshInput (appId, gameTokenId and the optional currentServer, left out when the session was told to move), which FleetSessionsAPI::refresh(session) sends (0.95.0; through 0.94.1 only refresh(session) built it, with the server's ip4)",
    ),
  },
  'player-datagram-checks': {
    path: 'src/binary-wire.ts',
    markers: ['export async function parsePlayerDatagram(', 'export interface PlayerDatagram {', 'export interface PlayerInbound {'],
    classification: classification(
      CATEGORY.NATIVE,
      "CrowdyJS 18.41.0 verifies what its binary relay hands a player's client (parsePlayerDatagram: a signed bundle or a long-spatial notification whose HMAC fails is dropped, one that nothing signed is dropped, error frames and channel notifications are delivered marked verified or not). replication::Connection::handleDatagram makes the same checks on its UDP socket (0.95.0: Stats::unsignedNotifications beside hmacFailures and malformed, GenericError::verified), and crowdy/wire/codec.hpp has the pieces (verifySignedBundle, verifyLongSpatial, forEachMessage)",
    ),
  },
  'player-receive-stats': {
    path: 'src/realtime.ts',
    markers: [
      'export interface RealtimeReceiveStats {',
      'receiveStats(): RealtimeReceiveStats {',
      'async settled(): Promise<void> {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "Connection::stats() carries the same counts under FleetSession's names (hmacFailures, malformed, unsignedNotifications, wrongApp, messagesReceivedByType[3] for the refusals, unverifiedTokenExpired), and a notification of another app than Config::appId is dropped as CrowdyJS drops one of another app than the subscribed one (0.95.0). settled() waits for CrowdyJS's asynchronous verification; here a datagram is verified on the network thread before it is queued, so poll() has nothing to wait for",
    ),
  },
  'binary-relay-dropped-callback': {
    path: 'src/binary-relay.ts',
    markers: ['export interface BinaryRelayDropped {', 'onDropped?(dropped: BinaryRelayDropped): void;', 'settled(): Promise<void> {'],
    classification: classification(
      CATEGORY.BROWSER,
      "the binary relay is a page's WebSocket to the Application API's UDP relay; a native client opens its own UDP socket, and what it drops is counted in Connection::stats() (player-receive-stats)",
    ),
  },
  // The table cap. A difference until 0.95.0 (CrowdyJS bounded its table from 18.40.0, on its
  // security review's word); the same cap since.
  'fleet-session-table-cap': {
    path: 'src/fleet/session.ts',
    markers: [
      'export const FLEET_TABLE_MARGIN = 32;',
      "| 'tableFull'",
      'carriesRefusedTableFull: number;',
      'get tableLimit(): number {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "FleetSession holds the same cap: a carry for a new player while the table holds tableLimit() rows (FleetConfig::maxPlayers, or kFleetMaxPlayersCeiling 1,024, and kFleetTableMargin 32 more) ends FleetCarryStatus::TableFull with nothing sent, reported from poll() and counted in Stats::carriesRefusedTableFull; a carry for a player the table holds and a `replaces` carry are never refused that way, and applyFleetRefresh passes a refresh's maxPlayers to setMaxPlayers (fleet_session_test runTheTableIsCapped, 0.95.0)",
    ),
  },
  'fleet-session-actor-heartbeats': {
    path: 'src/fleet/session.ts',
    markers: [
      'actorHeartbeatMs?: number;',
      'forgetActor(player: FleetId, uuid: string): void {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      "FleetSession keeps no timer per actor: the game server calls sendHeartbeat(player, chunk, uuid) from its own loop for an idle actor, as a player's game calls Connection::sendHeartbeat, so there is nothing to forget; the session's own keepalive is sendHeartbeat() and the capabilities advertisement",
    ),
  },
  'grid-host-call-voxel-bounds': {
    path: 'src/grid-mods/grid-host-calls.ts',
    markers: ['voxelBounds?: GridVoxelBounds;', 'export const DEFAULT_GRID_VOXEL_BOUNDS'],
    classification: classification(
      CATEGORY.BROWSER,
      'the page bounds a CLIENT half\'s voxel_set to the game\'s voxelBounds (default positions 0-15 and types 0-255, 18.7.0); a native engine bounds the voxel writes of its own sandbox',
    ),
  },
  // CrowdyJS 18.42.0 (CrowdyCPP 0.96.0): a client whose requests get no answer finds another
  // address, a refresh's answer names the address to use, a lost refresh is sent again, and
  // every move on a server's word asks one rule. The markers go stale when that source
  // changes, and the notes say where the two SDKs differ on purpose.
  'request-path-unreachable-count': {
    path: 'src/client.ts',
    markers: ['export interface UnreachableEndpoint {', 'private unreachableCount = 0;'],
    classification: classification(
      CATEGORY.NATIVE,
      'GraphQLClient::setUnreachableHandler(afterFailures, handler) and graphql::UnreachableEndpoint: requests in a row that got no answer (graphql::gotNoAnswer) are counted against the endpoint they were sent to, any answer starts the count again, and the handler runs once at the count, outside the client\'s locks (0.96.0)',
    ),
  },
  'request-names-its-endpoint': {
    path: 'src/client.ts',
    markers: ['(`portal.refresh` sends a lost refresh again this way, with the token it still holds).'],
    classification: classification(
      CATEGORY.NATIVE,
      'RequestOptions::endpoint sends a request to a named endpoint whatever the client\'s is by then, counts toward the unreachable count only while that is the client\'s endpoint, and a WRONG_DATACENTER retry goes where the client moved (0.96.0)',
    ),
  },
  'got-no-answer': {
    path: 'src/dropped-read.ts',
    markers: ['export function gotNoAnswer(error: unknown): boolean {'],
    classification: classification(
      CATEGORY.NATIVE,
      'graphql::gotNoAnswer(outcome) in crowdy/graphql/graphql_client.hpp: a network failure, a timeout, a body that is not GraphQL, or a 502, 503 or 504 with no GraphQL errors; a refusal is an answer whatever status it came with. It decides the unreachable count, an assignment\'s one re-discovery and the refresh resend (0.96.0)',
    ),
  },
  'request-path-rediscovery': {
    path: 'src/crowdy-client.ts',
    markers: [
      'export interface RediscoverResult {',
      'this.graphql.setUnreachableHandler(afterFailures, async (gone) => {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'CrowdyClient sets the unreachable handler in installSelfHandlers() and re-discovers with the endpoint that did not answer; rediscoverEndpoint(appId, unreachable) returns a RediscoverResult (moved, endpoint, onSharedOrigin, nowhereElse) and falls back to the shared origin when the answer names an address the client could not reach (0.96.0)',
    ),
  },
  'request-only-client-app-id': {
    path: 'src/crowdy-client.ts',
    markers: ["if (typeof answer?.appId === 'string' && answer.appId) this.tokenAppId = answer.appId;"],
    classification: classification(
      CATEGORY.NATIVE,
      'ClientConfig::appId names the app of a client with no realtime connection, and activeAppId() falls back to it; gameClientConfig() and startGameSession() set it from the app token, where CrowdyJS also learns it from an app token the client stores (0.96.0)',
    ),
  },
  'rediscover-callers-callback': {
    path: 'src/crowdy-client.ts',
    markers: ['const why = this.callerRediscovers'],
    classification: classification(
      CATEGORY.NATIVE,
      'the answer of ClientConfig::rediscover is held to graphql::whyNotFollow like the shared origin\'s, as it was held to the estate before 0.96.0; CrowdyJS follows its caller\'s callback as given, which is recorded as a follow-up for CrowdyJS (a bound is not loosened to match a sibling)',
    ),
  },
  'refresh-answer-address': {
    path: 'src/crowdy-client.ts',
    markers: [
      'if (!refreshed || !this.followsRefreshAddress) return;',
      'if (!wsUrl || !this.realtime.followEndpoint(wsUrl)) {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'CrowdyClient::followRefreshAddress, told by PortalAPI::setRefreshedHandler and by the gameplay refresh: after a refresh installs its token, requests go to the answer\'s applicationApiUrl when it names another address than the one in use (meant for Application API v2.95.1). CrowdyJS moves nothing while a realtime connection is wanted, because its requests and its socket share an instance; a native client has no such tie, so here the requests move, an open subscription socket stays (GraphQLSubscriptionClient::setNextEndpoint) and the realtime connection keeps its server (0.96.0)',
    ),
  },
  'follow-refresh-address-switch': {
    path: 'src/crowdy-client.ts',
    markers: ['followRefreshAddress?: boolean;', 'this.followsRefreshAddress = config.followRefreshAddress !== false;'],
    classification: classification(
      CATEGORY.NATIVE,
      'ClientConfig::followRefreshAddress (default true): false installs a refresh\'s token and moves nothing (0.96.0)',
    ),
  },
  'refresh-resend': {
    path: 'src/domains/portal.ts',
    markers: [
      'export const APP_TOKEN_REFRESH_RESEND_WAITS_MS: readonly number[] = [500, 2_000];',
      'const sentTo = this.api.getEndpoint();',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'PortalAPI::refresh sends a refresh that got no answer again, twice at most, domains::kAppTokenRefreshResendWaitsMs (500 and 2,000 ms) apart, with the token still held and to the endpoint of the first send; the blocking forms wait on the calling thread (setResendWait), the async forms on the Dispatcher (0.96.0, Application API v2.95.0)',
    ),
  },
  'voxel-updates-delete-max-calls': {
    path: 'src/domains/voxels.ts',
    markers: ['export const VOXEL_UPDATES_DELETE_MAX_CALLS = 40;', 'export interface VoxelUpdatesDeletion {'],
    classification: classification(
      CATEGORY.NATIVE,
      'domains::kVoxelUpdatesDeleteMaxCalls (40) and domains::VoxelUpdatesDeletion, what voxels().removeUntilComplete answers (0.96.0)',
    ),
  },
  'fleet-session-listing': {
    path: 'src/domains/fleetSessions.ts',
    markers: ["export type FleetSessionListing = FleetSessionsQuery['fleetSessions'][number];"],
    classification: classification(
      CATEGORY.NATIVE,
      'domains::FleetSessionListing, what fleetSessions().list answers for each open session; close() says an organization admin\'s session may end any of the organization\'s sessions (0.96.0, Application API v2.95.0)',
    ),
  },
  // CrowdyJS 18.43.0 / CrowdyCPP 0.97.0 and 0.97.1: the player pass (cks-minecraft-mod MC-35;
  // Application API v2.96.0, ck-exec 0.27.0). What of it sits outside the class scan.
  'exec-pass-refusals': {
    path: 'src/domains/exec.ts',
    markers: [
      "export const EXEC_PASS_REQUIRED = 'PASS_REQUIRED';",
      "export const EXEC_PASS_INVALID = 'PASS_INVALID';",
      'export const EXEC_PASS_MAX_BYTES = 2_048;',
      'readonly passRequired: boolean;',
      'readonly passInvalid: boolean;',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'domains::kExecPassRequiredCode, kExecPassInvalidCode and kExecPlayerPassMaxBytes (2,048), and ExecReply::passRequired() / passInvalid() where CrowdyJS has them on CrowdyExecError: a Denied reply whose message starts with the code and a colon (0.97.0)',
    ),
  },
  'exec-vouch-frame-and-result': {
    path: 'src/domains/exec.ts',
    markers: [
      "      kind: 'vouch';",
      'export type ExecVouchResult = { ok: true } | { ok: false; error: CrowdyExecError };',
      '   * - **The SDK never vouches by itself. You call this.** A host before ck-exec 0.27.0 ends',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'exec_wire::ClientFrame::Kind::Vouch (client frame 0x06, held to ck-exec\'s client-frames.json), and ExecConnection::vouch reports the gateway\'s ExecReply to its callback where CrowdyJS resolves an ExecVouchResult; explicit in both, never sent by the SDK itself. Here a vouch caught by a lost connection is not sent again, and a pass that is empty or longer than the bound answers Denied PASS_INVALID with nothing sent, where CrowdyJS throws a TypeError or a RangeError (0.97.0)',
    ),
  },
  'player-pass-in-token-answers': {
    path: 'src/domains/portal.ts',
    markers: [
      "  'token gameTokenId userId appId expiresAt applicationApiUrl applicationApiWsUrl gameApiUrl: applicationApiUrl gameApiWsUrl: applicationApiWsUrl discoveryUrl launchUrl playerPass runtimeGate { status reason }';",
      '  playerPass?: string | null;',
      'export interface PlayerPass {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'AppTokenResponse::playerPass (a NullableString) is selected by every call that answers an app token since 0.97.1, between launchUrl and runtimeGate as CrowdyJS\'s APP_TOKEN_FIELDS has it (tests/parity/app-token-fields.test.mjs holds the eight selections of portal.hpp to it, and operations/portal/Minecraft.graphql carries the ninth), so those calls need Application API v2.96.0; domains::PlayerPass { pass, expiresAt } is what portal().playerPass() answers (0.97.0)',
    ),
  },
  'app-token-required-reader': {
    path: 'src/errors.ts',
    markers: [
      "export const APP_TOKEN_REQUIRED_CODE = 'APP_TOKEN_REQUIRED';",
      'export function appTokenRequiredOf(value: unknown): boolean {',
    ],
    classification: classification(
      CATEGORY.NATIVE,
      'graphql::kAppTokenRequiredCode and graphql::appTokenRequiredOf in crowdy/graphql/errors.hpp: portal().playerPass() called with a session token (0.97.1)',
    ),
  },
};

const STRICT_NATIVE_SURFACE_GAPS = [];

// Surfaces CrowdyCPP carries before CrowdyJS does. The matrix reads from CrowdyJS toward
// this SDK, so nothing else would list them. Each entry names markers in this repository (a
// surface that is removed or renamed fails the gate) and markers CrowdyJS must not hold
// yet: once CrowdyJS carries the surface the entry is stale, the gate says so, and the
// entry is deleted so the class scan and CROSS_CUTTING_BEHAVIORS take over.
const NATIVE_FIRST_SURFACES = {
  // `fleet-session` and `exec-server-connection` were here while this SDK carried fleet
  // sessions first, until the pin moved to CrowdyJS 18.40.0 (CrowdyCPP 0.94.0). CrowdyJS
  // carries them now, so the class scan lists FleetSessionsAPI, ExecAPI and ExecConnection,
  // CROSS_CUTTING_EXPORT_MODULES maps src/fleet-wire.ts and src/fleet/, and
  // CROSS_CUTTING_BEHAVIORS holds the rest.
  //
  // `request-path-rediscovery` and `refresh-answer-address` were here for the hours 0.96.0
  // was ahead of CrowdyJS (2026-12-01). CrowdyJS 18.42.0 carries both, so they went stale at
  // the re-pin: src/estate.ts and src/unreachable-addresses.ts are in
  // CROSS_CUTTING_EXPORT_MODULES, and the `request-path-*`, `refresh-*` and `got-no-answer`
  // entries of CROSS_CUTTING_BEHAVIORS hold the rest.
  //
  // `exec-vouch`, `player-pass-query` and `exec-call-as-policy` were here for 0.97.0, the day
  // this SDK carried the player pass before the pinned CrowdyJS did (2026-12-02). CrowdyJS
  // 18.43.0 carries it, so they went stale at the re-pin, and at 0.97.0's promotion to test,
  // which re-pins to the tier's CrowdyJS. 0.97.1 removed them: the class scan lists
  // ExecConnection.vouch, PortalAPI.playerPass and ExecAPI's two policy calls, and the
  // `player-pass-*` and `exec-pass-*` entries of CROSS_CUTTING_BEHAVIORS hold the rest. A
  // release that carries a native-first entry stays on dev once the tier's CrowdyJS has the
  // surface, exactly as one that carries a dated SCHEMA_BASELINE group does.
};

if (!existsSync(join(crowdyjsPath, 'schema.gql'))) {
  fail(
    `CrowdyJS checkout is required at ${crowdyjsPath}; pass --crowdyjs <path>.`,
  );
}

const cppSchema = parseSchemaSurface(
  readFileSync(join(root, 'schema.gql'), 'utf8'),
);
const jsSchema = parseSchemaSurface(
  readFileSync(join(crowdyjsPath, 'schema.gql'), 'utf8'),
);
const schemaDifferences = compareSchemaSurfaces(
  cppSchema,
  jsSchema,
  'CrowdyCPP',
  'CrowdyJS',
);
const usedFields = operationRootFields();
for (const field of inlineRootFields()) usedFields.add(field);
const endpointOperationContracts = operationEndpointContracts();
const keyDtoContracts = keyDtoContractResults();
const endpointPlaneParity = endpointPlaneParityResults();
const crossCuttingSurfaces = crossCuttingSurfaceResults();

const state = {
  unclassified: [],
  stale: [],
  portable: [],
  native: [],
  browser: [],
  covered: [],
  deprecated: [],
  usedSchemaClassifications: new Set(),
  usedRootClassifications: new Set(),
  usedMethodClassifications: new Set(),
  usedClassClassifications: new Set(),
  usedMethodAliases: new Set(),
  usedClassMaps: new Set(),
  usedAsyncTwinWaivers: new Set(),
  asyncTwinsChecked: 0,
  dtoFieldsChecked: keyDtoContracts.checked,
  endpointPlanesChecked: endpointPlaneParity.checked,
  crossCuttingExportsChecked: crossCuttingSurfaces.exports.length,
  crossCuttingBehaviorsChecked: crossCuttingSurfaces.behaviors.length,
  nativeFirstChecked: 0,
};
for (const contract of endpointOperationContracts) {
  if (!contract.valid) {
    state.unclassified.push(
      `operation:${contract.domain}/${contract.file}:${contract.name}`,
    );
  }
}
state.unclassified.push(...keyDtoContracts.failures);
state.unclassified.push(...endpointPlaneParity.failures);
state.unclassified.push(...crossCuttingSurfaces.failures);
state.stale.push(...crossCuttingSurfaces.stale);

const targetVersion = JSON.parse(
  readFileSync(join(crowdyjsPath, 'package.json'), 'utf8'),
).version;
const targetCommit = gitRevision(crowdyjsPath);

let report = '# CrowdyCPP parity matrix\n\n';
report +=
  'Generated by `tools/parity/parity.mjs`; do not edit by hand. ' +
  'Portable gaps are real missing work, not waivers. Native equivalents and ' +
  'browser exclusions are the only intentional waivers.\n\n';
report += '## Target\n\n';
report += `- CrowdyJS: \`${targetVersion}\` at \`${targetCommit}\`\n`;
report += '- CrowdyCPP schema: current canonical Management + Game SDL merge\n';
report += options.strict
  ? '- Gate mode: strict portable parity (every portable gap is release-blocking)\n\n'
  : '- Gate mode: reviewed baseline (use `--strict` to reject every portable gap)\n\n';

report += '## Bidirectional schema comparison\n\n';
report +=
  '| Difference | Direction | Classification |\n' +
  '|---|---|---|\n';
if (schemaDifferences.length === 0) {
  report += '| — | — | schemas match semantically |\n';
}
for (const difference of schemaDifferences) {
  const expected = SCHEMA_BASELINE[difference.id];
  let status;
  if (
    expected &&
    expected.expectedKind === difference.kind &&
    expected.expectedSide === difference.side
  ) {
    state.usedSchemaClassifications.add(difference.id);
    recordClassification(state, expected, `schema:${difference.id}`);
    status = renderClassification(expected);
  } else {
    status = '**UNCLASSIFIED SCHEMA DIFFERENCE**';
    state.unclassified.push(`schema:${difference.id} (${difference.message})`);
  }
  report +=
    `| \`${escapeCell(difference.id)}\` | ${escapeCell(difference.side)} | ` +
    `${escapeCell(status)} |\n`;
}
report += '\n';

report += '## Exact operation validation\n\n';
report +=
  `- Isolated generated operations: ${endpointOperationContracts.length}\n` +
  `- Valid against schema.gql: ` +
  `${endpointOperationContracts.filter(({ valid }) => valid).length}\n` +
  `- Invalid: ` +
  `${endpointOperationContracts.filter(({ valid }) => !valid).length}\n\n`;

report += '## GraphQL root-field implementation\n\n';
for (const rootName of ['Query', 'Mutation', 'Subscription']) {
  const cppFields = new Map(
    rootFieldEntries(cppSchema, rootName).map((field) => [field.name, field]),
  );
  const jsFields = new Map(
    rootFieldEntries(jsSchema, rootName).map((field) => [field.name, field]),
  );
  const names = [...new Set([...cppFields.keys(), ...jsFields.keys()])].sort();
  report +=
    `### ${rootName} (${names.length} unique fields)\n\n` +
    '| Field | Schema | Implementation |\n' +
    '|---|---|---|\n';
  for (const name of names) {
    const cppField = cppFields.get(name);
    const jsField = jsFields.get(name);
    const key = `${rootName}.${name}`;
    const schemaDifference = schemaDifferences.find(
      ({ id }) => id === `type:${key}`,
    );
    const schemaStatus =
      cppField && jsField
        ? cppField.signature === jsField.signature
          ? 'both'
          : 'both; signature differs'
        : cppField
          ? 'CrowdyCPP only'
          : 'CrowdyJS only';
    let status;
    if (usedFields.has(name)) {
      const reviewed = SCHEMA_BASELINE[`type:${key}`];
      status = schemaDifference
        ? reviewed
          ? `covered operation; ${renderClassification(reviewed)}`
          : '**UNCLASSIFIED ROOT SIGNATURE DIFFERENCE**'
        : 'covered';
    } else if ((cppField ?? jsField)?.deprecated) {
      status = 'deprecated waiver';
      state.deprecated.push(`root:${key}`);
    } else {
      const expected = ROOT_CLASSIFICATIONS[key];
      if (expected) {
        state.usedRootClassifications.add(key);
        recordClassification(state, expected, `root:${key}`);
        status = renderClassification(expected);
      } else {
        status = '**UNCLASSIFIED GAP**';
        state.unclassified.push(`root:${key}`);
      }
    }
    report +=
      `| \`${escapeCell(name)}\` | ${escapeCell(schemaStatus)} | ` +
      `${escapeCell(status)} |\n`;
  }
  report += '\n';
}

const tsAll = collectTsClasses(crowdyjsPath);
const cppAll = cppClassMethods();
report += '## CrowdyJS class/method implementation\n\n';
for (const [tsClass, methods] of Object.entries(tsAll).sort(([left], [right]) =>
  left.localeCompare(right),
)) {
  const classClassification = CLASS_CLASSIFICATIONS[tsClass];
  const cppName = CLASS_MAP[tsClass] ?? tsClass;
  if (Object.hasOwn(CLASS_MAP, tsClass)) state.usedClassMaps.add(tsClass);
  if (classClassification) {
    state.usedClassClassifications.add(tsClass);
  }
  const cppMethodNames = cppAll[cppName] ?? [];
  const cppMethods = new Set(cppMethodNames.map(normalizeName));
  report += `### ${tsClass} -> ${cppName}\n\n`;
  report += '| CrowdyJS method | Status |\n|---|---|\n';
  for (const method of methods) {
    const key = `${tsClass}.${method}`;
    const alias = METHOD_ALIASES[key];
    if (alias !== undefined) state.usedMethodAliases.add(key);
    const cppMethod = alias ?? method;
    let status;
    if (cppMethods.has(normalizeName(cppMethod))) {
      status = 'covered';
      if (
        tsClass.endsWith('API') &&
        !cppMethods.has(normalizeName(`${cppMethod}Async`))
      ) {
        const waiver = ASYNC_TWIN_WAIVERS[key];
        if (waiver) {
          state.usedAsyncTwinWaivers.add(key);
          status = `covered; async-twin waiver — ${waiver}`;
        } else {
          status = '**MISSING ASYNC TWIN**';
          state.unclassified.push(`method-twin:${key}`);
        }
      } else if (tsClass.endsWith('API')) {
        state.asyncTwinsChecked++;
      }
    } else {
      const expected = METHOD_CLASSIFICATIONS[key] ?? classClassification;
      if (expected) {
        if (METHOD_CLASSIFICATIONS[key]) state.usedMethodClassifications.add(key);
        recordClassification(state, expected, `method:${key}`);
        status = renderClassification(expected);
      } else {
        status = '**UNCLASSIFIED GAP**';
        state.unclassified.push(`method:${key}`);
      }
    }
    report += `| \`${escapeCell(method)}\` | ${escapeCell(status)} |\n`;
  }
  report += '\n';
}

report += '## Cross-cutting export and behavior audit\n\n';
report +=
  '| CrowdyJS export | Classification |\n' +
  '|---|---|\n';
for (const entry of crossCuttingSurfaces.exports) {
  const id = `export:${entry.module}.${entry.symbol}`;
  recordClassification(state, entry.classification, id);
  report +=
    `| \`${escapeCell(`${entry.module}#${entry.symbol}`)}\` | ` +
    `${escapeCell(renderClassification(entry.classification))} |\n`;
}
report += '\n';
for (const entry of crossCuttingSurfaces.behaviors) {
  const id = `surface:${entry.id}`;
  recordClassification(state, entry.classification, id);
  report +=
    `- \`${escapeInlineCode(entry.id)}\`: ` +
    `${renderClassification(entry.classification)}\n`;
}
report += '\n';

report += '## Strict-native surfaces not represented by one method\n\n';
for (const gap of STRICT_NATIVE_SURFACE_GAPS) {
  state.portable.push(`surface:${gap}`);
  report += `- **portable gap:** ${gap}\n`;
}
report += '\n';

report += '## CrowdyCPP surfaces CrowdyJS does not carry yet\n\n';
for (const [id, surface] of Object.entries(NATIVE_FIRST_SURFACES).sort(([a], [b]) => a.localeCompare(b))) {
  for (const { path, markers } of surface.native) {
    const file = join(root, ...path.split('/'));
    const source = existsSync(file) ? readFileSync(file, 'utf8') : null;
    for (const marker of markers) {
      if (source === null || !source.includes(marker)) {
        state.unclassified.push(`native-first:${id} (missing ${marker} in ${path})`);
      }
    }
  }
  const theirs = join(crowdyjsPath, ...surface.crowdyjs.path.split('/'));
  const theirSource = existsSync(theirs) ? readFileSync(theirs, 'utf8') : '';
  if (surface.crowdyjs.absent.some((marker) => theirSource.includes(marker))) {
    state.stale.push(`native-first:${id} (CrowdyJS ${surface.crowdyjs.path} carries it now)`);
  }
  state.nativeFirstChecked += 1;
  report += `- \`${escapeInlineCode(id)}\`: native first: ${surface.note}\n`;
}
report += '\n';

checkStaleClassifications(state);

report += '## Summary\n\n';
report += `- Semantic schema differences: ${schemaDifferences.length}\n`;
report +=
  `- Schema signature differences: ${
    schemaDifferences.filter(({ kind }) => kind.includes('signature')).length
  }\n`;
report +=
  `- Schema-invalid generated operations: ${
    endpointOperationContracts.filter(({ valid }) => !valid).length
  }\n`;
report +=
  `- Second-plane assertions checked: ${state.endpointPlanesChecked}\n`;
report += `- C++ sync/async method twins checked: ${state.asyncTwinsChecked}\n`;
report +=
  `- Reviewed async-twin waivers: ${state.usedAsyncTwinWaivers.size}\n`;
report += `- Key DTO fields type-checked: ${state.dtoFieldsChecked}\n`;
report +=
  `- Cross-cutting exports checked: ${state.crossCuttingExportsChecked}\n`;
report +=
  `- Cross-cutting behaviors checked: ${state.crossCuttingBehaviorsChecked}\n`;
report += `- Reviewed method aliases checked: ${state.usedMethodAliases.size}\n`;
report += `- Reviewed class maps checked: ${state.usedClassMaps.size}\n`;
report += `- Native-first surfaces checked: ${state.nativeFirstChecked}\n`;
report += `- Portable gap entries: ${state.portable.length}\n`;
report += `- Native-equivalent waivers: ${state.native.length}\n`;
report += `- Browser-only waivers: ${state.browser.length}\n`;
report += `- Covered schema extensions: ${state.covered.length}\n`;
report += `- Deprecated waivers: ${state.deprecated.length}\n`;
report += `- Unclassified differences: ${state.unclassified.length}\n`;
report += `- Stale classifications: ${state.stale.length}\n\n`;
const portableByKind = countPrefixes(state.portable);
report +=
  `Portable breakdown: ${portableByKind.schema} schema, ` +
  `${portableByKind.root} roots, ${portableByKind.method} methods, ` +
  `${portableByKind.surface} cross-cutting surfaces.\n\n`;

report += '### Exact portable gaps\n\n';
for (const id of [...new Set(state.portable)].sort()) {
  report += `- \`${escapeInlineCode(id)}\`\n`;
}
report += '\n';

if (state.unclassified.length > 0) {
  report += '### Unclassified failures\n\n';
  for (const id of state.unclassified.sort()) report += `- \`${escapeInlineCode(id)}\`\n`;
  report += '\n';
}
if (state.stale.length > 0) {
  report += '### Stale baseline failures\n\n';
  for (const id of state.stale.sort()) report += `- \`${escapeInlineCode(id)}\`\n`;
  report += '\n';
}
report = `${report.trimEnd()}\n`;

if (options.write) {
  const path = repoPath(options.write);
  writeFileSync(path, report);
  console.log(`wrote ${relativeName(path)}`);
}
if (options.check) {
  const path = repoPath(options.check);
  if (!existsSync(path) || readFileSync(path, 'utf8') !== report) {
    state.unclassified.push(`generated-report:${relativeName(path)}`);
    // The report records its own gate mode, so a matrix written without
    // --strict can never satisfy a --strict check. Echo the flag back rather
    // than let that read as a real parity difference.
    console.error(
      `${relativeName(path)} is stale; regenerate with the same gate mode:\n` +
        `  node tools/parity/parity.mjs --crowdyjs <path>` +
        `${options.strict ? ' --strict' : ''} --write ${relativeName(path)}`,
    );
  } else {
    console.log(`${relativeName(path)} is current`);
  }
}

console.log(
  [
    `schema differences=${schemaDifferences.length}`,
    `portable gaps=${state.portable.length}`,
    `native waivers=${state.native.length}`,
    `browser waivers=${state.browser.length}`,
    `unclassified=${state.unclassified.length}`,
    `stale=${state.stale.length}`,
  ].join(' '),
);

if (
  state.unclassified.length > 0 ||
  state.stale.length > 0 ||
  (options.strict && state.portable.length > 0)
) {
  process.exitCode = 1;
}

function parseArgs(args) {
  const parsed = {
    crowdyjs: null,
    write: null,
    check: null,
    strict: false,
  };
  for (let index = 0; index < args.length; index++) {
    const argument = args[index];
    if (argument === '--strict') {
      parsed.strict = true;
    } else if (['--crowdyjs', '--write', '--check'].includes(argument)) {
      const value = args[++index];
      if (!value) fail(`missing value for ${argument}`);
      parsed[argument.slice(2)] = value;
    } else {
      fail(`unknown argument: ${argument}`);
    }
  }
  if (parsed.write && parsed.check) fail('--write and --check are mutually exclusive');
  return parsed;
}

function classification(category, reason, expectedKind, expectedSide) {
  return { category, reason, expectedKind, expectedSide };
}

function classifyNames(rootName, names, category, reason) {
  return Object.fromEntries(
    names.map((name) => [`${rootName}.${name}`, classification(category, reason)]),
  );
}

function classifySchema(ids, category, reason, expectedKind, expectedSide) {
  return Object.fromEntries(
    ids.map((id) => [
      id,
      classification(category, reason, expectedKind, expectedSide),
    ]),
  );
}

function exportModule(
  symbols,
  category,
  reason,
  nativeSymbols = {},
  nativePaths = null,
) {
  return {
    symbols: [...symbols].sort(),
    classification: classification(category, reason),
    nativeSymbols,
    nativePaths,
  };
}

function crossCuttingSurfaceResults() {
  const exports = [];
  const behaviors = [];
  const failures = [];
  const stale = [];
  const cppSources = new Map();

  for (const [module, baseline] of Object.entries(
    CROSS_CUTTING_EXPORT_MODULES,
  )) {
    if (
      STRICT_NATIVE_EXPORT_MODULES.has(module) &&
      baseline.classification.category !== CATEGORY.NATIVE
    ) {
      failures.push(
        `export-module:${module} (portable module must be a native equivalent)`,
      );
    }
    const path = join(crowdyjsPath, ...module.split('/'));
    if (!existsSync(path)) {
      stale.push(`export-module:${module} (module missing)`);
      continue;
    }
    const actual = typescriptExports(readFileSync(path, 'utf8'));
    const expected = new Set(baseline.symbols);
    for (const symbol of actual) {
      if (!expected.has(symbol)) {
        failures.push(`export:${module}.${symbol} (new cross-cutting export)`);
      }
    }
    for (const symbol of baseline.symbols) {
      const id = `export:${module}.${symbol}`;
      if (!actual.has(symbol)) {
        stale.push(id);
        continue;
      }
      exports.push({
        module,
        symbol,
        classification: baseline.classification,
      });
      if (baseline.classification.category !== CATEGORY.NATIVE) continue;

      const nativeSymbol = baseline.nativeSymbols[symbol];
      const nativePath =
        typeof baseline.nativePaths === 'string'
          ? baseline.nativePaths
          : baseline.nativePaths?.[symbol];
      if (!nativeSymbol || !nativePath) {
        failures.push(`${id} (native equivalent is not specified)`);
        continue;
      }
      if (!cppSources.has(nativePath)) {
        const fullPath = join(root, ...nativePath.split('/'));
        cppSources.set(
          nativePath,
          existsSync(fullPath) ? readFileSync(fullPath, 'utf8') : null,
        );
      }
      const cppSource = cppSources.get(nativePath);
      const identifier = new RegExp(
        `\\b${escapeRegExp(nativeSymbol)}\\b`,
        'u',
      );
      if (cppSource === null || !identifier.test(cppSource)) {
        failures.push(
          `${id} (missing ${nativeSymbol} in ${nativePath})`,
        );
      }
    }
  }

  for (const [id, baseline] of Object.entries(CROSS_CUTTING_BEHAVIORS)) {
    const path = join(crowdyjsPath, ...baseline.path.split('/'));
    if (!existsSync(path)) {
      stale.push(`surface:${id} (source missing)`);
      continue;
    }
    const source = readFileSync(path, 'utf8');
    let found = true;
    if (baseline.packageExport) {
      const manifest = JSON.parse(source);
      found = Object.hasOwn(manifest.exports ?? {}, baseline.packageExport);
    } else {
      found = baseline.markers.every((marker) => source.includes(marker));
    }
    if (!found) {
      stale.push(`surface:${id}`);
      continue;
    }
    behaviors.push({ id, classification: baseline.classification });
  }

  exports.sort(
    (left, right) =>
      left.module.localeCompare(right.module) ||
      left.symbol.localeCompare(right.symbol),
  );
  behaviors.sort((left, right) => left.id.localeCompare(right.id));
  return { exports, behaviors, failures, stale };
}

function typescriptExports(source) {
  const names = new Set();
  const declarationPattern =
    /\bexport\s+(?:(?:declare|abstract|async)\s+)*(?:class|function|const|let|var|interface|type|enum)\s+([A-Za-z_]\w*)/gu;
  for (const match of source.matchAll(declarationPattern)) names.add(match[1]);

  const listPattern =
    /\bexport\s+(?:type\s+)?\{([\s\S]*?)\}\s*(?:from\s+['"][^'"]+['"]\s*)?;/gu;
  for (const match of source.matchAll(listPattern)) {
    for (const raw of match[1].split(',')) {
      const value = raw.replace(/\/\*[\s\S]*?\*\//gu, '').trim();
      if (!value) continue;
      const withoutType = value.replace(/^type\s+/u, '');
      const parts = withoutType.split(/\s+as\s+/u);
      const exported = parts.at(-1)?.trim();
      if (/^[A-Za-z_]\w*$/u.test(exported ?? '')) names.add(exported);
    }
  }
  return names;
}

function escapeRegExp(value) {
  return String(value).replace(/[.*+?^${}()|[\]\\]/gu, '\\$&');
}

function renderClassification(value) {
  if (value.category === CATEGORY.PORTABLE) return `portable gap — ${value.reason}`;
  if (value.category === CATEGORY.NATIVE) return `native equivalent — ${value.reason}`;
  if (value.category === CATEGORY.BROWSER) return `browser exclusion — ${value.reason}`;
  return `covered — ${value.reason}`;
}

function recordClassification(state, value, id) {
  if (value.category === CATEGORY.PORTABLE) state.portable.push(id);
  else if (value.category === CATEGORY.NATIVE) state.native.push(id);
  else if (value.category === CATEGORY.BROWSER) state.browser.push(id);
  else if (value.category === CATEGORY.COVERED) state.covered.push(id);
  else state.unclassified.push(`${id} (unknown classification ${value.category})`);
}

function checkStaleClassifications(state) {
  for (const key of Object.keys(SCHEMA_BASELINE)) {
    if (!state.usedSchemaClassifications.has(key)) {
      state.stale.push(`schema:${key}`);
    }
  }
  for (const key of Object.keys(ROOT_CLASSIFICATIONS)) {
    if (!state.usedRootClassifications.has(key)) {
      state.stale.push(`root:${key}`);
    }
  }
  for (const key of Object.keys(METHOD_CLASSIFICATIONS)) {
    if (!state.usedMethodClassifications.has(key)) {
      state.stale.push(`method:${key}`);
    }
  }
  for (const key of Object.keys(CLASS_CLASSIFICATIONS)) {
    if (!state.usedClassClassifications.has(key)) {
      state.stale.push(`class:${key}`);
    }
  }
  for (const key of Object.keys(METHOD_ALIASES)) {
    if (!state.usedMethodAliases.has(key)) {
      state.stale.push(`method-alias:${key}`);
    }
  }
  for (const key of Object.keys(CLASS_MAP)) {
    if (!state.usedClassMaps.has(key)) {
      state.stale.push(`class-map:${key}`);
    }
  }
  for (const [key, expected] of Object.entries(STRICT_CLASS_MAPS)) {
    if (CLASS_MAP[key] !== expected) {
      state.stale.push(
        `class-map:${key} (expected ${expected}, got ${CLASS_MAP[key] ?? 'missing'})`,
      );
    }
  }
  for (const key of Object.keys(ASYNC_TWIN_WAIVERS)) {
    if (!state.usedAsyncTwinWaivers.has(key)) {
      state.stale.push(`async-twin:${key}`);
    }
  }
}

function operationEndpointContracts() {
  const apiSchema = buildSchema(readFileSync(join(root, 'schema.gql'), 'utf8'));
  const contracts = [];
  const operations = join(root, 'operations');
  for (const domain of readdirSync(operations).sort()) {
    const directory = join(operations, domain);
    if (!statSync(directory).isDirectory()) continue;
    for (const file of readdirSync(directory).sort()) {
      if (!file.endsWith('.graphql')) continue;
      const document = parse(readFileSync(join(directory, file), 'utf8'), {
        noLocation: true,
      });
      const fragments = new Map(
        document.definitions
          .filter(
            (definition) => definition.kind === Kind.FRAGMENT_DEFINITION,
          )
          .map((definition) => [definition.name.value, definition]),
      );
      for (const operation of document.definitions.filter(
        (definition) => definition.kind === Kind.OPERATION_DEFINITION,
      )) {
        if (!operation.name) {
          throw new Error(`${domain}/${file}: anonymous operation`);
        }
        const names = new Set();
        collectOperationSpreads(operation, names);
        const selected = [];
        const pending = [...names];
        while (pending.length > 0) {
          const name = pending.shift();
          if (selected.some((fragment) => fragment.name.value === name)) {
            continue;
          }
          const fragment = fragments.get(name);
          if (!fragment) {
            throw new Error(
              `${domain}/${file}:${operation.name.value} missing fragment ${name}`,
            );
          }
          selected.push(fragment);
          const nested = new Set();
          collectOperationSpreads(fragment, nested);
          pending.push(...nested);
        }
        const isolated = {
          kind: Kind.DOCUMENT,
          definitions: [operation, ...selected],
        };
        contracts.push({
          domain,
          file,
          name: operation.name.value,
          valid: validate(apiSchema, isolated).length === 0,
        });
      }
    }
  }
  return contracts;
}

function collectOperationSpreads(node, names) {
  if (!node || typeof node !== 'object') return;
  if (node.kind === Kind.FRAGMENT_SPREAD) names.add(node.name.value);
  for (const value of Object.values(node)) {
    if (Array.isArray(value)) {
      for (const entry of value) collectOperationSpreads(entry, names);
    } else {
      collectOperationSpreads(value, names);
    }
  }
}

// Both SDKs talk to ONE origin as of CrowdyJS 14 / CrowdyCPP 0.20.0. This used
// to compare, per operation, which of two planes each SDK routed it to — a check
// that becomes vacuous the moment there is one plane, and whose "no comparable
// routes found" failure would have been the only thing it could still say.
//
// Inverted: assert that NEITHER SDK has a second plane. It reads both sources
// because the collapse only holds while both agree; a management client
// reappearing on either side is a real regression, and one that would otherwise
// show up as a silent routing difference rather than as a parity failure.
function endpointPlaneParityResults() {
  const failures = [];
  let checked = 0;
  const sources = [
    {
      label: 'CrowdyCPP',
      path: join(root, 'include', 'crowdy', 'domains', 'marketplace.hpp'),
      patterns: [/\bmanagement_\b/gu, /\bmanagementGql\b/gu],
    },
    {
      label: 'CrowdyCPP',
      path: join(
        root, 'include', 'crowdy', 'domains', 'crowdy_studio_agent.hpp',
      ),
      patterns: [/\bmanagement_\b/gu, /\bmanagementGql\b/gu],
    },
    {
      label: 'CrowdyJS',
      path: join(crowdyjsPath, 'src', 'domains', 'marketplace.ts'),
      patterns: [/\bthis\.management\b/gu],
    },
    {
      label: 'CrowdyJS',
      path: join(crowdyjsPath, 'src', 'crowdy-client.ts'),
      patterns: [/\bthis\.management\s*=/gu],
    },
  ];
  for (const { label, path, patterns } of sources) {
    if (!existsSync(path)) {
      failures.push(`endpoint-plane:${path} (source missing)`);
      continue;
    }
    const source = readFileSync(path, 'utf8');
    for (const pattern of patterns) {
      checked++;
      const hits = [...source.matchAll(pattern)];
      if (hits.length > 0) {
        failures.push(
          `endpoint-plane:${label}.${basename(path)} reintroduces a second ` +
            `plane (${hits.length} x ${pattern.source})`,
        );
      }
    }
  }
  return { checked, failures };
}

function keyDtoContractResults() {
  const failures = [];
  let checked = 0;
  const cppTypes = readFileSync(
    join(root, 'include', 'crowdy', 'domains', 'types.hpp'),
    'utf8',
  );
  const tsAuth = readFileSync(
    join(crowdyjsPath, 'src', 'domains', 'auth.ts'),
    'utf8',
  );
  const cppAuthFields = dataFields(
    declarationBlock(cppTypes, /struct\s+AuthResponse\s*\{/gu),
  );
  const cppExec = readFileSync(
    join(root, 'include', 'crowdy', 'domains', 'exec.hpp'),
    'utf8',
  );
  // The CLIENT half a native sandbox receives (0.50.0: the legacy
  // ClientArtifactBytes went with player compute).
  const cppArtifactFields = dataFields(
    declarationBlock(cppExec, /struct\s+ExecModClientArtifactBytes\s*\{/gu),
  );
  const tsAuthFields = dataFields(
    declarationBlock(tsAuth, /export\s+interface\s+AuthResponse\s*\{/gu),
    true,
  );

  const assertField = (label, fields, name, type) => {
    checked++;
    const actual = fields.get(name);
    if (normalizeType(actual) !== normalizeType(type)) {
      failures.push(
        `dto:${label}.${name} (expected ${type}, got ${actual ?? 'missing'})`,
      );
    }
  };
  assertField('CrowdyCPP.AuthResponse', cppAuthFields, 'token', 'std::string');
  assertField(
    'CrowdyCPP.AuthResponse',
    cppAuthFields,
    'gameTokenId',
    'std::string',
  );
  assertField('CrowdyJS.AuthResponse', tsAuthFields, 'token', 'string');
  assertField(
    'CrowdyJS.AuthResponse',
    tsAuthFields,
    'gameTokenId',
    'string',
  );
  assertField(
    'CrowdyCPP.ExecModClientArtifactBytes',
    cppArtifactFields,
    'bytes',
    'std::vector<std::uint8_t>',
  );
  assertField(
    'CrowdyCPP.ExecModClientArtifactBytes',
    cppArtifactFields,
    'digest',
    'std::string',
  );
  assertField(
    'CrowdyCPP.ExecModClientArtifactBytes',
    cppArtifactFields,
    'fuelPerDispatch',
    'std::string',
  );
  assertField(
    'CrowdyCPP.ExecModClientArtifactBytes',
    cppArtifactFields,
    'capabilitySummaryJson',
    'std::string',
  );
  assertField(
    'CrowdyCPP.ExecModClientArtifactBytes',
    cppArtifactFields,
    'capabilityHash',
    'std::string',
  );
  assertField(
    'CrowdyCPP.ExecModClientArtifactBytes',
    cppArtifactFields,
    'abiVersion',
    'int',
  );
  return { checked, failures };
}

function declarationBlock(source, pattern) {
  const match = pattern.exec(source);
  if (!match) return '';
  return balancedBlock(source, pattern.lastIndex - 1);
}

function dataFields(body, typescript = false) {
  const fields = new Map();
  for (const rawLine of body.split('\n')) {
    const line = rawLine.replace(/\/\/.*$/u, '').trim();
    if (!line.endsWith(';')) continue;
    const match = typescript
      ? line.match(/^([A-Za-z_]\w*)\??\s*:\s*(.+);$/u)
      : line.match(/^(.+?)\s+([A-Za-z_]\w*)\s*(?:=[^;]+)?;$/u);
    if (!match) continue;
    const name = typescript ? match[1] : match[2];
    const type = typescript ? match[2] : match[1];
    fields.set(name, type.trim());
  }
  return fields;
}

function normalizeType(value) {
  return String(value ?? '').replace(/\s+/gu, '');
}

function operationRootFields() {
  const used = new Set();
  const operations = join(root, 'operations');
  for (const domain of readdirSync(operations).sort()) {
    const directory = join(operations, domain);
    if (!statSync(directory).isDirectory()) continue;
    for (const file of readdirSync(directory).sort()) {
      if (!file.endsWith('.graphql')) continue;
      collectRootFields(readFileSync(join(directory, file), 'utf8'), used);
    }
  }
  return used;
}

function inlineRootFields() {
  const used = new Set();
  walkFiles(join(root, 'include'), (path) => {
    if (!path.endsWith('.hpp')) return;
    const text = readFileSync(path, 'utf8');
    for (const match of text.matchAll(/R"gql\(([\s\S]*?)\)gql"/gu)) {
      collectRootFields(match[1], used);
    }
    const joined = text.replace(/"\s*\n\s*"/gu, '');
    for (const match of joined.matchAll(
      /"((?:query|mutation|subscription)\s+\w+[\s\S]*?)"/gu,
    )) {
      collectRootFields(match[1], used);
    }
  });
  return used;
}

/** Add each operation's root-level selections to `out`. */
function collectRootFields(document, out) {
  const tokens = documentTokens(document);
  let index = 0;
  while (index < tokens.length) {
    const kind = tokens[index];
    if (!['query', 'mutation', 'subscription'].includes(kind)) {
      index++;
      continue;
    }
    index++;
    if (isName(tokens[index])) index++;
    if (tokens[index] === '(') index = skipGroup(tokens, index, '(', ')');
    index = skipDirectives(tokens, index);
    if (tokens[index] !== '{') continue;
    const close = matchingToken(tokens, index, '{', '}');
    collectSelections(tokens.slice(index + 1, close), out);
    index = close + 1;
  }
}

function collectSelections(tokens, out) {
  let index = 0;
  while (index < tokens.length) {
    if (tokens[index] === '...') {
      index++;
      if (tokens[index] === 'on') index += 2;
      else index++;
      continue;
    }
    if (!isName(tokens[index])) {
      index++;
      continue;
    }
    let field = tokens[index++];
    if (tokens[index] === ':') {
      index++;
      field = tokens[index++];
    }
    if (field && !field.startsWith('__')) out.add(field);
    if (tokens[index] === '(') index = skipGroup(tokens, index, '(', ')');
    index = skipDirectives(tokens, index);
    if (tokens[index] === '{') {
      index = matchingToken(tokens, index, '{', '}') + 1;
    }
  }
}

function documentTokens(document) {
  const stripped = document
    .replace(/#[^\n]*/gu, ' ')
    .replace(/"""[\s\S]*?"""/gu, ' ')
    .replace(/"(?:\\.|[^"\\])*"/gu, '""');
  return stripped.match(/\.{3}|[_A-Za-z][_0-9A-Za-z]*|[$!():=@[\]{|}]/gu) ?? [];
}

function matchingToken(tokens, openIndex, open, close) {
  let depth = 0;
  for (let index = openIndex; index < tokens.length; index++) {
    if (tokens[index] === open) depth++;
    else if (tokens[index] === close) {
      depth--;
      if (depth === 0) return index;
    }
  }
  throw new Error(`unclosed GraphQL document ${open}`);
}

function skipGroup(tokens, index, open, close) {
  return matchingToken(tokens, index, open, close) + 1;
}

function skipDirectives(tokens, start) {
  let index = start;
  while (tokens[index] === '@') {
    index += 2;
    if (tokens[index] === '(') index = skipGroup(tokens, index, '(', ')');
  }
  return index;
}

function isName(value) {
  return typeof value === 'string' && /^[_A-Za-z][_0-9A-Za-z]*$/u.test(value);
}

function collectTsClasses(crowdyjs) {
  const all = {};
  const directories = [
    join(crowdyjs, 'src', 'domains'),
    join(crowdyjs, 'src', 'kit'),
    // The kit's typed clients for the starter hubs (CrowdyJS 18.11.0).
    join(crowdyjs, 'src', 'kit', 'modules'),
    join(crowdyjs, 'src', 'stores'),
  ];
  for (const directory of directories) {
    if (!existsSync(directory)) continue;
    mergeClasses(
      all,
      tsClassMethods(
        directory,
        readdirSync(directory).filter((file) => file.endsWith('.ts')),
      ),
    );
  }
  mergeClasses(all, tsClassMethods(join(crowdyjs, 'src'), ['world.ts']));
  mergeClasses(
    all,
    tsClassMethods(join(crowdyjs, 'src', 'crowdy-studio'), [
      'controller.ts',
      'dom-shell.ts',
      'layout.ts',
    ]),
  );
  mergeClasses(
    all,
    tsClassMethods(join(crowdyjs, 'src', 'crowdy-studio', 'github'), [
      'transport.ts',
    ]),
  );
  mergeClasses(
    all,
    tsClassMethods(join(crowdyjs, 'src', 'live-coding'), [
      'vfs.ts',
      'worker-transport.ts',
    ]),
  );
  mergeClasses(
    all,
    tsClassMethods(join(crowdyjs, 'src', 'crowdy-studio', 'embed'), [
      'dock.ts',
      'hud-layer.ts',
      'panel.ts',
    ]),
  );
  return all;
}

function tsClassMethods(directory, files) {
  const classes = {};
  for (const file of files) {
    const path = join(directory, file);
    if (!existsSync(path)) continue;
    const text = readFileSync(path, 'utf8');
    const classPattern = /export\s+class\s+(\w+)[^{]*\{/gu;
    let classMatch;
    while ((classMatch = classPattern.exec(text)) !== null) {
      const name = classMatch[1];
      const body = balancedBlock(text, classPattern.lastIndex - 1);
      const methods = new Set();
      const methodPattern =
        /(?:^|\n)  (?!private\b|protected\b)(?:(?:public|static|async|readonly|get|set)\s+)*([A-Za-z_]\w*)\s*(?:<[^;\n{]+>)?\s*[(=<]/gu;
      for (const methodMatch of body.matchAll(methodPattern)) {
        const identifier = methodMatch[1];
        if (
          ![
            'constructor',
            'if',
            'for',
            'return',
            'switch',
            'while',
            'catch',
          ].includes(identifier)
        ) {
          methods.add(identifier);
        }
      }
      for (const groupMatch of body.matchAll(
        /readonly\s+(\w+)\s*=\s*\{([\s\S]*?)\n  \};/gu,
      )) {
        methods.delete(groupMatch[1]);
        for (const methodMatch of groupMatch[2].matchAll(
          /(?:^|\n)    ([A-Za-z_]\w*)\s*:\s*(?:async\s*)?\(/gu,
        )) {
          methods.add(`${groupMatch[1]}.${methodMatch[1]}`);
        }
      }
      if (methods.size > 0) classes[name] = [...methods].sort();
    }
  }
  return classes;
}

function cppClassMethods() {
  const classes = {};
  walkFiles(join(root, 'include', 'crowdy'), (path) => {
    if (!path.endsWith('.hpp')) return;
    const text = readFileSync(path, 'utf8');
    const classPattern = /(?:^|\n)class\s+(\w+)[^;{]*\{/gu;
    let classMatch;
    while ((classMatch = classPattern.exec(text)) !== null) {
      const name = classMatch[1];
      const body = balancedBlock(text, classPattern.lastIndex - 1);
      const methods = new Set();
      let visible = !/\n\s*public:/u.test(body);
      for (const rawLine of body.split('\n')) {
        const line = rawLine.trim();
        if (line === 'public:') {
          visible = true;
          continue;
        }
        if (line === 'private:' || line === 'protected:') {
          visible = false;
          continue;
        }
        if (!visible) continue;
        const methodMatch = rawLine.match(
          /^\s{2}[^=;{}]+?[&*\s](\w+)\s*\(/u,
        );
        if (
          methodMatch &&
          !['if', 'for', 'while', 'switch', 'return', 'operator'].includes(
            methodMatch[1],
          ) &&
          methodMatch[1] !== name
        ) {
          methods.add(methodMatch[1]);
        }
      }
      if (methods.size > 0) {
        classes[name] = [
          ...new Set([...(classes[name] ?? []), ...methods]),
        ].sort();
      }
    }
  });
  return classes;
}

function balancedBlock(text, openBraceIndex) {
  let depth = 0;
  let quote = null;
  let escaped = false;
  let lineComment = false;
  let blockComment = false;
  for (let index = openBraceIndex; index < text.length; index++) {
    const character = text[index];
    const next = text[index + 1];
    if (lineComment) {
      if (character === '\n') lineComment = false;
      continue;
    }
    if (blockComment) {
      if (character === '*' && next === '/') {
        blockComment = false;
        index++;
      }
      continue;
    }
    if (quote) {
      if (!escaped && character === quote) quote = null;
      escaped = !escaped && character === '\\';
      if (character !== '\\') escaped = false;
      continue;
    }
    if (character === '/' && next === '/') {
      lineComment = true;
      index++;
      continue;
    }
    if (character === '/' && next === '*') {
      blockComment = true;
      index++;
      continue;
    }
    if (character === '"' || character === "'" || character === '`') {
      quote = character;
      escaped = false;
      continue;
    }
    if (character === '{') depth++;
    else if (character === '}') {
      depth--;
      if (depth === 0) return text.slice(openBraceIndex + 1, index);
    }
  }
  return text.slice(openBraceIndex + 1);
}

function mergeClasses(target, source) {
  for (const [name, methods] of Object.entries(source)) {
    target[name] = [...new Set([...(target[name] ?? []), ...methods])].sort();
  }
}

function walkFiles(directory, callback) {
  for (const entry of readdirSync(directory).sort()) {
    const path = join(directory, entry);
    if (statSync(path).isDirectory()) walkFiles(path, callback);
    else callback(path);
  }
}

function normalizeName(value) {
  return value.toLowerCase().replace(/[^a-z0-9]/gu, '');
}

function gitRevision(directory) {
  try {
    return execFileSync('git', ['rev-parse', 'HEAD'], {
      cwd: directory,
      encoding: 'utf8',
      stdio: ['ignore', 'pipe', 'ignore'],
    }).trim();
  } catch {
    return 'unknown';
  }
}

function repoPath(path) {
  return isAbsolute(path) ? path : join(root, path);
}

function relativeName(path) {
  return path.startsWith(`${root}/`) ? path.slice(root.length + 1) : path;
}

function escapeCell(value) {
  return String(value).replace(/\\/gu, '\\\\').replace(/\|/gu, '\\|').replace(/\n/gu, ' ');
}

function escapeInlineCode(value) {
  return String(value).replace(/\\/gu, '\\\\').replace(/`/gu, '\\`');
}

function countPrefixes(values) {
  const counts = { schema: 0, root: 0, method: 0, surface: 0 };
  for (const value of values) {
    const prefix = String(value).split(':', 1)[0];
    if (prefix in counts) counts[prefix]++;
  }
  return counts;
}

function fail(message) {
  console.error(message);
  process.exit(2);
}
