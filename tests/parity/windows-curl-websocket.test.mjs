import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { join, resolve } from 'node:path';

const root = resolve(import.meta.dirname, '..', '..');
const source = readFileSync(join(root, 'src/graphql/websocket_curl.cpp'), 'utf8');

test('websocket_curl.cpp defines NOMINMAX before curl.h', () => {
  const nomin = source.indexOf('NOMINMAX');
  const curl = source.indexOf('#include <curl/curl.h>');
  assert.ok(nomin !== -1 && curl !== -1);
  assert.ok(nomin < curl, 'NOMINMAX must be defined before curl.h includes windows.h');
});

test('websocket_curl.cpp drops windows.h min/max after the standard headers', () => {
  const limits = source.indexOf('#include <limits>');
  const guard = source.indexOf('#include "curl_windows.hpp"');
  const curl = source.indexOf('#include <curl/curl.h>');
  assert.ok(limits !== -1 && guard !== -1 && curl !== -1);
  assert.ok(curl < guard && limits < guard);
});

test('the queued-byte cap does not call max() as a macro', () => {
  assert.match(source, /numeric_limits<std::size_t>::max\)\(\)/u);
  assert.doesNotMatch(source, /numeric_limits<std::size_t>::max\(\)/u);
});
