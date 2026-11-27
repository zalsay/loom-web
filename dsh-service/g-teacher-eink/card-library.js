// Read-only Web counterpart to the firmware's project/cards browser. Card HTML
// is untrusted. Never create a document, iframe, link, image, or HTML sink from it.
export const PAGE = 12,
  MAX = 128,
  MAX_BYTES = 64 * 1024;
export const examples = [
  ['01-我的设计.html', '我想做的机械臂\n先画出它想抓起的东西，再决定夹爪应该有多大。'],
  ['02-今天的发现.html', '今天的发现\n把第一次和第二次试验的结果并排记下来，看哪一步变了。'],
].map(([name, text]) => ({ name, text }));
const enc = new TextEncoder();
function compare(a, b) {
  const x = enc.encode(a.name),
    y = enc.encode(b.name);
  for (let i = 0; i < Math.min(x.length, y.length); i++) if (x[i] !== y[i]) return x[i] - y[i];
  return x.length - y.length;
}
export function indexCards(selection) {
  const files = Array.from(selection);
  if (files.length > MAX) throw Error('count');
  const names = new Set();
  return files
    .map((file) => {
      const name = file.name;
      if (
        typeof name !== 'string' ||
        !/^.+\.html$/iu.test(name) ||
        /[\\/:\x00-\x1f\x7f]/u.test(name) ||
        enc.encode(name).length > 255 ||
        names.has(name)
      )
        throw Error('name');
      names.add(name);
      return { name, file };
    })
    .sort(compare);
}
export function cardText(html) {
  const body = html.match(/<body\b[^>]*>([\s\S]*?)(?:<\/body\s*>|$)/i)?.[1] ?? html;
  const entities = { amp: '&', lt: '<', gt: '>', quot: '"', apos: "'", nbsp: ' ' };
  return body
    .replace(/<!--[^]*?-->/g, '')
    .replace(/<(head|script|style)\b[^>]*>[\s\S]*?<\/\1\s*>/gi, '')
    .replace(/<\/?(?:p|h[1-6]|li|div|br|tr)\b[^>]*>/gi, '\n')
    .replace(/<[^>]+>/g, '')
    .replace(/&(amp|lt|gt|quot|apos|nbsp|#x[0-9a-f]+|#\d+);/gi, (s, n) => {
      if (n[0] !== '#') return entities[n.toLowerCase()] ?? s;
      const v = Number(n[1].toLowerCase() === 'x' ? '0x' + n.slice(2) : n.slice(1));
      return v > 0 && v <= 0x10ffff && !(v >= 0xd800 && v <= 0xdfff)
        ? String.fromCodePoint(v)
        : '�';
    })
    .replace(/[^\S\n]+/g, ' ')
    .replace(/\n\s*\n/g, '\n')
    .trim();
}
export async function openCard(card) {
  if (!card.file) return card.text;
  if (card.file.size <= 0 || card.file.size > MAX_BYTES) throw Error('size');
  return cardText(new TextDecoder('utf-8', { fatal: true }).decode(await card.file.arrayBuffer()));
}
const copy = {
  zh: [
    '只读卡片库',
    '示例项目 · robot-arm-01',
    '选择当前项目 cards 目录里的 HTML 卡片',
    '只在本页读取选中的文件，不上传、不运行 HTML。每页 12 张，最多 128 张。',
    '已选卡片',
    '上一页',
    '下一页',
    '返回列表',
    '无法打开：请选择非空、64 KiB 以内的 UTF-8 卡片。',
    '单次最多 128 张。原列表未更改。',
    '请选择文件名不同且有效的 .html 卡片。原列表未更改。',
    '卡片没有可显示的文字。',
    '读取中…',
    '重新看示例',
    '页',
  ],
  en: [
    'Read-only card library',
    'Sample project · robot-arm-01',
    'Select HTML cards from the current project’s cards folder',
    'Only selected files are read locally as text. Nothing is uploaded or executed. 12 per page, up to 128 cards.',
    'Selected cards',
    'Previous',
    'Next',
    'Back to list',
    'Cannot open: select a non-empty UTF-8 card up to 64 KiB.',
    'Select at most 128 cards. The old list is unchanged.',
    'Select valid .html cards with distinct names. The old list is unchanged.',
    'No displayable text.',
    'Reading…',
    'Show samples',
    'Page',
  ],
};
export function createCardLibrary(React) {
  const h = React.createElement;
  return function CardLibrary({ lang }) {
    const t = copy[lang] ?? copy.zh,
      [cards, set] = React.useState(examples),
      [page, turn] = React.useState(0),
      [detail, show] = React.useState(null),
      [error, report] = React.useState('');
    const revision = React.useRef(0);
    React.useEffect(
      () => () => {
        revision.current++;
      },
      [],
    );
    const choose = (items) => {
      revision.current++;
      set(items);
      turn(0);
      show(null);
      report('');
    };
    const button = (text, fn, disabled = false) =>
      h('button', { type: 'button', onClick: fn, disabled }, text);
    async function read(card) {
      const rev = ++revision.current;
      show({ name: card.name, pending: true });
      try {
        const text = await openCard(card);
        if (revision.current === rev) show({ name: card.name, text });
      } catch {
        if (revision.current === rev) show({ name: card.name, failed: true });
      }
    }
    if (detail)
      return h(
        'section',
        null,
        h('h3', null, detail.name.slice(0, -5)),
        h(
          'div',
          { className: 'loom-pad-card', tabIndex: 0 },
          detail.pending ? t[12] : detail.failed ? t[8] : detail.text || t[11],
        ),
        button(t[7], () => {
          revision.current++;
          show(null);
        }),
      );
    const pages = Math.max(1, Math.ceil(cards.length / PAGE));
    return h(
      'section',
      null,
      h('h3', null, t[0]),
      h('p', null, cards === examples ? t[1] : `${t[4]} · ${cards.length}`),
      h('p', null, t[3]),
      h(
        'label',
        null,
        t[2],
        h('input', {
          type: 'file',
          accept: '.html',
          multiple: true,
          onChange: (e) => {
            const el = e.currentTarget;
            try {
              if (el.files.length) choose(indexCards(el.files));
            } catch (err) {
              report(err.message === 'count' ? t[9] : t[10]);
            }
            el.value = '';
          },
        }),
      ),
      h('p', { role: 'status' }, error),
      h(
        'ul',
        null,
        ...cards.slice(page * PAGE, (page + 1) * PAGE).map((card) =>
          h(
            'li',
            { key: card.name },
            button(card.name.slice(0, -5), () => read(card)),
          ),
        ),
      ),
      h('p', null, `${t[14]} ${page + 1} / ${pages}`),
      pages > 1 && button(t[5], () => turn(page - 1), !page),
      pages > 1 && button(t[6], () => turn(page + 1), page + 1 >= pages),
      cards !== examples && button(t[13], () => choose(examples)),
    );
  };
}
