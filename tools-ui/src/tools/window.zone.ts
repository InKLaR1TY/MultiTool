import strings from '../i18n/window.zone.json'
import {button, errorLine, field, h, page, segmented, select, style, texts, toolbar, type Data, type Tool} from '../kit'
import {windowPicker, type OpenWindow} from '../windows'
import {between, covers, layouts, step, type Cells} from '../zones'

const tr = texts(strings)
interface Display {width: number, height: number, primary: boolean, current: boolean}
interface Answer {windows: OpenWindow[], displays: Display[]}
const gaps = ['0', '4', '8', '16']
const css = `
.zones { flex: 1; min-height: 0; overflow-y: auto; display: grid; grid-template-columns: repeat(auto-fill, minmax(132px, 1fr)); gap: 16px; align-content: start; padding: 2px; }
.zone-layout { display: flex; flex-direction: column; gap: 6px; }
.zone-screen { position: relative; border: var(--line) solid var(--border); border-radius: var(--small-radius); background: var(--background); touch-action: none; }
.zone-cell { position: absolute; display: flex; align-items: center; justify-content: center; border: var(--line) solid var(--borderControl); border-radius: var(--small-radius); background: var(--field); font-size: var(--type-12); color: var(--textMuted); }
.zone-cell:hover, .zone-cell.marked { background: var(--surfaceSelected); border-color: var(--accentText); color: var(--text); }
.zone-own { grid-column: 1 / -1; max-width: 420px; }
`

const tool: Tool = {
  id: 'window.zone',
  mount(root, context) {
    const saved = context.saved
    const part = (value: unknown, fallback: number) => Number.isInteger(value) && Number(value) >= 1 && Number(value) <= 8 ? Number(value) : fallback
    const options = {gap: gaps.includes(String(saved.gap)) ? Number(saved.gap) : 0, columns: part(saved.columns, 4), rows: part(saved.rows, 2)}
    let current: number | undefined, displays: Display[] = [], display = 0
    const before = new Map<number, Data>()
    const problem = errorLine(tr)
    const note = h('p', {class: 'small muted', role: 'status'}, tr('hint'))
    const grid = h('div', {class: 'zones'})
    const screens = h('div', {})
    const back = button(tr('back'), async () => {
      const window = current!, old = before.get(window)
      if (!old) return
      problem.hide()
      try {
        await context.call('restore', {window, before: old})
        before.delete(window)
        back.disabled = true
      } catch (error) {
        problem.show(error)
      }
    }, {disabled: true})
    const apply = async (zone: Cells) => {
      if (current === undefined) return
      const window = current
      problem.hide()
      try {
        const {before: old, fits} = await context.call<{before: Data, fits: boolean}>('apply', {window, display, gap: options.gap, ...zone})
        if (!before.has(window)) before.set(window, old)
        back.disabled = !before.has(current)
        note.textContent = tr(fits ? 'hint' : 'fixed')
      } catch (error) {
        problem.show(error)
      }
    }
    const shape = (element: HTMLElement) => {
      const {width, height} = displays[display] ?? {width: 16, height: 9}
      element.style.aspectRatio = `${width} / ${height}`
      return element
    }
    const seat = (element: HTMLElement, zone: Cells) => {
      const share = (value: number, count: number) => `calc(${value / count * 100}% + 2px)`
      const length = (value: number, count: number) => `calc(${value / count * 100}% - 4px)`
      Object.assign(element.style, {left: share(zone.column, zone.columns), top: share(zone.row, zone.rows), width: length(zone.column_span, zone.columns), height: length(zone.row_span, zone.rows)})
      return element
    }
    const own = () => {
      const {columns, rows} = options
      let anchor = 0, end = 0, drawing = false
      const cells = Array.from({length: columns * rows}, (_, index) => seat(h('button', {
        type: 'button', class: 'zone-cell', tabindex: index ? -1 : 0, 'data-index': index, 'aria-label': tr('cell', {column: index % columns + 1, row: Math.floor(index / columns) + 1})
      }), between(columns, rows, index, index)))
      const mark = () => cells.forEach((cell, index) => cell.classList.toggle('marked', covers(between(columns, rows, anchor, end), index)))
      const clear = () => { drawing = false; cells.forEach(cell => cell.classList.remove('marked')) }
      const screen = shape(h('div', {class: 'zone-screen', role: 'group', 'aria-label': tr('own')}, ...cells))
      const under = (event: PointerEvent) => {
        const found = document.elementFromPoint(event.clientX, event.clientY)?.closest<HTMLElement>('.zone-cell')
        return found && screen.contains(found) ? Number(found.dataset.index) : undefined
      }
      screen.addEventListener('pointerdown', event => {
        const index = under(event)
        if (index === undefined || event.button) return
        drawing = true
        anchor = end = index
        screen.setPointerCapture(event.pointerId)
        mark()
      })
      screen.addEventListener('pointermove', event => {
        const index = drawing ? under(event) : undefined
        if (index !== undefined && index !== end) { end = index; mark() }
      })
      screen.addEventListener('pointerup', () => {
        if (!drawing) return
        clear()
        void apply(between(columns, rows, anchor, end))
      })
      screen.addEventListener('pointercancel', clear)
      screen.addEventListener('keydown', event => {
        if (event.key === 'Enter' || event.key === ' ') void apply(between(columns, rows, anchor, end))
        else if (event.key.startsWith('Arrow')) {
          end = step(columns, rows, end, event.key)
          if (!event.shiftKey) anchor = end
          cells.forEach((cell, index) => { cell.tabIndex = index === end ? 0 : -1 })
          cells[end].focus()
          mark()
        } else return
        event.preventDefault()
      })
      screen.addEventListener('focusout', event => { if (!screen.contains(event.relatedTarget as Node | null)) clear() })
      return screen
    }
    const draw = () => {
      const count = (name: 'columns' | 'rows') => field(tr(name), select(tr(name), Array.from({length: 8}, (_, index) => [String(index + 1), String(index + 1)]), String(options[name]), value => {
        options[name] = Number(value)
        change()
      }, 72))
      grid.replaceChildren(...layouts.map(({id, zones}) => h('div', {class: 'zone-layout'},
        shape(h('div', {class: 'zone-screen', role: 'group', 'aria-label': tr('layout.' + id)}, ...zones.map((zone, index) => seat(h('button', {
          type: 'button', class: 'zone-cell', 'aria-label': `${tr('layout.' + id)}, ${index + 1}`, onclick: () => void apply(zone)
        }, zones.length > 1 && String(index + 1)), zone)))),
        h('span', {class: 'small muted'}, tr('layout.' + id)))),
      h('div', {class: 'zone-layout zone-own'}, h('h2', {}, tr('own')), toolbar(count('columns'), count('rows')), own(), h('span', {class: 'small muted'}, tr('own.hint'))))
    }
    const change = () => { context.save({...options}); draw() }
    const picker = windowPicker<Answer>(context, tr, (id, answer) => {
      current = id
      back.disabled = id === undefined || !before.has(id)
      if (JSON.stringify(displays) === JSON.stringify(answer.displays)) return
      displays = answer.displays
      display = Math.max(0, displays.findIndex(item => item.current))
      screens.replaceChildren(...displays.length > 1 ? [field(tr('display'), segmented(tr('display'),
        displays.map((item, index) => [String(index), `${index + 1}: ${item.width}×${item.height}`]), String(display), value => { display = Number(value); draw() }))] : [])
      draw()
    }, problem.show)
    style(css)
    root.append(page(picker.element, toolbar(screens, field(tr('gap'), segmented(tr('gap'), gaps.map(value => [value, value]), String(options.gap), value => {
      options.gap = Number(value)
      context.save({...options})
    }))), problem.element, grid, toolbar(back, note)))
    draw()
    void picker.refresh()
    return picker.stop
  }
}

export default tool
