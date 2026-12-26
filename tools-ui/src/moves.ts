import {t} from '../../studio-ui/src/i18n'
import {askRecycle, details, fileColumns, fraction, problemCell, progressText, spaceTicks, ticked, type Failure} from './files'
import {h, number, progressLine, table, type Column, type Texts, type ToolContext} from './kit'
import type {Action} from './rules'

export interface Move {path: string, folder: string, action: Action, size: number, modified: number, note?: string}
interface Row extends Move {to: string, problem: string}

export function moveList(context: ToolContext, tr: Texts, parts: {work: ReturnType<typeof progressLine>, report: ReturnType<typeof details>, note?: string, changed(): void, fail(error: unknown): void}) {
  let rows: Row[] = [], version = 0
  const chosen = new Set<string>()
  const allowed = (row: Row) => !row.problem
  const where = (row: Row) => row.problem ? t('files.moves.' + row.problem) : row.action === 'recycle' ? t('files.moves.recycle') : row.action === 'copy' ? t('files.moves.copy', {path: row.to}) : row.to
  const list = table<Row>({
    label: t('files.moves'), select: 'many', empty: t('files.nothing'),
    columns: [ticked<Row>(chosen, () => parts.changed(), allowed), fileColumns.name(), fileColumns.size(),
      {id: 'where', title: t('files.moves.where'), text: where, width: 'minmax(0, 5fr)', cell: row => row.problem === 'same' ? h('span', {class: 'muted'}, where(row)) : row.problem ? problemCell(where(row), where(row))
        : row.action === 'recycle' ? where(row) : h('span', {class: 'file-path'}, h('bdi', {}, where(row)))},
      ...(parts.note ? [{id: 'note', title: parts.note, text: row => row.note ?? '', width: 'minmax(0, 2fr)'} as Column<Row>] : [])],
    onOpen: row => void context.showFile(row.path).catch(parts.fail)
  })
  spaceTicks(list, chosen, () => parts.changed(), allowed)
  const plan = async (items: Move[]) => {
    const mine = ++version
    rows = []
    chosen.clear()
    if (items.length) {
      const answer = await context.call<{items: {to: string, problem: string}[]}>('plan', {items: items.map(({path, folder, action}) => ({path, folder, action}))})
      if (mine !== version) return
      rows = items.map((item, index) => ({...item, ...answer.items[index]}))
      for (const row of rows) if (allowed(row)) chosen.add(row.path)
    }
    list.update(rows)
    parts.changed()
  }
  const apply = async () => {
    const wanted = rows.filter(row => chosen.has(row.path)), gone = wanted.filter(row => row.action === 'recycle')
    if (gone.length && !await askRecycle(gone.length, gone.reduce((sum, row) => sum + row.size, 0))) return undefined
    const answer = await parts.work.run(signal => context.call<{moved: number, copied: number, recycled: number, failed: Failure[], cancelled: boolean}>('apply',
      {items: wanted.map(({path, to, action, size, modified}) => ({path, to, action, size, modified}))}, data => parts.work.show(progressText(data), fraction(data)), signal))
    const text = [answer.cancelled && t('files.stopped'), ...(['moved', 'copied', 'recycled'] as const).map(kind => answer[kind] > 0 && t('files.moves.' + kind, {n: number(answer[kind])}))].filter(Boolean).join('. ')
    return {text, report: () => parts.report.show(undefined, answer.failed, tr)}
  }
  return {
    element: list.element, plan, apply, count: () => chosen.size,
    summary: () => rows.length ? t('files.moves.ticked', {n: number(chosen.size), total: number(rows.length)}) : ''
  }
}
