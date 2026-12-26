import strings from '../i18n/file.paths.json'
import {t} from '../../../studio-ui/src/i18n'
import {filePage, foot, options, source, state} from '../files'
import {copyButton, errorLine, field, h, iconButton, number, select, table, texts, type Tool} from '../kit'
import {formed, forms, type Form, type Place} from '../pathforms'

const tr = texts(strings)
interface Row {id: Form, values: string[]}
const marks = {line: '\r\n', space: ' ', comma: ', '}

const tool: Tool = {
  id: 'file.paths',
  mount(root, context) {
    let between: keyof typeof marks = context.saved.between === 'space' || context.saved.between === 'comma' ? context.saved.between : 'line'
    let form = forms.find(item => item === context.saved.form) ?? 'windows', places: Place[] = [], version = 0
    const problem = errorLine(tr), status = state()
    const remember = () => context.save({between, form})
    const joinedText = (row: Row) => row.values.join(marks[between])
    const list = table<Row>({
      label: tr('list'), select: 'one',
      columns: [{id: 'form', title: tr('form'), text: row => tr('form.' + row.id), width: 'minmax(120px, 1fr)'}, {id: 'value', title: tr('value'), text: row => row.values.slice(0, 50).join('\n'), width: 'minmax(0, 4fr)', mono: true, cell: row => row.values[0]},
        {id: 'copy', title: '', text: () => '', width: '32px', cell: row => iconButton('ui.copy', tr('copy.form', {name: tr('form.' + row.id)}), () => void context.copy(joinedText(row)).then(() => { form = row.id; remember(); draw(); status.textContent = t('tools.copied') }).catch(problem.show), 14)}],
      onSelect: rows => { if (rows[0] && rows[0].id !== form) { form = rows[0].id; remember(); show() } },
      onOpen: row => void context.copy(joinedText(row)).then(() => { status.textContent = t('tools.copied') }).catch(problem.show)
    })
    const result = h('textarea', {class: 'field area paths-result', readonly: true, 'aria-label': tr('result'), spellcheck: 'false'})
    let rows: Row[] = []
    const show = () => { const row = rows.find(item => item.id === form) ?? rows[0]; result.value = row ? joinedText(row) : '' }
    const draw = () => {
      rows = forms.map(id => ({id, values: places.map(place => formed(place, id)).filter(Boolean)})).filter(row => row.values.length)
      list.update(rows)
      const row = rows.find(item => item.id === form)
      if (row) list.choose([row])
      show()
    }
    const read = async () => {
      const mine = ++version, paths = files.paths()
      problem.hide()
      places = paths.map(path => ({path, directory: false, exists: true, unc: '', short: ''}))
      for (const part of [list.element, line, result, bottom]) part.hidden = !paths.length
      draw()
      status.textContent = ''
      if (!paths.length) return
      try {
        const answer = await context.call<{items: Place[]}>('resolve', {paths})
        if (mine !== version) return
        places = answer.items
        const missing = places.filter(place => !place.exists).length
        status.textContent = missing ? tr('missing', {n: number(missing)}) : ''
        draw()
      } catch (error) {
        if (mine === version) problem.show(error)
      }
    }
    const files = source(context, {both: true, change: () => void read()})
    const line = options(field(tr('between'), select(tr('between'), (['line', 'space', 'comma'] as const).map(id => [id, tr('between.' + id)]), between, value => { between = value as typeof between; remember(); show() }, 140)))
    const bottom = foot(copyButton(context, () => result.value, {label: tr('copy')}), status)
    root.append(filePage(h('style', {}, '.tool-page.files > .paths-result { height: 84px; min-height: 84px; resize: vertical; } '), files.element, problem.element, list.element, line, result, bottom))
    void read()
  }
}

export default tool
