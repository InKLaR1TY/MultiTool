import {currentLanguage} from '../../../studio-ui/src/i18n'
import {fields, line, valueRows} from '../dev-view'
import strings from '../i18n/dev.server.json'
import {button, CallError, confirmDialog, errorLine, field, h, icon, number, page, size, style, table, texts, toggle, type Data, type Tool} from '../kit'

const tr = texts(strings)
const kept = 1000
interface Line {time: number, client: string, method: string, path: string, status: number, bytes: number}
interface Event extends Data {port: number, addresses: string[], log: never, requests: number}
const readable = (path: string) => {
  try { return decodeURIComponent(path).replace(/\p{C}/gu, '\uFFFD') } catch { return path }
}
const css = `
.server-folder { flex: 1 1 260px; }
.server-folder > div { display: flex; gap: 6px; }
.server-folder .field { flex: 1; min-width: 0; }
.server-port input { width: 92px; }
.tool-page > .server-log { min-height: 160px; }
`

const tool: Tool = {
  id: 'dev.server',
  mount(root, context) {
    style(css)
    const {saved} = context
    const options = {folder: typeof saved.folder === 'string' ? saved.folder : '', port: Number.isInteger(saved.port) ? Number(saved.port) : 8080, listing: saved.listing !== false}
    if (context.files[0]) options.folder = context.files[0]
    let lan = false, running: AbortController | undefined, port = 0, rows: Line[] = []
    const problem = errorLine(tr), status = h('span', {class: 'small muted', role: 'status'}, tr('stopped')), total = h('span', {class: 'small muted'})
    const folder = h('input', {type: 'text', class: 'field', readonly: true, 'aria-label': tr('folder'), placeholder: tr('none'), value: options.folder, title: options.folder})
    const entry = h('input', {type: 'text', class: 'field', inputmode: 'numeric', 'aria-label': tr('port'), maxlength: 5, value: String(options.port)})
    const take = (path?: string) => {
      if (!path || running) return
      options.folder = folder.value = folder.title = path
      problem.hide()
      keep()
      draw()
    }
    const pick = button(tr('choose'), () => { context.chooseFiles({folder: true}).then(files => take(files[0]), problem.show) }, {icon: 'ui.folder'})
    const listing = toggle(tr('listing'), options.listing, value => { options.listing = value; keep() })
    const network = toggle(tr('lan'), false, value => { lan = value; draw() })
    const start = button(tr('start'), () => void (running ? running.abort() : run()), {kind: 'primary'})
    const browse = button(tr('browse'), () => { context.call('browse', {port}).catch(problem.show) }, {icon: 'ui.external'})
    const warning = h('div', {class: 'notice warning'}, icon('ui.warning', 14), h('span', {}, tr('lan.note')))
    const addresses = valueRows(context, tr('addresses'), problem.show)
    const list = table<Line>({
      label: tr('log'), select: 'many', empty: tr('log.empty'),
      columns: [
        {id: 'time', title: tr('time'), text: row => new Date(row.time).toLocaleTimeString(currentLanguage()), width: '76px', compare: (a, b) => a.time - b.time},
        {id: 'status', title: tr('status'), text: row => String(row.status), width: '56px', align: 'right', compare: (a, b) => a.status - b.status},
        {id: 'path', title: tr('path'), text: row => `${row.method} ${readable(row.path)}`, width: 'minmax(0, 3fr)', mono: true},
        {id: 'size', title: tr('size'), text: row => size(row.bytes), width: '84px', align: 'right', compare: (a, b) => a.bytes - b.bytes},
        {id: 'client', title: tr('client'), text: row => row.client, width: 'minmax(0, 1fr)'}
      ]
    })
    list.element.classList.add('server-log')
    const keep = () => context.save({...options})
    const draw = () => {
      const on = !!running
      start.lastChild!.textContent = tr(on ? 'stop' : 'start')
      start.classList.toggle('primary', !on)
      start.classList.toggle('secondary', on)
      start.disabled = !options.folder
      pick.disabled = entry.disabled = listing.disabled = network.disabled = on
      browse.hidden = addresses.element.hidden = !on || !port
      warning.hidden = !lan
    }
    const receive = (event: Event) => {
      if (event.port) {
        port = event.port
        status.textContent = tr('running', {n: port})
        addresses.show([{label: tr('address.local'), value: `http://127.0.0.1:${port}/`}, ...event.addresses.map(address => ({label: tr('address.lan'), value: `http://${address}:${port}/`}))])
        draw()
      }
      const log = event.log as Line[] | undefined
      if (!log) return
      rows = [...log.reverse(), ...rows].slice(0, kept)
      list.update(rows)
      total.textContent = tr('total', {n: number(event.requests)})
    }
    const run = async () => {
      problem.hide()
      const wanted = Number(entry.value.trim())
      const good = Number.isInteger(wanted) && wanted > 0 && wanted < 65536
      entry.setAttribute('aria-invalid', String(!good))
      if (!good) { problem.show(new CallError('error.port')); entry.focus(); return }
      options.port = wanted
      keep()
      if (lan && !await confirmDialog({title: tr('lan.title'), text: tr('lan.text'), confirm: tr('lan.confirm'), danger: true})) return
      running = new AbortController()
      port = 0
      draw()
      try {
        await context.call('run', {...options, lan}, data => receive(data as Event), running.signal)
      } catch (error) {
        problem.show(error)
      } finally {
        running = undefined
        port = 0
        status.textContent = tr('stopped')
        draw()
      }
    }
    const place = field(tr('folder'), h('div', {}, folder, pick)), portField = field(tr('port'), entry)
    place.classList.add('server-folder')
    portField.classList.add('server-port')
    entry.addEventListener('keydown', event => { if (event.key === 'Enter' && !start.disabled) start.click() })
    root.addEventListener('dragover', event => { if (event.dataTransfer?.types.includes('Files')) event.preventDefault() })
    root.addEventListener('drop', event => {
      if (!event.dataTransfer?.files.length) return
      event.preventDefault()
      context.dropped(event.dataTransfer.files).then(files => take(files[0]), problem.show)
    })
    root.append(page(
      fields(place, portField), fields(field(tr('listing'), listing), field(tr('lan'), network), start, browse), problem.element, warning, h('div', {class: 'small muted'}, tr('note')), addresses.element, list.element,
      line(status, total, button(tr('clear'), () => { rows = []; list.update(rows) }, {small: true, kind: 'ghost'}))
    ))
    draw()
    ;(options.folder ? start : pick).focus()
  }
}

export default tool
