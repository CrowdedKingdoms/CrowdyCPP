/**
 * The documents written in headers (R"gql(...)gql" under include/crowdy/domains/) while the
 * published schema this SDK generates from trails the Application API they were written for.
 *
 * A generated document is checked against schema.gql by the code generator. A header-written
 * one is not, so this test does it: every such document must parse, and the ONLY things
 * schema.gql may refuse in it are the ones listed here, which are what Application API v2.97.0
 * added. A typo in a header document, or a field no release has, fails here instead of at a
 * player's first call.
 *
 * WHEN schema.gql CARRIES v2.97.0 THIS TEST FAILS, on purpose: the list below then names
 * refusals that no longer happen. That is the moment for the patch release (AGENTS.md, "What
 * to do when the published schema has v2.97"): move each document to operations/, alias the
 * header constant to the generated one, and empty this list.
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';
import { buildSchema, parse, validate } from 'graphql';

const repo = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const domains = join(repo, 'include', 'crowdy', 'domains');

/**
 * What schema.gql (Application API v2.96.0) refuses in each header-written document, by
 * operation name. Each line is graphql's own message. Application API v2.97.0 has all of it.
 */
const NEEDS_V2_97 = {
  PlayerChanges: ['Cannot query field "playerChanges" on type "Query".'],
  OrgTokenOperations: ['Cannot query field "orgTokenOperations" on type "Query".'],
  AppGraphqlOperations: [
    'Unknown argument "to" on field "Query.appGraphqlOperations".',
    'Cannot query field "calls" on type "GraphqlOperationUsageRow".',
  ],
  VoxelUpdateCount: ['Cannot query field "newestCreatedAt" on type "VoxelUpdateCount".'],
  ListVoxelUpdatesByDistance: [
    'Cannot query field "completeThrough" on type "VoxelUpdatesByDistanceResponse".',
  ],
  ListVoxelUpdatesByDistanceCells: [
    'Cannot query field "completeThrough" on type "VoxelUpdatesByDistanceResponse".',
  ],
  ListVoxelUpdatesByDistanceCellsTimed: [
    'Cannot query field "completeThrough" on type "VoxelUpdatesByDistanceResponse".',
  ],
  ExecInstances: [
    'Unknown argument "heldBack" on field "Query.execInstances".',
    'Unknown argument "nodeType" on field "Query.execInstances".',
    'Unknown argument "key" on field "Query.execInstances".',
    ...[
      'heldBackSince',
      'startFailures',
      'nextStartAt',
      'erasuresWaiting',
      'lastStartFuel',
      'lastStartFuelLimit',
      'lastSnapshotFuel',
      'lastSnapshotBytes',
      'fuelPerCall',
    ].map((field) => `Cannot query field "${field}" on type "ExecInstance".`),
  ],
  ExecAppStatus: ['Cannot query field "heldBack" on type "ExecAppStatus".'],
};

/** Every R"gql(...)gql" document in the domain headers: `{ file, name, text }`. */
function headerDocuments() {
  const found = [];
  for (const file of readdirSync(domains).filter((name) => name.endsWith('.hpp')).sort()) {
    const source = readFileSync(join(domains, file), 'utf8');
    for (const match of source.matchAll(/R"gql\(([\s\S]*?)\)gql"/g)) {
      const document = parse(match[1]);
      const operations = document.definitions.filter((d) => d.kind === 'OperationDefinition');
      assert.equal(operations.length, 1, `${file}: a header document holds one operation`);
      found.push({ file, name: operations[0].name.value, text: match[1], document });
    }
  }
  return found;
}

const schema = buildSchema(readFileSync(join(repo, 'schema.gql'), 'utf8'));
const documents = headerDocuments();

test('every header-written document parses, and is refused only for what v2.97.0 added', () => {
  for (const { file, name, document } of documents) {
    const refused = validate(schema, document).map((error) => error.message.replace(/ Did you mean .*$/, ''));
    const expected = NEEDS_V2_97[name] ?? [];
    assert.deepEqual(
      [...refused].sort(),
      [...expected].sort(),
      `${file}: ${name} is refused by schema.gql for something other than the list in this test`,
    );
  }
});

test('the list names only documents that exist, each once', () => {
  const names = documents.map((d) => d.name);
  assert.equal(new Set(names).size, names.length, 'an operation is written in one header only');
  for (const name of Object.keys(NEEDS_V2_97)) {
    assert.ok(names.includes(name), `${name} is in the list and in no header`);
  }
});

test('a header-written document has a reason to be there', () => {
  // One that schema.gql takes whole belongs in operations/, where the generator checks it.
  // The alias of a generated document (`= gen::...`) is not a literal and is not seen here.
  for (const { file, name } of documents) {
    assert.ok(NEEDS_V2_97[name]?.length, `${file}: ${name} validates against schema.gql; move it to operations/`);
  }
});
