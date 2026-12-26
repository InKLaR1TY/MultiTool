import {currentLanguage} from '../../../studio-ui/src/i18n'
import {draftKeeper, newDraftId} from '../drafts'
import {counts, firstHeading, htmlPage, localPicture, parseMarkdown, toHtml, type MarkChild} from '../dev-markdown'
import {fields, lazy, line} from '../dev-view'
import strings from '../i18n/dev.markdown.json'
import {button, confirmDialog, copyButton, errorLine, field, h, icon, number, page, segmented, style, texts, CallError, type Data, type Tool} from '../kit'

const tr = texts(strings)
const views = ['both', 'text', 'preview'] as const
type View = typeof views[number]
interface Document extends Data {path: string, encoding: string, bom: boolean, crlf: boolean, stamp: string, mixed: boolean, damaged: boolean}
interface Draft extends Data {id: string, path: string, title: string, changed: number}
const blank: Document = {path: '', encoding: 'utf-8', bom: false, crlf: false, stamp: '', mixed: false, damaged: false}
const allowed = new Set(['p', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'blockquote', 'ul', 'ol', 'li', 'pre', 'code', 'em', 'strong', 'del', 'a', 'br', 'hr', 'table', 'thead', 'tbody', 'tr', 'th', 'td', 'input'])
const css = `
.tool-page > .mark { flex: 1; min-height: 220px; display: grid; grid-template-columns: 1fr 1fr; gap: 12px; }
.mark > * { min-width: 0; min-height: 0; height: 100%; }
.mark[data-view=text], .mark[data-view=preview] { grid-template-columns: 1fr; }
.mark[data-view=text] > article, .mark[data-view=preview] > textarea { display: none; }
.mark > textarea { resize: none; }
.mark > article { overflow: auto; padding: 4px 16px; border: var(--line) solid var(--borderControl); border-radius: var(--control-radius); background: var(--surface); user-select: text; line-height: 1.55; overflow-wrap: anywhere; }
.mark article:focus-visible { outline: 2px solid var(--accentText); outline-offset: 1px; }
.mark article > :first-child { margin-top: 8px; }
.mark article :is(p, ul, ol, pre, blockquote, table) { margin: 0 0 12px; }
.mark article :is(h1, h2, h3, h4, h5, h6) { margin: 20px 0 8px; line-height: 1.3; font-weight: 600; }
.mark article h1 { font-size: 24px; } .mark article h2 { font-size: 20px; } .mark article h3 { font-size: 17px; } .mark article :is(h4, h5, h6) { font-size: var(--type-14); }
.mark article :is(ul, ol) { padding-left: 26px; list-style: revert; }
.mark article li > :is(ul, ol) { margin: 0; }
.mark article li.task { list-style: none; margin-left: -20px; }
.mark article li.task > input, .mark article li.task > p > input { margin: 0 4px 0 0; vertical-align: -2px; }
.mark article code { font: .93em "Cascadia Mono", Consolas, monospace; background: var(--surfaceHover); padding: 1px 4px; border-radius: 3px; }
.mark article pre { padding: 10px 12px; overflow: auto; background: var(--surfaceHover); border-radius: var(--small-radius); }
.mark article pre code { padding: 0; background: none; white-space: pre; overflow-wrap: normal; }
.mark article blockquote { padding-left: 12px; border-left: 3px solid var(--borderControl); color: var(--textMuted); }
.mark article table { display: block; max-width: 100%; overflow: auto; border-collapse: collapse; }
.mark article :is(th, td) { padding: 5px 10px; border: 1px solid var(--borderControl); text-align: left; }
.mark article hr { border: 0; border-top: 1px solid var(--borderControl); margin: 16px 0; }
.mark article a { color: var(--accentText); text-decoration: underline; cursor: default; }
.mark article img { max-width: 100%; }
.mark article .no-picture { padding: 1px 6px; border: 1px dashed var(--borderControl); border-radius: 3px; color: var(--textMuted); }
.tool-page > .drafts { flex: none; }
.drafts > ul { margin: 6px 0 0; padding: 0; list-style: none; max-height: 160px; overflow: auto; }
.drafts li { display: flex; align-items: center; gap: 8px; min-height: 32px; border-bottom: var(--line) solid var(--border); }
.drafts li > span:first-child { flex: 1; min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
@media (max-width: 640px) { .mark[data-view=both] { grid-template-columns: 1fr; grid-template-rows: 1fr 1fr; } }
`

function draw(children: MarkChild[]): DocumentFragment {
  const all = document.createDocumentFragment()
  for (const child of children) all.append(drawOne(child))
  return all
}

function drawOne(child: MarkChild): Node {
  if (typeof child === 'string') return document.createTextNode(child)
  const {tag, attrs = {}} = child
  if (tag === 'img') {
    const url = localPicture(attrs.src)
    if (url) return h('img', {src: url, alt: attrs.alt, title: attrs.title})
    return h('span', {class: 'no-picture', role: 'img', 'aria-label': attrs.alt || tr('picture.none'), title: tr('picture.title', {url: attrs.src})}, tr('picture', {alt: attrs.alt || tr('picture.none')}))
  }
  if (tag === 'a') {
    const link = h('a', {title: attrs.title ? `${attrs.title}\n${attrs.href}` : attrs.href})
    link.append(draw(child.children))
    return link
  }
  const element = document.createElement(allowed.has(tag) ? tag : 'span')
  if (tag === 'input') Object.assign(element, {type: 'checkbox', disabled: true, checked: 'checked' in attrs})
  if (attrs.start) element.setAttribute('start', attrs.start)
  if (attrs.align) element.style.textAlign = attrs.align
  if (attrs.class) element.className = attrs.class
  element.append(draw(child.children))
  return element
}

const tool: Tool = {
  id: 'dev.markdown',
  mount(root, context) {
    style(css)
    const {saved} = context
    let view: View = views.find(id => id === saved.view) ?? 'both', file = blank, clean: string | undefined = '', tree: MarkChild[] = []
    const problem = errorLine(tr), trouble = errorLine(tr)
    const warning = h('div', {class: 'notice', hidden: true}), waiting = h('div', {class: 'drafts', hidden: true})
    const area = h('textarea', {class: 'field area mono', 'aria-label': tr('source'), placeholder: tr('placeholder'), spellcheck: 'false', autocomplete: 'off'})
    const preview = h('article', {tabindex: 0, 'aria-label': tr('preview')})
    const panes = h('div', {class: 'mark', 'data-view': view}, area, preview)
    const name = h('span', {class: 'small muted'}), status = h('span', {class: 'small muted', role: 'status'}), total = h('span', {class: 'small muted'})
    const changed = () => area.value !== clean
    const title = (path: string) => path.split(/[\\/]/).at(-1) || tr('untitled')
    const keeper = draftKeeper<Document>({
      store: (id, text, file) => context.call('keep', {id, text, file}),
      forget: id => context.call('forget', {id}),
      leave: id => context.call('leave', {id}),
      unsaved: context.unsaved,
      problem: error => error ? trouble.show(error) : trouble.hide()
    })
    const keep = () => keeper.change(changed() ? area.value : undefined, file)
    const label = () => { name.textContent = changed() ? tr('changed', {name: title(file.path)}) : title(file.path); name.title = file.path }
    const warn = () => {
      warning.hidden = !file.damaged
      if (file.damaged) warning.replaceChildren(icon('ui.warning', 14), h('span', {}, tr('damaged')))
    }
    const render = () => {
      tree = parseMarkdown(area.value)
      const top = preview.scrollTop
      preview.replaceChildren(draw(tree))
      if (!tree.length) preview.append(h('p', {class: 'muted'}, tr('empty')))
      preview.scrollTop = top
      const {words, letters} = counts(area.value)
      total.textContent = tr('counts', {words: number(words), letters: number(letters)})
    }
    const update = lazy(render, () => area.value.length * 4)
    const put = (text: string, next: Document, saved: boolean) => {
      area.value = text
      file = next
      clean = saved ? area.value : undefined
      label()
      warn()
      render()
    }
    const mayReplace = async () => await keeper.flush() || confirmDialog({title: tr('discard.title'), text: tr('discard.text'), confirm: tr('discard.confirm'), danger: true})
    const open = async (path: string) => {
      problem.hide()
      status.textContent = ''
      try {
        const {text, ...how} = await context.call<Document & {text: string}>('open', {path})
        if (!await mayReplace()) return
        keeper.start(newDraftId(), false)
        put(text, {...how, path}, true)
        await showDrafts()
      } catch (error) {
        problem.show(error)
      }
    }
    const restore = async (id: string) => {
      problem.hide()
      status.textContent = ''
      try {
        const {text, file: how} = await context.call<{text: string, file: Partial<Document>}>('draft', {id})
        if (!await mayReplace()) {
          await context.call('leave', {id})
          return
        }
        keeper.start(id, true)
        put(text, {...blank, ...how} as Document, false)
        await showDrafts()
      } catch (error) {
        problem.show(error)
      }
    }
    const remove = async (item: Draft) => {
      if (!await confirmDialog({title: tr('drafts.remove.title'), text: tr('drafts.remove.text', {name: draftName(item)}), confirm: tr('drafts.remove'), danger: true})) return
      try {
        await context.call('forget', {id: item.id})
        await showDrafts()
      } catch (error) {
        problem.show(error)
      }
    }
    const draftName = (item: Draft) => item.path ? title(item.path) : item.title || tr('untitled')
    const when = new Intl.DateTimeFormat(currentLanguage(), {dateStyle: 'short', timeStyle: 'short'})
    let listed = false
    const showDrafts = async () => {
      const items = (await context.call<{items: Draft[]}>('drafts')).items.filter(item => item.id !== keeper.id())
      const same = file.path && items.some(item => item.path.toLowerCase() === file.path.toLowerCase())
      waiting.hidden = !items.length
      if (same) listed = true
      const list = h('ul', {hidden: !listed}, ...items.map(item => h('li', {},
        h('span', {title: item.path || item.title}, draftName(item)), h('span', {class: 'small muted'}, when.format(item.changed)),
        button(tr('drafts.open'), () => void restore(item.id), {small: true}), button(tr('drafts.remove'), () => void remove(item), {small: true, kind: 'ghost'}))))
      const toggle: HTMLButtonElement = button(tr(listed ? 'drafts.hide' : 'drafts.show'), () => {
        listed = !listed
        list.hidden = !listed
        toggle.textContent = tr(listed ? 'drafts.hide' : 'drafts.show')
      }, {small: true})
      waiting.replaceChildren(h('div', {class: 'tool-line'}, h('span', {class: 'small'}, tr(same ? 'drafts.same' : 'drafts', {n: number(items.length)})), toggle), list)
      return items
    }
    const write = async (path: string, text: string, how: Document) => context.call<{stamp: string, encoding: string, bom: boolean}>('save', {path, text, encoding: how.encoding, bom: how.bom, crlf: how.crlf, stamp: how.stamp})
    const save = async (again: boolean) => {
      problem.hide()
      status.textContent = ''
      try {
        const types = [{title: tr('type.markdown'), patterns: ['*.md', '*.markdown', '*.txt']}]
        const path = !again && file.path && !file.damaged ? file.path : await context.chooseSave({name: file.path ? title(file.path) : (fileName() || tr('untitled')) + '.md', types})
        if (!path) return
        if (file.mixed && !await confirmDialog({title: tr('mixed.title'), text: tr('mixed.text', {kind: file.crlf ? 'CRLF' : 'LF'}), confirm: tr('save')})) return
        const text = area.value, how = path === file.path ? file : {...file, stamp: ''}
        let done
        try {
          done = await write(path, text, how)
        } catch (error) {
          if (!(error instanceof CallError) || error.key !== 'dev.markdown.changed') throw error
          if (!await confirmDialog({title: tr('conflict.title'), text: tr('conflict.text'), confirm: tr('conflict.confirm'), danger: true})) return
          done = await write(path, text, {...how, stamp: ''})
        }
        status.textContent = done.encoding === how.encoding ? tr('saved', {name: title(path)}) : tr('saved.utf8')
        file = {...how, path, ...done, mixed: false, damaged: false}
        clean = text
        label()
        warn()
        keep()
      } catch (error) {
        problem.show(error)
      }
    }
    const fileName = () => firstHeading(tree).replace(/[<>:"/\\|?*\u0000-\u001F]+/g, ' ').replace(/\s+/g, ' ').slice(0, 80).replace(/[ .]+$/, '').trim()
    const webPage = () => { render(); return htmlPage(firstHeading(tree) || title(file.path), currentLanguage(), tree) }
    const saveHtml = async () => {
      problem.hide()
      try {
        const base = file.path ? title(file.path).replace(/\.[^.]*$/, '') : fileName() || tr('untitled')
        const path = await context.chooseSave({name: base + '.html', types: [{title: tr('type.html'), patterns: ['*.html']}]})
        if (!path) return
        await write(path, webPage(), blank)
        status.textContent = tr('saved', {name: title(path)})
      } catch (error) {
        problem.show(error)
      }
    }
    area.addEventListener('input', () => { label(); keep(); update() })
    const choose = () => { void context.chooseFiles({types: [{title: tr('type.markdown'), patterns: ['*.md', '*.markdown', '*.txt']}]}).then(files => { if (files[0]) void open(files[0]) }, problem.show) }
    const keys = (event: KeyboardEvent) => {
      if (!event.ctrlKey || event.altKey || document.querySelector('dialog[open]')) return
      if (event.code === 'KeyS') void save(event.shiftKey)
      else if (event.code === 'KeyO') choose()
      else return
      event.preventDefault()
    }
    document.addEventListener('keydown', keys)
    panes.addEventListener('dragover', event => { if (event.dataTransfer?.types.includes('Files')) event.preventDefault() })
    panes.addEventListener('drop', event => {
      if (!event.dataTransfer?.files.length) return
      event.preventDefault()
      context.dropped(event.dataTransfer.files).then(files => { if (files[0]) void open(files[0]) }, problem.show)
    })
    root.append(page(
      fields(button(tr('open'), choose, {icon: 'ui.folder'}), button(tr('save'), () => void save(false)), button(tr('save.as'), () => void save(true)), button(tr('save.html'), () => void saveHtml()),
        copyButton(context, () => { render(); return toHtml(tree) }, {label: tr('copy.html')}),
        field(tr('view'), segmented(tr('view'), views.map(id => [id, tr('view.' + id)]), view, value => { view = value as View; panes.dataset.view = view; context.save({view}) }))),
      problem.element, trouble.element, warning, waiting, panes, line(name, status, total)
    ))
    const start = async () => {
      if (context.files[0]) return open(context.files[0])
      put(context.text, blank, true)
      area.readOnly = true
      try {
        const [latest] = await showDrafts()
        if (latest && !context.text) await restore(latest.id)
      } catch (error) {
        problem.show(error)
      } finally {
        area.readOnly = false
        area.setSelectionRange(0, 0)
      }
    }
    void start()
    area.setSelectionRange(0, 0)
    area.focus()
    return () => { document.removeEventListener('keydown', keys); update.stop(); keeper.stop() }
  }
}

export default tool
