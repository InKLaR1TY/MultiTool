import strings from '../i18n/system.volume.json'
import {errorLine, h, iconButton, page, slider, style, texts, type Tool} from '../kit'
import {latest, poll} from '../system'

const tr = texts(strings)
interface Level {volume: number, muted: boolean}
interface Item extends Level {key: string, name: string, active: boolean, system: boolean}
interface State {master: Level & {name: string}, items: Item[]}
const css = `
.levels { flex: 1; min-height: 0; overflow-y: auto; padding: 2px; }
.level { display: grid; grid-template-columns: minmax(0, 1fr) 28px minmax(200px, 320px); align-items: center; gap: 12px; min-height: var(--v-44); border-bottom: var(--line) solid var(--border); }
.level-name { min-width: 0; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.level.master { font-weight: 600; }
.level.quiet .level-name { color: var(--textMuted); }
.level .icon-button[aria-pressed=true] { color: var(--danger); }
.level .slider { width: 100%; }
.level .slider input[type=range] { flex: 1; min-width: 0; }
@media (max-width: 640px) {
  .level { grid-template-columns: 28px minmax(0, 1fr); gap: 4px 12px; padding: 8px 0; }
  .level-name { grid-column: 1 / -1; }
}
`

const tool: Tool = {
  id: 'system.volume',
  mount(root, context) {
    const problem = errorLine(tr)
    const box = h('div', {class: 'levels'})
    const empty = h('p', {class: 'small muted'}, tr('empty'))
    const rows = new Map<string, {element: HTMLElement, show(item: Item): void}>()
    const send = async (input: {key: string, volume?: number, muted?: boolean}) => {
      try { await context.call('set', input) } catch (error) { problem.show(error) }
    }
    const row = (key: string) => {
      let level: Level | undefined, touched = 0
      const name = h('span', {class: 'level-name'})
      const mute = h('span', {}), place = h('span', {})
      const element = h('div', {class: `level${key === 'master' ? ' master' : ''}`, role: 'group'}, name, mute, place)
      const set = latest((volume: number) => send({key, volume}))
      const touch = () => { touched = Date.now() }
      const drawMute = (muted: boolean) => {
        const focused = mute.contains(document.activeElement)
        const control = iconButton(muted ? 'video.mute' : 'system.volume', tr(muted ? 'unmute' : 'mute'), () => {
          touch()
          level!.muted = !muted
          drawMute(!muted)
          void send({key, muted: !muted})
        })
        control.setAttribute('aria-pressed', String(muted))
        mute.replaceChildren(control)
        if (focused) control.focus()
      }
      return {
        element,
        show(item: Item) {
          const title = key === 'master' ? `${tr('master')}: ${item.name}` : item.system ? tr('system') : item.name
          name.textContent = name.title = title
          element.setAttribute('aria-label', title)
          element.classList.toggle('quiet', key !== 'master' && !item.active)
          if (level && Date.now() - touched < 1500) return
          if (level?.muted !== item.muted) drawMute(item.muted)
          if (level?.volume !== item.volume && !(level && place.matches(':active'))) {
            const focused = place.contains(document.activeElement) ? [...place.querySelectorAll('input')].indexOf(document.activeElement as HTMLInputElement) : -1
            place.replaceChildren(slider(title, item.volume, 0, 100, '%', volume => { touch(); level!.volume = volume; void set(volume) }))
            if (focused >= 0) place.querySelectorAll('input')[focused].focus()
          }
          level = {volume: item.volume, muted: item.muted}
        }
      }
    }
    const read = async () => {
      try {
        const {master, items} = await context.call<State>('read')
        const all = [{...master, key: 'master', active: true, system: false}, ...items]
        const keys = new Set(all.map(item => item.key))
        for (const key of [...rows.keys()]) if (!keys.has(key)) rows.delete(key)
        for (const item of all) {
          if (!rows.has(item.key)) rows.set(item.key, row(item.key))
          rows.get(item.key)!.show(item)
        }
        const wanted = [...all.map(item => rows.get(item.key)!.element), ...items.length ? [] : [empty]]
        if (wanted.length !== box.children.length || wanted.some((element, index) => box.children[index] !== element)) box.replaceChildren(...wanted)
      } catch (error) {
        problem.show(error)
      }
    }
    style(css)
    root.append(page(problem.element, box, h('p', {class: 'small muted'}, tr('hint'))))
    return poll(read, 1000).stop
  }
}

export default tool
