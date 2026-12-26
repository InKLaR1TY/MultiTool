import strings from '../i18n/system.startup.json'
import {button, confirmDialog, errorLine, h, page, style, table, texts, toggle, toolbar, type Tool} from '../kit'
import {matches, searchInput} from '../system'

const tr = texts(strings)
interface Item {source: string, machine: boolean, name: string, command: string, program: string, title: string, missing: boolean, enabled: boolean}

const css = `
@media (max-width: 640px) {
  .startup { --columns: 40px minmax(0, 1.2fr) minmax(0, 1fr) !important; }
  .startup :is(.grid-title, .grid-cell):nth-child(3) { display: none; }
}
`

const tool: Tool = {
  id: 'system.startup',
  mount(root, context) {
    let items: Item[] = [], search = ''
    const problem = errorLine(tr)
    const title = (item: Item) => item.title || item.name.replace(/\.(lnk|exe|url)$/i, '')
    const list = table<Item>({
      label: tr('title'), select: 'one', empty: tr('empty'),
      columns: [
        {id: 'enabled', title: tr('enabled'), text: item => tr(item.enabled ? 'yes' : 'no'), width: '76px', cell: item => toggle(title(item), item.enabled, next => change(item, next))},
        {id: 'title', title: tr('program'), text: title, width: 'minmax(0, 1fr)'},
        {id: 'source', title: tr('source'), text: item => tr('source.' + item.source), width: 'minmax(0, 150px)'},
        {id: 'command', title: tr('command'), text: item => item.command, width: 'minmax(0, 1.6fr)',
          cell: item => item.missing ? h('span', {class: 'danger'}, `${tr('missing')}: ${item.command}`) : item.command}
      ],
      onSelect: () => buttons()
    })
    const place = button(tr('tools.show_file'), async () => {
      problem.hide()
      try { await context.showFile(list.selected()[0].program) } catch (error) { problem.show(error) }
    })
    const buttons = () => { const item = list.selected()[0]; place.disabled = !item?.program || item.missing }
    const accept = (next: Item[]) => {
      const chosen = list.selected()[0]
      items = next
      filter()
      if (chosen) list.choose(items.filter(item => item.source === chosen.source && item.name === chosen.name))
    }
    const filter = () => { list.update(items.filter(item => matches(search, title(item), item.name, item.command))); buttons() }
    const read = async () => {
      problem.hide()
      try { accept((await context.call<{items: Item[]}>('list')).items) } catch (error) { problem.show(error) }
    }
    const change = async (item: Item, enabled: boolean) => {
      const sure = await confirmDialog({title: tr(enabled ? 'ask.on' : 'ask.off', {name: title(item)}), text: `${tr(enabled ? 'ask.on.text' : 'ask.off.text')}${item.machine ? ' ' + tr('ask.machine') : ''}`, confirm: tr(enabled ? 'on' : 'off')})
      if (!sure) return false
      problem.hide()
      try {
        accept((await context.call<{items: Item[]}>('switch', {source: item.source, name: item.name, enabled})).items)
        return true
      } catch (error) {
        problem.show(error)
        return false
      }
    }
    buttons()
    style(css)
    list.element.classList.add('startup')
    root.append(page(toolbar(searchInput(tr('search'), value => { search = value; filter() }), button(tr('refresh'), () => void read())), problem.element, list.element,
      toolbar(place), h('p', {class: 'small muted'}, tr('hint'))))
    void read()
  }
}

export default tool
