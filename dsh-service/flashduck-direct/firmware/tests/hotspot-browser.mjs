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
const writes = () => calls.filter(call => call.method === 'POST');
const browser = await chromium.launch(process.env.CHROME_PATH ? {executablePath: process.env.CHROME_PATH} : {channel: 'chrome'});
try {
  const page = await browser.newPage({...devices['Pixel 7'], serviceWorkers:'block'});
  page.on('pageerror', error => errors.push(error.message));
  const literalSsid = '<b>鸭子 & 网</b>';
  const profiles = new Map([[0, '路由器'], [5, literalSsid]]);
  let moveReply = 'ok', modeReply = 'ok', selected = 0;
  await page.route('**/*', async route => {
    const req = route.request(), url = new URL(req.url()), method = req.method();
    if (url.origin === origin && url.pathname === '/' && method === 'GET') {
      return route.fulfill({contentType:'text/html; charset=utf-8', headers:{'Referrer-Policy':'no-referrer','Content-Security-Policy':`default-src 'none'; style-src 'nonce-${nonce}'; script-src 'nonce-${nonce}'; connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'`}, body:html.replaceAll('@@FLASHDUCK_NONCE@@',nonce).replaceAll('@@FLASHDUCK_CSRF@@',csrf)});
    }
    const isRead = method === 'GET' && url.pathname === '/api/wifi';
    const isWrite = method === 'POST' && ['/api/move','/api/wifi','/api/mode/ai'].includes(url.pathname);
    if (url.origin !== origin || !(isRead || isWrite)) {
      unexpected.push(req.url()); return route.abort();
    }
    calls.push({method,path:url.pathname,body:req.postData(),csrf:req.headers()['x-flashduck-csrf'],type:req.headers()['content-type']});
    if (isRead) return route.fulfill({status:200,json:{profiles:[...profiles].map(([id, ssid])=>({id, ssid})),selected}});
    if (url.pathname === '/api/wifi') {
      const {ssid} = req.postDataJSON();
      const existing = [...profiles].find(([,name]) => name === ssid);
      const id = existing?.[0] ?? Array.from({length:8}, (_, i) => i).find(i => !profiles.has(i));
      if (id === undefined) return route.fulfill({status:409,json:{error:'wifi_list_full'}});
      profiles.set(id, ssid);
      return route.fulfill({status:200,json:{saved:true,id}});
    }
    if (url.pathname === '/api/mode/ai') {
      const {id} = req.postDataJSON();
      if (!profiles.has(id)) return route.fulfill({status:409,json:{error:'wifi_required'}});
      if (modeReply === 'lost') return route.abort('connectionreset');
      selected = id;
      return route.fulfill({status:202,json:{accepted:true}});
    }
    if (moveReply === 'lost') return route.abort('connectionreset');
    const [status, body] = moveReply === 'locked' ? [409,{error:'move_unavailable'}] : [202,{accepted:true}];
    return route.fulfill({status, json:body});
  });
  await page.goto(origin);
  const left = page.locator('[data-direction="1"]'), all = page.locator('[data-direction]'), moveStatus = page.locator('#move-status');
  const picker = page.locator('#wifi-profiles');
  const waitForChoice = id => page.waitForFunction(value => {
    const select = document.querySelector('#wifi-profiles');
    return !select.disabled && select.value === value;
  }, String(id));
  await waitForChoice(0);
  assert.equal(await all.count(),3);
  assert.deepEqual(calls,[{method:'GET',path:'/api/wifi',body:null,csrf,type:undefined}]);
  assert.equal(await picker.locator('option[value="5"]').textContent(),literalSsid);
  assert.equal(await picker.locator('b').count(),0);
  await page.reload();
  await waitForChoice(0);
  assert.equal(writes().length,0);
  for (const direction of ['1','0','2']) {
    await page.locator(`[data-direction="${direction}"]`).tap();
    await moveStatus.filter({hasText:'设备已受理'}).waitFor();
  }
  assert.deepEqual(writes().map(c=>c.body),['1','0','2']);
  assert(writes().every(c=>c.type==='text/plain' && c.csrf===csrf));
  moveReply = 'locked'; await left.tap(); await moveStatus.filter({hasText:'不能转头'}).waitFor();
  moveReply = 'lost'; await left.tap(); await moveStatus.filter({hasText:'未收到确认'}).waitFor();
  // Waiting for the button to enable crosses the UI debounce interval. No automatic replay.
  await page.waitForFunction(()=>!document.querySelector('[data-direction]').disabled);
  assert.equal(writes().length,5);

  const switchMode = page.locator('#mode-ai'), modeStatus = page.locator('#mode-status');
  const ssid = page.locator('#wifi-ssid'), password = page.locator('#wifi-password');
  const save = page.locator('#wifi-save'), wifiStatus = page.locator('#wifi-status');
  const discard = page.locator('#wifi-discard');
  const wifi = {ssid:' 鸭子"网 ',password:' pass"word '};
  assert.match(await page.locator('#mode-title').innerText(),/配置模式/);
  assert.match(await page.locator('main').innerText(),/开启配置模式.*屏幕上的密码/);
  assert.equal(await ssid.inputValue(),'');
  assert.equal(await password.inputValue(),'');
  await picker.selectOption('5');
  profiles.delete(5); // Browser has the old list until the device rejects the chosen ID.
  await switchMode.tap();
  await modeStatus.filter({hasText:'所选 Wi‑Fi 已不可用'}).waitFor();
  await waitForChoice(0);
  assert.equal(await left.isEnabled(),true);
  await ssid.fill(wifi.ssid);
  assert.equal(await switchMode.isDisabled(),true);
  await modeStatus.filter({hasText:'请先保存'}).waitFor();
  // Open networks and passwords outside printable ASCII must not be submitted.
  await save.tap();
  assert.equal(await password.evaluate(input => input.validity.valueMissing),true);
  await password.fill('不是ASCII');
  await save.tap();
  assert.equal(await password.evaluate(input => input.validity.patternMismatch),true);
  assert.equal(writes().length,6);
  await discard.tap();
  assert.equal(await ssid.inputValue(),'');
  assert.equal(await password.inputValue(),'');
  assert.equal(await picker.inputValue(),'0');
  assert.equal(await switchMode.isEnabled(),true);
  await ssid.fill(wifi.ssid);
  await password.fill(wifi.password);
  await save.tap();
  await wifiStatus.filter({hasText:'已保存，尚未切换'}).waitFor();
  await waitForChoice(1);
  assert.equal(await ssid.inputValue(),'');
  assert.equal(await password.inputValue(),'');
  assert.deepEqual(writes()[6],{method:'POST',path:'/api/wifi',body:JSON.stringify(wifi),csrf,type:'application/json'});
  assert.equal(writes().length,7);
  assert.equal((await page.locator('main').innerText()).includes(wifi.password),false);
  assert.deepEqual(await page.evaluate(() => [localStorage.length, sessionStorage.length]),[0,0]);

  // Entering the same SSID again updates its slot, not the persisted boot choice.
  await ssid.fill(wifi.ssid);
  await password.fill('revised12345');
  await save.tap();
  await wifiStatus.filter({hasText:'已保存，尚未切换'}).waitFor();
  await waitForChoice(1);
  assert.equal(await picker.locator('option').count(),3);
  assert.equal(writes().length,8);
  modeReply = 'lost';
  await switchMode.tap();
  await modeStatus.filter({hasText:'未确认是否切换成功'}).waitFor();
  assert.deepEqual(await all.evaluateAll(buttons => buttons.map(button => button.disabled)),[true,true,true]);
  assert.equal(await switchMode.isDisabled(),true);
  assert.equal(writes().length,9);
  modeReply = 'ok';
  await page.reload();
  await waitForChoice(0);
  assert.equal(writes().length,9);
  await picker.selectOption('1');
  await switchMode.tap();
  await modeStatus.filter({hasText:'设备已受理切换'}).waitFor();
  assert.deepEqual(await all.evaluateAll(buttons => buttons.map(button => button.disabled)),[true,true,true]);
  assert.equal(await ssid.isDisabled(),true);
  assert.deepEqual(writes().filter(c => c.path==='/api/mode/ai'),[5,1,1].map(id => ({method:'POST',path:'/api/mode/ai',body:JSON.stringify({id}),csrf,type:'application/json'})));
  assert.equal(writes().length,10);
  assert.deepEqual(unexpected,[]); assert.deepEqual(errors,[]);
  console.log(`PASS Chrome ${browser.version()} mobile viewport: saved profiles and upsert, safe SSID text, discard, only chosen mode ID, error recovery and motion debounce. HTTP responses mocked; no peripheral or firmware binary executed.`);
} finally {await browser.close();}
