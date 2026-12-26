import strings from '../i18n/file.duplicates.json'
import {t} from '../../../studio-ui/src/i18n'
import {chooseCopies, keepOne, removal, without, type Copy, type Group, type KeepRule} from '../duplicates'
import {askRecycle, checkbox, details, fileColumns, fileCount, filePage, foot, fraction, options, progressText, source, spaceTicks, state, ticked, type Failure, type SkippedPlaces} from '../files'
import {button, errorLine, field, number, progressLine, select, size, table, texts, type Tool} from '../kit'

const tr = texts(strings)
interface Row extends Copy {size: number, group: number}
const limits = ['0', '102400', '1048576', '10485760', '104857600']
const rules = ['newest', 'oldest', 'shortest', 'none'] as const

const tool: Tool = {
  id: 'file.duplicates',
  mount(root, context) {
    const saved = context.saved
    let smallest = limits.includes(String(saved.smallest)) ? String(saved.smallest) : '0'
    let empty = saved.empty === true
    let rule: KeepRule | 'none' = rules.find(item => item === saved.rule) ?? 'newest'
    let groups: Group[] = []
    const chosen = new Set<string>()
    const choose = (next: Iterable<string>) => { const list = [...next]; chosen.clear(); for (const path of list) chosen.add(path) }
    const remember = () => context.save({smallest, empty, rule})
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const rows = () => groups.flatMap((group, index) => group.files.map(file => ({...file, size: group.size, group: index + 1})))
    const bytes = () => groups.reduce((sum, group) => sum + group.size * group.files.filter(file => chosen.has(file.path)).length, 0)
    const summary = () => {
      status.textContent = groups.length ? tr('found', {groups: number(groups.length), count: fileCount(chosen.size), size: size(bytes())}) : ''
      remove.disabled = !chosen.size || work.busy()
    }
    const changed = () => {
      const fixed = keepOne(groups, chosen)
      summary()
      if (fixed) { status.textContent = tr('last'); list.refresh() }
    }
    const list = table<Row>({
      label: tr('list'), select: 'many', empty: tr('start'),
      columns: [
        ticked<Row>(chosen, () => changed()), {id: 'group', title: tr('group'), text: row => number(row.group), width: '60px', align: 'right', compare: (a, b) => a.group - b.group},
        fileColumns.name(), fileColumns.folder(), fileColumns.size(), fileColumns.modified()
      ],
      onOpen: row => void context.showFile(row.path).catch(problem.show)
    })
    const pick = () => {
      choose(rule === 'none' ? [] : chooseCopies(groups, rule))
      summary()
      list.refresh()
    }
    spaceTicks(list, chosen, changed)
    const show = () => { list.update(rows()); summary() }
    const find = async () => {
      problem.hide()
      report.clear()
      groups = []
      chosen.clear()
      show()
      search.disabled = true
      try {
        const answer = await work.run(signal => context.call<{groups: Group[], files: number, links: number, skipped: SkippedPlaces}>('find',
          {folders: places.paths(), smallest: Number(smallest), empty}, data => work.show(progressText(data, !!data.total), fraction(data)), signal))
        groups = answer.groups.sort((a, b) => b.size * (b.files.length - 1) - a.size * (a.files.length - 1))
        show()
        pick()
        report.show(answer.skipped)
        if (!groups.length) status.textContent = tr('none', {n: fileCount(answer.files)})
        else if (answer.links) status.textContent += '. ' + tr('links', {n: number(answer.links)})
      } catch (error) {
        problem.show(error)
      }
      search.disabled = !places.paths().length
    }
    const recycle = async () => {
      if (!await askRecycle(chosen.size, bytes())) return
      problem.hide()
      remove.disabled = true
      try {
        const answer = await work.run(signal => context.call<{removed: string[], bytes: number, failed: Failure[]}>('recycle', {groups: removal(groups, chosen)},
          data => work.show(progressText(data), fraction(data)), signal))
        groups = without(groups, answer.removed)
        const left = new Set(groups.flatMap(group => group.files.map(file => file.path)))
        choose([...chosen].filter(path => left.has(path)))
        show()
        report.show(undefined, answer.failed, tr)
        status.textContent = t('files.recycled', {count: fileCount(answer.removed.length), size: size(answer.bytes)})
      } catch (error) {
        problem.show(error)
        summary()
      }
    }
    const search = button(tr('find'), () => void find(), {kind: 'primary', disabled: true})
    const remove = button(t('files.recycle'), () => void recycle(), {icon: 'ui.trash', disabled: true})
    const places = source(context, {folder: true, change: () => visible()})
    const line = options(
      field(tr('smallest'), select(tr('smallest'), limits.map(value => [value, value === '0' ? tr('any') : size(Number(value))]), smallest, value => { smallest = value; remember() }, 140)),
      field(tr('rule'), select(tr('rule'), rules.map(id => [id, tr('rule.' + id)]), rule, value => { rule = value as typeof rule; remember(); pick() }, 180)),
      checkbox(tr('empty'), empty, value => { empty = value; remember() }), search
    )
    const bottom = foot(remove, status)
    const visible = () => {
      const ready = places.paths().length > 0
      search.disabled = !ready || work.busy()
      for (const part of [line, list.element, bottom]) part.hidden = !ready
      if (!ready) { groups = []; chosen.clear(); show(); report.clear() }
    }
    root.append(filePage(places.element, line, problem.element, work.element, list.element, report.element, bottom))
    visible()
    summary()
    if (places.paths().length) void find()
    return () => work.cancel()
  }
}

export default tool
