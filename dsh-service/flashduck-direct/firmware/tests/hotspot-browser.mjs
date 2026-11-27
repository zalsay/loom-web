// Test the actual embedded page in mobile Chrome. The HTTP peripheral is a fixture;
// this does not run ESP-IDF, contact a duck or test BLE/Wi-Fi radios.
import assert from 'node:assert/strict';
import { randomBytes } from 'node:crypto';
import { readFile } from 'node:fs/promises';
import { chromium, devices } from 'playwright';

const html = await readFile(new URL('../project/main/gamepad.html', import.meta.url), 'utf8');
const csrf = randomBytes(16).toString('hex');
const nonce = randomBytes(16).toString('hex');
const origin = 'http://flashduck.test'; // All requests are intercepted. Never route to actual hardware.
const calls = [], unexpected = [], errors = [];
const browser = await chromium.launch(process.env.CHROME_PATH ? {executablePath: process.env.CHROME_PATH} : {channel: 'chrome'});
try {
  const page = await browser.newPage({...devices['Pixel 7'], serviceWorkers:'block'});
  page.on('pageerror', error => errors.push(error.message));
  let reply = 'ok';
  await page.route('**/*', async route => {
    const req = route.request(), url = new URL(req.url());
    if (url.origin === origin && url.pathname === '/' && req.method() === 'GET') {
      return route.fulfill({contentType:'text/html; charset=utf-8', headers:{'Content-Security-Policy':`default-src 'none'; style-src 'nonce-${nonce}'; script-src 'nonce-${nonce}'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'`}, body:html.replaceAll('@@FLASHDUCK_NONCE@@',nonce).replaceAll('@@FLASHDUCK_CSRF@@',csrf)});
    }
    if (url.origin !== origin || req.method() !== 'POST' || !['/api/move','/api/pairing'].includes(url.pathname)) {
      unexpected.push(req.url()); return route.abort();
    }
    calls.push({path:url.pathname,body:req.postData(),csrf:req.headers()['x-flashduck-csrf'],type:req.headers()['content-type']});
    if (reply === 'lost') return route.abort('connectionreset');
    const [status, body] = url.pathname === '/api/pairing' ? [200,{passkey:'000007'}] : reply === 'locked' ? [409,{error:'move_unavailable'}] : [202,{accepted:true}];
    return route.fulfill({status, json:body});
  });
  await page.goto(origin);
  const left = page.locator('[data-direction="1"]'), all = page.locator('[data-direction]'), moveStatus = page.locator('#move-status');
  await left.waitFor();
  assert.equal(await all.count(),3); assert.equal(calls.length,0);
  await page.reload(); assert.equal(calls.length,0);
  for (const direction of ['1','0','2']) {
    await page.locator(`[data-direction="${direction}"]`).tap();
    await moveStatus.filter({hasText:'设备已受理'}).waitFor();
  }
  assert.deepEqual(calls.map(c=>c.body),['1','0','2']);
  assert(calls.every(c=>c.type==='text/plain' && c.csrf===csrf));
  reply = 'locked'; await left.tap(); await moveStatus.filter({hasText:'不能转头'}).waitFor();
  reply = 'lost'; await left.tap(); await moveStatus.filter({hasText:'未收到确认'}).waitFor();
  // Waiting for the button to enable crosses the UI debounce interval. No automatic replay.
  await page.waitForFunction(()=>!document.querySelector('[data-direction]').disabled);
  assert.equal(calls.length,5);
  reply = 'ok'; await page.locator('#pair').tap(); await page.locator('#passkey').filter({hasText:'000007'}).waitFor();
  assert.equal(calls.at(-1).path,'/api/pairing'); assert.equal(calls.at(-1).csrf,csrf);
  assert.equal(await all.evaluateAll(items=>items.every(x=>x.disabled)),true);
  assert.equal(await page.locator('#pair').isDisabled(),true);
  assert.equal(calls.length,6); assert.deepEqual(unexpected,[]); assert.deepEqual(errors,[]);
  console.log(`PASS Chrome ${browser.version()} mobile viewport: load/reload silent; left/center/right single submits; locked response; lost response not replayed; 6-digit pairing code and action lock. HTTP responses mocked; no peripheral or firmware binary executed.`);
} finally {await browser.close();}
