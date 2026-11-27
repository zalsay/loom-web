import test from 'node:test';
import assert from 'node:assert/strict';
import { createTeamPage, createTableRounds } from './team.factory.js';

function mount() {
  const store = createTableRounds()('bound-session');
  return { store, act: (type, args = {}) => store.dispatch({ revision: store.snapshot().revision, type, ...args }) };
}

test('only an explicitly selected predefined template can be published; no private payload is retained', () => {
  const { store, act } = mount();
  act('publish'); act('select', { template: '__proto__' }); act('select', { template: 'private words' });
  assert.equal(store.snapshot().revision, 0);
  act('select', { template: 'observe', name: 'private A' });
  act('publish', { childId: 'fake B', transcript: 'secrets', projectId: 'secret ID' });
  assert.deepEqual(store.snapshot(), { stage: 'offered', template: 'observe', points: 0, revision: 2 });
});

test('physical handoff, claim and both confirmations score once, stale control cannot score later card', () => {
  const { store, act } = mount();
  act('select', { template: 'compare' }); act('publish');
  act('ownerConfirm'); act('partnerConfirm'); assert.equal(store.snapshot().stage, 'offered');
  act('claim'); act('ownerConfirm'); assert.equal(store.snapshot().points, 0);
  act('partnerConfirm'); const old = store.snapshot().revision;
  act('ownerConfirm'); act('ownerConfirm'); assert.equal(store.snapshot().points, 1);
  act('another'); act('select', { template: 'show' }); act('publish'); act('claim'); act('partnerConfirm');
  act('ownerConfirm', { revision: old }); assert.equal(store.snapshot().points, 1);
  act('ownerConfirm'); assert.equal(store.snapshot().points, 2);
});

test('withdrawal at every unscored stage returns to picker and invalidates prior clicks', () => {
  for (const extras of [[], ['claim'], ['claim', 'partnerConfirm']]) {
    const { store, act } = mount();
    act('select', { template: 'observe' }); act('publish'); extras.forEach(type => act(type));
    const old = store.snapshot().revision; act('withdraw'); act('ownerConfirm', { revision: old });
    assert.deepEqual(store.snapshot(), { stage: 'choose', template: null, points: 0, revision: old + 1 });
  }
});

test('page factory retains same-session progress, never bridges browser instances or sessions', () => {
  const pages = createTableRounds(); const a = pages('a'); const b = pages('b');
  let updates = 0; const remove = a.subscribe(() => ++updates);
  a.dispatch({ type: 'select', template: 'observe', revision: 0 }); remove();
  a.dispatch({ type: 'publish', revision: 1 }); assert.equal(updates, 1);
  assert.equal(pages('a').snapshot().stage, 'offered'); assert.equal(b.snapshot().stage, 'choose');
  assert.equal(createTableRounds()('a').snapshot().stage, 'choose'); assert.throws(() => pages(''));
  assert.throws(() => { a.snapshot().points = 99; });
});

test('React boundary forwards only the local card store and locale, not chat, project name, or credentials', () => {
  const component = createTeamPage({createElement(type, props, ...children) { return { type, props, children }; }});
  const node = component({sessionId: 'mounted', lang: 'zh', projectName: 'private', useChat() { throw Error('not allowed'); }});
  assert.deepEqual(Object.keys(node.props).sort(), ['key','lang','store']);
  assert.equal(component({sessionId:'',lang:'en'}).type, 'p');
});
