import {areaInput} from '../forms'
import strings from '../i18n/help.qr.json'
import {button, errorLine, field, h, icon, page, segmented, select, style, texts, toggle, toolbar, type Child, type Tool} from '../kit'
import {encodeQr, type QrLevel} from '../qr'
import {contact, mail, readable, svg, wifi, type Contact, type Mail, type Wifi} from '../qr-content'

type Kind = 'text' | 'wifi' | 'contact' | 'mail'

const tr = texts(strings)
const css = `
.qr { flex: 1; min-height: 0; display: grid; grid-template-columns: minmax(0, 1fr) minmax(200px, 320px); gap: 20px; align-items: start; overflow-y: auto; padding: 2px; }
.qr-form, .qr-view { display: flex; flex-direction: column; gap: 12px; min-width: 0; }
.qr-form .field { width: 100%; }
.qr-form .toolbar { margin: 0; align-items: flex-end; }
.qr-pair { display: grid; grid-template-columns: repeat(auto-fit, minmax(150px, 1fr)); gap: 12px; }
.qr-picture { aspect-ratio: 1; display: grid; place-items: center; border: var(--line) solid var(--border); border-radius: var(--control-radius); overflow: hidden; }
.qr-picture svg { width: 100%; height: 100%; }
.qr-picture .empty { padding: 16px; text-align: center; }
.qr-check { display: flex; align-items: center; gap: 8px; }
.qr-colour { width: 56px; height: 32px; padding: 3px; }
.qr-form p { margin: 0; }
.qr-status { flex: none; display: flex; align-items: center; gap: 12px; min-height: 28px; overflow-wrap: anywhere; }
@media (max-width: 640px) { .qr { grid-template-columns: minmax(0, 1fr); } .qr-view { order: -1; } .qr-picture { width: 200px; justify-self: center; align-self: center; } }
`

const tool: Tool = {
  id: 'help.qr',
  mount(root, context) {
    style(css)
    const saved = context.saved
    const pick = <T extends string>(value: unknown, known: readonly T[], other: T) => known.includes(value as T) ? value as T : other
    const colour = (value: unknown, other: string) => typeof value === 'string' && /^#[\da-f]{6}$/i.test(value) ? value : other
    const kinds = ['text', 'wifi', 'contact', 'mail'] as const, levels = ['L', 'M', 'Q', 'H'] as const
    let kind: Kind = context.text ? 'text' : pick(saved.kind, kinds, 'text')
    const look = {
      level: pick(saved.level, levels, 'M') as QrLevel, size: pick(saved.size, ['256', '512', '1024', '2048'], '1024'), margin: pick(saved.margin, ['4', '2', '0'], '4'),
      dark: colour(saved.dark, '#000000'), light: colour(saved.light, '#ffffff')
    }
    const remember = () => context.save({kind, ...look})
    const network: Wifi = {name: '', password: '', security: 'WPA', hidden: false}
    const person: Contact = {first: '', last: '', company: '', position: '', phone: '', mail: '', site: '', address: ''}
    const letter: Mail = {to: '', subject: '', text: ''}
    let plain = context.text.slice(0, 5000), rows: boolean[][] | undefined
    const problem = errorLine(tr)
    const warning = h('div', {class: 'notice warning', role: 'status', hidden: true})
    const picture = h('div', {class: 'qr-picture', role: 'img', 'aria-label': tr('preview')})
    const status = h('div', {class: 'small qr-status', role: 'status'})
    const inputs = h('div', {class: 'qr-form'})

    const content = () => kind === 'text' ? plain : kind === 'wifi' ? network.name && (network.security === 'nopass' || network.password) ? wifi(network) : ''
      : kind === 'contact' ? Object.values(person).some(value => value.trim()) ? contact(person) : '' : letter.to.trim() ? mail(letter) : ''
    const draw = () => {
      problem.hide()
      status.replaceChildren()
      rows = undefined
      const text = content()
      if (text) try { rows = encodeQr(text, look.level) } catch (error) {
        if (!(error instanceof RangeError)) throw error
        problem.element.hidden = false
        problem.element.querySelector('span')!.textContent = tr(error.message)
      }
      if (rows) picture.innerHTML = svg(rows, {size: 300, margin: Number(look.margin), dark: look.dark, light: look.light})
      else picture.replaceChildren(h('div', {class: 'empty'}, tr('empty')))
      const advice = !readable(look.dark, look.light) ? 'contrast' : look.margin === '0' ? 'narrow' : ''
      warning.hidden = !rows || !advice
      if (advice) warning.replaceChildren(icon('ui.warning', 14), h('span', {}, tr(advice)))
      for (const action of actions) action.disabled = !rows
    }
    const line = <K extends string>(target: Record<K, string>, name: K, label: string, options: {type?: string, limit?: number} = {}) => {
      const input = h('input', {type: options.type ?? 'text', class: 'field', 'aria-label': label, value: target[name], maxlength: options.limit ?? 300, autocomplete: 'off', spellcheck: 'false'})
      input.addEventListener('input', () => { target[name] = input.value; draw() })
      return input
    }
    const area = (value: string, label: string, rowsShown: number, change: (value: string) => void, placeholder?: string) => {
      const input = areaInput(label, value, {rows: rowsShown, limit: 5000, placeholder})
      input.addEventListener('input', () => { change(input.value); draw() })
      return input
    }
    const pair = (...children: Child[]) => h('div', {class: 'qr-pair'}, ...children)
    const strings = network as unknown as Record<'name' | 'password', string>
    const form = () => {
      const card = (name: keyof Contact, label: string) => field(tr(label), line(person as unknown as Record<keyof Contact, string>, name, tr(label)))
      if (kind === 'text') inputs.replaceChildren(area(plain, tr('text.label'), 6, value => { plain = value }, tr('text.placeholder')))
      else if (kind === 'wifi') {
        const password = line(strings, 'password', tr('wifi.password'), {type: 'password', limit: 200})
        const secret = field(tr('wifi.password'), password)
        const reveal = h('div', {class: 'qr-check'}, toggle(tr('wifi.show'), false, value => { password.type = value ? 'text' : 'password' }), h('span', {}, tr('wifi.show')))
        const show = () => { secret.hidden = reveal.hidden = note.hidden = network.security === 'nopass' }
        const note = h('p', {class: 'small muted'}, tr('wifi.note'))
        inputs.replaceChildren(field(tr('wifi.name'), line(strings, 'name', tr('wifi.name'), {limit: 100})), secret, reveal,
          field(tr('wifi.security'), select(tr('wifi.security'), [['WPA', tr('wifi.wpa')], ['WEP', tr('wifi.wep')], ['nopass', tr('wifi.open')]], network.security, value => { network.security = value as Wifi['security']; show(); draw() }, 190)),
          h('div', {class: 'qr-check'}, toggle(tr('wifi.hidden'), network.hidden, value => { network.hidden = value; draw() }), h('span', {}, tr('wifi.hidden'))), note)
        show()
      } else if (kind === 'contact') inputs.replaceChildren(pair(card('first', 'first'), card('last', 'last'), card('company', 'company'), card('position', 'position'), card('phone', 'phone'), card('mail', 'email'), card('site', 'site'), card('address', 'address')))
      else inputs.replaceChildren(field(tr('mail.to'), line(letter as unknown as Record<keyof Mail, string>, 'to', tr('mail.to'))), field(tr('mail.subject'), line(letter as unknown as Record<keyof Mail, string>, 'subject', tr('mail.subject'))),
        field(tr('mail.text'), area(letter.text, tr('mail.text'), 4, value => { letter.text = value })))
      inputs.querySelector<HTMLElement>('input, textarea')?.focus()
    }

    const image = () => ({rows: rows!.map(row => row.map(Number).join('')), size: Number(look.size), margin: Number(look.margin), dark: look.dark, light: look.light})
    const run = async (work: () => Promise<Child[]>) => {
      problem.hide()
      try { status.replaceChildren(...(await work()) as Node[]) } catch (error) { problem.show(error) }
    }
    const save = (format: 'png' | 'svg') => run(async () => {
      const path = await context.chooseSave({name: `${tr('file')}.${format}`, types: [{title: tr(format + '.type'), patterns: ['*.' + format]}]})
      if (!path || !rows) return []
      if (format === 'png') await context.call('save', {path, ...image()})
      else await context.call('save_svg', {path, svg: svg(rows, {size: Number(look.size), margin: Number(look.margin), dark: look.dark, light: look.light})})
      return [h('span', {}, tr('saved', {path})), button(tr('show'), () => void context.showFile(path).catch(problem.show), {small: true})]
    })
    const actions = [
      button(tr('copy'), () => void run(async () => { await context.call('copy_image', image()); return [h('span', {}, tr('copied'))] }), {kind: 'primary', icon: 'ui.copy'}),
      button(tr('png'), () => void save('png')), button(tr('svg'), () => void save('svg'))
    ]
    const change = <K extends keyof typeof look>(name: K) => (value: string) => { look[name] = value as (typeof look)[K]; remember(); draw() }
    const paint = (name: 'dark' | 'light') => {
      const input = h('input', {type: 'color', class: 'field qr-colour', 'aria-label': tr(name), value: look[name]})
      input.addEventListener('input', () => change(name)(input.value))
      return field(tr(name), input)
    }
    const options = h('div', {class: 'qr-form'}, toolbar(
      field(tr('level'), select(tr('level'), levels.map(id => [id, tr('level.' + id)]), look.level, change('level'), 170)),
      field(tr('size'), select(tr('size'), ['256', '512', '1024', '2048'].map(id => [id, tr('size.value', {n: id})]), look.size, change('size'), 130)),
      field(tr('margin'), select(tr('margin'), ['4', '2', '0'].map(id => [id, tr('margin.' + id)]), look.margin, change('margin'), 120)), paint('dark'), paint('light')))
    root.append(page(h('div', {}, segmented(tr('kind'), kinds.map(id => [id, tr(id)] as [Kind, string]), kind, value => { kind = value; remember(); form(); draw() })), problem.element,
      h('div', {class: 'qr'}, h('div', {class: 'qr-form'}, inputs, options), h('div', {class: 'qr-view'}, picture, warning)), toolbar(...actions), status))
    form()
    draw()
  }
}

export default tool
