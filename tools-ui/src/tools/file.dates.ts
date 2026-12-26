import strings from '../i18n/file.dates.json'
import {t} from '../../../studio-ui/src/i18n'
import {dateParts} from '../filenames'
import {newDates, kinds, type DateKind, type DateMode, type NewDates} from '../dates'
import {checkbox, details, fileColumns, filePage, foot, fraction, options, problemCell, progressText, source, state, time, top, undoLine, type Failure, type Listed} from '../files'
import {button, errorLine, field, h, number, progressLine, segmented, select, table, textInput, texts, type Column, type Tool} from '../kit'
import type {FileItem} from '../rename'

const tr = texts(strings)
interface Row extends NewDates {path: string, item: FileItem}
const contents = ['no', 'files', 'all'] as const
const modes = ['set', 'shift', 'taken', 'name'] as const

const tool: Tool = {
  id: 'file.dates',
  mount(root, context) {
    const saved = context.saved
    let mode: DateMode = modes.find(item => item === saved.mode) ?? 'set'
    let inside = contents.find(item => item === saved.contents) ?? 'files'
    const chosen = new Set<DateKind>(Array.isArray(saved.kinds) ? kinds.filter(kind => (saved.kinds as unknown[]).includes(kind)) : ['modified'])
    let items: FileItem[] = [], rows: Row[] = []
    const shift = {days: 0, hours: 0, minutes: 0}
    const remember = () => context.save({mode, contents: inside, kinds: [...chosen]})
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const column = (kind: DateKind): Column<Row> => ({
      id: kind, title: tr(kind), width: 'minmax(0, 2fr)', text: row => row.times[kind] === undefined ? time(row.item[kind]) : `${time(row.item[kind])} → ${time(row.times[kind]!)}`,
      cell: row => row.times[kind] === undefined ? h('span', {class: 'muted'}, time(row.item[kind])) : time(row.times[kind]!), compare: (a, b) => (a.times[kind] ?? a.item[kind]) - (b.times[kind] ?? b.item[kind])
    })
    const list = table<Row>({
      label: tr('list'), empty: t('files.nothing'),
      columns: [{...fileColumns.name<Row>(), cell: row => row.problem ? problemCell(`${row.path.slice(row.path.lastIndexOf('\\') + 1)} · ${tr(row.problem)}`, tr(row.problem)) : row.path.slice(row.path.lastIndexOf('\\') + 1)}, ...kinds.map(column)],
      onOpen: row => void context.showFile(row.path).catch(problem.show)
    })
    const changes = () => rows.filter(row => Object.keys(row.times).length)
    const preview = () => {
      const set = when.value ? new Date(when.value).getTime() : undefined
      rows = items.map(item => ({path: item.path, item, ...newDates(item, mode, [...chosen], {set, shift})}))
      list.update(rows)
      const count = changes().length, without = rows.filter(row => row.problem === 'nodate').length
      status.textContent = rows.length ? [tr.plural('will', count), without && mode !== 'set' ? tr('nodate.count', {n: number(without)}) : ''].filter(Boolean).join(', ') : ''
      main.disabled = !count || work.busy()
    }
    const read = async () => {
      show()
      report.clear()
      problem.hide()
      items = []
      if (files.paths().length) try {
        const answer = await work.run(signal => context.call<Listed<FileItem>>('list', {paths: files.paths(), contents: inside, taken: true}, data => work.show(progressText(data), fraction(data)), signal))
        items = answer.items
        report.show(answer.skipped)
      } catch (error) {
        problem.show(error)
      }
      preview()
    }
    const run = async () => {
      const wanted = changes()
      main.disabled = true
      problem.hide()
      try {
        const answer = await work.run(signal => context.call<{done: number, failed: Failure[], cancelled: boolean}>('apply', {items: wanted.map(row => ({path: row.path, ...row.times}))}, data => work.show(progressText(data), fraction(data)), signal))
        if (mode === 'shift') { shift.days = shift.hours = shift.minutes = 0; draw() }
        await read()
        report.show(undefined, answer.failed, tr)
        status.textContent = [tr('done', {n: number(answer.done)}), answer.cancelled && t('files.stopped')].filter(Boolean).join('. ')
      } catch (error) {
        problem.show(error)
        preview()
      }
      await undo.refresh()
    }
    const undo = undoLine(context, task => work.run(task), async answer => {
      await read()
      report.show(undefined, answer.failed, tr)
      status.textContent = t('files.undo.done', {n: number(answer.done)})
    }, problem.show)
    const files = source(context, {both: true, change: () => void read()})
    const main = button(tr('run'), () => void run(), {kind: 'primary', disabled: true})
    const when = h('input', {type: 'datetime-local', step: 1, class: 'field dates-when', 'aria-label': tr('when'), oninput: () => preview()})
    when.value = dateParts(new Date(), 'YYYY-MM-DD') + 'T' + dateParts(new Date(), 'HH:mm:ss')
    const line = options()
    const draw = () => line.replaceChildren(
      ...mode === 'set' ? [field(tr('when'), when)] : mode === 'shift' ? (['days', 'hours', 'minutes'] as const).map(id => field(tr(id), textInput(tr(id), String(shift[id]), value => { shift[id] = Number(value); preview() },
        {width: 80, limit: 7, valid: value => /^-?\d{1,6}$/.test(value), message: tr('whole')}))) : [h('p', {class: 'small muted dates-help'}, tr('help.' + mode))],
      field(tr('which'), h('span', {class: 'file-options'}, ...kinds.map(kind => checkbox(tr(kind), chosen.has(kind), value => { value ? chosen.add(kind) : chosen.delete(kind); remember(); preview() })))))
    const choose = h('div', {}, segmented(tr('mode'), modes.map(id => [id, tr('mode.' + id)]), mode, value => { mode = value as DateMode; remember(); draw(); preview() }))
    const inner = select(t('files.contents'), contents.map(id => [id, t('files.contents.' + id)]), inside, value => { inside = value as typeof inside; remember(); void read() }, 210)
    const bottom = foot(main, status)
    const show = () => { for (const part of [choose, line, list.element, bottom, inner]) part.hidden = !files.paths().length }
    draw()
    root.append(filePage(h('style', {}, '.dates-when { width: 210px; } .dates-help { flex: 1 1 300px; margin: 0; align-self: center; }'), top(files.element, inner), choose, line, problem.element, work.element, list.element, report.element, bottom, undo.element))
    void read()
    return () => work.cancel()
  }
}

export default tool
