import test from 'node:test';
import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';

const html = await readFile(new URL('../web/garden.html', import.meta.url), 'utf8');
const css = await readFile(new URL('../web/garden.css', import.meta.url), 'utf8');
const script = await readFile(new URL('../web/js/garden.js', import.meta.url), 'utf8');

test('the farm guide panel ships collapsed behind an accessible toggle', () => {
  assert.match(html, /class="hud-panel is-collapsed" id="farm-panel"/);
  assert.match(html, /id="farm-panel-body"[^>]*hidden/);
  assert.match(html, /id="panel-toggle"[\s\S]*?aria-expanded="false"/);
  assert.match(html, /aria-controls="farm-panel-body"/);
  assert.match(html, /id="farm-panel-body"[\s\S]*id="farm-landmarks"[\s\S]*id="select-light"/);
  assert.match(css, /\.hud-panel\.is-collapsed/);
  assert.match(css, /\.panel-toggle\b/);
  assert.match(script, /setPanelCollapsed\(true\)/);
  assert.match(script, /panelBody\.hidden = collapsed/);
});
