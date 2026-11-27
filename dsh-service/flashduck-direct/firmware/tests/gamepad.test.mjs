import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import test from 'node:test';
import { runInNewContext } from 'node:vm';

const page = readFileSync(new URL('../project/main/gamepad.html', import.meta.url), 'utf8');
const script = page.match(/<script[^>]*>([\s\S]+?)<\/script>/u)[1];
const csrf = '1234567890abcdef'.repeat(2);

function element(extra = {}) {
    const listeners = new Map();
    return { disabled: true, textContent: '', hidden: true, ...extra,
        addEventListener: (event, callback) => listeners.set(event, callback),
        fire: (event, args) => listeners.get(event)?.(args),
    };
}

function mount(next) {
    const buttons = ['1', '0', '2'].map(direction => element({ dataset: { direction } }));
    const nodes = Object.fromEntries(['pair', 'passkey', 'pair-status', 'move-status'].map(id => [id, element()]));
    const calls = [];
    runInNewContext(script, {
        document: {
            querySelector: () => ({ content: csrf }),
            querySelectorAll: () => buttons,
            getElementById: id => nodes[id],
        },
        AbortController,
        window: {
            setTimeout(callback, ms) { if (ms === 800) queueMicrotask(callback); return 1; },
            clearTimeout() {},
        },
        fetch: async (url, options) => { calls.push({ url, options }); return next(); },
    }, { timeout: 500 });
    return { buttons, nodes, calls };
}

test('one explicit direction click submits one same-origin request; no click on page load', async () => {
    const { buttons, calls, nodes } = mount(async () => ({ status: 202, json: async () => ({ accepted: true }) }));
    assert.equal(calls.length, 0);
    let prevented = false;
    buttons[0].fire('keydown', { repeat: true, key: 'Enter', preventDefault() { prevented = true; } });
    assert.equal(prevented, true);
    const first = buttons[0].fire('click');
    await buttons[2].fire('click');
    await first;
    assert.equal(calls.length, 1);
    assert.equal(calls[0].url, '/api/move');
    assert.equal(calls[0].options.body, '1');
    assert.equal(calls[0].options.mode, 'same-origin');
    assert.equal(calls[0].options.headers['X-FlashDuck-CSRF'], csrf);
    assert.equal(calls[0].options.headers['Content-Type'], 'text/plain');
    assert.match(nodes['move-status'].textContent, /未验证/);
});

test('network failure never retries a motion automatically', async () => {
    const { buttons, calls, nodes } = mount(async () => { throw new Error('connection lost'); });
    await buttons[1].fire('click');
    assert.equal(calls.length, 1);
    assert.match(nodes['move-status'].textContent, /未收到确认/);
});

test('pairing starts only when clicked and keeps leading zeros on the six-digit code', async () => {
    const { buttons, nodes, calls } = mount(async () => ({ status: 200, json: async () => ({ passkey: '000007' }) }));
    await nodes.pair.fire('click');
    await nodes.pair.fire('click');
    await buttons[1].fire('click');
    assert.equal(buttons[1].disabled, true);
    assert.equal(calls.length, 1);
    assert.equal(calls[0].url, '/api/pairing');
    assert.equal(calls[0].options.body, undefined);
    assert.equal(nodes.passkey.textContent, '000007');
    assert.equal(nodes.passkey.hidden, false);
});
