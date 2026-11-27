(() => {
  // card-library.js
  var PAGE = 12;
  var MAX = 128;
  var MAX_BYTES = 64 * 1024;
  var examples = [
    ["01-\u6211\u7684\u8BBE\u8BA1.html", "\u6211\u60F3\u505A\u7684\u673A\u68B0\u81C2\n\u5148\u753B\u51FA\u5B83\u60F3\u6293\u8D77\u7684\u4E1C\u897F\uFF0C\u518D\u51B3\u5B9A\u5939\u722A\u5E94\u8BE5\u6709\u591A\u5927\u3002"],
    ["02-\u4ECA\u5929\u7684\u53D1\u73B0.html", "\u4ECA\u5929\u7684\u53D1\u73B0\n\u628A\u7B2C\u4E00\u6B21\u548C\u7B2C\u4E8C\u6B21\u8BD5\u9A8C\u7684\u7ED3\u679C\u5E76\u6392\u8BB0\u4E0B\u6765\uFF0C\u770B\u54EA\u4E00\u6B65\u53D8\u4E86\u3002"]
  ].map(([name, text]) => ({ name, text }));
  var enc = new TextEncoder();
  function compare(a, b) {
    const x = enc.encode(a.name), y = enc.encode(b.name);
    for (let i = 0; i < Math.min(x.length, y.length); i++) if (x[i] !== y[i]) return x[i] - y[i];
    return x.length - y.length;
  }
  function indexCards(selection) {
    const files = Array.from(selection);
    if (files.length > MAX) throw Error("count");
    const names = /* @__PURE__ */ new Set();
    return files.map((file) => {
      const name = file.name;
      if (typeof name !== "string" || !/^.+\.html$/iu.test(name) || /[\\/:\x00-\x1f\x7f]/u.test(name) || enc.encode(name).length > 255 || names.has(name))
        throw Error("name");
      names.add(name);
      return { name, file };
    }).sort(compare);
  }
  function cardText(html) {
    const body = html.match(/<body\b[^>]*>([\s\S]*?)(?:<\/body\s*>|$)/i)?.[1] ?? html;
    const entities = { amp: "&", lt: "<", gt: ">", quot: '"', apos: "'", nbsp: " " };
    return body.replace(/<!--[^]*?-->/g, "").replace(/<(head|script|style)\b[^>]*>[\s\S]*?<\/\1\s*>/gi, "").replace(/<\/?(?:p|h[1-6]|li|div|br|tr)\b[^>]*>/gi, "\n").replace(/<[^>]+>/g, "").replace(/&(amp|lt|gt|quot|apos|nbsp|#x[0-9a-f]+|#\d+);/gi, (s, n) => {
      if (n[0] !== "#") return entities[n.toLowerCase()] ?? s;
      const v = Number(n[1].toLowerCase() === "x" ? "0x" + n.slice(2) : n.slice(1));
      return v > 0 && v <= 1114111 && !(v >= 55296 && v <= 57343) ? String.fromCodePoint(v) : "\uFFFD";
    }).replace(/[^\S\n]+/g, " ").replace(/\n\s*\n/g, "\n").trim();
  }
  async function openCard(card) {
    if (!card.file) return card.text;
    if (card.file.size <= 0 || card.file.size > MAX_BYTES) throw Error("size");
    return cardText(new TextDecoder("utf-8", { fatal: true }).decode(await card.file.arrayBuffer()));
  }
  var copy = {
    zh: [
      "\u53EA\u8BFB\u5361\u7247\u5E93",
      "\u793A\u4F8B\u9879\u76EE \xB7 robot-arm-01",
      "\u9009\u62E9\u5F53\u524D\u9879\u76EE cards \u76EE\u5F55\u91CC\u7684 HTML \u5361\u7247",
      "\u53EA\u5728\u672C\u9875\u8BFB\u53D6\u9009\u4E2D\u7684\u6587\u4EF6\uFF0C\u4E0D\u4E0A\u4F20\u3001\u4E0D\u8FD0\u884C HTML\u3002\u6BCF\u9875 12 \u5F20\uFF0C\u6700\u591A 128 \u5F20\u3002",
      "\u5DF2\u9009\u5361\u7247",
      "\u4E0A\u4E00\u9875",
      "\u4E0B\u4E00\u9875",
      "\u8FD4\u56DE\u5217\u8868",
      "\u65E0\u6CD5\u6253\u5F00\uFF1A\u8BF7\u9009\u62E9\u975E\u7A7A\u300164 KiB \u4EE5\u5185\u7684 UTF-8 \u5361\u7247\u3002",
      "\u5355\u6B21\u6700\u591A 128 \u5F20\u3002\u539F\u5217\u8868\u672A\u66F4\u6539\u3002",
      "\u8BF7\u9009\u62E9\u6587\u4EF6\u540D\u4E0D\u540C\u4E14\u6709\u6548\u7684 .html \u5361\u7247\u3002\u539F\u5217\u8868\u672A\u66F4\u6539\u3002",
      "\u5361\u7247\u6CA1\u6709\u53EF\u663E\u793A\u7684\u6587\u5B57\u3002",
      "\u8BFB\u53D6\u4E2D\u2026",
      "\u91CD\u65B0\u770B\u793A\u4F8B",
      "\u9875"
    ],
    en: [
      "Read-only card library",
      "Sample project \xB7 robot-arm-01",
      "Select HTML cards from the current project\u2019s cards folder",
      "Only selected files are read locally as text. Nothing is uploaded or executed. 12 per page, up to 128 cards.",
      "Selected cards",
      "Previous",
      "Next",
      "Back to list",
      "Cannot open: select a non-empty UTF-8 card up to 64 KiB.",
      "Select at most 128 cards. The old list is unchanged.",
      "Select valid .html cards with distinct names. The old list is unchanged.",
      "No displayable text.",
      "Reading\u2026",
      "Show samples",
      "Page"
    ]
  };
  function createCardLibrary(React) {
    const h = React.createElement;
    return function CardLibrary({ lang }) {
      const t = copy[lang] ?? copy.zh, [cards, set] = React.useState(examples), [page, turn] = React.useState(0), [detail, show] = React.useState(null), [error, report] = React.useState("");
      const revision = React.useRef(0);
      React.useEffect(
        () => () => {
          revision.current++;
        },
        []
      );
      const choose = (items) => {
        revision.current++;
        set(items);
        turn(0);
        show(null);
        report("");
      };
      const button = (text, fn, disabled = false) => h("button", { type: "button", onClick: fn, disabled }, text);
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
          "section",
          null,
          h("h3", null, detail.name.slice(0, -5)),
          h(
            "div",
            { className: "loom-pad-card", tabIndex: 0 },
            detail.pending ? t[12] : detail.failed ? t[8] : detail.text || t[11]
          ),
          button(t[7], () => {
            revision.current++;
            show(null);
          })
        );
      const pages = Math.max(1, Math.ceil(cards.length / PAGE));
      return h(
        "section",
        null,
        h("h3", null, t[0]),
        h("p", null, cards === examples ? t[1] : `${t[4]} \xB7 ${cards.length}`),
        h("p", null, t[3]),
        h(
          "label",
          null,
          t[2],
          h("input", {
            type: "file",
            accept: ".html",
            multiple: true,
            onChange: (e) => {
              const el = e.currentTarget;
              try {
                if (el.files.length) choose(indexCards(el.files));
              } catch (err) {
                report(err.message === "count" ? t[9] : t[10]);
              }
              el.value = "";
            }
          })
        ),
        h("p", { role: "status" }, error),
        h(
          "ul",
          null,
          ...cards.slice(page * PAGE, (page + 1) * PAGE).map(
            (card) => h(
              "li",
              { key: card.name },
              button(card.name.slice(0, -5), () => read(card))
            )
          )
        ),
        h("p", null, `${t[14]} ${page + 1} / ${pages}`),
        pages > 1 && button(t[5], () => turn(page - 1), !page),
        pages > 1 && button(t[6], () => turn(page + 1), page + 1 >= pages),
        cards !== examples && button(t[13], () => choose(examples))
      );
    };
  }

  // pad-pages.js
  var routes = {
    libraryLink: /^\/l\/[0-9a-f]{32}\/$/,
    singleLink: /^\/s\/[0-9a-f]{32}\/card$/,
    photos: /^\/u\/[0-9a-f]{32}\/$/
  };
  function checkedPadURL(raw, kind) {
    if (typeof raw !== "string" || raw.length > 160 || !Object.hasOwn(routes, kind)) return null;
    const match = /^http:\/\/(\d{1,3}\.\d{1,3}\.\d{1,3}\.\d{1,3}):8088(\/[^\s?#]+)$/.exec(raw.trim());
    if (!match || !routes[kind].test(match[2])) return null;
    const bytes = match[1].split(".").map(Number);
    if (bytes.join(".") !== match[1] || bytes.some((b) => b > 255)) return null;
    if (!(bytes[0] === 10 || bytes[0] === 172 && bytes[1] >= 16 && bytes[1] <= 31 || bytes[0] === 192 && bytes[1] === 168))
      return null;
    return `http://${match[1]}:8088${match[2]}`;
  }
  var words = {
    zh: {
      onPad: "\u5728\u666E\u901A\u7248\u5B9E\u4F53 Pad\uFF1A\u8BBE\u7F6E \u2192 \u5B58\u50A8 \u2192 ",
      libraryLink: "\u5206\u4EAB\u672C\u9879\u76EE\u5361\u7247\u5217\u8868",
      singleLink: "\u5206\u4EAB\u5F53\u524D\u9879\u76EE\u5361",
      photos: "\u4ECE\u624B\u673A\u52A0\u7167\u7247",
      instructions: "\u6D4F\u89C8\u7AEF\uFF1A\u8FDE\u63A5\u5141\u8BB8\u4E92\u8BBF\u7684\u540C\u4E00 Wi-Fi\uFF0C\u626B\u7801\uFF0C\u6216\u5728\u8FD9\u91CC\u7C98\u8D34 Pad \u663E\u793A\u7684\u5B8C\u6574\u94FE\u63A5\u3002\u9ED8\u8BA4\u4E94\u5206\u949F\u6709\u6548\uFF1B\u505C\u6B62\u5171\u4EAB\u8BF7\u56DE\u5B9E\u4F53 Pad\u3002\u8BF7\u52FF\u628A\u542B\u51ED\u636E\u7684\u5730\u5740\u53D1\u5230\u4F1A\u8BDD\u3002",
      libraryDetail: "\u6838\u5BF9\u9879\u76EE\u540E\uFF0C\u70B9\u300C\u751F\u6210\u53EA\u8BFB\u4E8C\u7EF4\u7801\u300D\u3002\u6D4F\u89C8\u5668\u53EF\u9009\u5361\u548C\u7FFB\u9875\uFF0C\u4E0D\u80FD\u4E0A\u4F20\u7167\u7247\u3002",
      singleDetail: "\u6D4F\u89C8\u5668\u53EA\u80FD\u67E5\u770B\u5DF2\u5206\u4EAB\u7684\u5F53\u524D\u5361\u9759\u6001\u5FEB\u7167\uFF0C\u4E0D\u662F\u5F52\u6863\u5217\u8868\u3002",
      photoDetail: "\u6838\u5BF9\u9879\u76EE\u540E\uFF0C\u70B9\u300C\u5F00\u59CB\u63A5\u6536\u7167\u7247\u300D\u3002\u6D4F\u89C8\u5668\u6253\u5F00\u4E0A\u4F20\u9875\u9762\u540E\u9009\u56FE\u3001\u9884\u89C8\u3001\u786E\u8BA4\uFF1B\u4E00\u6B21\u6700\u591A 8 \u5F20 JPEG\uFF0C\u6BCF\u5F20\u4E0D\u8D85\u8FC7 1 MiB\u3002\u4E0D\u8FDB\u5165 DSH \u4F1A\u8BDD\u3002",
      url: "Pad \u5C4F\u5E55\u4E0A\u7684\u5B8C\u6574\u94FE\u63A5\uFF08\u4EC5\u4FDD\u7559\u5728\u6B64\u9875\uFF09",
      open: "\u5728\u65B0\u6807\u7B7E\u6253\u5F00 Pad \u9875\u9762",
      invalid: "\u8BF7\u8F93\u5165\u672C\u6A21\u5F0F\u7684\u666E\u901A\u7248\u56FA\u4EF6\u94FE\u63A5\uFF08\u79C1\u7F51 IPv4\uFF0C\u7AEF\u53E3 8088\uFF09\u3002",
      host: "\u5C06\u6253\u5F00\u7684\u8BBE\u5907\uFF1A",
      duckStatus: "\u79BB\u7EBF\u624B\u67C4\u7EC3\u4E60 \xB7 \u672A\u8FDE\u63A5\u5C0F\u9E2D",
      duckHint: "\u9009\u4E00\u4E2A\u65B9\u5411\uFF0C\u770B\u7EB8\u9762\u9E2D\u5934\u5982\u4F55\u8F6C\u52A8\u3002\u53EA\u7EC3\u4E60\u5934\u90E8\u4E94\u6863\uFF1B\u4E0D\u4F1A\u8FDE\u63A5\u84DD\u7259\u3001\u8054\u7F51\u6216\u53D1\u9001\u52A8\u4F5C\u3002",
      head: "\u7EB8\u9762\u9E2D\u7684\u9888\u4F4D",
      dirs: ["\u5411\u5DE6\u770B", "\u7A0D\u5411\u5DE6", "\u56DE\u6B63", "\u7A0D\u5411\u53F3", "\u5411\u53F3\u770B"],
      exit: "\u9000\u51FA\u7EC3\u4E60",
      parent: "\u6B64 Web \u7EC8\u7AEF\u4F7F\u7528\u6D4F\u89C8\u5668\u73B0\u6709\u7F51\u7EDC\u4E0E\u5F53\u524D DSH \u4F1A\u8BDD\u3002\u4E0D\u91C7\u96C6 Wi-Fi \u5BC6\u7801\uFF0C\u4E5F\u6CA1\u6709\u7ED1\u5B9A\u513F\u7AE5\u6216\u5B9E\u4F53\u8BBE\u5907\u3002\u914D\u7F51\u548C\u8BBE\u5907\u7ED1\u5B9A\u9700\u7531\u5BB6\u957F\u5728\u53D7\u652F\u6301\u7684\u5B9E\u4F53 Pad \u5B8C\u6210\u3002",
      storage: "\u666E\u901A\u7248\u8BBE\u7F6E \u2192 \u5B58\u50A8",
      parentPrivacy: "\u7ED9\u5B69\u5B50\u5355\u5F00\u9879\u76EE\u4F1A\u8BDD\u3002\u5173\u95ED\u7A97\u53E3\u4E0D\u662F\u9501\u5C4F\uFF1B\u540C\u684C\u5361\u4E0D\u4EE3\u8868\u8EAB\u4EFD\u8BA4\u8BC1\u3002"
    },
    en: {
      onPad: "On the standard physical Pad: Settings \u2192 Storage \u2192 ",
      libraryLink: "Share this project\u2019s card list",
      singleLink: "Share current project card",
      photos: "Add photos from phone",
      instructions: "Browser side: join the same Wi-Fi with peer access. Scan the code, or paste the complete link from the Pad. Default expiry is five minutes. Stop sharing on the physical Pad. Do not post these credential-bearing links in chat.",
      libraryDetail: "Check the project and generate a read-only QR code. Browse the list and turn pages; photo uploads are not permitted.",
      singleDetail: "View one read-only snapshot of the current card, not an archive.",
      photoDetail: "Check the project, then start receiving. Choose, preview and confirm a photo on the Pad\u2019s upload page; up to 8 JPEGs at 1 MiB each. Nothing is sent to DSH.",
      url: "Complete link from the Pad (only held on this page)",
      open: "Open Pad page in a new tab",
      invalid: "Enter a standard firmware link for this mode (private IPv4, port 8088).",
      host: "Device to open: ",
      duckStatus: "Offline controller practice \xB7 No duck connected",
      duckHint: "Pick a direction to turn the paper duck\u2019s head. These five neck positions are practice only: no Bluetooth, network or commands.",
      head: "Paper duck neck position",
      dirs: ["Look left", "Slightly left", "Center", "Slightly right", "Look right"],
      exit: "Leave practice",
      parent: "This Web Pad uses the current browser network and DSH session. It does not collect Wi-Fi passwords or bind children or devices. Use a supported physical Pad for parent-controlled Wi-Fi and pairing.",
      storage: "Standard Pad settings \u2192 Storage",
      parentPrivacy: "Use a dedicated project session. Closing the popup is not a screen lock; teamwork cards do not verify identities."
    }
  };
  function createPadPages(React) {
    const h = React.createElement;
    function LinkPage({ lang, kind }) {
      const t = words[lang] ?? words.zh, id = React.useId(), [raw, setRaw] = React.useState("");
      const url = checkedPadURL(raw, kind);
      return h(
        "section",
        { className: "loom-pad-page" },
        h("strong", null, t.onPad + t[kind]),
        h(
          "p",
          null,
          t[{ libraryLink: "libraryDetail", singleLink: "singleDetail", photos: "photoDetail" }[kind]]
        ),
        h("p", null, t.instructions),
        h("label", { htmlFor: id }, t.url),
        h("input", {
          id,
          type: "password",
          inputMode: "url",
          autoComplete: "off",
          spellCheck: false,
          value: raw,
          maxLength: 160,
          onChange: (e) => setRaw(e.target.value)
        }),
        h("p", { role: "status" }, url ? t.host + new URL(url).host : raw ? t.invalid : ""),
        h(
          "button",
          {
            type: "button",
            disabled: !url,
            onClick: () => {
              if (url) window.open(url, "_blank", "noopener,noreferrer");
            }
          },
          t.open
        )
      );
    }
    function Duck({ lang, exit }) {
      const t = words[lang] ?? words.zh, [pos, set] = React.useState(2);
      return h(
        "section",
        { className: "loom-pad-page" },
        h("strong", null, t.duckStatus),
        h("p", null, t.duckHint),
        h(
          "p",
          { className: "loom-pad-preview", "aria-live": "polite" },
          h("span", { "aria-hidden": true }, ["\u2190", "\u2196", "\u2191", "\u2197", "\u2192"][pos] + "   "),
          t.head + ": " + t.dirs[pos]
        ),
        h(
          "div",
          { className: "loom-pad-choices" },
          ...[0, 2, 4, 1, 3].map(
            (i) => h(
              "button",
              { type: "button", key: i, "aria-pressed": i === pos, onClick: () => set(i) },
              t.dirs[i]
            )
          )
        ),
        h("button", { type: "button", onClick: exit }, t.exit)
      );
    }
    function Parents({ lang, go }) {
      const t = words[lang] ?? words.zh;
      return h(
        "section",
        { className: "loom-pad-page" },
        h("p", null, t.parent),
        h("p", null, t.parentPrivacy),
        h("strong", null, t.storage),
        ...["libraryLink", "singleLink", "photos"].map(
          (k) => h("button", { type: "button", key: k, onClick: () => go(k) }, t[k])
        )
      );
    }
    return { LinkPage, Duck, Parents };
  }

  // team.factory.js
  var copy2 = {
    zh: {
      title: "\u540C\u684C\u4E92\u52A9",
      points: "\u672C\u6B21\u5C0F\u961F\u79EF\u5206",
      scope: "\u4E24\u4EBA\u9762\u5BF9\u9762\uFF0C\u5171\u770B\u8FD9\u4E00\u5F20\u5361\u3002\u4E0D\u8054\u7F51\u3001\u4E0D\u9A8C\u8BC1\u8EAB\u4EFD\u3002\u56DE\u5230\u672C\u4F1A\u8BDD\u53EF\u4EE5\u63A5\u7740\u505A\uFF1B\u5173\u6389\u6D4F\u89C8\u5668\u6807\u7B7E\u9875\u6216\u5237\u65B0\u4F1A\u6E05\u96F6\u3002",
      privacy: "\u53EA\u5C55\u793A\u9009\u4E2D\u7684\u6A21\u677F\uFF0C\u4E0D\u5E26\u540D\u5B57\u3001\u9879\u76EE\u6216\u804A\u5929\u8BB0\u5F55\u3002\u8BF7\u81EA\u5DF1\u4FDD\u7BA1\u8BBE\u5907\uFF0C\u7ED9\u961F\u53CB\u770B\u8FD9\u5F20\u5361\u5373\u53EF\uFF1B\u8FD9\u4E0D\u662F\u9501\u5C4F\u6A21\u5F0F\u3002",
      missing: "\u8BF7\u5148\u6253\u5F00\u81EA\u5DF1\u7684\u4F1A\u8BDD\u3002",
      choose: "\u9009\u4E00\u5F20\u4F60\u613F\u610F\u7ED9\u540C\u684C\u770B\u7684\u5361",
      publish: "\u53D1\u5E03\u5230\u540C\u684C\u5361\u9762",
      offered: "\u8BF7\u628A\u8FD9\u5F20\u5361\u5C55\u793A\u7ED9\u8EAB\u8FB9\u613F\u610F\u5E2E\u5FD9\u7684\u961F\u53CB\u3002",
      claim: "\u961F\u53CB\uFF1A\u6211\u613F\u610F\u9886\u53D6",
      claimed: "\u4E00\u8D77\u5230\u4F5C\u54C1\u65C1\u8BD5\u4E00\u8BD5\u3002\u4E0D\u5FC5\u4FEE\u597D\u4F5C\u54C1\uFF0C\u5B9E\u9645\u5408\u4F5C\u8FC7\u5C31\u53EF\u4EE5\u786E\u8BA4\u3002",
      helped: "\u961F\u53CB\uFF1A\u6211\u4EEC\u4E00\u8D77\u8BD5\u8FC7\u4E86",
      returned: "\u8BF7\u56DE\u5230\u53D1\u8D77\u4EBA\uFF0C\u7531\u53D1\u8D77\u4EBA\u786E\u8BA4\u672C\u6B21\u5408\u4F5C\u3002",
      confirm: "\u53D1\u8D77\u4EBA\uFF1A\u786E\u8BA4\u5408\u4F5C\uFF0C\u7ED9\u5C0F\u961F\u52A0 1 \u5206",
      done: "\u53CC\u65B9\u5DF2\u7ECF\u786E\u8BA4\uFF0C\u5C0F\u961F\u83B7\u5F97 1 \u5206\u3002",
      again: "\u518D\u9009\u4E00\u5F20\u5361",
      cancel: "\u64A4\u56DE\u8FD9\u5F20\u5361\uFF0C\u4E0D\u8BA1\u5206",
      observe: "\u8BF7\u5E2E\u6211\u89C2\u5BDF\u53D1\u751F\u4E86\u4EC0\u4E48",
      compare: "\u8BF7\u548C\u6211\u6BD4\u8F83\u4E24\u79CD\u505A\u6CD5",
      show: "\u8BF7\u770B\u6211\u6F14\u793A\u4E00\u6B21"
    },
    en: {
      title: "Tabletop teamwork",
      points: "Team points this visit",
      scope: "Meet face to face and look at this card together. No network sharing or identity check. Return to this session to continue; refreshing or closing this browser tab clears the activity.",
      privacy: "Only the chosen template is shown, never names, projects or chats. Keep control of your device and show the card to your partner. This is not a lock screen.",
      missing: "Open your own session first.",
      choose: "Choose a card to show your partner",
      publish: "Publish to the tabletop card",
      offered: "Show the card to someone at your table who wants to help.",
      claim: "Partner: I\u2019ll take this card",
      claimed: "Try it together with the creation. You can confirm the collaboration even if the problem is not fixed.",
      helped: "Partner: we tried it together",
      returned: "Return to the person who asked for help for their confirmation.",
      confirm: "Requester: confirm and add one team point",
      done: "Both people confirmed. Your team earned one point.",
      again: "Choose another card",
      cancel: "Withdraw the card without scoring",
      observe: "Help me observe what happens",
      compare: "Compare two ways with me",
      show: "Watch me demonstrate it once"
    }
  };
  var templates = Object.freeze(["observe", "compare", "show"]);
  var newTeamRound = () => ({ stage: "choose", template: null, points: 0, revision: 0 });
  function advanceTeam(state, event) {
    if (!event || event.revision !== state.revision) return state;
    let stage = state.stage, template = state.template, points = state.points;
    switch (event.type) {
      case "select":
        if (stage !== "choose" || !templates.includes(event.template) || template === event.template) return state;
        template = event.template;
        break;
      case "publish":
        if (stage !== "choose" || !templates.includes(template)) return state;
        stage = "offered";
        break;
      case "claim":
        if (stage !== "offered") return state;
        stage = "claimed";
        break;
      case "partnerConfirm":
        if (stage !== "claimed") return state;
        stage = "returned";
        break;
      case "ownerConfirm":
        if (stage !== "returned") return state;
        stage = "done";
        points++;
        break;
      case "withdraw":
        if (!["offered", "claimed", "returned"].includes(stage)) return state;
        stage = "choose";
        template = null;
        break;
      case "another":
        if (stage !== "done") return state;
        stage = "choose";
        template = null;
        break;
      default:
        return state;
    }
    return { stage, template, points, revision: state.revision + 1 };
  }
  function createTableRounds() {
    const bySession = /* @__PURE__ */ new Map();
    return function forSession(id) {
      if (typeof id !== "string" || !id.trim()) throw new TypeError("Expected a mounted session");
      if (bySession.has(id)) return bySession.get(id);
      let current = Object.freeze(newTeamRound());
      const listeners = /* @__PURE__ */ new Set();
      const store = Object.freeze({
        snapshot: () => current,
        subscribe(fn) {
          listeners.add(fn);
          return () => listeners.delete(fn);
        },
        dispatch(event) {
          const next = advanceTeam(current, event);
          if (next === current) return;
          current = Object.freeze(next);
          for (const fn of listeners) fn();
        }
      });
      bySession.set(id, store);
      return store;
    };
  }
  function createTeamPage(React) {
    const h = React.createElement;
    const rounds = createTableRounds();
    function Round({ lang, store }) {
      const t = copy2[lang === "en" ? "en" : "zh"];
      const s = React.useSyncExternalStore(store.subscribe, store.snapshot, store.snapshot);
      const { dispatch } = store;
      const act = (type, template) => () => dispatch({ type, template, revision: s.revision });
      const button = (label, fn, props = {}) => h("button", { type: "button", onClick: fn, ...props }, label);
      const stage = s.stage;
      return h(
        "section",
        { className: "loom-pad-team", "aria-label": t.title },
        h("h3", null, t.title),
        h("p", null, t.scope),
        h("p", null, t.privacy),
        h("p", null, h("strong", null, t.points + ": " + s.points)),
        stage === "choose" ? h("fieldset", null, h("legend", null, t.choose), ...templates.map((id) => button(t[id], act("select", id), { key: id, "aria-pressed": s.template === id }))) : null,
        s.template ? h("blockquote", null, t[s.template]) : null,
        h("p", { role: "status" }, stage === "choose" ? "" : t[stage]),
        stage === "choose" ? button(t.publish, act("publish"), { disabled: !s.template }) : stage === "offered" ? button(t.claim, act("claim")) : stage === "claimed" ? button(t.helped, act("partnerConfirm")) : stage === "returned" ? button(t.confirm, act("ownerConfirm")) : button(t.again, act("another")),
        ["offered", "claimed", "returned"].includes(stage) ? button(t.cancel, act("withdraw")) : null
      );
    }
    return function TeamPage({ sessionId, lang }) {
      if (typeof sessionId !== "string" || !sessionId.trim()) return h("p", null, copy2[lang === "en" ? "en" : "zh"].missing);
      return h(Round, { key: sessionId, lang, store: rounds(sessionId) });
    };
  }

  // project-notes.js
  var PREFIX = "loom-g-teacher-pad:notes:1:";
  var empty = () => ({ project: "", note: "" });
  function notebook(store, id) {
    if (typeof id !== "string" || !id) throw new Error("Missing session");
    const key = PREFIX + encodeURIComponent(id);
    function checked(value) {
      if (!value || typeof value.project !== "string" || value.project.length > 80 || typeof value.note !== "string" || value.note.length > 1200)
        throw new Error("Invalid note");
      return { project: value.project, note: value.note };
    }
    return {
      read() {
        const raw = store.getItem(key);
        return raw === null ? empty() : checked(JSON.parse(raw));
      },
      save(value) {
        store.setItem(key, JSON.stringify(checked(value)));
      },
      clear() {
        store.removeItem(key);
      }
    };
  }
  var copy3 = {
    zh: [
      "\u6211\u7684\u9879\u76EE\u7B14\u8BB0",
      "\u9879\u76EE\u540D\u79F0",
      "\u6211\u8BD5\u4E86\u4EC0\u4E48\uFF1F\u4E0B\u6B21\u60F3\u8BD5\u4EC0\u4E48\uFF1F",
      "\u53EA\u5728\u70B9\u4FDD\u5B58\u65F6\u8BB0\u5230\u8FD9\u4E2A\u6D4F\u89C8\u5668\uFF0C\u4E0D\u53D1\u7ED9 G \u8001\u5E08\u6216\u961F\u53CB\u3002\u5171\u7528\u6D4F\u89C8\u5668\u7684\u4EBA\u53EF\u80FD\u770B\u5230\u3002",
      "\u4FDD\u5B58\u7B14\u8BB0",
      "\u5220\u9664\u8FD9\u4EFD\u7B14\u8BB0",
      "\u5DF2\u4FDD\u5B58\u3002",
      "\u5DF2\u5220\u9664\u3002",
      "\u65E0\u6CD5\u8BFB\u53D6\u6216\u4FDD\u5B58\uFF0C\u8BF7\u5148\u590D\u5236\u9700\u8981\u4FDD\u7559\u7684\u5185\u5BB9\u3002",
      "\u786E\u5B9A\u5220\u9664\u8FD9\u6B21\u4F1A\u8BDD\u5728\u672C\u673A\u7684\u7B14\u8BB0\uFF1F",
      "\u786E\u5B9A\u5220\u9664",
      "\u53D6\u6D88"
    ],
    en: [
      "My project notes",
      "Project name",
      "What did I try? What will I try next?",
      "Saved only on this browser when you choose Save. Not sent to G Teacher or a teammate. People sharing the browser may see it.",
      "Save notes",
      "Delete these notes",
      "Saved.",
      "Deleted.",
      "Storage unavailable. Copy anything you want to keep.",
      "Delete this session\u2019s notes on this browser?",
      "Delete",
      "Cancel"
    ]
  };
  function createProjectNotes(React) {
    const h = React.createElement;
    function Form({ sessionId, lang }) {
      const t = copy3[lang] || copy3.zh;
      const [initial] = React.useState(() => {
        try {
          return { value: notebook(window.localStorage, sessionId).read() };
        } catch {
          return { value: empty(), error: true };
        }
      });
      const [data, set] = React.useState(initial.value);
      const [status, report] = React.useState(initial.error ? 8 : null);
      const [confirm, ask] = React.useState(false);
      const id = React.useId();
      const change = (key) => (e) => {
        set({ ...data, [key]: e.target.value });
        report(null);
        ask(false);
      };
      const act = (remove) => {
        try {
          const book = notebook(window.localStorage, sessionId);
          if (remove) {
            book.clear();
            set(empty());
          } else {
            book.save(data);
          }
          report(remove ? 7 : 6);
        } catch {
          report(8);
        }
        ask(false);
      };
      return h(
        "details",
        null,
        h("summary", null, t[0]),
        h("p", null, t[3]),
        h("label", { htmlFor: id + "-project" }, t[1]),
        h("input", {
          id: id + "-project",
          maxLength: 80,
          value: data.project,
          onChange: change("project")
        }),
        h("label", { htmlFor: id + "-note" }, t[2]),
        h("textarea", {
          id: id + "-note",
          maxLength: 1200,
          rows: 3,
          value: data.note,
          onChange: change("note")
        }),
        h(
          "div",
          null,
          h("button", { type: "button", onClick: () => act(false) }, t[4]),
          " ",
          h("button", { type: "button", onClick: () => ask(true) }, t[5])
        ),
        confirm ? h(
          "div",
          null,
          h("p", null, t[9]),
          h("button", { type: "button", onClick: () => act(true) }, t[10]),
          " ",
          h("button", { type: "button", onClick: () => ask(false) }, t[11])
        ) : null,
        h("p", { role: "status" }, status === null ? "" : t[status])
      );
    }
    return (props) => h(Form, { ...props, key: props.sessionId });
  }

  // client.js
  var namespace = "loom-g-teacher-eink";
  var slot = "conversation.composer.dock";
  var dictionaries = {
    zh: {
      lang: "zh",
      scope: "\u4F7F\u7528\u5F53\u524D DSH \u4F1A\u8BDD\u53CA\u5176\u6743\u9650\uFF1B\u7ED9\u5B69\u5B50\u4F7F\u7528\u524D\uFF0C\u8BF7\u6253\u5F00\u4E13\u7528\u9879\u76EE\u4F1A\u8BDD\u3002",
      title: "G \u8001\u5E08 \xB7 \u58A8\u6C34\u5C4F\u7EC8\u7AEF",
      brand: "\u7EC7\u754C\u5B9E\u9A8C\u5BA4 / \u4E2A\u4EBA Pad",
      home: "G \u8001\u5E08",
      menu: "\u83DC\u5355",
      projects: "\u6211\u7684\u9879\u76EE",
      projectsHint: "\u63A5\u7740\u505A\u3001\u9879\u76EE\u5361\u3001\u5206\u4EAB\u548C\u6536\u7167\u7247",
      duck: "\u73A9\u5C0F\u9E2D",
      duckHint: "\u4E94\u6863\u5934\u90E8\u624B\u67C4 \xB7 \u79BB\u7EBF\u7EC3\u4E60",
      parents: "\u5BB6\u957F\u8BBE\u7F6E",
      parentsHint: "\u914D\u7F51\u3001\u8BBE\u5907\u7ED1\u5B9A\u4E0E\u666E\u901A\u7248\u5B58\u50A8\u8BF4\u660E",
      cards: "\u9879\u76EE\u5361",
      cardsHint: "\u53EA\u8BFB\u6D4F\u89C8\u672C\u9879\u76EE\u5361\u7247\u5E93",
      photos: "\u4ECE\u624B\u673A\u52A0\u7167\u7247",
      photosHint: "\u6253\u5F00\u5B9E\u4F53 Pad \u7684\u63A5\u6536\u9875\u9762",
      share: "\u5206\u4EAB\u5361\u7247",
      shareHint: "\u6253\u5F00\u5B9E\u4F53 Pad \u5206\u4EAB\u7684\u5217\u8868\u6216\u5355\u5F20\u5361",
      libraryLink: "\u5206\u4EAB\u672C\u9879\u76EE\u5361\u7247\u5217\u8868",
      libraryLinkHint: "\u540C\u4E00 Wi-Fi \xB7 \u53EA\u8BFB\u5F52\u6863",
      singleLink: "\u5206\u4EAB\u5F53\u524D\u9879\u76EE\u5361",
      singleLinkHint: "\u540C\u4E00 Wi-Fi \xB7 \u53EA\u8BFB\u5FEB\u7167",
      prev: "\u8FD4\u56DE\u4E0A\u4E00\u7EA7",
      keyboard: "\u952E\u5165\u6216\u4FEE\u6539\u95EE\u9898",
      reviewVoice: "\u6838\u5BF9\u8F6C\u5199",
      againVoice: "\u91CD\u8BF4",
      cancelVoice: "\u53D6\u6D88\u672C\u6B21\u8BED\u97F3",
      alternatives: "\u5176\u4ED6\u8F93\u5165\u65B9\u5F0F",
      welcome: "\u4ECA\u5929\u60F3\u600E\u4E48\u7EE7\u7EED\uFF1F",
      next: "\u63A5\u7740\u505A",
      nextHint: "\u770B\u4E0A\u4E00\u6761\u63D0\u793A\uFF0C\u8BB0\u4E0B\u65B0\u7684\u53D1\u73B0",
      help: "G \u8001\u5E08\uFF0C\u5E2E\u6211",
      helpHint: "\u628A\u95EE\u9898\u8BF4\u6E05\u695A\uFF0C\u518D\u8BF7\u8001\u5E08\u5E2E\u5FD9",
      team: "\u627E\u961F\u53CB",
      teamHint: "\u5F53\u9762\u53D1\u4E00\u5F20\u4E92\u52A9\u5361",
      close: "\u5173\u95ED\u7EC8\u7AEF",
      back: "\u8FD4\u56DE\u9996\u9875",
      reply: "\u6700\u8FD1\u5B8C\u6210\u7684\u56DE\u590D",
      waiting: "\u672C\u4F1A\u8BDD\u6B63\u5728\u5904\u7406\uFF0C\u8BF7\u7A0D\u7B49\u3002",
      loading: "\u6B63\u5728\u8BFB\u53D6\u672C\u4F1A\u8BDD\u2026",
      unavailable: "\u6682\u65F6\u65E0\u6CD5\u8BFB\u53D6\u672C\u4F1A\u8BDD\u7684\u56DE\u590D\u3002",
      partial: "\u5DF2\u52A0\u8F7D\u7684\u5BF9\u8BDD\u4E2D\u8FD8\u6CA1\u6709\u5B8C\u6574\u7684\u6587\u5B57\u56DE\u590D\u3002",
      empty: "\u8FD8\u6CA1\u6709\u63D0\u793A\u3002\u4F60\u53EF\u4EE5\u5148\u544A\u8BC9 G \u8001\u5E08\uFF0C\u4F60\u60F3\u505A\u4EC0\u4E48\u3002",
      question: "\u4F60\u60F3\u505A\u4EC0\u4E48\uFF0C\u6216\u54EA\u91CC\u5361\u4F4F\u4E86\uFF1F",
      type: "\u7528\u81EA\u5DF1\u7684\u8BDD\u5199\u4E0B\u6765\u2026",
      check: "\u6838\u5BF9\u6211\u7684\u95EE\u9898",
      review: "\u8FD9\u662F\u4F60\u60F3\u95EE\u7684\u5417\uFF1F",
      edit: "\u56DE\u53BB\u4FEE\u6539",
      confirm: "\u786E\u8BA4\u5E76\u53D1\u9001",
      hint: "\u786E\u8BA4\u540E\u7531\u5F53\u524D DSH \u4F1A\u8BDD\u63D0\u4EA4\u4E0B\u65B9\u5B8C\u6574\u6D88\u606F\u3002\u53D6\u6D88\u4E0D\u4F1A\u53D1\u9001\u3002",
      inserted: "\u5DF2\u8BF7\u6C42 DSH \u63D0\u4EA4\u3002\u8BF7\u5230\u300C\u63A5\u7740\u505A\u300D\u770B\u56DE\u590D\uFF1B\u82E5\u672A\u9001\u8FBE\uFF0C\u8BF7\u68C0\u67E5\u4F1A\u8BDD\u8F93\u5165\u6846\u3002",
      sendError: "\u672A\u80FD\u8BF7\u6C42\u63D0\u4EA4\u3002\u6587\u5B57\u53EF\u80FD\u4ECD\u5728\u4F1A\u8BDD\u8F93\u5165\u6846\u4E2D\uFF0C\u53EF\u4EE5\u5728\u90A3\u91CC\u4FEE\u6539\u6216\u91CD\u8BD5\u3002",
      prefix: "G \u8001\u5E08\uFF0C\u5E2E\u6211\uFF1A",
      occupied: "\u8F93\u5165\u6846\u91CC\u5DF2\u6709\u8349\u7A3F\u6216\u9644\u4EF6\uFF0C\u4E0D\u80FD\u8986\u76D6\u3002\u8BF7\u5148\u5904\u7406\u539F\u5185\u5BB9\u3002",
      busy: "\u4F1A\u8BDD\u8F93\u5165\u6846\u6B63\u5FD9\uFF0C\u8BF7\u7A0D\u540E\u518D\u8BD5\u3002",
      rejected: "\u672A\u80FD\u653E\u5165\u8F93\u5165\u6846\uFF0C\u95EE\u9898\u4ECD\u5728\u8FD9\u91CC\u3002\u8BF7\u518D\u8BD5\u4E00\u6B21\u3002",
      audio: "\u6309\u4F4F\u8BF4\u8BDD\uFF0C\u677E\u5F00\u7ED3\u675F",
      voice: "\u6309\u4E0B\u524D\u8BF7\u786E\u8BA4\uFF1A\u7531\u6D4F\u89C8\u5668\u5728\u672C\u673A\u8F6C\u5199\uFF0C\u63D2\u4EF6\u4E0D\u4FDD\u5B58\u5F55\u97F3\uFF0C\u4E0D\u53D1\u9001\u8BED\u97F3\u3002",
      tapTalk: "\u70B9\u6309\u5F00\u59CB\u8BF4\u8BDD",
      tapStop: "\u70B9\u6309\u7ED3\u675F\u8BF4\u8BDD",
      noVoice: "\u6B64\u6D4F\u89C8\u5668\u4E0D\u652F\u6301\u672C\u673A\u8BED\u97F3\u8F6C\u5199\uFF0C\u8BF7\u952E\u5165\u95EE\u9898\u3002",
      listening: "\u6B63\u5728\u542C\uFF0C\u677E\u5F00\u7ED3\u675F\u3002",
      processing: "\u6B63\u5728\u5B8C\u6210\u672C\u673A\u8F6C\u5199\u2026",
      voiceError: "\u672C\u673A\u8F6C\u5199\u4E0D\u53EF\u7528\u6216\u672A\u83B7\u6388\u6743\uFF0C\u8BF7\u952E\u5165\u6216\u91CD\u8BD5\u3002",
      silent: "\u6CA1\u6709\u542C\u6E05\uFF0C\u53EF\u4EE5\u91CD\u8BD5\u6216\u952E\u5165\u3002",
      added: "\u8F6C\u5199\u5DF2\u52A0\u5230\u95EE\u9898\u4E2D\uFF0C\u8BF7\u68C0\u67E5\u6587\u5B57\u3002",
      unsupported: "\u6B64\u6D4F\u89C8\u5668\u65E0\u6CD5\u6253\u5F00\u539F\u751F\u5BF9\u8BDD\u6846\uFF0C\u8BF7\u4F7F\u7528\u65B0\u7248\u6D4F\u89C8\u5668\u3002"
    },
    en: {
      lang: "en",
      scope: "Uses the current DSH session and its permissions. Open a dedicated project session before handing this to a child.",
      title: "G Teacher \xB7 E-ink terminal",
      brand: "LOOM AILAB / PERSONAL PAD",
      home: "G Teacher",
      menu: "Menu",
      projects: "My projects",
      projectsHint: "Continue, read cards, share or add photos",
      duck: "Play with the duck",
      duckHint: "Five neck positions \xB7 offline practice",
      parents: "Parent settings",
      parentsHint: "Network, binding and standard Pad storage",
      cards: "Project cards",
      cardsHint: "Browse a read-only project library",
      photos: "Add photos from phone",
      photosHint: "Open the physical Pad\u2019s receiving page",
      share: "Share cards",
      shareHint: "Open a shared library or single card",
      libraryLink: "Share this project\u2019s card list",
      libraryLinkHint: "Same Wi-Fi \xB7 read-only archive",
      singleLink: "Share current project card",
      singleLinkHint: "Same Wi-Fi \xB7 read-only snapshot",
      prev: "Back one level",
      keyboard: "Type or edit a question",
      reviewVoice: "Review transcript",
      againVoice: "Record again",
      cancelVoice: "Cancel this recording",
      alternatives: "Other input options",
      welcome: "What would you like to do?",
      next: "Keep building",
      nextHint: "Read a hint and note a discovery",
      help: "G Teacher, help me",
      helpHint: "Prepare and review your question",
      team: "Find a teammate",
      teamHint: "Use a face-to-face help card",
      close: "Close terminal",
      back: "Back to home",
      reply: "Latest completed reply",
      waiting: "This session is working. Please wait.",
      loading: "Loading this session\u2026",
      unavailable: "Could not read this session\u2019s replies.",
      partial: "No completed text reply in the loaded history.",
      empty: "No hints yet. Tell G Teacher what you want to make.",
      question: "What are you making, or where are you stuck?",
      type: "Write it in your own words\u2026",
      check: "Review my question",
      review: "Is this what you want to ask?",
      edit: "Edit my question",
      confirm: "Confirm and send",
      hint: "Confirm to submit the exact message below through this DSH session. Canceling sends nothing.",
      inserted: "Submission requested. Check Keep building for a reply, or check the composer if delivery failed.",
      sendError: "Could not request submission. Your text may still be in the composer to edit or retry.",
      prefix: "G Teacher, help me:",
      occupied: "The composer has a draft or attachment. Keep it or clear it first.",
      busy: "The composer is busy. Please try again later.",
      rejected: "Could not insert the text. Your question is still here; please try again.",
      audio: "Hold to speak; release to finish",
      voice: "Before pressing: your browser transcribes on this device. The plugin does not save or send audio.",
      tapTalk: "Tap to start speaking",
      tapStop: "Tap to finish speaking",
      noVoice: "On-device transcription is unavailable in this browser. Type your question instead.",
      listening: "Listening. Release to finish.",
      processing: "Finishing on-device transcription\u2026",
      voiceError: "Local transcription is unavailable or permission was denied. Type or retry.",
      silent: "No words detected. Try again or type.",
      added: "Transcription added. Please check the words.",
      unsupported: "This browser cannot open a native dialog. Use an updated browser."
    }
  };
  var css = `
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
  function latestCompletedReply(chat) {
    for (let i = chat.order.length - 1; i >= 0; i--) {
      const row = chat.nodes.get(chat.order[i]);
      if (row?.kind !== "turn-tail") continue;
      const c = row.data.closing;
      if (c?.status !== "settled" || !c.finalNode?.messageId || c.finalNode.interrupted || c.blocks.some((b) => b.kind === "tool-call"))
        continue;
      const text = c.blocks.filter((b) => b.kind === "text").map((b) => b.text).join("").trim();
      if (text) return text;
    }
    return "";
  }
  function draftBlocker(input) {
    if (["adjudicating", "submitting", "sending"].includes(input.phase)) return "busy";
    return input.draft || input.attachmentIds.length || input.phase !== "plain" ? "occupied" : null;
  }
  function putQuestion(input, actions, text) {
    if (!text.trim()) return "rejected";
    const blocker = draftBlocker(input);
    if (blocker) return blocker;
    try {
      const span = actions.captureInsertion();
      if (span.draftRev !== input.draftRev || span.start !== 0 || span.end !== 0) return "rejected";
      return actions.insertText(text.trim(), span) ? "inserted" : "rejected";
    } catch {
      return "rejected";
    }
  }
  function localRecognizer(env) {
    const Ctor = env.SpeechRecognition ?? env.webkitSpeechRecognition;
    return env.isSecureContext && Ctor?.prototype && "processLocally" in Ctor.prototype ? Ctor : null;
  }
  function startLocalVoice(Ctor, lang, callbacks) {
    const rec = new Ctor();
    rec.processLocally = true;
    if (rec.processLocally !== true) throw Error("local recognition unavailable");
    rec.lang = lang === "zh" ? "zh-CN" : "en-US";
    rec.interimResults = false;
    rec.continuous = false;
    let ended = false, stopping = false, transcript = "";
    function finish(status) {
      if (ended) return;
      ended = true;
      rec.onresult = rec.onerror = rec.onend = null;
      callbacks.done(status, transcript);
    }
    rec.onresult = (event) => {
      transcript = Array.from(event.results).filter((r) => r.isFinal).map((r) => r[0]?.transcript ?? "").join(" ").trim();
    };
    rec.onerror = () => finish("voiceError");
    rec.onend = () => finish(transcript ? "added" : "silent");
    rec.start();
    return {
      stop() {
        if (!ended && !stopping) {
          stopping = true;
          try {
            rec.stop();
          } catch {
            this.abort();
            callbacks.done("voiceError", "");
          }
        }
      },
      abort() {
        if (!ended) {
          ended = true;
          rec.onend = rec.onerror = rec.onresult = null;
          try {
            rec.abort();
          } catch {
          }
        }
      }
    };
  }
  window.__ModuleLoader__.load({
    id: namespace,
    factory(require2) {
      const React = require2("react"), h = React.createElement;
      const TeamPage = createTeamPage(React), ProjectNotes = createProjectNotes(React), CardLibrary = createCardLibrary(React), { LinkPage, Duck, Parents } = createPadPages(React);
      const button = (label, onClick, extra) => h("button", { type: "button", onClick, ...extra }, label);
      function Reading({ useChat, useSession, useSessionStatus, sessionId, lang, t, go }) {
        const reply = useChat(latestCompletedReply);
        const openState = useSession((s) => s.openState), more = useSession((s) => s.hasMore);
        const running = useSessionStatus((s) => s.get(sessionId)?.running);
        const fallback = openState === "error" ? "unavailable" : openState !== "open" ? "loading" : more ? "partial" : "empty";
        return h(
          "div",
          { className: "loom-pad-page" },
          h("h3", null, t("reply")),
          running && h("p", { role: "status" }, t("waiting")),
          h(
            "div",
            { className: "loom-pad-card", tabIndex: 0 },
            openState === "open" && reply || t(fallback)
          ),
          button(t("help"), () => go("help")),
          h(ProjectNotes, { sessionId, lang })
        );
      }
      function Voice({ lang, t, append, onActive, compact, keyboard }) {
        const active = React.useRef(null), [status, setStatus] = React.useState("");
        const Ctor = localRecognizer(window);
        const abort = () => {
          active.current?.abort();
          active.current = null;
        };
        React.useLayoutEffect(() => {
          const stopHidden = () => {
            if (document.hidden) cancel2();
          };
          const cancel2 = () => {
            if (active.current) {
              abort();
              onActive(false);
              setStatus("silent");
            }
          };
          document.addEventListener("visibilitychange", stopHidden);
          window.addEventListener("blur", cancel2);
          return () => {
            document.removeEventListener("visibilitychange", stopHidden);
            window.removeEventListener("blur", cancel2);
            abort();
          };
        }, []);
        function start() {
          if (!Ctor || active.current) return;
          try {
            active.current = startLocalVoice(Ctor, lang, {
              done(key, words2) {
                active.current = null;
                onActive(false);
                setStatus(key);
                if (key === "added") append(words2);
              }
            });
            onActive(true);
            setStatus("listening");
          } catch {
            active.current = null;
            onActive(false);
            setStatus("voiceError");
          }
        }
        function stop() {
          if (active.current) {
            setStatus("processing");
            active.current.stop();
          }
        }
        function cancel() {
          if (active.current) {
            abort();
            onActive(false);
            setStatus("silent");
          }
        }
        const tap = Ctor && button(
          t(status === "listening" ? "tapStop" : "tapTalk"),
          () => active.current ? stop() : start(),
          { disabled: status === "processing", "aria-pressed": status === "listening" }
        );
        return h(
          "div",
          null,
          h("p", { className: "loom-pad-note" }, t(Ctor ? "voice" : "noVoice")),
          Ctor && button(t("audio"), void 0, {
            className: "loom-pad-talk",
            onPointerDown(e) {
              if (e.button !== 0 || !e.isPrimary) return;
              e.currentTarget.setPointerCapture(e.pointerId);
              start();
            },
            onPointerUp: stop,
            onPointerCancel: cancel,
            onKeyDown(e) {
              if (e.key === " " || e.key === "Enter") {
                e.preventDefault();
                if (!e.repeat) start();
              }
            },
            onKeyUp(e) {
              if (e.key === " " || e.key === "Enter") {
                e.preventDefault();
                stop();
              }
            },
            onBlur: cancel
          }),
          compact && tap ? h("details", null, h("summary", null, t("alternatives")), tap, keyboard) : tap,
          h("p", { role: "status", className: "loom-pad-note" }, status && t(status))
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
        onTranscript
      }) {
        const [review, setReview] = React.useState(!!reviewFirst), [feedback, setFeedback] = React.useState(""), [speaking, setSpeaking] = React.useState(false);
        const formId = React.useId(), reviewHeading = React.useRef(null), field = React.useRef(null), submitLock = React.useRef(false);
        const message = `${t("prefix")}
${question.trim()}`;
        const phase = useInput((s) => s.phase), draft = useInput((s) => s.draft), attachmentIds = useInput((s) => s.attachmentIds), draftRev = useInput((s) => s.draftRev);
        const input = { phase, draft, attachmentIds, draftRev }, blocker = draftBlocker(input);
        React.useLayoutEffect(() => {
          if (review) reviewHeading.current?.focus();
        }, [review]);
        return h(
          "div",
          { className: "loom-pad-page" },
          review ? h(
            "div",
            null,
            feedback !== "inserted" && h("h3", { tabIndex: -1, ref: reviewHeading }, t("review")),
            feedback !== "inserted" && h("p", { className: "loom-pad-preview" }, message),
            feedback !== "inserted" && h("p", { className: "loom-pad-note" }, t("hint")),
            feedback === "inserted" ? button(t("next"), () => go("next")) : h(
              "div",
              { className: "loom-pad-choices" },
              reviewFirst && button(t("againVoice"), () => go("home")),
              reviewFirst && button(t("cancelVoice"), () => go("home")),
              button(t("edit"), () => {
                setReview(false);
                setFeedback("");
              }),
              button(
                t("confirm"),
                () => {
                  if (submitLock.current) return;
                  submitLock.current = true;
                  let result = putQuestion(input, inputActions, message);
                  if (result === "inserted") {
                    try {
                      inputActions.submit();
                    } catch {
                      result = "sendError";
                    }
                  }
                  if (result !== "inserted") submitLock.current = false;
                  else setQuestion("");
                  setFeedback(result);
                },
                { disabled: !!blocker, className: "loom-pad-primary" }
              )
            ),
            h("p", { role: "status" }, (feedback || blocker) && t(feedback || blocker))
          ) : h(
            "div",
            null,
            h("p", { role: "status", className: "loom-pad-note" }, blocker && t(blocker)),
            h("label", { htmlFor: formId }, t("question")),
            h("textarea", {
              id: formId,
              ref: field,
              value: question,
              placeholder: t("type"),
              maxLength: 2e3,
              onChange: (e) => setQuestion(e.target.value)
            }),
            !reviewFirst && h(Voice, {
              lang,
              t,
              append: onTranscript,
              onActive: setSpeaking
            }),
            button(t("check"), () => setReview(true), {
              disabled: !question.trim() || speaking,
              className: "loom-pad-primary"
            })
          )
        );
      }
      function Home({ lang, t, go, useChat, useSession, onTranscript }) {
        const reply = useChat(latestCompletedReply), ready = useSession((s) => s.openState) === "open";
        const [speaking, setSpeaking] = React.useState(false);
        return h(
          "section",
          { className: "loom-pad-page loom-pad-home" },
          h(Voice, {
            lang,
            t,
            onActive: setSpeaking,
            compact: true,
            keyboard: button(t("keyboard"), () => go("help"), { disabled: speaking }),
            append: onTranscript
          }),
          !localRecognizer(window) && button(t("keyboard"), () => go("help"), { disabled: speaking }),
          ready && reply && h(
            "details",
            null,
            h("summary", null, t("reply")),
            h("p", { className: "loom-pad-card" }, reply)
          ),
          h("p", { className: "loom-pad-note" }, t("scope"))
        );
      }
      function Device(props) {
        const { t, lang, sessionId } = props, dialog = React.useRef(null), opener = React.useRef(null), heading = React.useRef(null), titleId = React.useId();
        const [question, setQuestion] = React.useState("");
        const [transcript, setTranscript] = React.useState("");
        const trail = React.useRef([]);
        const [open, setOpen] = React.useState(false), [page, go] = React.useState("home"), [status, setStatus] = React.useState("");
        React.useLayoutEffect(() => {
          if (open) heading.current?.focus();
        }, [open, page]);
        const close = () => {
          setTranscript("");
          dialog.current?.close();
          setOpen(false);
          go("home");
          opener.current?.focus();
        };
        function launch() {
          try {
            dialog.current.showModal();
            setStatus("");
            trail.current = [];
            go("home");
            setOpen(true);
          } catch {
            setStatus("unsupported");
          }
        }
        function onTranscript(words2) {
          if (!words2.trim()) return;
          setTranscript(words2.trim().slice(0, 2e3));
          go("voiceReview");
        }
        function navigate(to) {
          if (page === "voiceReview") setTranscript("");
          if (to === "home") {
            trail.current = [];
            go("home");
            return;
          }
          trail.current.push(page === "voiceReview" ? "home" : page);
          go(to);
        }
        function previous() {
          if (page === "voiceReview") {
            setTranscript("");
            go("home");
            return;
          }
          go(trail.current.pop() || "home");
        }
        function tile(key, index) {
          return button(
            h(
              "span",
              { style: { display: "contents" } },
              h("span", { className: "loom-pad-index", "aria-hidden": true }, index),
              h("span", null, h("strong", null, t(key)), h("small", null, t(key + "Hint")))
            ),
            () => navigate(key),
            { className: "loom-pad-tile" }
          );
        }
        return h(
          "div",
          { className: "loom-pad-entry" },
          h("style", null, css),
          button(t("title"), launch, {
            ref: opener,
            "aria-haspopup": "dialog",
            "aria-expanded": open
          }),
          h("span", { role: "status" }, status && t(status)),
          h(
            "dialog",
            {
              ref: dialog,
              className: "loom-pad-device",
              "aria-labelledby": titleId,
              onCancel: (e) => {
                e.preventDefault();
                close();
              },
              onClose: () => {
                if (!dialog.current?.open) {
                  setOpen(false);
                  go("home");
                }
              }
            },
            open && h(
              "div",
              null,
              h(
                "header",
                null,
                h("span", { className: "loom-pad-kicker" }, t("brand")),
                page === "home" && button(t("menu"), () => navigate("menu")),
                button(t("close"), close)
              ),
              h(
                "h2",
                { id: titleId, ref: heading, tabIndex: -1 },
                t(page === "voiceReview" ? "reviewVoice" : page)
              ),
              page === "home" ? h(Home, { ...props, go: navigate, onTranscript }) : page === "menu" ? h(
                "nav",
                { className: "loom-pad-menu", "aria-label": t("menu") },
                tile("duck", "01"),
                tile("projects", "02"),
                tile("team", "03"),
                tile("parents", "04")
              ) : page === "projects" ? h(
                "nav",
                { className: "loom-pad-menu", "aria-label": t("projects") },
                tile("next", "01"),
                tile("cards", "02"),
                tile("photos", "03"),
                tile("share", "04")
              ) : page === "share" ? h(
                "nav",
                { className: "loom-pad-menu", "aria-label": t("share") },
                tile("libraryLink", "01"),
                tile("singleLink", "02")
              ) : page === "cards" ? h(CardLibrary, { lang }) : page === "parents" ? h(Parents, { lang, go: navigate }) : page === "duck" ? h(Duck, { lang, exit: () => navigate("home") }) : ["libraryLink", "singleLink", "photos"].includes(page) ? h(LinkPage, { key: page, lang, kind: page }) : page === "next" ? h(Reading, { ...props, go: navigate }) : page === "help" || page === "voiceReview" ? h(Help, {
                ...props,
                go: navigate,
                key: page,
                question: page === "voiceReview" ? transcript : question,
                setQuestion: page === "voiceReview" ? setTranscript : setQuestion,
                onTranscript,
                reviewFirst: page === "voiceReview"
              }) : h(TeamPage, { sessionId, lang }),
              page !== "home" && h(
                "footer",
                { className: "loom-pad-nav" },
                page !== "menu" && button(t("prev"), previous),
                button(t("back"), () => navigate("home"))
              )
            )
          )
        );
      }
      return {
        inject: ["slots", "locale"],
        apply(ctx) {
          const locale = ctx.locale, subscribe = (fn) => locale.subscribe(fn), getSnapshot = () => locale.getSnapshot(), t = locale.bind(namespace);
          ctx.effect(() => locale.register(namespace, dictionaries), `${namespace}: locale`);
          function Terminal(props) {
            React.useSyncExternalStore(subscribe, getSnapshot, getSnapshot);
            return h(Device, { ...props, key: props.sessionId, lang: t("lang"), t });
          }
          ctx.slots.inject(
            slot,
            () => ctx.slots.register({ name: slot, id: "loom-g-teacher-eink-pad-v3", order: 5 }, Terminal)
          );
        }
      };
    }
  });
})();
