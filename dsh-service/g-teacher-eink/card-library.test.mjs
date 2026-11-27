import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import { PAGE, MAX, MAX_BYTES, examples, indexCards, openCard, cardText } from './card-library.js';
test('bundled demonstration matches the upstream archive fixtures', async () => {
  for (const c of examples) {
    const raw = await readFile(
      new URL('../pad-share/examples/project/robot-arm-01/cards/' + c.name, import.meta.url),
      'utf8',
    );
    assert.equal(c.text, cardText(raw));
  }
});
test('snapshot accepts 128 distinct safe HTML filenames, sorts and paginates in groups of 12', () => {
  const files = Array.from({ length: MAX }, (_, i) => ({
    name: `${String(MAX - i).padStart(3, '0')}.html`,
  }));
  const indexed = indexCards(files);
  assert.equal(indexed.slice(PAGE, 2 * PAGE)[0].name, '013.html');
  assert.throws(() => indexCards([...files, { name: '129.html' }]), /count/);
  for (const name of [
    'bad/file.html',
    'bad\\name.html',
    '.html',
    'test.htm',
    'a'.repeat(251) + '.html',
  ])
    assert.throws(() => indexCards([{ name }]), /name/);
  assert.throws(() => indexCards([files[0], files[0]]), /name/);
});
test('only text is returned and only when a valid card is opened', async () => {
  const html = '<body><h1>Headline</h1><style>.hidden{}</style><p>Try &amp; compare.</p></body>';
  const card = indexCards([new File([html], '01.html')])[0];
  assert.equal(await openCard(card), 'Headline\nTry & compare.');
  await assert.rejects(
    openCard({ file: new File(['x'.repeat(MAX_BYTES + 1)], 'big.html') }),
    /size/,
  );
  await assert.rejects(openCard({ file: new File([new Uint8Array([0xff])], 'bad.html') }));
});
