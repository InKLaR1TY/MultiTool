import strings from '../i18n/file.large.json'
import {t} from '../../../studio-ui/src/i18n'
import {parts, nameOf} from '../filenames'
import {askRecycle, details, fileColumns, fileCount, filePage, foot, fraction, options, progressText, source, spaceTicks, state, ticked, type Failure, type SkippedPlaces} from '../files'
import {button, errorLine, field, h, number, progressLine, select, size, table, texts, type Tool} from '../kit'

const tr = texts(strings)
interface Row {path: string, size: number, modified: number, cloud: boolean}
const counts = ['50', '200', '1000'], limits = ['0', '10485760', '104857600', '1073741824'], ages = {any: 0, month: 30, half: 182, year: 365, three: 1096}

const tool: Tool = {
  id: 'file.large',
  mount(root, context) {
    const saved = context.saved
    let count = counts.includes(String(saved.count)) ? String(saved.count) : '200'
    let smallest = limits.includes(String(saved.smallest)) ? String(saved.smallest) : '0'
    let age: keyof typeof ages = 'any'
    let items: Row[] = [], scanned = ''
    const chosen = new Set<string>()
    const remember = () => context.save({count, smallest})
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const ticks = () => items.filter(item => chosen.has(item.path))
    const total = () => ticks().reduce((sum, item) => sum + item.size, 0)
    const summary = () => {
      status.textContent = chosen.size ? tr('ticked', {count: fileCount(chosen.size), size: size(total())}) : scanned
      remove.disabled = !chosen.size || work.busy()
    }
    const list = table<Row>({
      label: tr('list'), select: 'many', empty: tr('start'),
      columns: [
        ticked<Row>(chosen, () => summary()), fileColumns.size(), {...fileColumns.name<Row>(), cell: row => row.cloud ? h('span', {}, nameOf(row.path) + ' ', h('span', {class: 'small muted'}, tr('cloud'))) : nameOf(row.path)},
        {id: 'kind', title: tr('kind'), text: row => parts(nameOf(row.path)).extension.toLowerCase(), width: '64px'}, fileColumns.folder(), fileColumns.modified()
      ],
      onOpen: row => void context.showFile(row.path).catch(problem.show)
    })
    spaceTicks(list, chosen, summary)
    const find = async () => {
      problem.hide()
      report.clear()
      items = []
      chosen.clear()
      list.update(items)
      scanned = ''
      search.disabled = true
      summary()
      try {
        const answer = await work.run(signal => context.call<{items: Row[], files: number, bytes: number, skipped: SkippedPlaces}>('find',
          {folders: places.paths(), count: Number(count), smallest: Number(smallest), older: ages[age] ? Date.now() - ages[age] * 86400000 : 0}, data => work.show(progressText(data)), signal))
        items = answer.items
        list.update(items)
        report.show(answer.skipped)
        scanned = tr('scanned', {count: fileCount(answer.files), size: size(answer.bytes)})
      } catch (error) {
        problem.show(error)
      }
      search.disabled = !places.paths().length
      summary()
    }
    const recycle = async () => {
      const wanted = ticks()
      if (!await askRecycle(wanted.length, total())) return
      problem.hide()
      remove.disabled = true
      try {
        const answer = await work.run(signal => context.call<{removed: string[], bytes: number, failed: Failure[]}>('recycle',
          {items: wanted.map(({path, size: bytes, modified}) => ({path, size: bytes, modified}))}, data => work.show(progressText(data), fraction(data)), signal))
        const gone = new Set(answer.removed)
        for (const path of gone) chosen.delete(path)
        items = items.filter(item => !gone.has(item.path))
        list.update(items)
        report.show(undefined, answer.failed, tr)
        summary()
        status.textContent = t('files.recycled', {count: fileCount(gone.size), size: size(answer.bytes)})
      } catch (error) {
        problem.show(error)
        summary()
      }
    }
    const search = button(tr('find'), () => void find(), {kind: 'primary'})
    const remove = button(t('files.recycle'), () => void recycle(), {icon: 'ui.trash', disabled: true})
    const places = source(context, {folder: true, change: () => visible()})
    const line = options(
      field(tr('count'), select(tr('count'), counts.map(value => [value, tr('count.n', {n: number(Number(value))})]), count, value => { count = value; remember() }, 170)),
      field(tr('smallest'), select(tr('smallest'), limits.map(value => [value, value === '0' ? tr('any') : size(Number(value))]), smallest, value => { smallest = value; remember() }, 140)),
      field(tr('older'), select(tr('older'), Object.keys(ages).map(id => [id, tr('older.' + id)]), age, value => { age = value as keyof typeof ages }, 170)), search
    )
    const bottom = foot(remove, status)
    const visible = () => {
      const ready = places.paths().length > 0
      search.disabled = !ready || work.busy()
      for (const part of [line, list.element, bottom]) part.hidden = !ready
      if (!ready) { items = []; chosen.clear(); scanned = ''; list.update(items); report.clear(); summary() }
    }
    root.append(filePage(places.element, line, problem.element, work.element, list.element, report.element, bottom))
    visible()
    if (places.paths().length) void find()
    return () => work.cancel()
  }
}

export default tool
