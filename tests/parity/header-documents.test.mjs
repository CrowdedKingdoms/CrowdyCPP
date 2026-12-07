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
 * WHEN schema.gql CATCHES UP THIS TEST FAILS, on purpose: the list below then names refusals
 * that no longer happen. That is the moment for the patch release: move each document to
 * operations/, alias the header constant to the generated one, and empty the list. 0.98.1
 * did that for the nine documents of 0.98.0 (AGENTS.md, "0.98.1").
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
 * What schema.gql refuses in each header-written document, by operation name. Each line is
 * graphql's own message. Empty since 0.98.1: schema.gql carries Application API v2.100.0,
 * and the nine documents 0.98.0 wrote in headers are generated from operations/. The next
 * release that is ahead of the published schema lists its documents here.
 */
const NEEDS_V2_97 = {};

/**
 * Documents that validate against schema.gql and are written in a header all the same: the
 * three stored-edits reads WITHOUT `completeThrough`, which are sent in place of the
 * generated ones once an Application API has refused that field (one before v2.97.0).
 * operations/ holds one document for each operation name, and the generated one asks with
 * the field, so the fallback's lives in the header.
 */
const FALLBACK = new Set([
  'ListVoxelUpdatesByDistance',
  'ListVoxelUpdatesByDistanceCells',
  'ListVoxelUpdatesByDistanceCellsTimed',
]);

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
    if (FALLBACK.has(name)) continue;
    assert.ok(NEEDS_V2_97[name]?.length, `${file}: ${name} validates against schema.gql; move it to operations/`);
  }
  // A fallback is the operation less one field, so it asks for nothing the other does not.
  for (const { file, name, text } of documents) {
    if (!FALLBACK.has(name)) continue;
    assert.equal(text.includes('completeThrough'), false, `${file}: the fallback ${name} must not ask for completeThrough`);
    const generated = readFileSync(join(repo, 'operations', 'voxels', `${name}.graphql`), 'utf8');
    assert.equal(generated.includes('completeThrough'), true, `operations/voxels/${name}.graphql asks for completeThrough`);
  }
  assert.equal(documents.filter((d) => FALLBACK.has(d.name)).length, FALLBACK.size, 'each fallback is written once');
});
