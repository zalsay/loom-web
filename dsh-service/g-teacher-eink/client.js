import { createCardLibrary } from './card-library.js';
import { createPadPages } from './pad-pages.js';
import { createTeamPage } from './team.factory.js';
import { createProjectNotes } from './project-notes.js';

const namespace = 'loom-g-teacher-eink';
const slot = 'conversation.composer.dock';
const dictionaries = {
  zh: {
    lang: 'zh',
    scope: '使用当前 DSH 会话及其权限；给孩子使用前，请打开专用项目会话。',
    title: 'G 老师 · 墨水屏终端',
    brand: '织界实验室 / 个人 Pad',
    home: 'G 老师',
    menu: '菜单',
    projects: '我的项目',
    projectsHint: '接着做、项目卡、分享和收照片',
    duck: '玩小鸭',
    duckHint: '五档头部手柄 · 离线练习',
    parents: '家长设置',
    parentsHint: '配网、设备绑定与普通版存储说明',
    cards: '项目卡',
    cardsHint: '只读浏览本项目卡片库',
    photos: '从手机加照片',
    photosHint: '打开实体 Pad 的接收页面',
    share: '分享卡片',
    shareHint: '打开实体 Pad 分享的列表或单张卡',
    libraryLink: '分享本项目卡片列表',
    libraryLinkHint: '同一 Wi-Fi · 只读归档',
    singleLink: '分享当前项目卡',
    singleLinkHint: '同一 Wi-Fi · 只读快照',
    prev: '返回上一级',
    keyboard: '键入或修改问题',
    reviewVoice: '核对转写',
    againVoice: '重说',
    cancelVoice: '取消本次语音',
    alternatives: '其他输入方式',
    welcome: '今天想怎么继续？',
    next: '接着做',
    nextHint: '看上一条提示，记下新的发现',
    help: 'G 老师，帮我',
    helpHint: '把问题说清楚，再请老师帮忙',
    team: '找队友',
    teamHint: '当面发一张互助卡',
    close: '关闭终端',
    back: '返回首页',
    reply: '最近完成的回复',
    waiting: '本会话正在处理，请稍等。',
    loading: '正在读取本会话…',
    unavailable: '暂时无法读取本会话的回复。',
    partial: '已加载的对话中还没有完整的文字回复。',
    empty: '还没有提示。你可以先告诉 G 老师，你想做什么。',
    question: '你想做什么，或哪里卡住了？',
    type: '用自己的话写下来…',
    check: '核对我的问题',
    review: '这是你想问的吗？',
    edit: '回去修改',
    confirm: '确认并发送',
    hint: '确认后由当前 DSH 会话提交下方完整消息。取消不会发送。',
    inserted: '已请求 DSH 提交。请到「接着做」看回复；若未送达，请检查会话输入框。',
    sendError: '未能请求提交。文字可能仍在会话输入框中，可以在那里修改或重试。',
    prefix: 'G 老师，帮我：',
    occupied: '输入框里已有草稿或附件，不能覆盖。请先处理原内容。',
    busy: '会话输入框正忙，请稍后再试。',
    rejected: '未能放入输入框，问题仍在这里。请再试一次。',
    audio: '按住说话，松开结束',
    voice: '按下前请确认：由浏览器在本机转写，插件不保存录音，不发送语音。',
    tapTalk: '点按开始说话',
    tapStop: '点按结束说话',
    noVoice: '此浏览器不支持本机语音转写，请键入问题。',
    listening: '正在听，松开结束。',
    processing: '正在完成本机转写…',
    voiceError: '本机转写不可用或未获授权，请键入或重试。',
    silent: '没有听清，可以重试或键入。',
    added: '转写已加到问题中，请检查文字。',
    unsupported: '此浏览器无法打开原生对话框，请使用新版浏览器。',
  },
  en: {
    lang: 'en',
    scope:
      'Uses the current DSH session and its permissions. Open a dedicated project session before handing this to a child.',
    title: 'G Teacher · E-ink terminal',
    brand: 'LOOM AILAB / PERSONAL PAD',
    home: 'G Teacher',
    menu: 'Menu',
    projects: 'My projects',
    projectsHint: 'Continue, read cards, share or add photos',
    duck: 'Play with the duck',
    duckHint: 'Five neck positions · offline practice',
    parents: 'Parent settings',
    parentsHint: 'Network, binding and standard Pad storage',
    cards: 'Project cards',
    cardsHint: 'Browse a read-only project library',
    photos: 'Add photos from phone',
    photosHint: 'Open the physical Pad’s receiving page',
    share: 'Share cards',
    shareHint: 'Open a shared library or single card',
    libraryLink: 'Share this project’s card list',
    libraryLinkHint: 'Same Wi-Fi · read-only archive',
    singleLink: 'Share current project card',
    singleLinkHint: 'Same Wi-Fi · read-only snapshot',
    prev: 'Back one level',
    keyboard: 'Type or edit a question',
    reviewVoice: 'Review transcript',
    againVoice: 'Record again',
    cancelVoice: 'Cancel this recording',
    alternatives: 'Other input options',
    welcome: 'What would you like to do?',
    next: 'Keep building',
    nextHint: 'Read a hint and note a discovery',
    help: 'G Teacher, help me',
    helpHint: 'Prepare and review your question',
    team: 'Find a teammate',
    teamHint: 'Use a face-to-face help card',
    close: 'Close terminal',
    back: 'Back to home',
    reply: 'Latest completed reply',
    waiting: 'This session is working. Please wait.',
    loading: 'Loading this session…',
    unavailable: 'Could not read this session’s replies.',
    partial: 'No completed text reply in the loaded history.',
    empty: 'No hints yet. Tell G Teacher what you want to make.',
    question: 'What are you making, or where are you stuck?',
    type: 'Write it in your own words…',
    check: 'Review my question',
    review: 'Is this what you want to ask?',
    edit: 'Edit my question',
    confirm: 'Confirm and send',
    hint: 'Confirm to submit the exact message below through this DSH session. Canceling sends nothing.',
    inserted:
      'Submission requested. Check Keep building for a reply, or check the composer if delivery failed.',
    sendError:
      'Could not request submission. Your text may still be in the composer to edit or retry.',
    prefix: 'G Teacher, help me:',
    occupied: 'The composer has a draft or attachment. Keep it or clear it first.',
    busy: 'The composer is busy. Please try again later.',
    rejected: 'Could not insert the text. Your question is still here; please try again.',
    audio: 'Hold to speak; release to finish',
    voice:
      'Before pressing: your browser transcribes on this device. The plugin does not save or send audio.',
    tapTalk: 'Tap to start speaking',
    tapStop: 'Tap to finish speaking',
    noVoice: 'On-device transcription is unavailable in this browser. Type your question instead.',
    listening: 'Listening. Release to finish.',
    processing: 'Finishing on-device transcription…',
    voiceError: 'Local transcription is unavailable or permission was denied. Type or retry.',
    silent: 'No words detected. Try again or type.',
    added: 'Transcription added. Please check the words.',
    unsupported: 'This browser cannot open a native dialog. Use an updated browser.',
  },
};

const css = `
.loom-pad-entry {min-width:0;padding:.2rem 0;line-height:1.4;color:var(--dsw-alias-label-primary)}
.loom-pad-entry button,.loom-pad-device button {font:inherit;cursor:pointer;color:inherit;background:var(--dsw-alias-bg-base,Canvas);border:1px solid var(--dsw-alias-border-l2,GrayText);border-radius:.5rem;padding:.45rem .7rem}
.loom-pad-entry>button{font-size:.82rem}.loom-pad-device button{min-height:44px;text-align:start}.loom-pad-device button:disabled{opacity:.5;cursor:not-allowed}.loom-pad-device button:enabled:hover,.loom-pad-entry>button:hover {background:var(--dsw-alias-interactive-bg-hover)}
.loom-pad-entry :focus-visible {outline:2px solid currentColor;outline-offset:2px}
.loom-pad-device{box-sizing:border-box;position:fixed;inset:0;margin:auto;width:min(31rem,calc(100vw - 1rem));max-width:100%;max-height:calc(100vh - 1rem);max-height:calc(100dvh - 1rem);overscroll-behavior:contain;overflow:auto;color:var(--dsw-alias-label-primary,CanvasText);background:var(--dsw-alias-bg-base,Canvas);border:5px solid var(--dsw-alias-label-primary,CanvasText);border-radius:1.35rem;padding:clamp(.8rem,3vw,1.4rem);font:normal 1rem/1.55 system-ui,sans-serif;text-align:start;overflow-wrap:anywhere;color-scheme:inherit}
.loom-pad-device:not([open]){display:none}.loom-pad-device::backdrop{background:var(--dsw-alias-bg-base,Canvas);opacity:1}
.loom-pad-device *{box-sizing:border-box}.loom-pad-device header,.loom-pad-nav,.loom-pad-choices{display:flex;align-items:center;justify-content:space-between;gap:.6rem;flex-wrap:wrap}.loom-pad-device header{border-bottom:2px solid currentColor;padding-bottom:.55rem}.loom-pad-kicker{font:600 .72rem/1.4 ui-monospace,monospace;letter-spacing:.09em}.loom-pad-device h2{font-size:1.55rem;line-height:1.25;margin:1.1rem 0 .55rem}.loom-pad-device h3{font-size:1rem;margin:.65rem 0}.loom-pad-device p{margin:.5rem 0}.loom-pad-page{display:grid;gap:.7rem}.loom-pad-menu{display:grid;gap:.55rem}.loom-pad-device .loom-pad-tile{display:grid;grid-template-columns:2.5rem 1fr;align-items:center;gap:.8rem;padding:.75rem .85rem;border-color:currentColor}.loom-pad-index{font:500 1.05rem ui-monospace,monospace;text-align:center}.loom-pad-tile strong,.loom-pad-tile small{display:block}.loom-pad-tile small,.loom-pad-note{font-size:.82rem;color:var(--dsw-alias-label-secondary,CanvasText)}
.loom-pad-card,.loom-pad-preview{padding:.85rem;border:1px dashed currentColor;border-radius:.3rem;white-space:pre-wrap}.loom-pad-card{max-height:35vh;overflow:auto}.loom-pad-device textarea{width:100%;max-width:100%;min-height:6rem;padding:.6rem;resize:vertical;font:inherit;color:inherit;background:var(--dsw-alias-bg-layer-1,Canvas);border:1px solid currentColor;border-radius:.4rem}.loom-pad-home .loom-pad-talk{width:100%;min-height:6.5rem;text-align:center;font-size:1.35rem;font-weight:bold;margin:.4rem 0}.loom-pad-device input{box-sizing:border-box;max-width:100%;font:inherit}.loom-pad-talk{touch-action:none;user-select:none;-webkit-user-select:none}.loom-pad-nav{margin-top:1rem;border-top:1px solid var(--dsw-alias-border-l2);padding-top:.65rem}.loom-pad-choices{justify-content:flex-start}.loom-pad-device .loom-pad-primary{border:2px solid currentColor;font-weight:650}.loom-pad-entry [role=status]:empty{display:none}
@media(max-width:400px){.loom-pad-device{border-width:3px}.loom-pad-choices>button{width:100%}}
`;

export function latestCompletedReply(chat) {
  for (let i = chat.order.length - 1; i >= 0; i--) {
    const row = chat.nodes.get(chat.order[i]);
    if (row?.kind !== 'turn-tail') continue;
    const c = row.data.closing;
    if (
      c?.status !== 'settled' ||
      !c.finalNode?.messageId ||
      c.finalNode.interrupted ||
      c.blocks.some((b) => b.kind === 'tool-call')
    )
      continue;
    const text = c.blocks
      .filter((b) => b.kind === 'text')
      .map((b) => b.text)
      .join('')
      .trim();
    if (text) return text;
  }
  return '';
}
export function draftBlocker(input) {
  if (['adjudicating', 'submitting', 'sending'].includes(input.phase)) return 'busy';
  return input.draft || input.attachmentIds.length || input.phase !== 'plain' ? 'occupied' : null;
}
export function putQuestion(input, actions, text) {
  if (!text.trim()) return 'rejected';
  const blocker = draftBlocker(input);
  if (blocker) return blocker;
  try {
    const span = actions.captureInsertion();
    if (span.draftRev !== input.draftRev || span.start !== 0 || span.end !== 0) return 'rejected';
    return actions.insertText(text.trim(), span) ? 'inserted' : 'rejected';
  } catch {
    return 'rejected';
  }
}

// Do not instantiate on mount, download language packs or fall back to a network recognizer.
export function localRecognizer(env) {
  const Ctor = env.SpeechRecognition ?? env.webkitSpeechRecognition;
  return env.isSecureContext && Ctor?.prototype && 'processLocally' in Ctor.prototype ? Ctor : null;
}
export function startLocalVoice(Ctor, lang, callbacks) {
  const rec = new Ctor();
  rec.processLocally = true;
  if (rec.processLocally !== true) throw Error('local recognition unavailable');
  rec.lang = lang === 'zh' ? 'zh-CN' : 'en-US';
  rec.interimResults = false;
  rec.continuous = false;
  let ended = false,
    stopping = false,
    transcript = '';
  function finish(status) {
    if (ended) return;
    ended = true;
    rec.onresult = rec.onerror = rec.onend = null;
    callbacks.done(status, transcript);
  }
  rec.onresult = (event) => {
    transcript = Array.from(event.results)
      .filter((r) => r.isFinal)
      .map((r) => r[0]?.transcript ?? '')
      .join(' ')
      .trim();
  };
  rec.onerror = () => finish('voiceError');
  rec.onend = () => finish(transcript ? 'added' : 'silent');
  rec.start();
  return {
    stop() {
      if (!ended && !stopping) {
        stopping = true;
        try {
          rec.stop();
        } catch {
          this.abort();
          callbacks.done('voiceError', '');
        }
      }
    },
    abort() {
      if (!ended) {
        ended = true;
        rec.onend = rec.onerror = rec.onresult = null;
        try {
          rec.abort();
        } catch {}
      }
    },
  };
}

window.__ModuleLoader__.load({
  id: namespace,
  factory(require) {
    const React = require('react'),
      h = React.createElement;
    const TeamPage = createTeamPage(React),
      ProjectNotes = createProjectNotes(React),
      CardLibrary = createCardLibrary(React),
      { LinkPage, Duck, Parents } = createPadPages(React);
    const button = (label, onClick, extra) =>
      h('button', { type: 'button', onClick, ...extra }, label);
    function Reading({ useChat, useSession, useSessionStatus, sessionId, lang, t, go }) {
      const reply = useChat(latestCompletedReply);
      const openState = useSession((s) => s.openState),
        more = useSession((s) => s.hasMore);
      const running = useSessionStatus((s) => s.get(sessionId)?.running);
      const fallback =
        openState === 'error'
          ? 'unavailable'
          : openState !== 'open'
            ? 'loading'
            : more
              ? 'partial'
              : 'empty';
      return h(
        'div',
        { className: 'loom-pad-page' },
        h('h3', null, t('reply')),
        running && h('p', { role: 'status' }, t('waiting')),
        h(
          'div',
          { className: 'loom-pad-card', tabIndex: 0 },
          (openState === 'open' && reply) || t(fallback),
        ),
        button(t('help'), () => go('help')),
        h(ProjectNotes, { sessionId, lang }),
      );
    }
    function Voice({ lang, t, append, onActive, compact, keyboard }) {
      const active = React.useRef(null),
        [status, setStatus] = React.useState('');
      const Ctor = localRecognizer(window);
      const abort = () => {
        active.current?.abort();
        active.current = null;
      };
      React.useLayoutEffect(() => {
        const stopHidden = () => {
          if (document.hidden) cancel();
        };
        const cancel = () => {
          if (active.current) {
            abort();
            onActive(false);
            setStatus('silent');
          }
        };
        document.addEventListener('visibilitychange', stopHidden);
        window.addEventListener('blur', cancel);
        return () => {
          document.removeEventListener('visibilitychange', stopHidden);
          window.removeEventListener('blur', cancel);
          abort();
        };
      }, []);
      function start() {
        if (!Ctor || active.current) return;
        try {
          active.current = startLocalVoice(Ctor, lang, {
            done(key, words) {
              active.current = null;
              onActive(false);
              setStatus(key);
              if (key === 'added') append(words);
            },
          });
          onActive(true);
          setStatus('listening');
        } catch {
          active.current = null;
          onActive(false);
          setStatus('voiceError');
        }
      }
      function stop() {
        if (active.current) {
          setStatus('processing');
          active.current.stop();
        }
      }
      function cancel() {
        if (active.current) {
          abort();
          onActive(false);
          setStatus('silent');
        }
      }
      const tap =
        Ctor &&
        button(
          t(status === 'listening' ? 'tapStop' : 'tapTalk'),
          () => (active.current ? stop() : start()),
          { disabled: status === 'processing', 'aria-pressed': status === 'listening' },
        );
      return h(
        'div',
        null,
        h('p', { className: 'loom-pad-note' }, t(Ctor ? 'voice' : 'noVoice')),
        Ctor &&
          button(t('audio'), undefined, {
            className: 'loom-pad-talk',
            onPointerDown(e) {
              if (e.button !== 0 || !e.isPrimary) return;
              e.currentTarget.setPointerCapture(e.pointerId);
              start();
            },
            onPointerUp: stop,
            onPointerCancel: cancel,
            onKeyDown(e) {
              if (e.key === ' ' || e.key === 'Enter') {
                e.preventDefault();
                if (!e.repeat) start();
              }
            },
            onKeyUp(e) {
              if (e.key === ' ' || e.key === 'Enter') {
                e.preventDefault();
                stop();
              }
            },
            onBlur: cancel,
          }),
        compact && tap
          ? h('details', null, h('summary', null, t('alternatives')), tap, keyboard)
          : tap,
        h('p', { role: 'status', className: 'loom-pad-note' }, status && t(status)),
      );
    }
    function Help({
      useInput,
      inputActions,
      lang,
      t,
      go,
      question,
      setQuestion,
      reviewFirst,
      onTranscript,
    }) {
      const [review, setReview] = React.useState(!!reviewFirst),
        [feedback, setFeedback] = React.useState(''),
        [speaking, setSpeaking] = React.useState(false);
      const formId = React.useId(),
        reviewHeading = React.useRef(null),
        field = React.useRef(null),
        submitLock = React.useRef(false);
      const message = `${t('prefix')}\n${question.trim()}`;
      const phase = useInput((s) => s.phase),
        draft = useInput((s) => s.draft),
        attachmentIds = useInput((s) => s.attachmentIds),
        draftRev = useInput((s) => s.draftRev);
      const input = { phase, draft, attachmentIds, draftRev },
        blocker = draftBlocker(input);
      React.useLayoutEffect(() => {
        if (review) reviewHeading.current?.focus();
      }, [review]);
      return h(
        'div',
        { className: 'loom-pad-page' },
        review
          ? h(
              'div',
              null,
              feedback !== 'inserted' && h('h3', { tabIndex: -1, ref: reviewHeading }, t('review')),
              feedback !== 'inserted' && h('p', { className: 'loom-pad-preview' }, message),
              feedback !== 'inserted' && h('p', { className: 'loom-pad-note' }, t('hint')),
              feedback === 'inserted'
                ? button(t('next'), () => go('next'))
                : h(
                    'div',
                    { className: 'loom-pad-choices' },
                    reviewFirst && button(t('againVoice'), () => go('home')),
                    reviewFirst && button(t('cancelVoice'), () => go('home')),
                    button(t('edit'), () => {
                      setReview(false);
                      setFeedback('');
                    }),
                    button(
                      t('confirm'),
                      () => {
                        if (submitLock.current) return;
                        submitLock.current = true;
                        let result = putQuestion(input, inputActions, message);
                        if (result === 'inserted') {
                          try {
                            inputActions.submit();
                          } catch {
                            result = 'sendError';
                          }
                        }
                        if (result !== 'inserted') submitLock.current = false;
                        else setQuestion('');
                        setFeedback(result);
                      },
                      { disabled: !!blocker, className: 'loom-pad-primary' },
                    ),
                  ),
              h('p', { role: 'status' }, (feedback || blocker) && t(feedback || blocker)),
            )
          : h(
              'div',
              null,
              h('p', { role: 'status', className: 'loom-pad-note' }, blocker && t(blocker)),
              h('label', { htmlFor: formId }, t('question')),
              h('textarea', {
                id: formId,
                ref: field,
                value: question,
                placeholder: t('type'),
                maxLength: 2000,
                onChange: (e) => setQuestion(e.target.value),
              }),
              !reviewFirst &&
                h(Voice, {
                  lang,
                  t,
                  append: onTranscript,
                  onActive: setSpeaking,
                }),
              button(t('check'), () => setReview(true), {
                disabled: !question.trim() || speaking,
                className: 'loom-pad-primary',
              }),
            ),
      );
    }
    function Home({ lang, t, go, useChat, useSession, onTranscript }) {
      const reply = useChat(latestCompletedReply),
        ready = useSession((s) => s.openState) === 'open';
      const [speaking, setSpeaking] = React.useState(false);
      return h(
        'section',
        { className: 'loom-pad-page loom-pad-home' },
        h(Voice, {
          lang,
          t,
          onActive: setSpeaking,
          compact: true,
          keyboard: button(t('keyboard'), () => go('help'), { disabled: speaking }),
          append: onTranscript,
        }),
        !localRecognizer(window) && button(t('keyboard'), () => go('help'), { disabled: speaking }),
        ready &&
          reply &&
          h(
            'details',
            null,
            h('summary', null, t('reply')),
            h('p', { className: 'loom-pad-card' }, reply),
          ),
        h('p', { className: 'loom-pad-note' }, t('scope')),
      );
    }
    function Device(props) {
      const { t, lang, sessionId } = props,
        dialog = React.useRef(null),
        opener = React.useRef(null),
        heading = React.useRef(null),
        titleId = React.useId();
      // One Device instance belongs to one session. The draft survives closing or
      // changing Pad pages, but never enters storage or TeamPage props.
      const [question, setQuestion] = React.useState('');
      const [transcript, setTranscript] = React.useState('');
      const trail = React.useRef([]);
      const [open, setOpen] = React.useState(false),
        [page, go] = React.useState('home'),
        [status, setStatus] = React.useState('');
      React.useLayoutEffect(() => {
        if (open) heading.current?.focus();
      }, [open, page]);
      const close = () => {
        setTranscript('');
        dialog.current?.close();
        setOpen(false);
        go('home');
        opener.current?.focus();
      };
      function launch() {
        try {
          dialog.current.showModal();
          setStatus('');
          trail.current = [];
          go('home');
          setOpen(true);
        } catch {
          setStatus('unsupported');
        }
      }
      function onTranscript(words) {
        if (!words.trim()) return;
        setTranscript(words.trim().slice(0, 2000));
        go('voiceReview');
      }
      function navigate(to) {
        if (page === 'voiceReview') setTranscript('');
        if (to === 'home') {
          trail.current = [];
          go('home');
          return;
        }
        trail.current.push(page === 'voiceReview' ? 'home' : page);
        go(to);
      }
      function previous() {
        if (page === 'voiceReview') {
          setTranscript('');
          go('home');
          return;
        }
        go(trail.current.pop() || 'home');
      }
      function tile(key, index) {
        return button(
          h(
            'span',
            { style: { display: 'contents' } },
            h('span', { className: 'loom-pad-index', 'aria-hidden': true }, index),
            h('span', null, h('strong', null, t(key)), h('small', null, t(key + 'Hint'))),
          ),
          () => navigate(key),
          { className: 'loom-pad-tile' },
        );
      }
      return h(
        'div',
        { className: 'loom-pad-entry' },
        h('style', null, css),
        button(t('title'), launch, {
          ref: opener,
          'aria-haspopup': 'dialog',
          'aria-expanded': open,
        }),
        h('span', { role: 'status' }, status && t(status)),
        h(
          'dialog',
          {
            ref: dialog,
            className: 'loom-pad-device',
            'aria-labelledby': titleId,
            onCancel: (e) => {
              e.preventDefault();
              close();
            },
            onClose: () => {
              if (!dialog.current?.open) {
                setOpen(false);
                go('home');
              }
            },
          },
          open &&
            h(
              'div',
              null,
              h(
                'header',
                null,
                h('span', { className: 'loom-pad-kicker' }, t('brand')),
                page === 'home' && button(t('menu'), () => navigate('menu')),
                button(t('close'), close),
              ),
              h(
                'h2',
                { id: titleId, ref: heading, tabIndex: -1 },
                t(page === 'voiceReview' ? 'reviewVoice' : page),
              ),
              page === 'home'
                ? h(Home, { ...props, go: navigate, onTranscript })
                : page === 'menu'
                  ? h(
                      'nav',
                      { className: 'loom-pad-menu', 'aria-label': t('menu') },
                      tile('duck', '01'),
                      tile('projects', '02'),
                      tile('team', '03'),
                      tile('parents', '04'),
                    )
                  : page === 'projects'
                    ? h(
                        'nav',
                        { className: 'loom-pad-menu', 'aria-label': t('projects') },
                        tile('next', '01'),
                        tile('cards', '02'),
                        tile('photos', '03'),
                        tile('share', '04'),
                      )
                    : page === 'share'
                      ? h(
                          'nav',
                          { className: 'loom-pad-menu', 'aria-label': t('share') },
                          tile('libraryLink', '01'),
                          tile('singleLink', '02'),
                        )
                      : page === 'cards'
                        ? h(CardLibrary, { lang })
                        : page === 'parents'
                          ? h(Parents, { lang, go: navigate })
                          : page === 'duck'
                            ? h(Duck, { lang, exit: () => navigate('home') })
                            : ['libraryLink', 'singleLink', 'photos'].includes(page)
                              ? h(LinkPage, { key: page, lang, kind: page })
                              : page === 'next'
                                ? h(Reading, { ...props, go: navigate })
                                : page === 'help' || page === 'voiceReview'
                                  ? h(Help, {
                                      ...props,
                                      go: navigate,
                                      key: page,
                                      question: page === 'voiceReview' ? transcript : question,
                                      setQuestion:
                                        page === 'voiceReview' ? setTranscript : setQuestion,
                                      onTranscript,
                                      reviewFirst: page === 'voiceReview',
                                    })
                                  : h(TeamPage, { sessionId, lang }),
              page !== 'home' &&
                h(
                  'footer',
                  { className: 'loom-pad-nav' },
                  page !== 'menu' && button(t('prev'), previous),
                  button(t('back'), () => navigate('home')),
                ),
            ),
        ),
      );
    }
    return {
      inject: ['slots', 'locale'],
      apply(ctx) {
        const locale = ctx.locale,
          subscribe = (fn) => locale.subscribe(fn),
          getSnapshot = () => locale.getSnapshot(),
          t = locale.bind(namespace);
        ctx.effect(() => locale.register(namespace, dictionaries), `${namespace}: locale`);
        function Terminal(props) {
          React.useSyncExternalStore(subscribe, getSnapshot, getSnapshot);
          return h(Device, { ...props, key: props.sessionId, lang: t('lang'), t });
        }
        ctx.slots.inject(slot, () =>
          ctx.slots.register({ name: slot, id: 'loom-g-teacher-eink-pad-v3', order: 5 }, Terminal),
        );
      },
    };
  },
});
