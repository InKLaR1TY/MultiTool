import strings from '../i18n/dev.hash.json'
import {algorithmNames, algorithms, baseName, readSums, verdict, type AlgorithmId, type Values} from '../dev-hash'
import {fields, lazy, line} from '../dev-view'
import {button, CallError, copyButton, dropZone, errorLine, field, h, icon, page, progressLine, segmented, size, style, table, texts, toggle, type Tool} from '../kit'

const tr = texts(strings)
interface FileItem {path: string, size?: number, values?: Values, error?: string}
interface Row {path: string, algorithm: string, value: string, bad: boolean, verdict: string}
const css = `
.hash-sets { display: flex; flex-wrap: wrap; gap: 6px 12px; min-height: var(--v-32); align-items: center; }
.hash-sets label { display: inline-flex; align-items: center; gap: 6px; }
.hash-sets .toggle { margin: 0; }
.tool-page > .hash-text { flex: 0 0 120px; }
.tool-page > .hash-compare { flex: none; height: 64px; min-height: 48px; }
.tool-page > .hash-list { min-height: 168px; }
.tool-page > .hash-drop { min-height: 92px; }
@media (max-width: 640px) { .hash-one .hash-value { font-size: 11px; } }
.hash-one .grid-head > :first-child, .hash-one .grid-row > :first-child { display: none; }
.hash-value { user-select: text; }
.hash-value.match { color: var(--success); }
.hash-value.mismatch, .hash-value.bad { color: var(--danger); }
`

const tool: Tool = {
  id: 'dev.hash',
  mount(root, context) {
    style(css)
    const {saved} = context
    const chosen = Array.isArray(saved.chosen) ? algorithms.filter(id => (saved.chosen as unknown[]).includes(id)) : []
    const options = {mode: context.files.length || !context.text && saved.mode === 'files' ? 'files' : 'text', chosen: chosen.length ? chosen : ['md5', 'sha1', 'sha256', 'crc32'] as AlgorithmId[], lines: saved.lines === true, upper: saved.upper === true}
    let hmac = false, key = '', files: string[] = [...context.files], items: FileItem[] = [], order = 0
    const problem = errorLine(tr), progress = progressLine()
    const text = h('textarea', {class: 'field area hash-text', 'aria-label': tr('text'), placeholder: tr('text.hint'), spellcheck: 'false', autocomplete: 'off', oninput: () => update()})
    text.value = context.text
    const expected = h('textarea', {class: 'field area hash-compare', 'aria-label': tr('compare'), placeholder: tr('compare.hint'), spellcheck: 'false', autocomplete: 'off', oninput: () => show()})
    const answer = h('div', {role: 'status'})
    const list = table<Row>({
      label: tr('list'), select: 'many',
      columns: [
        {id: 'file', title: tr('file'), text: row => baseName(row.path), width: 'minmax(0, 1fr)'},
        {id: 'algorithm', title: tr('algorithm'), text: row => row.algorithm, width: '76px'},
        {id: 'value', title: tr('value'), text: row => row.value, mono: true, width: 'minmax(0, 2.4fr)', cell: row => h('span', {class: `mono hash-value ${row.bad ? 'bad' : row.verdict}`}, row.value)}
      ],
      onOpen: row => void context.copy(row.value).catch(problem.show)
    })
    const drop = dropZone(context, {onFiles: next => { files = [...new Set([...files, ...next])]; update.now() }})
    drop.classList.add('hash-drop')
    const rows = (): Row[] => items.flatMap((item): Row[] => {
      if (item.error) return [{path: item.path, algorithm: '', value: tr('failed', {text: tr.error(new CallError(item.error))}), bad: true, verdict: ''}]
      return options.chosen.flatMap(id => {
        const value = item.values?.[id]
        if (!value) return []
        const sums = readSums(expected.value).filter(sum => sum.algorithm === id)
        return [{path: item.path, algorithm: algorithmNames[id], value: options.upper ? value.toUpperCase() : value, bad: false, verdict: sums.length ? verdict(sums, item.values!, baseName(item.path)) : ''}]
      })
    })
    list.element.classList.add('hash-list')
    const show = () => {
      list.update(rows())
      copy.disabled = !items.length
      const sums = readSums(expected.value), ready = items.filter(item => item.values)
      answer.replaceChildren()
      if (!expected.value.trim() || !ready.length) return
      const results = ready.map(item => verdict(sums, item.values!, baseName(item.path)))
      const good = results.filter(result => result === 'match').length
      const state = !sums.length ? 'unreadable' : good === results.length ? 'match' : results.every(result => result === 'absent') ? 'absent' : 'mismatch'
      answer.append(h('div', {class: `notice ${state === 'match' ? 'success' : state === 'mismatch' ? 'danger' : 'warning'}`}, icon(state === 'match' ? 'ui.check' : 'ui.warning', 14),
        results.length > 1 && good ? tr('match.some', {n: good, total: results.length}) : tr(state)))
    }
    const run = async () => {
      const mine = ++order
      problem.hide()
      progress.cancel()
      const input = {algorithms: options.chosen.filter(id => !hmac || id !== 'crc32'), ...hmac ? {key} : {}}
      if (!input.algorithms.length || options.mode === 'files' && !files.length) { items = []; show(); return }
      try {
        let next: FileItem[]
        if (options.mode === 'text') {
          const value = options.lines ? text.value.replace(/\r?\n/g, '\r\n') : text.value
          const {values} = await context.call<{values: Values}>('text', {...input, text: value})
          next = [{path: '', values}]
        } else {
          const names = files
          next = (await progress.run(signal => context.call<{items: FileItem[]}>('files', {...input, files: names},
            data => progress.show(tr('progress', {name: baseName(names[Number(data.file)] ?? ''), done: size(Number(data.done)), total: size(Number(data.total))}), Number(data.total) ? Number(data.done) / Number(data.total) : 1), signal))).items
        }
        if (mine !== order) return
        items = next
        show()
      } catch (error) {
        if (mine === order) problem.show(error)
      }
    }
    const update = lazy(() => void run(), () => options.mode === 'files' ? 0 : text.value.length)
    const arrange = () => {
      const isText = options.mode === 'text'
      text.hidden = linesField.hidden = !isText
      drop.hidden = clear.hidden = isText
      keyField.hidden = !hmac
      list.element.classList.toggle('hash-one', isText)
      list.element.style.setProperty('--columns', isText ? '76px minmax(0, 1fr)' : 'minmax(0, 1fr) 76px minmax(0, 2.4fr)')
    }
    const change = () => { context.save({mode: options.mode, chosen: options.chosen, lines: options.lines, upper: options.upper}); arrange(); update.now() }
    const keyInput = h('input', {type: 'text', class: 'field mono', 'aria-label': tr('key'), placeholder: tr('key.hint'), spellcheck: 'false', autocomplete: 'off', oninput: () => { key = keyInput.value; update() }})
    const keyField = field(tr('key'), keyInput)
    const linesField = field(tr('lines'), toggle(tr('lines'), options.lines, value => { options.lines = value; change() }))
    const clear = button(tr('clear'), () => { files = []; progress.cancel(); update.now() })
    const copy = copyButton(context, () => (list.selected().length ? list.selected() : list.rows()).map(row => row.path ? `${row.value}  ${baseName(row.path)}` : row.value).join('\r\n'), {label: tr('copy')})
    root.append(page(
      fields(
        field(tr('mode'), segmented(tr('mode'), [['text', tr('mode.text')], ['files', tr('mode.files')]], options.mode, value => { options.mode = value; items = []; change() })),
        field(tr('algorithms'), h('div', {class: 'hash-sets'}, ...algorithms.map(id => h('label', {}, toggle(algorithmNames[id], options.chosen.includes(id), value => {
          options.chosen = algorithms.filter(item => item === id ? value : options.chosen.includes(item))
          change()
        }), algorithmNames[id])))),
        field(tr('hmac'), toggle(tr('hmac'), hmac, value => { hmac = value; arrange(); update.now() })), keyField, linesField,
        field(tr('upper'), toggle(tr('upper'), options.upper, value => { options.upper = value; change() }))
      ),
      problem.element, text, drop, progress.element, list.element, expected, line(copy, clear, answer), h('div', {class: 'small muted'}, tr('weak'))
    ))
    arrange()
    update.now()
    if (options.mode === 'text') text.focus()
    return () => { update.stop(); progress.cancel(); key = '' }
  }
}

export default tool
