import strings from '../i18n/system.network.json'
import {button, copyButton, errorLine, field, h, number, page, progressLine, segmented, select, style, table, texts, toolbar, type Tool} from '../kit'
import {cleanHost, pingSummary, type Ping, type Times} from '../network'
import {plainInput} from '../system'

const tr = texts(strings)
interface Adapter {name: string, device: string, kind: string, up: boolean, speed: number, addresses: string[], gateways: string[], dns: string[], physical: string, automatic: boolean}
interface Answer {type: string, value: string, ttl: number}
const views = ['adapters', 'ping', 'dns', 'address'] as const
type View = typeof views[number]
const css = `
.net-view { flex: 1; min-height: 0; overflow-y: auto; display: flex; flex-direction: column; gap: 12px; padding: 2px; }
.net-view > .grid { flex: 1; }
.net-view > .toolbar { margin: 0; align-items: flex-end; }
.net-adapter { padding-bottom: 12px; border-bottom: var(--line) solid var(--border); }
.net-adapter.off { color: var(--textMuted); }
.net-adapter dl { margin: 6px 0 0; display: grid; grid-template-columns: minmax(88px, 140px) minmax(0, 1fr); gap: 2px 16px; }
.net-adapter dt { color: var(--textMuted); }
.net-adapter dd { margin: 0; user-select: text; overflow-wrap: anywhere; }
.net-host { flex: 1 1 200px; min-width: 0; }
.net-result { font-size: var(--type-20); user-select: text; overflow-wrap: anywhere; }
`

const tool: Tool = {
  id: 'system.network',
  mount(root, context) {
    let view: View = views.find(item => item === context.saved.view) ?? 'adapters'
    const problem = errorLine(tr)
    const status = h('span', {class: 'small muted', role: 'status'})
    const failed = (error: unknown) => problem.show(error)
    const row = (label: string, values: string[]) => values.some(Boolean) ? [h('dt', {}, label), h('dd', {}, values.filter(Boolean).join(', '))] : []
    const speed = (bits: number) => !bits ? '' : bits >= 1e9 ? `${number(bits / 1e9, 1)} ${tr('gigabit')}` : `${number(bits / 1e6)} ${tr('megabit')}`

    const cards = h('div', {class: 'net-view'})
    const read = async () => {
      problem.hide()
      try {
        const {items} = await context.call<{items: Adapter[]}>('adapters')
        cards.replaceChildren(...items.map(item => h('section', {class: `net-adapter${item.up ? '' : ' off'}`},
          h('h2', {}, item.name), h('p', {class: 'small muted'}, [item.device, tr('kind.' + item.kind), tr(item.up ? 'up' : 'down'), speed(item.speed)].filter(Boolean).join(', ')),
          item.up && h('dl', {},
            ...row('IPv4', item.addresses.filter(text => !text.includes(':'))), ...row('IPv6', item.addresses.filter(text => text.includes(':'))),
            ...row(tr('gateway'), item.gateways), ...row('DNS', item.dns), ...row('MAC', [item.physical]), ...row(tr('settings'), [tr(item.automatic ? 'automatic' : 'manual')])))),
        ...items.length ? [] : [h('p', {class: 'small muted'}, tr('no_adapters'))])
      } catch (error) {
        failed(error)
      }
    }

    const line = progressLine()
    const pingHost = plainInput(tr('host'), '', {placeholder: 'example.com'})
    const pings = h('div', {role: 'status'})
    const showPing = ({address, times}: Ping, done: boolean) => {
      const {lost, low, middle, high} = pingSummary(times as Times)
      pings.replaceChildren(h('p', {}, tr('answers', {address})), ...times.map((time, index) => h('p', {class: time === null ? 'danger' : ''}, `${index + 1}. ${time === null ? tr('lost') : tr('time', {n: time})}`)),
        ...done ? [h('p', {}, lost === times.length ? tr('silent') : tr('summary', {low, middle, high, lost, count: times.length}))] : [])
    }
    const ping = async () => {
      const host = cleanHost(pingHost.value)
      if (!host || line.busy()) return
      problem.hide()
      pings.replaceChildren()
      try {
        showPing(await line.run(signal => context.call<Ping>('ping', {host}, data => showPing(data as unknown as Ping, false), signal)), true)
      } catch (error) {
        failed(error)
      }
    }

    let type = 'A', order = 0
    const dnsHost = plainInput(tr('host'), '', {placeholder: 'example.com'})
    const records = table<Answer>({
      label: tr('records'), empty: tr('records.empty'), onOpen: item => void context.copy(item.value).then(() => { status.textContent = tr('tools.copied') }, failed),
      columns: [
        {id: 'type', title: tr('type'), text: item => item.type, width: '72px'},
        {id: 'value', title: tr('value'), text: item => item.value, mono: true},
        {id: 'ttl', title: tr('ttl'), text: item => number(item.ttl), width: '96px', align: 'right', compare: (a, b) => a.ttl - b.ttl}
      ]
    })
    const lookup = async () => {
      const host = cleanHost(dnsHost.value), mine = ++order
      if (!host) return
      problem.hide()
      status.textContent = ''
      records.update([])
      try {
        const {items} = await context.call<{items: Answer[]}>('lookup', {host, type})
        if (mine !== order) return
        records.update(items)
        if (!items.length) status.textContent = tr('no_records')
      } catch (error) {
        if (mine === order) failed(error)
      }
    }
    const flush = button(tr('flush'), async () => {
      problem.hide()
      try {
        await context.call('flush')
        status.textContent = tr('flushed')
      } catch (error) {
        failed(error)
      }
    })

    let outer = ''
    const result = h('div', {role: 'status'})
    const copy = copyButton(context, () => outer)
    copy.hidden = true
    const ask = button(tr('ask'), async () => {
      problem.hide()
      ask.disabled = true
      try {
        const {four, six} = await context.call<{four: string, six: string}>('address')
        outer = [four, six].filter(Boolean).join('\r\n')
        copy.hidden = false
        result.replaceChildren(...[four, six].filter(Boolean).map(text => h('p', {class: 'net-result'}, text)))
      } catch (error) {
        failed(error)
      } finally {
        ask.disabled = false
      }
    }, {kind: 'primary'})

    const enter = (input: HTMLInputElement, action: () => void) => input.addEventListener('keydown', event => { if (event.key === 'Enter') { event.preventDefault(); action() } })
    enter(pingHost, () => void ping())
    enter(dnsHost, () => void lookup())
    const host = (input: HTMLInputElement) => { const box = field(tr('host'), input); box.classList.add('net-host'); return box }
    const panels: Record<View, HTMLElement> = {
      adapters: h('div', {class: 'net-view'}, cards, toolbar(button(tr('refresh'), () => void read()))),
      ping: h('div', {class: 'net-view'}, toolbar(host(pingHost), button(tr('ping'), () => void ping(), {kind: 'primary'})), line.element, pings),
      dns: h('div', {class: 'net-view'}, toolbar(host(dnsHost), field(tr('type'), select(tr('type'), ['A', 'AAAA', 'CNAME', 'MX', 'NS', 'TXT', 'PTR'].map(item => [item, item]), type, value => { type = value }, 96)),
        button(tr('lookup'), () => void lookup(), {kind: 'primary'})), records.element, h('p', {class: 'small muted'}, tr('dns.hint')), toolbar(flush, status)),
      address: h('div', {class: 'net-view'}, h('p', {}, tr('address.note')), toolbar(ask, copy), result)
    }
    const show = (next: View) => {
      view = next
      problem.hide()
      for (const name of views) panels[name].hidden = name !== view
      records.refresh()
      if (view === 'adapters') void read()
    }
    style(css)
    root.append(page(toolbar(segmented(tr('view'), views.map(name => [name, tr('view.' + name)]), view, next => { context.save({view: next}); show(next) })), problem.element, ...Object.values(panels)))
    show(view)
    return line.cancel
  }
}

export default tool
