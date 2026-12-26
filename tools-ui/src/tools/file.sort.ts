import strings from '../i18n/file.sort.json'
import {t} from '../../../studio-ui/src/i18n'
import {joined} from '../filenames'
import {details, filePage, foot, fraction, options, progressText, source, state, target, top, undoLine, type Listed} from '../files'
import {button, errorLine, field, number, progressLine, segmented, select, texts, type Tool} from '../kit'
import {moveList} from '../moves'
import type {DateSource, FileItem} from '../rename'
import {baseOf, dateFormats, subfolder} from '../sort'

const tr = texts(strings)
const ways = ['type', 'extension', 'date'] as const, sources = ['taken', 'modified', 'created'] as const
const names = Object.fromEntries(['pictures', 'video', 'audio', 'documents', 'archives', 'programs', 'other'].map(id => [id, id]))

const tool: Tool = {
  id: 'file.sort',
  mount(root, context) {
    const saved = context.saved
    let by = ways.find(item => item === saved.by) ?? 'type'
    let date: DateSource = sources.find(item => item === saved.date) ?? 'taken'
    let format = dateFormats.find(item => item === saved.format) ?? 'YYYY-MM'
    let inside: 'files' | 'all' = saved.contents === 'all' ? 'all' : 'files'
    let items: FileItem[] = []
    const remember = () => context.save({by, date, format, contents: inside})
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const summary = () => {
      const hidden = items.filter(item => item.hidden).length
      status.textContent = [moves.summary(), hidden && tr('hidden', {n: number(hidden)})].filter(Boolean).join('. ')
      main.disabled = !moves.count() || work.busy()
    }
    const moves = moveList(context, tr, {work, report, changed: () => summary(), fail: problem.show})
    const preview = () => {
      const folders = Object.fromEntries(Object.keys(names).map(id => [id, tr('type.' + id)]))
      return moves.plan(items.filter(item => !item.hidden && !item.directory).map(item => ({path: item.path, action: 'move' as const, size: item.size, modified: item.modified,
        folder: joined(place.folder() || baseOf(item.path, files.paths()), subfolder(item, {by, date, format, names: folders, none: tr('none')}))}))).catch(problem.show)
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
      await preview()
    }
    const run = async () => {
      main.disabled = true
      problem.hide()
      try {
        const done = await moves.apply()
        if (done) {
          await read()
          done.report()
          status.textContent = done.text
        }
      } catch (error) {
        problem.show(error)
        summary()
      }
      await undo.refresh()
    }
    const undo = undoLine(context, task => work.run(task), async answer => {
      await read()
      report.show(undefined, answer.failed, tr)
      status.textContent = t('files.undo.done', {n: number(answer.done)})
    }, problem.show)
    const files = source(context, {both: true, change: () => void read()})
    const place = target(context, problem.show, {title: tr('base'), near: tr('base.near'), change: () => void preview()})
    const main = button(tr('run'), () => void run(), {kind: 'primary', disabled: true})
    const dates = options(field(tr('date'), select(tr('date'), sources.map(id => [id, tr('date.' + id)]), date, value => { date = value as DateSource; remember(); void preview() }, 210)),
      field(tr('format'), select(tr('format'), dateFormats.map(id => [id, id.replace('YYYY', '2026').replace('MM', '05').replace('DD', '14')]), format, value => { format = value; remember(); void preview() }, 130)))
    const line = options(field(tr('by'), segmented(tr('by'), ways.map(id => [id, tr('by.' + id)]), by, value => { by = value as typeof by; dates.hidden = by !== 'date'; remember(); void preview() })), dates, place.element)
    const inner = select(t('files.contents'), (['files', 'all'] as const).map(id => [id, t('files.contents.' + id)]), inside, value => { inside = value as typeof inside; remember(); void read() }, 210)
    const bottom = foot(main, status)
    const show = () => { for (const part of [line, moves.element, bottom, inner]) part.hidden = !files.paths().length }
    dates.hidden = by !== 'date'
    root.append(filePage(top(files.element, inner), line, problem.element, work.element, moves.element, report.element, bottom, undo.element))
    void read()
    return () => work.cancel()
  }
}

export default tool
