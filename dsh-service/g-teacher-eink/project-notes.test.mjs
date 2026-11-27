import test from 'node:test';
import assert from 'node:assert/strict';
import { notebook } from './project-notes.js';
test('notes are opt-in, scoped, bounded, deletable, and storage errors remain errors', () => {
  const map = new Map();
  const store = {
    getItem: (k) => map.get(k) ?? null,
    setItem: (k, v) => map.set(k, v),
    removeItem: (k) => map.delete(k),
  };
  const a = notebook(store, 'a'),
    b = notebook(store, 'b');
  assert.deepEqual(a.read(), { project: '', note: '' });
  assert.equal(map.size, 0);
  a.save({ project: 'robot', note: 'try changing the tail', transcript: 'must not persist' });
  assert.equal(b.read().note, '');
  assert.deepEqual(notebook(store, 'a').read(), {
    project: 'robot',
    note: 'try changing the tail',
  });
  assert.throws(() => a.save({ project: 'x'.repeat(81), note: '' }));
  assert.throws(() => notebook(store, ''));
  b.save({ project: 'b', note: 'saved' });
  a.clear();
  assert.equal(b.read().note, 'saved');
  assert.equal(map.size, 1);
  assert.throws(
    () =>
      notebook(
        {
          setItem() {
            throw Error('quota');
          },
        },
        'a',
      ).save({ project: 'a', note: '' }),
    /quota/,
  );
});
