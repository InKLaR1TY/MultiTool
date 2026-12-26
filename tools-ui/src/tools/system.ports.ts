import strings from '../i18n/system.ports.json'
import {button, errorLine, h, page, segmented, style, table, texts, toolbar, type Tool} from '../kit'
import {endpoint, findPorts, portKey, type Port} from '../ports'
import {closeProcesses} from '../processes'
import {kept, poll, searchInput} from '../system'

const tr = texts(strings)

const css = `
.ports.listening { --columns: 56px 44px minmax(110px, 1fr) minmax(0, 1fr) !important; }
.ports.listening :is(.grid-title, .grid-cell):nth-child(n + 5) { display: none; }
@media (max-width: 640px) {
  .ports:not(.listening) { --columns: 56px 44px minmax(0, 1fr) minmax(0, 1fr) !important; }
  .ports:not(.listening) :is(.grid-title, .grid-cell):is(:nth-child(4), :nth-child(6)) { display: none; }
}
`

const tool: Tool = {
  id: 'system.ports',
  mount(root, context) {
    const known = new Map<string, Port>()
    let items: Port[] = [], search = '', listening = context.saved.all !== true
    const problem = errorLine(tr)
    const status = h('span', {class: 'small muted', role: 'status'})
    const list = table<Port>({
      label: tr('title'), select: 'one', empty: tr('empty'),
      columns: [
        {id: 'port', title: tr('port'), text: item => String(item.port), width: '56px', align: 'right', compare: (a, b) => a.port - b.port || a.protocol.localeCompare(b.protocol)},
        {id: 'protocol', title: tr('protocol'), text: item => item.protocol, width: '44px'},
        {id: 'name', title: tr('process'), text: item => `${item.name || tr('unknown')} (${item.pid})`, width: 'minmax(110px, 1.2fr)'},
        {id: 'local', title: tr('local'), text: item => item.local, mono: true, width: 'minmax(0, 1fr)'},
        {id: 'remote', title: tr('remote'), text: item => endpoint(item.remote, item.remote_port), mono: true, width: 'minmax(0, 1.2fr)'},
        {id: 'state', title: tr('state'), text: item => item.protocol === 'UDP' || !item.state ? '' : tr('state.' + item.state), width: 'minmax(0, 96px)'}
      ],
      onSelect: () => buttons()
    })
    const close = button(tr('close'), async () => {
      problem.hide()
      status.textContent = await closeProcesses(context, list.selected(), problem.show)
      void live.now()
    }, {kind: 'danger'})
    const place = button(tr('tools.show_file'), async () => {
      problem.hide()
      try { await context.showFile(list.selected()[0].path) } catch (error) { problem.show(error) }
    })
    const buttons = () => {
      const item = list.selected()[0]
      close.disabled = !item?.started
      place.disabled = !item?.path
    }
    const filter = () => { list.element.classList.toggle('listening', listening); list.update(findPorts(items, search, listening)); buttons() }
    const read = async () => {
      try {
        items = kept(known, (await context.call<{items: Port[]}>('list')).items, portKey)
        filter()
      } catch (error) {
        problem.show(error)
      }
    }
    style(css)
    list.element.classList.add('ports')
    list.sort('port')
    buttons()
    root.append(page(
      toolbar(segmented(tr('show'), [['listen', tr('listen')], ['all', tr('all')]], listening ? 'listen' : 'all', value => { listening = value === 'listen'; context.save({all: !listening}); filter() }),
        searchInput(tr('search'), value => { search = value; filter() })),
      problem.element, list.element, toolbar(close, place, status), h('p', {class: 'small muted'}, tr('hint'))))
    const live = poll(read, 3000)
    return live.stop
  }
}

export default tool
