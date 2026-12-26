import strings from '../i18n/file.listing.json'
import {currentLanguage} from '../../../studio-ui/src/i18n'
import {nameOf} from '../filenames'
import {checkbox, details, filePage, foot, options, progressText, source, state, type SkippedPlaces} from '../files'
import {button, copyButton, errorLine, field, h, number, progressLine, select, size, texts, type Tool} from '../kit'
import {asCsv, asHtml, asJson, asText, columns, type Line, type ListColumn} from '../listing'

const tr = texts(strings)
const formats = {text: {make: asText, extension: 'txt'}, csv: {make: asCsv, extension: 'csv'}, json: {make: asJson, extension: 'json'}, html: {make: asHtml, extension: 'html'}}
type Format = keyof typeof formats
const shownLimit = 100000

const tool: Tool = {
  id: 'file.listing',
  mount(root, context) {
    const saved = context.saved
    let format: Format = typeof saved.format === 'string' && saved.format in formats ? saved.format as Format : 'text'
    let depth = [1, 2, 3, 5, 200].find(item => item === saved.depth) ?? 1, files = saved.files !== false, hidden = saved.hidden === true
    const chosen = new Set<ListColumn>(Array.isArray(saved.columns) ? columns.filter(id => (saved.columns as unknown[]).includes(id)) : ['size'])
    let answer: {folder: string, items: Line[], size: number, files: number, skipped: SkippedPlaces} | undefined, text = ''
    const remember = () => context.save({format, depth, files, hidden, columns: [...chosen]})
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const result = h('textarea', {class: 'field area mono listing-result', readonly: true, wrap: 'off', 'aria-label': tr('result'), spellcheck: 'false'})
    const cut = h('p', {class: 'small muted', hidden: true}, tr('cut'))
    const draw = () => {
      text = answer ? formats[format].make(answer.items, {
        columns: columns.filter(id => chosen.has(id)), size, comma: currentLanguage() !== 'ru', heading: answer.folder,
        titles: {name: tr('name'), type: tr('type'), folder: tr('folder'), file: tr('file'), size: tr('column.size'), modified: tr('column.modified'), created: tr('column.created'), files: tr('column.files')}
      }) : ''
      result.value = text.slice(0, shownLimit)
      cut.hidden = text.length <= shownLimit
      status.textContent = answer ? tr('total', {n: number(answer.items.length), files: number(answer.files), size: size(answer.size)}) : ''
      copy.disabled = save.disabled = !answer
    }
    const read = async () => {
      const folder = places.paths()[0]
      for (const part of [line, more, result, bottom]) part.hidden = !folder
      problem.hide()
      report.clear()
      answer = undefined
      draw()
      if (!folder) { work.cancel(); return }
      try {
        answer = await work.run(signal => context.call('scan', {folder, depth, files, hidden}, data => work.show(progressText(data)), signal))
        report.show(answer!.skipped)
      } catch (error) {
        problem.show(error)
      }
      draw()
    }
    const copy = copyButton(context, () => text)
    const save = button(tr('save'), async () => {
      try {
        const {extension} = formats[format]
        const path = await context.chooseSave({name: `${nameOf(answer!.folder).replace(/[:\\]/g, '')}.${extension}`, types: [{title: tr('format.' + format), patterns: ['*.' + extension]}]})
        if (!path) return
        await context.call('save', {path, text, mark: format === 'csv'})
        status.textContent = tr('saved', {path})
      } catch (error) {
        problem.show(error)
      }
    })
    const places = source(context, {folder: true, many: false, change: () => void read()})
    const line = options(field(tr('format'), select(tr('format'), (Object.keys(formats) as Format[]).map(id => [id, tr('format.' + id)]), format, value => { format = value as Format; remember(); draw() }, 150)),
      field(tr('depth'), select(tr('depth'), [1, 2, 3, 5, 200].map(value => [String(value), value === 200 ? tr('depth.all') : String(value)]), String(depth), value => { depth = Number(value); remember(); void read() }, 120)),
      checkbox(tr('files'), files, value => { files = value; remember(); void read() }), checkbox(tr('hidden'), hidden, value => { hidden = value; remember(); void read() }))
    const more = field(tr('columns'), options(...columns.map(id => checkbox(tr('column.' + id), chosen.has(id), value => { value ? chosen.add(id) : chosen.delete(id); remember(); draw() }))))
    const bottom = foot(copy, save, status)
    root.append(filePage(h('style', {}, '.tool-page.files > .listing-result { flex: 1 0 180px; white-space: pre; overflow: auto; } '), places.element, line, more, problem.element, work.element, result, cut, report.element, bottom))
    void read()
    return () => work.cancel()
  }
}

export default tool
