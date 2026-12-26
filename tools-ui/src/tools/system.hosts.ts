import {asBefore, flat, hostLine, hostsText, lineChanges, parseHosts, unended, validAddress, validName, withEndings, withLine, wrongLine, type HostLine} from '../hosts'
import strings from '../i18n/system.hosts.json'
import {button, confirmDialog, errorLine, field, h, page, segmented, select, table, texts, toggle, toolbar, type Tool} from '../kit'
import {formDialog, lineList, matches, plainInput, searchInput} from '../system'

const tr = texts(strings)
interface State {text: string, digest: string, copies: string[], folder: string}

const tool: Tool = {
  id: 'system.hosts',
  mount(root, context) {
    let state: State = {text: '', digest: '', copies: [], folder: ''}
    let lines: HostLine[] = [], text = '', view: 'list' | 'text' = 'list', search = ''
    const problem = errorLine(tr)
    const status = h('span', {class: 'small muted', role: 'status'})
    const list = table<HostLine>({
      label: tr('title'), select: 'one', empty: tr('empty'),
      columns: [
        {id: 'enabled', title: tr('enabled'), text: line => tr(line.enabled ? 'yes' : 'no'), width: '76px',
          cell: line => toggle(`${line.address} ${line.names.join(' ')}`, line.enabled, enabled => put(line, {...line, enabled}))},
        {id: 'address', title: tr('address'), text: line => line.address, mono: true, width: 'minmax(96px, 1fr)'},
        {id: 'names', title: tr('names'), text: line => line.names.join(' '), mono: true, width: 'minmax(0, 2fr)'},
        {id: 'comment', title: tr('comment'), text: line => line.comment, width: 'minmax(0, 1fr)'}
      ],
      onSelect: () => buttons(), onOpen: line => void edit(line)
    })
    const area = h('textarea', {class: 'field area', 'aria-label': tr('title'), spellcheck: 'false', oninput: () => { text = flat(state.text) === area.value ? state.text : withEndings(text, area.value); show() }})
    const change = h('button', {type: 'button', class: 'button secondary', onclick: () => void edit(list.selected()[0])}, tr('edit'))
    const remove = button(tr('remove'), () => {
      const line = list.selected()[0]
      lines = lines.filter(item => item !== line)
      text = unended(hostsText(lines), state.text)
      show()
    })
    const save = button(tr('save'), () => void write(), {kind: 'primary'})
    const drop = button(tr('drop'), () => { text = state.text; area.value = text; show() })
    const copies = h('span', {})
    const buttons = () => { change.disabled = remove.disabled = !list.selected().length }
    const show = () => {
      lines = parseHosts(text)
      const wrong = wrongLine(lines, state.text)
      const changed = text !== state.text
      save.disabled = !changed || wrong >= 0
      drop.disabled = !changed
      status.className = `small ${wrong >= 0 ? 'danger' : 'muted'}`
      status.textContent = wrong >= 0 ? tr('hosts.line') + ` (${wrong + 1})` : changed ? tr('unsaved') : ''
      filter()
    }
    const filter = () => {
      list.update(lines.filter(line => line.kind === 'entry' && matches(search, line.address, ...line.names, line.comment)))
      buttons()
    }
    const put = (old: HostLine | undefined, next: Pick<HostLine, 'enabled' | 'address' | 'names' | 'comment'>) => {
      const made = hostLine(next, old?.raw)
      const line = old ? asBefore(made, lines.indexOf(old), parseHosts(state.text)) : made
      lines = old ? lines.map(item => item === old ? line : item) : withLine(lines, line)
      text = unended(hostsText(lines), state.text)
      show()
      list.choose(lines.filter(item => item.raw.trim() === line.raw.trim()).slice(-1))
    }
    const edit = async (old?: HostLine) => {
      const address = plainInput(tr('address'), old?.address ?? '127.0.0.1', {mono: true})
      const names = plainInput(tr('names'), old?.names.join(' ') ?? '', {mono: true, placeholder: 'site.test www.site.test'})
      const comment = plainInput(tr('comment'), old?.comment ?? '')
      const words = () => names.value.trim().split(/\s+/).filter(Boolean)
      const good = await formDialog({
        title: tr(old ? 'edit.title' : 'add.title'), confirm: tr('done'), cancel: tr('tools.cancel'),
        body: h('div', {class: 'tool-page'}, field(tr('address'), address), field(tr('names'), names), field(tr('comment'), comment)),
        check: () => !validAddress(address.value.trim()) ? tr('wrong.address') : !words().length || !words().every(validName) ? tr('wrong.names') : words().length > 9 ? tr('wrong.many') : undefined
      })
      if (good) put(old, {enabled: old?.enabled ?? true, address: address.value.trim(), names: words(), comment: comment.value.trim()})
    }
    const accept = (next: State) => {
      state = next
      text = area.value = state.text
      copies.replaceChildren(...state.copies.length ? [select(tr('copies'), [['', tr('copies')], ...state.copies.map((name): [string, string] => [name, name.replace(/^hosts-|\.txt$/g, '')])], '', name => void take(name), 200)] : [])
      show()
    }
    const take = async (name: string) => {
      if (!name) return
      problem.hide()
      try {
        text = area.value = (await context.call<{text: string}>('copy', {name})).text
        show()
      } catch (error) {
        problem.show(error)
      }
    }
    const read = async () => {
      problem.hide()
      try { accept(await context.call<State>('read')) } catch (error) { problem.show(error) }
    }
    const write = async () => {
      const details = lineList(lineChanges(state.text, text))
      if (!await confirmDialog({title: tr('ask'), text: tr('ask.text', {folder: state.folder}), details, confirm: tr('save')})) return
      problem.hide()
      save.disabled = true
      try {
        accept(await context.call<State>('write', {text, digest: state.digest}))
        status.textContent = tr('saved')
      } catch (error) {
        problem.show(error)
        save.disabled = false
      }
    }
    const own = toolbar(button(tr('add'), () => void edit(), {icon: 'ui.plus'}), change, remove)
    const choose = (next: 'list' | 'text') => {
      view = next
      list.element.hidden = own.hidden = finder.hidden = view !== 'list'
      area.hidden = view !== 'text'
      area.value = text
      list.refresh()
    }
    const finder = searchInput(tr('search'), value => { search = value; filter() })
    root.append(page(
      toolbar(segmented(tr('view'), [['list', tr('list')], ['text', tr('text')]], view, choose), finder, copies),
      problem.element, list.element, area, own, toolbar(save, drop, status)
    ))
    choose('list')
    void read()
  }
}

export default tool
