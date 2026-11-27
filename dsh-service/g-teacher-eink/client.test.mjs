import assert from 'node:assert/strict';
import { readFile } from 'node:fs/promises';
import test from 'node:test';
import vm from 'node:vm';
import { transform } from 'esbuild';
import * as padPages from './pad-pages.js';

const { code: source } = await transform(
  await readFile(new URL('./client.js', import.meta.url), 'utf8'),
  { format: 'cjs', loader: 'js' },
);
const plugin = 'loom-g-teacher-eink';
const dock = 'conversation.composer.dock';
const snapshot = (...rows) => ({
  order: rows.map((_, index) => String(index)),
  nodes: new Map(rows.map((row, index) => [String(index), row])),
});
const block = (text, kind = 'text') => ({ kind, text });
const reply = (blocks, options = {}) => ({
  kind: 'turn-tail',
  data: { closing: { status: 'settled', finalNode: { messageId: 'durable' }, blocks, ...options } },
});

// A small contract fixture runs the real browser factory without depending on a
// DSH checkout or a DOM. Live appearance and editor behavior still need Web GUI verification.
function fixture(env = {}) {
  const components = new Map();
  const effects = [];
  let current;
  let registration;
  let options;
  let dictionaries;
  let active = 'en';
  let localeSnapshot = { active };
  let localeReads = 0;
  const calls = [];
  const store = {
    session: { sessionId: 'a', openState: 'open', hasMore: false },
    chat: snapshot(),
    input: { draft: '', attachmentIds: [], phase: 'plain', draftRev: 1 },
    capture: null,
    acceptInsertion: true,
  };
  const react = {
    createElement: (type, props, ...children) => ({ type, props: props ?? {}, children }),
    useState(initial) {
      const { hooks, index } = current;
      current.index += 1;
      if (!(index in hooks)) hooks[index] = initial;
      return [
        hooks[index],
        (next) => {
          hooks[index] = typeof next === 'function' ? next(hooks[index]) : next;
        },
      ];
    },
    useRef(initial) {
      return react.useState({ current: initial })[0];
    },
    useLayoutEffect() {},
    useId: () => `fixture-${current.path}`,
    useSyncExternalStore(subscribe, getSnapshot) {
      subscribe(() => {})();
      localeReads += 1;
      return getSnapshot();
    },
  };
  let module;
  const esm = { exports: {} };
  vm.runInNewContext(source, {
    module: esm,
    require(id) {
      if (id === './pad-pages.js') return padPages;
      if (id === './card-library.js')
        return {
          createCardLibrary: (R) => () => R.createElement('section', null, 'READ-ONLY-LIBRARY'),
        };
      if (id === './team.factory.js')
        return {
          createTeamPage:
            (R) =>
            ({ sessionId, lang }) =>
              R.createElement('section', null, `TEAM:${sessionId}:${lang}`),
        };
      if (id === './project-notes.js')
        return {
          createProjectNotes:
            (R) =>
            ({ sessionId }) =>
              R.createElement('section', null, `NOTES:${sessionId}`),
        };
      throw Error(id);
    },
    window: {
      ...env,
      __ModuleLoader__: {
        load: (value) => {
          module = value;
        },
      },
    },
  });
  assert.equal(module.id, plugin);
  const client = module.factory((name) => {
    assert.equal(name, 'react');
    return react;
  });
  assert.deepEqual(Array.from(client.inject), ['slots', 'locale']);
  client.apply({
    effect(effect) {
      effects.push(effect());
    },
    locale: {
      subscribe: () => () => {},
      getSnapshot: () => localeSnapshot,
      bind(ns) {
        assert.equal(ns, plugin);
        return (key) => dictionaries?.[active]?.[key] ?? dictionaries?.en?.[key];
      },
      register(ns, values) {
        assert.equal(ns, plugin);
        dictionaries = values;
        return () => {
          dictionaries = null;
        };
      },
    },
    slots: {
      inject(name, effect) {
        assert.equal(name, dock);
        effects.push(effect());
      },
      register(props, component) {
        options = props;
        registration = component;
        return () => {
          registration = null;
        };
      },
    },
  });
  const props = {
    sessionId: 'a',
    useSessionStatus: (selector) =>
      selector(new Map([[store.session.sessionId, { running: !!store.running }]])),
    useSession: (selector) => selector(store.session),
    useChat: (selector) => selector(store.chat),
    useInput: (selector) => selector(store.input),
    inputActions: {
      captureInsertion() {
        calls.push(['capture', store.session.sessionId]);
        return store.capture ?? { start: 0, end: 0, draftRev: store.input.draftRev };
      },
      insertText(text, span) {
        calls.push(['insert', store.session.sessionId, text, span]);
        if (!store.acceptInsertion) return false;
        store.input = { ...store.input, draft: text, draftRev: store.input.draftRev + 1 };
        return true;
      },
      submit: () => {
        calls.push(['submit', store.session.sessionId, store.input.draft]);
        if (store.throwSubmit) throw Error('submission');
      },
      setDraft: () => assert.fail('The plugin must not replace a whole draft'),
    },
  };
  function render() {
    props.sessionId = store.session.sessionId;
    const visited = new Set();
    function expand(node, path) {
      if (!node || typeof node !== 'object') return node;
      if (typeof node.type === 'function') {
        const key = `${path}.${node.type.name}.${node.props.key ?? ''}`;
        visited.add(key);
        const hooks = components.get(key) ?? [];
        components.set(key, hooks);
        current = { path: key, hooks, index: 0 };
        return expand(node.type(node.props), key);
      }
      if (node.props.ref && !node.props.ref.current)
        node.props.ref.current =
          node.type === 'dialog'
            ? {
                open: false,
                showModal() {
                  this.open = true;
                },
                close() {
                  this.open = false;
                },
              }
            : { focus() {} };
      return {
        ...node,
        children: node.children.map((child, index) => expand(child, `${path}.${index}`)),
      };
    }
    const tree = registration ? expand(react.createElement(registration, props), 'root') : null;
    for (const key of components.keys()) if (!visited.has(key)) components.delete(key);
    return tree;
  }
  return {
    store,
    calls,
    options,
    render,
    lib: esm.exports,
    get dictionaries() {
      return dictionaries;
    },
    get localeReads() {
      return localeReads;
    },
    selectLocale(locale) {
      active = locale;
      localeSnapshot = { active };
    },
    dispose() {
      for (const effect of effects.reverse()) effect();
    },
  };
}

function elements(node, type) {
  if (!node || typeof node !== 'object') return [];
  return [
    ...(node.type === type ? [node] : []),
    ...node.children.flatMap((child) => elements(child, type)),
  ];
}

function text(node) {
  if (node?.type === 'style' || !node) return '';
  if (typeof node === 'string' || typeof node === 'number') return String(node);
  return node.children.map(text).join(' ');
}

function buttons(f) {
  return elements(f.render(), 'button');
}
function click(f, label) {
  const btn = buttons(f).find((n) => text(n).includes(label));
  assert.ok(btn, `missing ${label}`);
  assert.ok(!btn.props.disabled);
  btn.props.onClick();
}
function open(f) {
  click(f, 'E-ink terminal');
  const dialog = elements(f.render(), 'dialog')[0];
  assert.equal(dialog.props.ref.current.open, true);
}
function ask(f, question) {
  open(f);
  click(f, 'Type or edit a question');
  elements(f.render(), 'textarea')[0].props.onChange({ target: { value: question } });
  click(f, 'Review my question');
}

test('localized v3 dock opens on the conversation; the four main tools are behind Menu, with HOME and ESC', () => {
  const f = fixture();
  assert.equal(f.options.name, dock);
  assert.equal(f.options.id, 'loom-g-teacher-eink-pad-v3');
  open(f);
  assert.doesNotMatch(
    text(f.render()),
    /Find a teammate|My projects|Parent settings|Play with the duck/,
  );
  click(f, 'Menu');
  for (const entry of ['Play with the duck', 'My projects', 'Find a teammate', 'Parent settings'])
    assert.match(text(f.render()), new RegExp(entry));
  click(f, 'Find a teammate');
  assert.match(text(f.render()), /TEAM:a:en/);
  assert.doesNotMatch(text(f.render()), /NOTES|Latest completed/);
  click(f, 'Back to home');
  click(f, 'Menu');
  click(f, 'My projects');
  click(f, 'Keep building');
  assert.match(text(f.render()), /NOTES:a/);
  const dlg = elements(f.render(), 'dialog')[0];
  let prevented = false;
  dlg.props.onCancel({
    preventDefault() {
      prevented = true;
    },
  });
  assert.ok(prevented);
  assert.equal(dlg.props.ref.current.open, false);
  f.selectLocale('zh');
  click(f, 'G 老师 · 墨水屏终端');
  click(f, '菜单');
  click(f, '找队友');
  assert.match(text(f.render()), /TEAM:a:zh/);
  assert.deepEqual(f.calls, []);
  f.dispose();
  assert.equal(f.render(), null);
});
test('keep building shows the prior completed reply while waiting, not thought/tool/partial/stopped text', () => {
  const f = fixture();
  f.store.running = true;
  f.store.chat = snapshot(
    reply([block('Paper hinge'), block('Hidden thought', 'reasoning')]),
    reply([block('Tool narration'), block('', 'tool-call')]),
    reply([block('Interrupted')], { status: 'interrupted' }),
    { kind: 'assistant-step', data: { status: 'running', blocks: [block('stream')] } },
  );
  open(f);
  click(f, 'Menu');
  click(f, 'My projects');
  click(f, 'Keep building');
  assert.match(text(f.render()), /Paper hinge/);
  assert.match(text(f.render()), /Please wait/);
  assert.doesNotMatch(text(f.render()), /Tool narration|Hidden thought|Interrupted|stream/);
  f.store.session = { sessionId: 'b', openState: 'loading', hasMore: false };
  f.store.chat = snapshot();
  assert.doesNotMatch(text(f.render()), /Paper hinge|NOTES/);
  open(f);
  click(f, 'Menu');
  click(f, 'My projects');
  click(f, 'Keep building');
  assert.match(text(f.render()), /Loading this session/);
  f.store.session.openState = 'error';
  assert.match(text(f.render()), /Could not read/);
  f.store.session.openState = 'open';
  f.store.session.hasMore = true;
  assert.match(text(f.render()), /loaded history/);
  f.store.session.hasMore = false;
  assert.match(text(f.render()), /No hints yet/);
});
test('only explicit confirmation inserts exactly the preview then calls submit once', () => {
  const f = fixture();
  ask(f, ' /example ');
  assert.deepEqual(f.calls, []);
  assert.match(text(f.render()), /G Teacher, help me:\n\/example/);
  click(f, 'Edit my question');
  assert.equal(elements(f.render(), 'textarea')[0].props.value, ' /example ');
  click(f, 'Review my question');
  const confirm = buttons(f).find((b) => text(b) === 'Confirm and send');
  confirm.props.onClick();
  confirm.props.onClick();
  assert.deepEqual(
    f.calls.map((c) => c[0]),
    ['capture', 'insert', 'submit'],
  );
  assert.equal(f.calls[1][2], 'G Teacher, help me:\n/example');
  assert.equal(f.calls[2][2], f.calls[1][2]);
  assert.match(text(f.render()), /Submission requested/);
});
test('old drafts, attachments, busy and stale compose states never submit; failed insertion preserves question', () => {
  const f = fixture();
  ask(f, 'Which part moves?');
  for (const change of [{ draft: 'older' }, { attachmentIds: ['keep'] }, { phase: 'sending' }]) {
    const old = f.store.input;
    f.store.input = { ...old, ...change };
    assert.ok(buttons(f).find((b) => text(b) === 'Confirm and send').props.disabled);
    f.store.input = old;
  }
  assert.deepEqual(f.calls, []);
  f.store.capture = { start: 0, end: 0, draftRev: 0 };
  click(f, 'Confirm and send');
  assert.deepEqual(
    f.calls.map((c) => c[0]),
    ['capture'],
  );
  f.store.capture = null;
  f.store.acceptInsertion = false;
  click(f, 'Confirm and send');
  assert.match(text(f.render()), /Could not insert/);
  assert.match(text(f.render()), /Which part moves/);
  assert.equal(f.store.input.draft, '');
  f.store.acceptInsertion = true;
  f.store.throwSubmit = true;
  click(f, 'Confirm and send');
  assert.match(text(f.render()), /Could not request submission/);
  assert.match(f.store.input.draft, /Which part moves/);
});
test('speech never uses a network-only recognizer; explicit stop finalizes and abort drops late results', () => {
  const f = fixture();
  const { localRecognizer, startLocalVoice } = f.lib;
  class Remote {}
  assert.equal(localRecognizer({ isSecureContext: true, SpeechRecognition: Remote }), null);
  let service;
  class Local {
    get processLocally() {
      return this.local;
    }
    set processLocally(v) {
      this.local = v;
    }
    constructor() {
      service = this;
    }
    start() {
      assert.equal(this.processLocally, true);
    }
    stop() {
      this.stopped = true;
    }
    abort() {
      this.aborted = true;
    }
  }
  assert.equal(localRecognizer({ isSecureContext: true, SpeechRecognition: Local }), Local);
  assert.equal(localRecognizer({ isSecureContext: false, SpeechRecognition: Local }), null);
  const log = [];
  const callbacks = { done: (...args) => log.push(args) };
  const active = startLocalVoice(Local, 'zh', callbacks);
  assert.equal(service.lang, 'zh-CN');
  service.onresult({ results: [{ isFinal: true, 0: { transcript: '纸板' } }] });
  active.stop();
  assert.ok(service.stopped);
  assert.deepEqual(log, []);
  service.onend();
  assert.deepEqual(log, [['added', '纸板']]);
  const next = startLocalVoice(Local, 'en', callbacks);
  next.abort();
  assert.ok(service.aborted);
  assert.equal(service.onend, null);
  assert.equal(service.onresult, null);
  assert.equal(log.length, 1);
});

test('editing shows composer conflicts; a private draft survives returning or closing, but not success or another session', () => {
  const f = fixture();
  f.store.input.draft = 'Keep this';
  open(f);
  assert.match(text(f.render()), /dedicated project session/);
  click(f, 'Type or edit a question');
  assert.match(text(f.render()), /composer has a draft/);
  elements(f.render(), 'textarea')[0].props.onChange({ target: { value: 'Private note' } });
  click(f, 'Back to home');
  click(f, 'Menu');
  click(f, 'Find a teammate');
  assert.doesNotMatch(text(f.render()), /Private note|Keep this/);
  click(f, 'Close terminal');
  open(f);
  click(f, 'Type or edit a question');
  assert.equal(elements(f.render(), 'textarea')[0].props.value, 'Private note');
  f.store.input.draft = '';
  click(f, 'Review my question');
  click(f, 'Confirm and send');
  click(f, 'Close terminal');
  open(f);
  click(f, 'Type or edit a question');
  assert.equal(elements(f.render(), 'textarea')[0].props.value, '');
  elements(f.render(), 'textarea')[0].props.onChange({ target: { value: 'Second private note' } });
  f.store.session.sessionId = 'other';
  f.store.input.draft = '';
  open(f);
  click(f, 'Type or edit a question');
  assert.equal(elements(f.render(), 'textarea')[0].props.value, '');
});
test('the separate speech toggle responds to click-only assistive input without a second start', () => {
  let started = 0,
    stopped = 0,
    service;
  class Local {
    get processLocally() {
      return this.local;
    }
    set processLocally(x) {
      this.local = x;
    }
    start() {
      started++;
      service = this;
    }
    stop() {
      stopped++;
    }
    abort() {}
  }
  const f = fixture({ isSecureContext: true, SpeechRecognition: Local });
  open(f);
  click(f, 'Type or edit a question');
  assert.equal(started, 0);
  click(f, 'Tap to start speaking');
  assert.equal(started, 1);
  click(f, 'Tap to finish speaking');
  assert.equal(stopped, 1);
  service.onend();
  assert.equal(started, 1);
  assert.deepEqual(f.calls, []);
});

test('HOME offers a voluntary hold, and reviewing its transcript sends nothing', () => {
  let recorder;
  class Local {
    set processLocally(v) {
      this.local = v;
    }
    get processLocally() {
      return this.local;
    }
    start() {
      recorder = this;
    }
    stop() {}
    abort() {}
  }
  const f = fixture({ isSecureContext: true, SpeechRecognition: Local });
  open(f);
  assert.equal(recorder, undefined);
  click(f, 'Type or edit a question');
  elements(f.render(), 'textarea')[0].props.onChange({ target: { value: 'my keyboard draft' } });
  click(f, 'Back to home');
  const speak = (words) => {
    click(f, 'Tap to start speaking');
    recorder.onresult({ results: [{ isFinal: true, 0: { transcript: words } }] });
    click(f, 'Tap to finish speaking');
    recorder.onend();
  };
  speak('First question');
  assert.doesNotMatch(text(f.render()), /my keyboard draft/);
  click(f, 'Record again');
  speak('New recording');
  assert.match(text(f.render()), /New recording/);
  assert.doesNotMatch(text(f.render()), /First question|my keyboard draft/);
  click(f, 'Cancel this recording');
  assert.deepEqual(f.calls, []);
  click(f, 'Type or edit a question');
  assert.equal(elements(f.render(), 'textarea')[0].props.value, 'my keyboard draft');
  click(f, 'Back to home');
  speak('Try a hinge');
  assert.match(text(f.render()), /Is this what you want to ask/);
  click(f, 'Confirm and send');
  assert.equal(f.calls[2][2], 'G Teacher, help me:\nTry a hinge');
  click(f, 'Back to home');
  click(f, 'Type or edit a question');
  assert.equal(elements(f.render(), 'textarea')[0].props.value, 'my keyboard draft');
});

test('project menu separates archived cards, share a single card and phone photo receipt', () => {
  const f = fixture();
  open(f);
  click(f, 'Menu');
  click(f, 'My projects');
  click(f, 'Project cards');
  assert.match(text(f.render()), /READ-ONLY-LIBRARY/);
  click(f, 'Back one level');
  click(f, 'Share cards');
  click(f, 'Share current project card');
  assert.match(text(f.render()), /one read-only snapshot/);
  assert.ok(buttons(f).find((n) => text(n).includes('new tab')).props.disabled);
  click(f, 'Back one level');
  click(f, 'Share this project’s card list');
  assert.match(text(f.render()), /photo uploads are not permitted/);
  const input = elements(f.render(), 'input')[0];
  input.props.onChange({ target: { value: 'http://10.2.0.3:8088/l/' + 'b'.repeat(32) + '/' } });
  assert.equal(buttons(f).find((n) => text(n).includes('new tab')).props.disabled, false);
  click(f, 'Back to home');
  click(f, 'Menu');
  click(f, 'Parent settings');
  click(f, 'Add photos from phone');
  assert.match(text(f.render()), /up to 8 JPEGs/);
  assert.equal(elements(f.render(), 'input')[0].props.value, '');
  assert.deepEqual(f.calls, []);
});

test('five duck positions provide local practice only, HOME does not submit a command', () => {
  const f = fixture();
  open(f);
  click(f, 'Menu');
  click(f, 'Play with the duck');
  assert.match(text(f.render()), /No duck connected/);
  for (const dir of ['Slightly right', 'Look left', 'Center', 'Look right', 'Slightly left']) {
    click(f, dir);
    assert.equal(buttons(f).find((n) => text(n) === dir).props['aria-pressed'], true);
  }
  click(f, 'Leave practice');
  assert.match(text(f.render()), /Type or edit a question/);
  assert.deepEqual(f.calls, []);
});
