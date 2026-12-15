import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { setImmediate } from 'node:timers/promises';
import { runInNewContext } from 'node:vm';

const page = readFileSync(new URL('../project/main/gamepad.html', import.meta.url), 'utf8');
const script = page.match(/<script[^>]*>([\s\S]+?)<\/script>/u)[1];
const csrf = '1234567890abcdef'.repeat(2);
const reply = (status, payload) => ({ status, json: async () => payload });
const profile = (id, ssid = `Wi-Fi ${id}`) => ({ id, ssid });
const list = (profiles = [profile(0), profile(4)], selected = 0) => reply(200, { profiles, selected });
const submit = { preventDefault() {} };

function element(extra = {}) {
    const listeners = new Map();
    return { disabled: true, textContent: '', value: '', ...extra,
        addEventListener: (event, callback) => listeners.set(event, callback),
        fire: (event, args) => listeners.get(event)?.(args),
    };
}

async function mount(next, token = csrf) {
    const buttons = ['1', '0', '2'].map(direction => element({ dataset: { direction } }));
    const nodes = Object.fromEntries([
        'move-status', 'wifi-profiles', 'wifi-refresh', 'wifi-list-status', 'wifi-form', 'wifi-ssid',
        'wifi-password', 'wifi-save', 'wifi-discard', 'wifi-status', 'mode-ai', 'mode-status', 'voice-test',
    ].map(id => [id, element()]));
    const selection = nodes['wifi-profiles'];
    selection.replaceChildren = (...children) => { selection.options = children; };
    const calls = [];
    runInNewContext(script, {
        document: {
            querySelector: () => ({ content: token }),
            querySelectorAll: () => buttons,
            getElementById: id => nodes[id],
            createElement: () => element(),
        },
        AbortController,
        TextEncoder,
        window: {
            setTimeout(callback, ms) { if (ms === 800) queueMicrotask(callback); return 1; },
            clearTimeout() {},
        },
        fetch: async (url, options) => { calls.push({ url, options }); return next(url, options); },
    }, { timeout: 500 });
    await setImmediate();
    return { buttons, nodes, calls, selection };
}

function editWifi(nodes, ssid, password) {
    nodes['wifi-ssid'].value = ssid;
    nodes['wifi-password'].value = password;
    nodes['wifi-password'].fire('input');
}
function choose(selection, value) {
    selection.value = value;
    selection.fire('change');
}
function assertSafety(options) {
    assert.equal(options.mode, 'same-origin');
    assert.equal(options.referrerPolicy, 'same-origin');
    assert.equal(options.cache, 'no-store');
    assert.equal(options.credentials, 'omit');
    assert.equal(options.redirect, 'error');
    assert.equal(options.headers['X-FlashDuck-CSRF'], csrf);
}

const posts = calls => calls.filter(call => call.options.method === 'POST');

test('voice test is opt-in, sent once with the selected profile and locked during reboot', async () => {
    const { nodes, calls } = await mount(url => url === '/api/wifi' ? list() : reply(202, { accepted: true }));
    const checkbox = nodes['voice-test'];
    assert.equal(checkbox.checked, false);
    assert.equal(checkbox.disabled, false);
    checkbox.checked = true;
    await nodes['mode-ai'].fire('click');
    assert.equal(checkbox.disabled, true);
    await nodes['mode-ai'].fire('click');
    assert.equal(posts(calls).length, 1);
    assert.deepEqual(JSON.parse(posts(calls)[0].options.body), { id: 0, voice_test: true });
});

test('one explicit direction click sends one motion command; page startup reads only the profile list', async () => {
    const { buttons, calls, nodes } = await mount((url, {method}) => method === 'GET' ? list() : reply(202, { accepted: true }));
    assert.deepEqual(calls.map(call => [call.options.method, call.url]), [['GET', '/api/wifi']]);
    const read = calls[0].options;
    assertSafety(read);
    assert.equal(Object.hasOwn(read, 'body'), false);
    assert.equal(Object.hasOwn(read.headers, 'Content-Type'), false);
    let prevented = false;
    buttons[0].fire('keydown', { repeat: true, key: 'Enter', preventDefault() { prevented = true; } });
    assert.equal(prevented, true);
    const first = buttons[0].fire('click');
    await buttons[2].fire('click');
    await first;
    const [move] = posts(calls);
    assert.equal(posts(calls).length, 1);
    assert.equal(move.url, '/api/move');
    assert.equal(move.options.body, '1');
    assertSafety(move.options);
    assert.equal(move.options.headers['Content-Type'], 'text/plain');
    assert.match(nodes['move-status'].textContent, /未验证/);
});

test('network failure never retries a motion automatically', async () => {
    const { buttons, calls, nodes } = await mount((url, {method}) => {
        if (method === 'GET') return list();
        throw new Error('connection lost');
    });
    await buttons[1].fire('click');
    assert.equal(posts(calls).length, 1);
    assert.match(nodes['move-status'].textContent, /未收到确认/);
});

test('configuration page retains CSP markers, offline command and no other pairing or browser storage path', () => {
    assert.deepEqual(page.match(/@@FLASHDUCK_[A-Z]+@@/g), ['@@FLASHDUCK_CSRF@@', '@@FLASHDUCK_NONCE@@', '@@FLASHDUCK_NONCE@@']);
    assert.match(page, /开启配置模式/);
    assert.match(page, /Pad 模式.*预留/);
    assert.match(page, /鸭子板上的 DuckClaw Agent/);
    assert.match(page, /同名 Wi‑Fi 会更新密码/);
    assert.match(page, /id="wifi-password" type="password" autocomplete="new-password"/);
    assert.doesNotMatch(page, /api\/(pairing|scan)|id="pair"|navigator\.bluetooth|localStorage|sessionStorage|innerHTML/);
});

test('invalid page token prevents even the Wi-Fi list request', async () => {
    const { buttons, calls, nodes } = await mount(() => assert.fail('unexpected request'), 'not-a-token');
    assert.equal(calls.length, 0);
    assert.ok([...buttons, nodes['wifi-save'], nodes['mode-ai'], nodes['wifi-refresh']].every(control => control.disabled));
    assert.match(nodes['mode-status'].textContent, /无法安全连接/);
});

test('persisted saved choice is preselected, SSIDs display literally, and discard keeps the chosen profile', async () => {
    const odd = '<b>"鸭子" & 网</b>';
    const { calls, nodes, selection } = await mount(() => list([profile(0), profile(4, odd)], 4));
    assert.equal(selection.value, '4');
    assert.deepEqual(Array.from(selection.options, opt => opt.textContent), ['请选择 Wi‑Fi', 'Wi-Fi 0', odd]);
    assert.equal(nodes['wifi-ssid'].value, '');
    assert.equal(nodes['wifi-password'].value, '');
    assert.equal(nodes['mode-ai'].disabled, false);
    editWifi(nodes, '', 'uncleared input');
    choose(selection, '0');
    assert.equal(nodes['mode-ai'].disabled, true);
    assert.match(nodes['mode-status'].textContent, /请先保存/);
    await nodes['mode-ai'].fire('click');
    nodes['wifi-discard'].fire('click');
    assert.deepEqual([nodes['wifi-ssid'].value, nodes['wifi-password'].value], ['', '']);
    assert.equal(selection.value, '0');
    assert.equal(nodes['wifi-discard'].disabled, true);
    assert.equal(nodes['mode-ai'].disabled, false);
    await nodes['wifi-refresh'].fire('click');
    assert.equal(selection.value, '4');
    assert.equal(posts(calls).length, 0);
});

test('no persisted selection does not imply slot zero, and only IDs in the list are usable', async () => {
    const { calls, nodes, selection } = await mount(() => list([profile(0), profile(4)], null));
    assert.equal(selection.value, '');
    for (const value of ['', '7', '04', ' 4']) {
        choose(selection, value);
        assert.equal(nodes['mode-ai'].disabled, true);
        await nodes['mode-ai'].fire('click');
    }
    assert.equal(posts(calls).length, 0);
    choose(selection, '0');
    assert.equal(nodes['mode-ai'].disabled, false);
});

test('loading profiles does not disable motion; invalid lists fail closed and are refreshable', async () => {
    const { buttons, calls, nodes, selection } = await mount(() => new Promise(() => {}));
    assert.equal(nodes['wifi-refresh'].disabled, true);
    assert.equal(nodes['wifi-save'].disabled, true);
    assert.equal(nodes['mode-ai'].disabled, true);
    assert.equal(buttons[0].disabled, false);
    await nodes['mode-ai'].fire('click');
    assert.equal(posts(calls).length, 0);
    assert.equal(selection.value, '');
    const malformed = [list([profile(0), profile(0)], 0), list([profile(8)], 8), list([profile('0')], null),
        list([profile(0)], '0'), list([profile(0)], 4), list([profile(0, '')], 0),
        list([profile(0, '🦆'.repeat(9))], 0), list([profile(0, 'abc\n')], 0), list([profile(0, '\ud800')], 0),
        list(Array.from({length: 9}, (_, id) => profile(id)), 0), reply(503, { error: 'secret' })];
    for (const incorrect of malformed) {
        let reads = 0;
        const vm = await mount(() => reads++ ? list() : incorrect);
        assert.equal(vm.selection.value, '');
        assert.equal(vm.nodes['mode-ai'].disabled, true);
        assert.equal(vm.nodes['wifi-refresh'].disabled, false);
        assert.equal(vm.selection.options.length, 1);
        assert.match(vm.nodes['wifi-list-status'].textContent, /无法读取.*刷新/);
        assert.doesNotMatch(vm.nodes['wifi-list-status'].textContent, /secret/);
        await vm.nodes['wifi-refresh'].fire('click');
        assert.equal(vm.selection.value, '0');
        assert.equal(vm.nodes['mode-ai'].disabled, false);
    }
});

test('save sends only the entered credentials, clears fields and selects the saved ID after GET without switching', async () => {
    const ssid = ' 鸭子"网 \\';
    const password = ' keep "spaces" \\';
    let saved = false;
    const { buttons, calls, nodes, selection } = await mount((url, {method}) => {
        if (method === 'GET') return list(saved ? [profile(0), profile(4, ssid)] : [profile(0)], 0);
        saved = true;
        return reply(200, { saved: true, id: 4 });
    });
    editWifi(nodes, ssid, password);
    assert.equal(nodes['mode-ai'].disabled, true);
    assert.equal(nodes['wifi-save'].disabled, false);
    const saving = nodes['wifi-form'].fire('submit', submit);
    assert.ok([...buttons, nodes['wifi-save'], nodes['mode-ai'], nodes['wifi-profiles'], nodes['wifi-refresh']].every(control => control.disabled));
    await nodes['wifi-form'].fire('submit', submit);
    await saving;
    assert.deepEqual(calls.map(call => [call.options.method, call.url]), [['GET', '/api/wifi'], ['POST', '/api/wifi'], ['GET', '/api/wifi']]);
    const [{ options }] = posts(calls);
    assertSafety(options);
    assert.equal(options.headers['Content-Type'], 'application/json');
    assert.equal(options.body, JSON.stringify({ ssid, password }));
    assert.equal(nodes['wifi-ssid'].value, '');
    assert.equal(nodes['wifi-password'].value, '');
    assert.match(nodes['wifi-status'].textContent, /已保存，尚未切换/);
    assert.equal(nodes['wifi-status'].textContent.includes(password), false);
    assert.equal(selection.value, '4');
    assert.equal(nodes['mode-ai'].disabled, false);
});

test('failed or unconfirmed saves keep inputs dirty, without echoing server detail or retrying', async () => {
    const password = 'do not echo';
    for (const [next, message] of [
        [() => reply(400, { error: password }), /设置无效/],
        [() => reply(409, { error: 'wifi_list_full' }), /已保存 8 个.*仍可更新/],
        [() => reply(409, { error: password }), /暂时无法保存/],
        [() => reply(503, { error: 'storage_error' }), /无法写入/],
        [() => reply(200, { saved: false, password }), /未确认保存/],
        [() => reply(200, { saved: true, id: '0' }), /未确认保存/],
        [() => { throw new Error(password); }, /未收到保存确认/],
    ]) {
        const { calls, nodes } = await mount((url, {method}) => method === 'GET' ? list() : next());
        editWifi(nodes, 'My Wi-Fi', password);
        await nodes['wifi-form'].fire('submit', submit);
        assert.equal(nodes['wifi-ssid'].value, 'My Wi-Fi');
        assert.equal(nodes['wifi-password'].value, password);
        assert.equal(nodes['mode-ai'].disabled, true);
        assert.equal(nodes['wifi-save'].disabled, false);
        assert.match(nodes['wifi-status'].textContent, message);
        assert.equal(nodes['wifi-status'].textContent.includes(password), false);
        assert.equal(calls.length, 2);
    }
});

test('save remains confirmed but cannot switch when refreshed list misses the returned slot', async () => {
    const { calls, nodes, selection } = await mount((url, {method}) => method === 'GET' ? list() : reply(200, { saved: true, id: 7 }));
    editWifi(nodes, 'Another network', 'fixture-password');
    await nodes['wifi-form'].fire('submit', submit);
    assert.equal(calls.length, 3);
    assert.equal(nodes['wifi-password'].value, '');
    assert.equal(selection.value, '');
    assert.equal(nodes['mode-ai'].disabled, true);
    assert.equal(nodes['wifi-refresh'].disabled, false);
    assert.match(nodes['wifi-status'].textContent, /已保存/);
    assert.match(nodes['wifi-list-status'].textContent, /无法读取.*刷新/);
});

test('AI sends exact JSON for the chosen slot and locks other actions before and after acceptance', async () => {
    const { buttons, calls, nodes, selection } = await mount((url, {method}) => method === 'GET' ? list() : reply(202, { accepted: true }));
    choose(selection, '4');
    const switching = nodes['mode-ai'].fire('click');
    const controls = [...buttons, nodes['mode-ai'], nodes['wifi-save'], nodes['wifi-ssid'], nodes['wifi-password'], selection, nodes['wifi-refresh']];
    assert.ok(controls.every(control => control.disabled));
    assert.match(nodes['mode-status'].textContent, /正在请求切换/);
    await buttons[0].fire('click');
    await nodes['wifi-form'].fire('submit', submit);
    await nodes['wifi-refresh'].fire('click');
    await nodes['mode-ai'].fire('click');
    await switching;
    assert.equal(calls.length, 2);
    const [{ url, options }] = posts(calls);
    assert.equal(url, '/api/mode/ai');
    assertSafety(options);
    assert.equal(options.method, 'POST');
    assert.equal(options.body, '{"id":4}');
    assert.equal(options.headers['Content-Type'], 'application/json');
    assert.ok(controls.every(control => control.disabled));
    assert.match(nodes['mode-status'].textContent, /已受理.*无法验证/);
});

test('stale selection gets a read-only refresh and other explicit rejections unlock controls', async () => {
    for (const [status, error, message] of [
        [409, 'wifi_required', /所选 Wi‑Fi 已不可用/],
        [409, 'mode_unavailable', /当前不能切换/],
        [503, 'storage_error', /未受理切换/],
        [403, 'forbidden', /请求被拒绝/],
    ]) {
        let stale = false;
        const { buttons, calls, nodes, selection } = await mount((url, {method}) => {
            if (method === 'GET') return stale ? list([], null) : list();
            stale = error === 'wifi_required';
            return reply(status, { error });
        });
        await nodes['mode-ai'].fire('click');
        assert.equal(posts(calls).length, 1);
        assert.equal(calls.length, stale ? 3 : 2);
        assert.ok([...buttons, nodes['wifi-ssid'], nodes['wifi-refresh']].every(control => !control.disabled));
        assert.equal(nodes['mode-ai'].disabled, stale);
        assert.equal(selection.value, stale ? '' : '0');
        assert.match(nodes['mode-status'].textContent, message);
    }
});

test('lost mode response stays locked, with no retry of mode, motion or refresh', async () => {
    const { buttons, calls, nodes } = await mount((url, {method}) => {
        if (method === 'GET') return list();
        throw new Error('connection lost');
    });
    await nodes['mode-ai'].fire('click');
    await nodes['mode-ai'].fire('click');
    await nodes['wifi-refresh'].fire('click');
    await buttons[1].fire('click');
    assert.equal(calls.length, 2);
    assert.match(nodes['mode-status'].textContent, /未确认.*可能正在重启/);
    assert.ok([...buttons, nodes['mode-ai'], nodes['wifi-ssid']].every(control => control.disabled));
});
