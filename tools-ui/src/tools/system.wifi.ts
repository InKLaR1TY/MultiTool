import strings from '../i18n/system.wifi.json'
import {button, errorLine, h, page, table, texts, toolbar, type Tool} from '../kit'
import {encodeQr} from '../qr'
import {svg, wifi} from '../qr-content'
import {matches, searchInput} from '../system'

const tr = texts(strings)
interface Network {device: string, profile: string, ssid: string, security: string, hidden: boolean, has_key: boolean, current: boolean}
const names: Record<string, string> = {open: 'open', WEP: 'WEP', WPAPSK: 'WPA', WPA2PSK: 'WPA2', WPA3SAE: 'WPA3', WPA: 'work', WPA2: 'work', WPA3: 'work', WPA3ENT: 'work', WPA3ENT192: 'work', OWE: 'OWE'}
const shownFor = 60000

const tool: Tool = {
  id: 'system.wifi',
  mount(root, context) {
    let networks: Network[] = [], search = '', order = 0, busy = false
    let timer: ReturnType<typeof setTimeout> | undefined
    const problem = errorLine(tr)
    const status = h('span', {class: 'small muted', role: 'status'})
    const security = ({security}: Network) => {
      const name = names[security] ?? security
      return name === 'open' || name === 'work' ? tr('security.' + name) : name
    }
    const list = table<Network>({
      label: tr('title'), select: 'one', empty: tr('empty'),
      columns: [
        {id: 'ssid', title: tr('network'), text: item => item.ssid + (item.current ? ` (${tr('current')})` : ''), width: 'minmax(0, 2fr)'},
        {id: 'security', title: tr('security'), text: security, width: 'minmax(0, 1fr)'},
        {id: 'hidden', title: tr('hidden'), text: item => item.hidden ? tr('yes') : '', width: '96px'}
      ],
      onSelect: () => hide()
    })
    const field = h('output', {class: 'field mono', 'aria-label': tr('password')})
    Object.assign(field.style, {flex: '1 1 200px', display: 'flex', alignItems: 'center', minWidth: '0', height: 'auto', minHeight: 'var(--v-32)', userSelect: 'text', overflowWrap: 'anywhere'})
    const show = button(tr('show'), () => { if (field.textContent) hide(); else void ask(key => reveal(key)) }, {kind: 'primary'})
    const copy = button(tr('copy'), () => void ask(async key => {
      await context.copy(key, true)
      status.textContent = tr('copied')
    }))
    const picture = h('div', {role: 'img', 'aria-label': tr('qr'), hidden: true})
    Object.assign(picture.style, {width: '200px', height: '200px', flex: 'none', alignSelf: 'center'})
    const free = (item?: Network) => item?.security === 'open' || item?.security === 'OWE'
    const code = button(tr('qr'), () => {
      const item = list.selected()[0]
      if (!picture.hidden) hide()
      else if (free(item)) draw(item, '')
      else void ask(key => draw(item, key))
    })
    const buttons = () => {
      const item = list.selected()[0]
      show.disabled = copy.disabled = busy || !item?.has_key
      code.disabled = busy || !item || !free(item) && (!item.has_key || names[item.security] === 'work')
    }
    const hide = () => {
      ++order
      clearTimeout(timer)
      field.textContent = status.textContent = ''
      picture.replaceChildren()
      picture.hidden = true
      code.textContent = tr('qr')
      show.textContent = tr('show')
      buttons()
    }
    const reveal = (key: string) => {
      field.textContent = key
      show.textContent = tr('hide')
      clearTimeout(timer)
      timer = setTimeout(hide, shownFor)
    }
    const draw = (item: Network, key: string) => {
      const text = wifi({name: item.ssid, password: key, security: free(item) ? 'nopass' : item.security === 'WEP' ? 'WEP' : 'WPA', hidden: item.hidden})
      const image = new DOMParser().parseFromString(svg(encodeQr(text), {size: 200, margin: 4, dark: '#000000', light: '#ffffff'}), 'image/svg+xml')
      picture.replaceChildren(document.importNode(image.documentElement, true))
      picture.hidden = false
      code.textContent = tr('qr.hide')
      status.textContent = tr('qr.hint')
      clearTimeout(timer)
      timer = setTimeout(hide, shownFor)
    }
    const ask = async (use: (key: string) => unknown) => {
      const {device, profile} = list.selected()[0], mine = ++order
      problem.hide()
      busy = true
      buttons()
      try {
        const {key} = await context.call<{key: string}>('password', {device, profile})
        if (mine === order) await use(key)
      } catch (error) {
        if (mine === order) problem.show(error)
      } finally {
        busy = false
        buttons()
      }
    }
    const filter = () => { list.update(networks.filter(item => matches(search, item.ssid))); buttons() }
    const read = async () => {
      hide()
      problem.hide()
      try {
        networks = (await context.call<{items: Network[]}>('list')).items.sort((a, b) => Number(b.current) - Number(a.current))
        filter()
        list.choose(networks.filter(item => item.current).slice(0, 1))
      } catch (error) {
        problem.show(error)
      }
    }
    buttons()
    root.append(page(toolbar(searchInput(tr('search'), value => { search = value; filter() }), button(tr('refresh'), () => void read())), problem.element, list.element,
      picture, toolbar(field, show, copy, code, status), h('p', {class: 'small muted'}, tr('hint'))))
    void read()
    return hide
  }
}

export default tool
