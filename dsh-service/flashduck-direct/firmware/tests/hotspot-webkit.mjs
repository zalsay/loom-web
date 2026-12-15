// Real browser HTTP headers, but no Duck hardware or real Wi-Fi credentials.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import { createServer } from 'node:http';
import { devices, webkit } from 'playwright';

const csrf = randomBytes(16).toString('hex');
const nonce = randomBytes(16).toString('hex');
const template = await readFile(new URL('../project/main/gamepad.html', import.meta.url), 'utf8');
const pageHtml = template.replaceAll('@@FLASHDUCK_CSRF@@', csrf).replaceAll('@@FLASHDUCK_NONCE@@', nonce);
const calls = [];
const profiles = [{id: 0, ssid: 'Previous network'}];
const fixture = {ssid: 'Fixture Wi-Fi', password: 'fixture1234'};
const server = createServer(async (req, res) => {
  res.setHeader('Referrer-Policy', 'no-referrer');
  res.setHeader('Cache-Control', 'no-store');
  if (req.method === 'GET' && req.url === '/') {
    res.setHeader('Content-Type', 'text/html; charset=utf-8');
    res.setHeader('Content-Security-Policy', `default-src 'none'; style-src 'nonce-${nonce}'; script-src 'nonce-${nonce}'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'`);
    res.end(pageHtml);
    return;
  }
  const read = req.method === 'GET' && req.url === '/api/wifi';
  const write = req.method === 'POST' && ['/api/wifi', '/api/mode/ai'].includes(req.url);
  if (!(read || write)) {
    res.writeHead(404).end();
    return;
  }
  const chunks = [];
  for await (const chunk of req) chunks.push(chunk);
  const body = Buffer.concat(chunks).toString('utf8');
  calls.push({ method: req.method, path: req.url, body, type: req.headers['content-type'] });
  res.setHeader('Content-Type', 'application/json');
  if ((req.headers.origin !== undefined && req.headers.origin !== `http://${req.headers.host}`) ||
      (req.headers['sec-fetch-site'] !== undefined && req.headers['sec-fetch-site'] !== 'same-origin') ||
      req.headers['x-flashduck-csrf'] !== csrf) {
    res.writeHead(403).end('{"error":"forbidden"}');
  } else if (read && body === '') {
    res.end(JSON.stringify({profiles, selected: 0}));
  } else if (write && req.headers['content-type'] === 'application/json' && req.url === '/api/wifi' && body === JSON.stringify(fixture)) {
    profiles.push({id: 1, ssid: fixture.ssid});
    res.end('{"saved":true,"id":1}');
  } else if (write && req.headers['content-type'] === 'application/json' && req.url === '/api/mode/ai' && body === '{"id":0}') {
    res.writeHead(202).end('{"accepted":true}');
  } else {
    res.writeHead(400).end('{"error":"bad_request"}');
  }
});
await new Promise((resolve, reject) => server.once('error', reject).listen(0, '127.0.0.1', resolve));
try {
  const browser = await webkit.launch();
  try {
    const page = await browser.newPage(devices['iPhone 13']);
    const picker = page.locator('#wifi-profiles');
    const ssid = page.locator('#wifi-ssid');
    const password = page.locator('#wifi-password');
    const waitForChoice = id => page.waitForFunction(value => {
      const select = document.querySelector('#wifi-profiles');
      return !select.disabled && select.value === value;
    }, String(id));
    await page.goto(`http://127.0.0.1:${server.address().port}/`);
    await waitForChoice(0);
    await ssid.fill(fixture.ssid);
    await password.fill(fixture.password);
    await page.locator('#wifi-save').tap();
    await page.locator('#wifi-status').filter({ hasText: '已保存，尚未切换' }).waitFor({ timeout: 4000 });
    await waitForChoice(1);
    await picker.selectOption('0');
    assert.equal(await ssid.inputValue(), '');
    assert.equal(await password.inputValue(), '');
    await page.locator('#mode-ai').tap();
    await page.locator('#mode-status').filter({ hasText: '设备已受理切换' }).waitFor({ timeout: 4000 });
    assert.deepEqual(calls, [
      { method: 'GET', path: '/api/wifi', body: '', type: undefined },
      { method: 'POST', path: '/api/wifi', body: JSON.stringify(fixture), type: 'application/json' },
      { method: 'GET', path: '/api/wifi', body: '', type: undefined },
      { method: 'POST', path: '/api/mode/ai', body: '{"id":0}', type: 'application/json' },
    ]);
    console.log('PASS mobile WebKit: actual HTTP headers pass device-style Origin/CSRF checks; save refreshes profiles, and an existing network switches without entering credentials.');
  } finally {
    await browser.close();
  }
} finally {
  await new Promise(resolve => server.close(resolve));
}
