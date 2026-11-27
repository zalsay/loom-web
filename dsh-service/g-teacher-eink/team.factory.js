// A same-table activity, not an identity or cross-device service. The only data
// the card can hold is one whitelisted template key. No chat or browser storage.
const copy = {
  zh: {
    title: '同桌互助', points: '本次小队积分',
    scope: '两人面对面，共看这一张卡。不联网、不验证身份。回到本会话可以接着做；关掉浏览器标签页或刷新会清零。',
    privacy: '只展示选中的模板，不带名字、项目或聊天记录。请自己保管设备，给队友看这张卡即可；这不是锁屏模式。',
    missing: '请先打开自己的会话。', choose: '选一张你愿意给同桌看的卡', publish: '发布到同桌卡面',
    offered: '请把这张卡展示给身边愿意帮忙的队友。', claim: '队友：我愿意领取',
    claimed: '一起到作品旁试一试。不必修好作品，实际合作过就可以确认。', helped: '队友：我们一起试过了',
    returned: '请回到发起人，由发起人确认本次合作。', confirm: '发起人：确认合作，给小队加 1 分',
    done: '双方已经确认，小队获得 1 分。', again: '再选一张卡', cancel: '撤回这张卡，不计分',
    observe: '请帮我观察发生了什么', compare: '请和我比较两种做法', show: '请看我演示一次',
  },
  en: {
    title: 'Tabletop teamwork', points: 'Team points this visit',
    scope: 'Meet face to face and look at this card together. No network sharing or identity check. Return to this session to continue; refreshing or closing this browser tab clears the activity.',
    privacy: 'Only the chosen template is shown, never names, projects or chats. Keep control of your device and show the card to your partner. This is not a lock screen.',
    missing: 'Open your own session first.', choose: 'Choose a card to show your partner', publish: 'Publish to the tabletop card',
    offered: 'Show the card to someone at your table who wants to help.', claim: 'Partner: I’ll take this card',
    claimed: 'Try it together with the creation. You can confirm the collaboration even if the problem is not fixed.', helped: 'Partner: we tried it together',
    returned: 'Return to the person who asked for help for their confirmation.', confirm: 'Requester: confirm and add one team point',
    done: 'Both people confirmed. Your team earned one point.', again: 'Choose another card', cancel: 'Withdraw the card without scoring',
    observe: 'Help me observe what happens', compare: 'Compare two ways with me', show: 'Watch me demonstrate it once',
  },
};

const templates = Object.freeze(['observe', 'compare', 'show']);
export const newTeamRound = () => ({ stage: 'choose', template: null, points: 0, revision: 0 });

// Publishing never accepts free text, an account id or a payload. Guard the
// expected revision so stale buttons cannot advance or score a later card.
export function advanceTeam(state, event) {
  if (!event || event.revision !== state.revision) return state;
  let stage = state.stage, template = state.template, points = state.points;
  switch (event.type) {
    case 'select':
      if (stage !== 'choose' || !templates.includes(event.template) || template === event.template) return state;
      template = event.template; break;
    case 'publish': if (stage !== 'choose' || !templates.includes(template)) return state; stage = 'offered'; break;
    case 'claim': if (stage !== 'offered') return state; stage = 'claimed'; break;
    case 'partnerConfirm': if (stage !== 'claimed') return state; stage = 'returned'; break;
    case 'ownerConfirm': if (stage !== 'returned') return state; stage = 'done'; points++; break;
    case 'withdraw': if (!['offered', 'claimed', 'returned'].includes(stage)) return state; stage = 'choose'; template = null; break;
    case 'another': if (stage !== 'done') return state; stage = 'choose'; template = null; break;
    default: return state;
  }
  return { stage, template, points, revision: state.revision + 1 };
}

// An instance belongs to one plugin generation in this browser page. No ambient
// singleton, sessionStorage, BroadcastChannel, identity lookup or remote service.
export function createTableRounds() {
  const bySession = new Map();
  return function forSession(id) {
    if (typeof id !== 'string' || !id.trim()) throw new TypeError('Expected a mounted session');
    if (bySession.has(id)) return bySession.get(id);
    let current = Object.freeze(newTeamRound());
    const listeners = new Set();
    const store = Object.freeze({
      snapshot: () => current,
      subscribe(fn) { listeners.add(fn); return () => listeners.delete(fn); },
      dispatch(event) {
        const next = advanceTeam(current, event);
        if (next === current) return;
        current = Object.freeze(next);
        for (const fn of listeners) fn();
      },
    });
    bySession.set(id, store);
    return store;
  };
}

export function createTeamPage(React) {
  const h = React.createElement;
  const rounds = createTableRounds();
  function Round({ lang, store }) {
    const t = copy[lang === 'en' ? 'en' : 'zh'];
    const s = React.useSyncExternalStore(store.subscribe, store.snapshot, store.snapshot);
    const { dispatch } = store;
    const act = (type, template) => () => dispatch({ type, template, revision: s.revision });
    const button = (label, fn, props = {}) => h('button', { type: 'button', onClick: fn, ...props }, label);
    const stage = s.stage;
    return h('section', { className: 'loom-pad-team', 'aria-label': t.title },
      h('h3', null, t.title), h('p', null, t.scope), h('p', null, t.privacy),
      h('p', null, h('strong', null, t.points + ': ' + s.points)),
      stage === 'choose' ? h('fieldset', null, h('legend', null, t.choose), ...templates.map(id =>
        button(t[id], act('select', id), { key: id, 'aria-pressed': s.template === id }))) : null,
      s.template ? h('blockquote', null, t[s.template]) : null,
      h('p', { role: 'status' }, stage === 'choose' ? '' : t[stage]),
      stage === 'choose' ? button(t.publish, act('publish'), { disabled: !s.template }) :
        stage === 'offered' ? button(t.claim, act('claim')) : stage === 'claimed' ? button(t.helped, act('partnerConfirm')) :
        stage === 'returned' ? button(t.confirm, act('ownerConfirm')) : button(t.again, act('another')),
      ['offered', 'claimed', 'returned'].includes(stage) ? button(t.cancel, act('withdraw')) : null);
  }
  return function TeamPage({ sessionId, lang }) {
    if (typeof sessionId !== 'string' || !sessionId.trim()) return h('p', null, copy[lang === 'en' ? 'en' : 'zh'].missing);
    // The mounted slot supplies this scope. It is not a child identity or a
    // cross-tab address, and no UI action can enter another session's ID.
    return h(Round, { key: sessionId, lang, store: rounds(sessionId) });
  };
}
