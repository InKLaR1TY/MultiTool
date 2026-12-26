import strings from '../i18n/system.processes.json'
import {button, errorLine, h, number, page, segmented, size, style, table, texts, toolbar, type Tool} from '../kit'
import {closeProcesses, processKey, usage, type Sample} from '../processes'
import {kept, matches, poll, searchInput} from '../system'

const tr = texts(strings)
interface Item {pid: number, name: string, started: string, cpu: number, memory: number, path: string, title: string, load: number}

const css = `
@media (max-width: 640px) {
  .processes { --columns: minmax(0, 1fr) 56px 60px 84px !important; }
  .processes :is(.grid-title, .grid-cell):nth-child(5) { display: none; }
}
`

const tool: Tool = {
  id: 'system.processes',
  mount(root, context) {
    const known = new Map<string, Item>()
    let items: Item[] = [], sample: Sample | undefined, search = '', apps = context.saved.apps === true
    const problem = errorLine(tr)
    const status = h('span', {class: 'small muted', role: 'status'})
    const total = h('span', {class: 'small muted'})
    const list = table<Item>({
      label: tr('title'), select: 'many', empty: tr('empty'),
      columns: [
        {id: 'name', title: tr('name'), text: item => item.title ? `${item.name}: ${item.title}` : item.name, width: 'minmax(120px, 1.4fr)'},
        {id: 'pid', title: 'PID', text: item => String(item.pid), width: '60px', align: 'right', compare: (a, b) => a.pid - b.pid},
        {id: 'cpu', title: tr('cpu'), text: item => number(item.load, 1) + ' %', width: '64px', align: 'right', compare: (a, b) => a.load - b.load || a.memory - b.memory},
        {id: 'memory', title: tr('memory'), text: item => size(item.memory), width: '76px', align: 'right', compare: (a, b) => a.memory - b.memory},
        {id: 'path', title: tr('path'), text: item => item.path, width: 'minmax(0, 1.4fr)'}
      ],
      onSelect: () => buttons()
    })
    const close = button(tr('tools.process.close'), async () => {
      problem.hide()
      status.textContent = await closeProcesses(context, list.selected(), problem.show)
      void live.now()
    }, {kind: 'danger'})
    const place = button(tr('tools.show_file'), async () => {
      problem.hide()
      try { await context.showFile(list.selected()[0].path) } catch (error) { problem.show(error) }
    })
    const buttons = () => {
      const chosen = list.selected()
      close.disabled = !chosen.length
      place.disabled = chosen.length !== 1 || !chosen[0].path
    }
    const filter = () => { list.update(items.filter(item => (!apps || item.title) && matches(search, item.name, String(item.pid), item.title, item.path))); buttons() }
    const read = async () => {
      try {
        const answer = await context.call<{items: Item[], time: number, cores: number}>('list')
        const next: Sample = {time: answer.time, cores: answer.cores, cpu: new Map(answer.items.map(item => [processKey(item), item.cpu]))}
        for (const item of answer.items) item.load = usage(sample, next, processKey(item))
        sample = next
        items = kept(known, answer.items, processKey)
        total.textContent = tr('total', {count: number(items.length), cpu: number(Math.min(100, items.reduce((sum, item) => sum + item.load, 0)))})
        filter()
      } catch (error) {
        problem.show(error)
      }
    }
    list.sort('memory', true)
    buttons()
    style(css)
    list.element.classList.add('processes')
    root.append(page(
      toolbar(segmented(tr('show'), [['all', tr('all')], ['apps', tr('apps')]], apps ? 'apps' : 'all', value => { apps = value === 'apps'; context.save({apps}); filter() }),
        searchInput(tr('search'), value => { search = value; filter() }), total),
      problem.element, list.element, toolbar(close, place, status)))
    const live = poll(read, 2000)
    return live.stop
  }
}

export default tool
