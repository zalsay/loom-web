// Opt-in local notebook. Never put a session transcript, recording or attachment in it.
const PREFIX = 'loom-g-teacher-pad:notes:1:';
const empty = () => ({ project: '', note: '' });
export function notebook(store, id) {
  if (typeof id !== 'string' || !id) throw new Error('Missing session');
  const key = PREFIX + encodeURIComponent(id);
  function checked(value) {
    if (
      !value ||
      typeof value.project !== 'string' ||
      value.project.length > 80 ||
      typeof value.note !== 'string' ||
      value.note.length > 1200
    )
      throw new Error('Invalid note');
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
    },
  };
}
const copy = {
  zh: [
    '我的项目笔记',
    '项目名称',
    '我试了什么？下次想试什么？',
    '只在点保存时记到这个浏览器，不发给 G 老师或队友。共用浏览器的人可能看到。',
    '保存笔记',
    '删除这份笔记',
    '已保存。',
    '已删除。',
    '无法读取或保存，请先复制需要保留的内容。',
    '确定删除这次会话在本机的笔记？',
    '确定删除',
    '取消',
  ],
  en: [
    'My project notes',
    'Project name',
    'What did I try? What will I try next?',
    'Saved only on this browser when you choose Save. Not sent to G Teacher or a teammate. People sharing the browser may see it.',
    'Save notes',
    'Delete these notes',
    'Saved.',
    'Deleted.',
    'Storage unavailable. Copy anything you want to keep.',
    'Delete this session’s notes on this browser?',
    'Delete',
    'Cancel',
  ],
};
export function createProjectNotes(React) {
  const h = React.createElement;
  function Form({ sessionId, lang }) {
    const t = copy[lang] || copy.zh;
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
      'details',
      null,
      h('summary', null, t[0]),
      h('p', null, t[3]),
      h('label', { htmlFor: id + '-project' }, t[1]),
      h('input', {
        id: id + '-project',
        maxLength: 80,
        value: data.project,
        onChange: change('project'),
      }),
      h('label', { htmlFor: id + '-note' }, t[2]),
      h('textarea', {
        id: id + '-note',
        maxLength: 1200,
        rows: 3,
        value: data.note,
        onChange: change('note'),
      }),
      h(
        'div',
        null,
        h('button', { type: 'button', onClick: () => act(false) }, t[4]),
        ' ',
        h('button', { type: 'button', onClick: () => ask(true) }, t[5]),
      ),
      confirm
        ? h(
            'div',
            null,
            h('p', null, t[9]),
            h('button', { type: 'button', onClick: () => act(true) }, t[10]),
            ' ',
            h('button', { type: 'button', onClick: () => ask(false) }, t[11]),
          )
        : null,
      h('p', { role: 'status' }, status === null ? '' : t[status]),
    );
  }
  return (props) => h(Form, { ...props, key: props.sessionId });
}
