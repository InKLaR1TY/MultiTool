import strings from '../i18n/file.join.json'
import {t} from '../../../studio-ui/src/i18n'
import {joined, nameOf, parts} from '../filenames'
import {filePage, foot, fraction, options, progressText, source, state, target} from '../files'
import {button, errorLine, field, h, icon, number, progressLine, size, table, textInput, texts, type Tool} from '../kit'

const tr = texts(strings)
interface Found {folder: string, name: string, parts: {path: string, number: number, size: number}[], missing: string[], size: number, uneven: boolean, uncertain: boolean, checksum: boolean, exists: boolean}
interface Row {number: number, name: string, size: number, missing: boolean}

const tool: Tool = {
  id: 'file.join',
  mount(root, context) {
    let found: Found | undefined, name = '', made = ''
    const problem = errorLine(tr), work = progressLine(), status = state(), notes = h('div', {class: 'file-report'})
    const list = table<Row>({
      label: tr('list'),
      columns: [{id: 'number', title: tr('number'), text: row => String(row.number), width: '56px', align: 'right', compare: (a, b) => a.number - b.number},
        {id: 'name', title: t('files.name'), text: row => row.name, cell: row => row.missing ? h('span', {class: 'danger'}, row.name) : row.name},
        {id: 'state', title: '', text: row => tr(row.missing ? 'missing' : 'present'), width: '110px', cell: row => h('span', {class: row.missing ? 'danger' : 'muted'}, tr(row.missing ? 'missing' : 'present'))},
        {id: 'size', title: t('files.size'), text: row => row.missing ? '' : size(row.size), width: '90px', align: 'right', compare: (a, b) => a.size - b.size}]
    })
    const note = (key: string, kind: string, values = {}) => h('p', {class: 'notice ' + kind}, icon(kind === 'danger' ? 'ui.error' : kind === 'warning' ? 'ui.warning' : 'ui.info', 14), h('span', {}, tr(key, values)))
    const show = () => {
      const ready = !!found
      for (const part of [list.element, line, bottom]) part.hidden = !ready
      main.disabled = !found || found.missing.length > 0 || !name || work.busy()
    }
    const find = async () => {
      found = undefined
      made = ''
      reveal.hidden = true
      problem.hide()
      notes.replaceChildren()
      const path = files.paths()[0]
      if (path) try {
        found = await context.call<Found>('find', {path})
        const rows: Row[] = [...found.parts.map(part => ({number: part.number, name: nameOf(part.path), size: part.size, missing: false})),
          ...found.missing.map(missing => ({number: Number(missing.slice(missing.lastIndexOf('.') + 1)), name: missing, size: 0, missing: true}))]
        list.update(rows.sort((a, b) => a.number - b.number))
        const {stem, extension} = parts(found.name)
        name = found.exists ? `${stem} (2)${extension && '.' + extension}` : found.name
        line.replaceChildren(field(tr('name'), textInput(tr('name'), name, value => { name = value; show() }, {width: 280, limit: 255})), place.element)
        notes.replaceChildren(...[found.missing.length > 0 && note('missing.list', 'danger', {names: found.missing.slice(0, 20).join(', ') + (found.missing.length > 20 ? '…' : '')}), found.uneven && note('uneven', 'warning'),
          found.uncertain && note('uncertain', 'warning'), found.checksum && note('checksum', 'muted')].filter((item): item is HTMLParagraphElement => !!item))
        status.textContent = tr('found', {n: number(found.parts.length), size: size(found.size)})
      } catch (error) {
        problem.show(error)
      }
      show()
    }
    const run = async () => {
      if (!found) return
      problem.hide()
      main.disabled = true
      try {
        const answer = await work.run(signal => context.call<{path: string, checked: boolean}>('run', {path: files.paths()[0], target: joined(place.folder() || found!.folder, name)},
          data => work.show(progressText(data, true), fraction(data)), signal))
        made = answer.path
        reveal.hidden = false
        status.textContent = [tr('done', {path: made}), answer.checked && tr('checked')].filter(Boolean).join('. ')
      } catch (error) {
        problem.show(error)
      }
      show()
    }
    const files = source(context, {many: false, label: tr('drop'), change: () => void find()})
    const place = target(context, problem.show)
    const line = options()
    const main = button(tr('run'), () => void run(), {kind: 'primary', disabled: true})
    const reveal = button(t('files.open_place'), () => void context.showFile(made).catch(problem.show))
    const bottom = foot(main, button(tr('again'), () => void find(), {icon: 'ui.reset'}), reveal, status)
    root.append(filePage(files.element, line, notes, problem.element, work.element, list.element, bottom))
    void find()
    return () => work.cancel()
  }
}

export default tool
