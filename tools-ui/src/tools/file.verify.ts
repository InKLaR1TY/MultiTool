import strings from '../i18n/file.verify.json'
import {t} from '../../../studio-ui/src/i18n'
import {folderOf, nameOf} from '../filenames'
import {details, fileColumns, filePage, foot, fraction, options, progressText, source, state, type SkippedPlaces} from '../files'
import {button, copyButton, errorLine, field, h, icon, number, progressLine, segmented, select, size, table, texts, type Tool} from '../kit'
import {algorithms, pastedSum, sumList, titles, type Algorithm} from '../sums'
import {CallError} from '../tool'

const tr = texts(strings)
interface Row {path: string, size?: number, sums?: Record<string, string>, sum: string, state: string, key?: string, detail?: string}
interface Difference {name: string, state: string, left?: number, right?: number, at?: number}
const tone = (state: string) => state === 'same' ? 'success' : state ? 'danger' : 'muted'

const tool: Tool = {
  id: 'file.verify',
  mount(root, context) {
    let algorithm = algorithms.find(id => id === context.saved.algorithm) ?? 'sha256'
    let mode: 'sums' | 'compare' = context.files.length === 2 && context.saved.mode === 'compare' ? 'compare' : 'sums'
    let used: Algorithm = algorithm, rows: Row[] = [], order = 0, delay: ReturnType<typeof setTimeout> | undefined
    const pair: [string, string] = mode === 'compare' ? [context.files[0], context.files[1]] : ['', '']
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const remember = () => context.save({algorithm, mode})
    const list = table<Row>({
      label: tr('list'), select: 'many',
      columns: [fileColumns.name(), {id: 'sum', title: tr('sum'), text: row => row.sum || (row.key ? tr.error(new CallError(row.key, row.detail)) : ''), width: 'minmax(0, 5fr)', mono: true},
        {id: 'state', title: tr('result'), text: row => row.state && tr(row.state), width: '110px', cell: row => h('span', {class: tone(row.state)}, row.state && tr(row.state))}],
      onOpen: row => void context.showFile(row.path).catch(problem.show)
    })
    const judge = () => {
      const wanted = pastedSum(expected.value)
      expected.setAttribute('aria-invalid', String(!!expected.value.trim() && !wanted))
      wrong.hidden = !expected.value.trim() || !!wanted
      if (!checked) for (const row of rows) row.state = row.key ? 'failed' : wanted && row.sum ? row.sum === wanted.sum ? 'same' : 'different' : ''
      list.update([...rows])
      const same = rows.filter(row => row.state === 'same').length, bad = rows.filter(row => row.state && row.state !== 'same').length
      status.className = 'small file-state ' + (bad ? 'danger' : same ? 'success' : 'muted')
      status.textContent = !rows.length ? '' : bad ? tr('some', {same: number(same), bad: number(bad)}) : same ? tr('all_same', {n: number(same)}) : tr('counted', {n: number(rows.length)})
      copy.disabled = save.disabled = !rows.some(row => row.sum)
    }
    let checked = false
    const count = async () => {
      const mine = ++order, paths = files.paths()
      problem.hide()
      report.clear()
      rows = []
      judge()
      visible()
      if (!paths.length) { work.cancel(); return }
      checked = paths.length === 1 && sumList(paths[0]) && !expected.value.trim()
      used = pastedSum(expected.value)?.algorithm ?? algorithm
      try {
        if (checked) {
          const answer = await work.run(signal => context.call<{items: (Row & {algorithm: string, expected: string, sum?: string})[]}>('check', {list: paths[0]}, data => work.show(progressText(data, true), fraction(data)), signal))
          if (mine !== order) return
          rows = answer.items.map(item => ({...item, sum: item.sum ?? ''}))
        } else {
          const answer = await work.run(signal => context.call<{items: Row[], skipped: SkippedPlaces}>('hash', {paths, algorithms: [used]}, data => work.show(progressText(data, true), fraction(data)), signal))
          if (mine !== order) return
          rows = answer.items.map(item => ({...item, sum: item.sums?.[used] ?? '', state: ''}))
          report.show(answer.skipped)
        }
      } catch (error) {
        if (mine === order) problem.show(error)
      }
      if (mine === order) judge()
    }
    const lines = () => rows.filter(row => row.sum)
    const listText = (base: string) => lines().map(row => `${row.sum} *${row.path.toUpperCase().startsWith(base.toUpperCase() + '\\') ? row.path.slice(base.length + 1) : row.path}`).join('\r\n') + '\r\n'
    const expected = h('input', {type: 'text', class: 'field mono', 'aria-label': tr('expected'), placeholder: tr('expected.hint'), spellcheck: 'false', autocomplete: 'off', oninput: () => {
      clearTimeout(delay)
      const wanted = pastedSum(expected.value)
      if (wanted && wanted.algorithm !== used || checked && wanted) delay = setTimeout(() => void count(), 200)
      else judge()
    }})
    const wrong = h('span', {class: 'notice danger', role: 'alert', hidden: true}, icon('ui.error', 14), tr('expected.error'))
    const copy = copyButton(context, () => lines().length === 1 ? lines()[0].sum : lines().map(row => `${row.sum} *${nameOf(row.path)}`).join('\r\n'), {label: tr('copy')})
    const save = button(tr('save'), async () => {
      try {
        const path = await context.chooseSave({name: `checksums.${used}`, types: [{title: titles[used], patterns: ['*.' + used]}]})
        if (!path) return
        await context.call('save', {path, text: listText(folderOf(path))})
        status.className = 'small muted file-state'
        status.textContent = tr('saved', {path})
      } catch (error) {
        problem.show(error)
      }
    })
    const files = source(context, {both: true, label: tr('drop'), change: () => void count()})
    const line = options(field(tr('algorithm'), select(tr('algorithm'), algorithms.map(id => [id, titles[id]]), algorithm, value => { algorithm = value as Algorithm; remember(); void count() }, 130)),
      h('div', {class: 'tool-field verify-expected'}, h('span', {class: 'small muted'}, tr('expected')), expected, wrong))

    const differences = table<Difference>({
      label: tr('differences'), empty: tr('no_differences'),
      columns: [{id: 'name', title: t('files.name'), text: row => row.name}, {id: 'state', title: tr('result'), width: '150px', text: row => tr(row.state === 'left' || row.state === 'right' ? 'only.' + row.state : row.state)},
        {id: 'left', title: tr('size.left'), width: '80px', align: 'right', text: row => row.left === undefined ? '' : size(row.left), compare: (a, b) => (a.left ?? -1) - (b.left ?? -1)},
        {id: 'right', title: tr('size.right'), width: '80px', align: 'right', text: row => row.right === undefined ? '' : size(row.right), compare: (a, b) => (a.right ?? -1) - (b.right ?? -1)}]
    })
    const answer = h('p', {class: 'verify-answer', role: 'status'})
    const clear = () => { answer.textContent = ''; differences.element.hidden = true; report.clear(); problem.hide() }
    const compare = async () => {
      clear()
      go.disabled = true
      try {
        const result = await work.run(signal => context.call<{folders: boolean, same: number, items: Difference[], skipped: SkippedPlaces}>('compare', {left: pair[0], right: pair[1]},
          data => work.show(progressText(data, !!data.total), fraction(data)), signal))
        const bad = result.folders ? result.items.length : result.items.filter(item => item.state !== 'same').length
        answer.className = 'verify-answer ' + (bad ? 'danger' : 'success')
        answer.textContent = result.folders ? tr(bad ? 'folders.different' : 'folders.same', {n: number(result.same), bad: number(bad)})
          : bad ? tr('files.different', {at: number((result.items[0].at ?? 0) + 1)}) : tr('files.same')
        differences.element.hidden = !result.folders || !bad
        differences.update(result.folders ? result.items : [])
        report.show(result.skipped)
      } catch (error) {
        problem.show(error)
      }
      go.disabled = !pair[0] || !pair[1]
    }
    const side = (index: 0 | 1, title: string) => {
      const path = h('span', {class: 'path verify-path'})
      const put = (list: string[]) => { if (list.length) { pair[index] = list[0]; if (list.length > 1 && index === 0) pair[1] = list[1]; draw() } }
      const box = h('div', {class: 'verify-side'}, h('span', {class: 'small muted'}, tr(title)), path, h('span', {class: 'buttons'},
        button(tr('file'), () => void context.chooseFiles().then(put).catch(problem.show), {small: true}), button(tr('folder'), () => void context.chooseFiles({folder: true}).then(put).catch(problem.show), {small: true})))
      box.addEventListener('dragover', event => event.preventDefault())
      box.addEventListener('drop', event => { event.preventDefault(); if (event.dataTransfer?.files.length) void context.dropped(event.dataTransfer.files).then(put).catch(problem.show) })
      return {box, draw: () => { path.textContent = pair[index] || tr('not_chosen') }}
    }
    const left = side(0, 'left'), right = side(1, 'right')
    const draw = () => { left.draw(); right.draw(); clear(); go.disabled = !pair[0] || !pair[1] }
    const go = button(tr('compare'), () => void compare(), {kind: 'primary', disabled: true})
    const both = h('div', {class: 'verify-sides'}, left.box, right.box)
    const actions = foot(go, button(tr('swap'), () => { pair.reverse(); draw() }))
    const bottom = foot(copy, save, status)
    const visible = () => {
      const sums = mode === 'sums', ready = files.paths().length > 0
      files.element.hidden = !sums
      for (const part of [line, list.element, bottom]) part.hidden = !sums || !ready
      for (const part of [both, actions, answer]) part.hidden = sums
      if (sums) differences.element.hidden = true
    }
    root.append(filePage(h('style', {}, `
      .verify-expected { flex: 1 1 260px; } .verify-expected .field { width: 100%; }
      .verify-sides { display: grid; grid-template-columns: repeat(auto-fit, minmax(240px, 1fr)); gap: 12px; }
      .verify-side { display: flex; flex-direction: column; gap: 8px; padding: 12px; border: 1px dashed var(--borderControl); border-radius: var(--control-radius); min-width: 0; }
      .verify-path { color: var(--text); min-height: 40px; }
      .verify-answer { font-weight: 600; } .verify-answer:empty { display: none; }
    `), h('div', {}, segmented(tr('mode'), [['sums', tr('mode.sums')], ['compare', tr('mode.compare')]], mode, value => { mode = value; remember(); work.cancel(); clear(); visible(); if (mode === 'compare') draw() })),
      files.element, line, both, actions, problem.element, work.element, answer, list.element, differences.element, report.element, bottom))
    draw()
    visible()
    if (mode === 'sums') void count()
    else void compare()
    return () => work.cancel()
  }
}

export default tool
