import strings from '../i18n/system.audio.json'
import {button, errorLine, field, h, icon, page, style, texts, toggle, toolbar, type Tool} from '../kit'
import {poll} from '../system'

const tr = texts(strings)
interface Device {id: string, name: string, main: boolean, calls: boolean}
interface State {output: Device[], input: Device[]}
const css = `
.sound-lists { flex: 1; min-height: 0; overflow-y: auto; display: flex; flex-direction: column; gap: 20px; padding: 2px; }
.sound-row { display: flex; align-items: center; gap: 8px; min-height: var(--v-40); border-bottom: var(--line) solid var(--border); }
.sound-pick { flex: 1; min-width: 0; min-height: var(--v-34); display: flex; align-items: center; gap: 10px; padding: 0 8px; border-radius: var(--small-radius); }
.sound-pick:hover { background: var(--surfaceHover); }
.sound-pick[aria-checked=true] { background: var(--surfaceSelected); }
.sound-pick .icon { visibility: hidden; color: var(--accentText); }
.sound-pick[aria-checked=true] .icon { visibility: visible; }
.sound-calls { flex: none; width: 116px; display: flex; align-items: center; justify-content: center; gap: 4px; }
`

const tool: Tool = {
  id: 'system.audio',
  mount(root, context) {
    let together = context.saved.together !== false, shown = ''
    const problem = errorLine(tr)
    const lists = h('div', {class: 'sound-lists'})
    const act = async (name: string, input = {}) => {
      try { draw(await context.call<State>(name, input)) } catch (error) { problem.show(error) }
    }
    const choose = (device: Device, main: boolean, calls: boolean) => { problem.hide(); void act('choose', {id: device.id, main, calls}) }
    const section = (kind: 'output' | 'input', devices: Device[]) => {
      const group = h('div', {role: 'radiogroup', 'aria-label': tr(kind)}, ...devices.map(device => h('div', {class: 'sound-row'},
        h('button', {type: 'button', role: 'radio', class: 'sound-pick', 'aria-checked': String(device.main), 'data-key': `main ${device.id}`, onclick: () => choose(device, true, together)}, icon('ui.check'), device.name),
        device.calls ? h('span', {class: 'sound-calls small muted'}, icon('ui.check', 14), tr('calls')) : button(tr('for_calls'), () => choose(device, false, true), {small: true, kind: 'ghost'}))))
      return h('section', {}, h('h2', {}, tr(kind)), devices.length ? group : h('p', {class: 'small muted'}, tr('none')))
    }
    const draw = (state: State) => {
      const next = JSON.stringify(state)
      if (next === shown) return
      shown = next
      const focused = (document.activeElement as HTMLElement | null)?.dataset.key
      lists.replaceChildren(section('output', state.output), section('input', state.input))
      if (focused) [...lists.querySelectorAll<HTMLElement>('[data-key]')].find(item => item.dataset.key === focused)?.focus()
    }
    style(css)
    root.append(page(problem.element, lists, toolbar(field(tr('together'), toggle(tr('together'), together, value => { together = value; context.save({together}) }))), h('p', {class: 'small muted'}, tr('hint'))))
    return poll(() => act('list'), 2000).stop
  }
}

export default tool
