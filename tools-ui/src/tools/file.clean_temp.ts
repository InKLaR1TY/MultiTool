import strings from '../i18n/file.clean_temp.json'
import {t} from '../../../studio-ui/src/i18n'
import {checkbox, details, filePage, foot, fraction, progressText, state, tick, type Failure, type SkippedPlaces} from '../files'
import {button, confirmDialog, errorLine, h, number, progressLine, size, table, texts, type Tool} from '../kit'

const tr = texts(strings)
interface Row {id: string, folders: string[], size: number, files: number, recent: number}

const tool: Tool = {
  id: 'file.clean_temp',
  mount(root, context) {
    let rows: Row[] = [], permanent = false
    const chosen = new Set(['user', 'windows', 'thumbnails', 'dumps'])
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state(), note = h('p', {class: 'small muted', hidden: true})
    const wanted = () => rows.filter(row => chosen.has(row.id) && row.files > 0)
    const total = (list: Row[]) => list.reduce((sum, row) => sum + row.size, 0)
    const summary = () => {
      status.textContent = rows.length ? wanted().length ? tr('chosen', {size: size(total(wanted()))}) : tr('nothing') : ''
      run.disabled = !wanted().length || work.busy()
      again.disabled = work.busy()
    }
    const list = table<Row>({
      label: tr('list'), select: 'one',
      columns: [{id: 'tick', title: '', width: '20px', text: () => '', cell: row => tick(tr(row.id), chosen.has(row.id) && row.files > 0, value => { value ? chosen.add(row.id) : chosen.delete(row.id); summary() }, !row.files)},
        {id: 'place', title: tr('place'), text: row => [tr(row.id), ...row.folders].join('\n'), cell: row => tr(row.id)},
        {id: 'count', title: tr('count'), text: row => number(row.files), width: '90px', align: 'right', compare: (a, b) => a.files - b.files},
        {id: 'size', title: t('files.size'), text: row => size(row.size), width: '100px', align: 'right', compare: (a, b) => a.size - b.size}]
    })
    list.element.addEventListener('keydown', event => {
      const row = list.selected()[0]
      if (event.key !== ' ' || event.target !== list.element || !row?.files) return
      event.preventDefault()
      event.stopImmediatePropagation()
      chosen.has(row.id) ? chosen.delete(row.id) : chosen.add(row.id)
      list.refresh()
      summary()
    }, {capture: true})
    const scan = async () => {
      problem.hide()
      report.clear()
      run.disabled = again.disabled = true
      try {
        const answer = await work.run(signal => context.call<{items: Row[], skipped: SkippedPlaces}>('scan', {}, data => work.show(progressText(data)), signal))
        rows = answer.items
        list.element.hidden = false
        list.update(rows)
        note.hidden = false
        note.textContent = tr('note', {n: number(rows.reduce((sum, row) => sum + row.recent, 0))})
        report.show(answer.skipped)
      } catch (error) {
        problem.show(error)
      }
      summary()
    }
    const clean = async () => {
      const list = wanted(), bin = list.some(row => row.id === 'bin'), files = list.some(row => row.id !== 'bin')
      const text = [files && tr(permanent ? 'ask.permanent' : 'ask.recycle'), bin && tr('ask.bin')].filter(Boolean).join(' ')
      if (!await confirmDialog({title: tr('ask', {size: size(total(list))}), text, confirm: tr('run'), danger: permanent || bin})) return
      problem.hide()
      run.disabled = again.disabled = true
      try {
        const answer = await work.run(signal => context.call<{size: number, bin: number, failed: Failure[], skipped: SkippedPlaces, cancelled: boolean}>('clean', {ids: list.map(row => row.id), permanent}, data => work.show(progressText(data), fraction(data)), signal))
        await scan()
        report.show(answer.skipped, answer.failed, tr)
        status.textContent = [answer.cancelled && t('tools.error.cancelled'), files && tr(permanent ? 'done.permanent' : 'done.recycle', {size: size(answer.size)}), answer.bin > 0 && tr('done.bin', {size: size(answer.bin)})].filter(Boolean).join('. ')
      } catch (error) {
        problem.show(error)
        summary()
      }
    }
    const run = button(tr('run'), () => void clean(), {kind: 'primary', disabled: true}), again = button(tr('scan'), () => void scan(), {icon: 'ui.reset'})
    root.append(filePage(problem.element, work.element, list.element, note, checkbox(tr('permanent'), permanent, value => { permanent = value }), report.element, foot(run, again, status)))
    list.element.hidden = true
    void scan()
    return () => work.cancel()
  }
}

export default tool
