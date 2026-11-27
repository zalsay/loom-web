import assert from 'node:assert/strict';
import test from 'node:test';
import { checkedPadURL } from './pad-pages.js';
const base = 'http://192.168.1.22:8088',
  token = 'a1'.repeat(16);
const paths = {
  libraryLink: `/l/${token}/`,
  singleLink: `/s/${token}/card`,
  photos: `/u/${token}/`,
};
test('the exact firmware URLs work only for their corresponding mode', () => {
  for (const [kind, path] of Object.entries(paths)) {
    assert.equal(checkedPadURL('  ' + base + path + ' ', kind), base + path);
    for (const other of Object.keys(paths))
      if (other !== kind) assert.equal(checkedPadURL(base + path, other), null);
  }
});
test('reject arbitrary external domains, alternate paths, protocol and encoded origins', () => {
  const path = paths.libraryLink;
  for (const input of [
    'javascript:void(0)',
    'data:text/plain,abc',
    'http://example.org:8088' + path,
    'http://127.0.0.1:8088' + path,
    'http://192.168.1.022:8088' + path,
    'http://192.168.1.22:8088@elsewhere.invalid' + path,
    'https://192.168.1.22:8088' + path,
    base + '/l/wrong/',
    base + path + '#anchor',
    base + path + '?token=x',
    base + path + 'c1',
    base + path + '../',
    base + path + '%2f',
    base + path + '\\',
    base + '/u/' + token + '/photo',
  ])
    assert.equal(checkedPadURL(input, 'libraryLink'), null, input);
  assert.equal(checkedPadURL(base + path, 'toString'), null);
});
