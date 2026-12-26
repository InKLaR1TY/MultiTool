import strings from '../i18n/file.empty_folders.json'
import {t} from '../../../studio-ui/src/i18n'
import {checkbox, details, fileColumns, filePage, foot, fraction, options, progressText, source, spaceTicks, state, ticked, type Failure, type SkippedPlaces} from '../files'
import {button, confirmDialog, errorLine, number, progressLine, table, texts, type Tool} from '../kit'

const tr = texts(strings)
interface Row {path: string, nested: number, modified: number}

const tool: Tool = {
  id: 'file.empty_folders',
  mount(root, context) {
    let leftovers = context.saved.leftovers === true
    let items: Row[] = []
    const chosen = new Set<string>()
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const summary = () => {
      status.textContent = items.length ? tr('ticked', {n: number(chosen.size)}) : ''
      remove.disabled = !chosen.size || work.busy()
      every.disabled = !items.length
      every.textContent = tr(items.length && chosen.size === items.length ? 'clear' : 'all')
    }
    const list = table<Row>({
      label: tr('list'), select: 'many', empty: tr('none'),
      columns: [ticked<Row>(chosen, () => summary()), fileColumns.name(), fileColumns.folder(),
        {id: 'nested', title: tr('nested'), text: row => row.nested ? number(row.nested) : '', width: '110px', align: 'right', compare: (a, b) => a.nested - b.nested},
        {...fileColumns.modified<Row>(), title: tr('modified')}],
      onOpen: row => void context.showFile(row.path).catch(problem.show)
    })
    spaceTicks(list, chosen, summary)
    const find = async () => {
      problem.hide()
      report.clear()
      search.disabled = true
      items = []
      chosen.clear()
      try {
        const answer = await work.run(signal => context.call<{items: Row[], skipped: SkippedPlaces}>('find', {folders: places.paths(), leftovers}, data => work.show(progressText(data)), signal))
        items = answer.items
        for (const item of items) chosen.add(item.path)
        report.show(answer.skipped)
      } catch (error) {
        problem.show(error)
      }
      list.update(items)
      search.disabled = !places.paths().length
      summary()
    }
    const recycle = async () => {
      if (!await confirmDialog({title: tr('ask', {n: number(chosen.size)}), text: tr('ask.text'), confirm: t('files.recycle')})) return
      problem.hide()
      remove.disabled = true
      try {
        const answer = await work.run(signal => context.call<{removed: string[], failed: Failure[]}>('recycle', {folders: places.paths(), items: [...chosen], leftovers}, data => work.show(progressText(data), fraction(data)), signal))
        const gone = new Set(answer.removed)
        for (const path of gone) chosen.delete(path)
        items = items.filter(item => !gone.has(item.path))
        list.update(items)
        report.show(undefined, answer.failed, tr)
        summary()
        status.textContent = tr('done', {n: number(gone.size)})
      } catch (error) {
        problem.show(error)
        summary()
      }
    }
    const search = button(tr('find'), () => void find(), {kind: 'primary'})
    const remove = button(t('files.recycle'), () => void recycle(), {icon: 'ui.trash', disabled: true})
    const every = button(tr('all'), () => {
      const all = chosen.size === items.length
      chosen.clear()
      if (!all) for (const item of items) chosen.add(item.path)
      summary()
      list.refresh()
    })
    const places = source(context, {folder: true, change: () => visible()})
    const line = options(checkbox(tr('leftovers'), leftovers, value => { leftovers = value; context.save({leftovers}) }), search)
    const bottom = foot(remove, every, status)
    const visible = () => {
      const ready = places.paths().length > 0
      search.disabled = !ready || work.busy()
      for (const part of [line, list.element, bottom]) part.hidden = !ready
      if (!ready) { items = []; chosen.clear(); list.update(items); report.clear(); summary() }
    }
    root.append(filePage(places.element, line, problem.element, work.element, list.element, report.element, bottom))
    visible()
    summary()
    if (places.paths().length) void find()
    return () => work.cancel()
  }
}

export default tool
