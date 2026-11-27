// Offline pages for the planned personal Pad, plus browser-side entry to the
// three *existing* ordinary Metalio storage pages. Never proxy a Pad request.
const routes = {
  libraryLink: /^\/l\/[0-9a-f]{32}\/$/,
  singleLink: /^\/s\/[0-9a-f]{32}\/card$/,
  photos: /^\/u\/[0-9a-f]{32}\/$/,
};
export function checkedPadURL(raw, kind) {
  // Firmware formats a numeric IPv4 and fixed port. No userinfo, alternate
  // authorities, escapes, queries, control characters or path normalization.
  if (typeof raw !== 'string' || raw.length > 160 || !Object.hasOwn(routes, kind)) return null;
  const match = /^http:\/\/(\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}):8088(\/[^\s?#]+)$/.exec(raw.trim());
  if (!match || !routes[kind].test(match[2])) return null;
  const bytes = match[1].split('.').map(Number);
  if (bytes.join('.') !== match[1] || bytes.some((b) => b > 255)) return null;
  if (
    !(
      bytes[0] === 10 ||
      (bytes[0] === 172 && bytes[1] >= 16 && bytes[1] <= 31) ||
      (bytes[0] === 192 && bytes[1] === 168)
    )
  )
    return null;
  return `http://${match[1]}:8088${match[2]}`;
}
const words = {
  zh: {
    onPad: '在普通版实体 Pad：设置 → 存储 → ',
    libraryLink: '分享本项目卡片列表',
    singleLink: '分享当前项目卡',
    photos: '从手机加照片',
    instructions:
      '浏览端：连接允许互访的同一 Wi-Fi，扫码，或在这里粘贴 Pad 显示的完整链接。默认五分钟有效；停止共享请回实体 Pad。请勿把含凭据的地址发到会话。',
    libraryDetail: '核对项目后，点「生成只读二维码」。浏览器可选卡和翻页，不能上传照片。',
    singleDetail: '浏览器只能查看已分享的当前卡静态快照，不是归档列表。',
    photoDetail:
      '核对项目后，点「开始接收照片」。浏览器打开上传页面后选图、预览、确认；一次最多 8 张 JPEG，每张不超过 1 MiB。不进入 DSH 会话。',
    url: 'Pad 屏幕上的完整链接（仅保留在此页）',
    open: '在新标签打开 Pad 页面',
    invalid: '请输入本模式的普通版固件链接（私网 IPv4，端口 8088）。',
    host: '将打开的设备：',
    duckStatus: '离线手柄练习 · 未连接小鸭',
    duckHint: '选一个方向，看纸面鸭头如何转动。只练习头部五档；不会连接蓝牙、联网或发送动作。',
    head: '纸面鸭的颈位',
    dirs: ['向左看', '稍向左', '回正', '稍向右', '向右看'],
    exit: '退出练习',
    parent:
      '此 Web 终端使用浏览器现有网络与当前 DSH 会话。不采集 Wi-Fi 密码，也没有绑定儿童或实体设备。配网和设备绑定需由家长在受支持的实体 Pad 完成。',
    storage: '普通版设置 → 存储',
    parentPrivacy: '给孩子单开项目会话。关闭窗口不是锁屏；同桌卡不代表身份认证。',
  },
  en: {
    onPad: 'On the standard physical Pad: Settings → Storage → ',
    libraryLink: 'Share this project’s card list',
    singleLink: 'Share current project card',
    photos: 'Add photos from phone',
    instructions:
      'Browser side: join the same Wi-Fi with peer access. Scan the code, or paste the complete link from the Pad. Default expiry is five minutes. Stop sharing on the physical Pad. Do not post these credential-bearing links in chat.',
    libraryDetail:
      'Check the project and generate a read-only QR code. Browse the list and turn pages; photo uploads are not permitted.',
    singleDetail: 'View one read-only snapshot of the current card, not an archive.',
    photoDetail:
      'Check the project, then start receiving. Choose, preview and confirm a photo on the Pad’s upload page; up to 8 JPEGs at 1 MiB each. Nothing is sent to DSH.',
    url: 'Complete link from the Pad (only held on this page)',
    open: 'Open Pad page in a new tab',
    invalid: 'Enter a standard firmware link for this mode (private IPv4, port 8088).',
    host: 'Device to open: ',
    duckStatus: 'Offline controller practice · No duck connected',
    duckHint:
      'Pick a direction to turn the paper duck’s head. These five neck positions are practice only: no Bluetooth, network or commands.',
    head: 'Paper duck neck position',
    dirs: ['Look left', 'Slightly left', 'Center', 'Slightly right', 'Look right'],
    exit: 'Leave practice',
    parent:
      'This Web Pad uses the current browser network and DSH session. It does not collect Wi-Fi passwords or bind children or devices. Use a supported physical Pad for parent-controlled Wi-Fi and pairing.',
    storage: 'Standard Pad settings → Storage',
    parentPrivacy:
      'Use a dedicated project session. Closing the popup is not a screen lock; teamwork cards do not verify identities.',
  },
};
export function createPadPages(React) {
  const h = React.createElement;
  function LinkPage({ lang, kind }) {
    const t = words[lang] ?? words.zh,
      id = React.useId(),
      [raw, setRaw] = React.useState('');
    const url = checkedPadURL(raw, kind);
    return h(
      'section',
      { className: 'loom-pad-page' },
      h('strong', null, t.onPad + t[kind]),
      h(
        'p',
        null,
        t[
          { libraryLink: 'libraryDetail', singleLink: 'singleDetail', photos: 'photoDetail' }[kind]
        ],
      ),
      h('p', null, t.instructions),
      h('label', { htmlFor: id }, t.url),
      h('input', {
        id,
        type: 'password',
        inputMode: 'url',
        autoComplete: 'off',
        spellCheck: false,
        value: raw,
        maxLength: 160,
        onChange: (e) => setRaw(e.target.value),
      }),
      h('p', { role: 'status' }, url ? t.host + new URL(url).host : raw ? t.invalid : ''),
      h(
        'button',
        {
          type: 'button',
          disabled: !url,
          onClick: () => {
            if (url) window.open(url, '_blank', 'noopener,noreferrer');
          },
        },
        t.open,
      ),
    );
  }
  function Duck({ lang, exit }) {
    const t = words[lang] ?? words.zh,
      [pos, set] = React.useState(2);
    return h(
      'section',
      { className: 'loom-pad-page' },
      h('strong', null, t.duckStatus),
      h('p', null, t.duckHint),
      h(
        'p',
        { className: 'loom-pad-preview', 'aria-live': 'polite' },
        h('span', { 'aria-hidden': true }, ['←', '↖', '↑', '↗', '→'][pos] + '   '),
        t.head + ': ' + t.dirs[pos],
      ),
      h(
        'div',
        { className: 'loom-pad-choices' },
        ...[0, 2, 4, 1, 3].map((i) =>
          h(
            'button',
            { type: 'button', key: i, 'aria-pressed': i === pos, onClick: () => set(i) },
            t.dirs[i],
          ),
        ),
      ),
      h('button', { type: 'button', onClick: exit }, t.exit),
    );
  }
  function Parents({ lang, go }) {
    const t = words[lang] ?? words.zh;
    return h(
      'section',
      { className: 'loom-pad-page' },
      h('p', null, t.parent),
      h('p', null, t.parentPrivacy),
      h('strong', null, t.storage),
      ...['libraryLink', 'singleLink', 'photos'].map((k) =>
        h('button', { type: 'button', key: k, onClick: () => go(k) }, t[k]),
      ),
    );
  }
  return { LinkPage, Duck, Parents };
}
