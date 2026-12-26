import {ColorError, contrast, contrastText, formats, harmonies, harmony, hex, nearestName, readable, readColor, shades, writeColor, type Color, type Harmony} from '../dev-color'
import {fields, line, redraw, valueRows, type ValueRow} from '../dev-view'
import strings from '../i18n/dev.color.json'
import {button, copyButton, errorLine, field, h, icon, page, select, style, texts, type Tool} from '../kit'

const tr = texts(strings)
const css = `
.tint { flex: 1 1 260px; }
.tint > div { display: flex; gap: 6px; }
.tint input[type=text] { flex: 1; min-width: 0; }
.tint input[type=color] { flex: none; width: 44px; height: var(--v-32); padding: 2px; border: var(--line) solid var(--borderControl); border-radius: var(--small-radius); background: none; cursor: pointer; }
.tool-page > .color-body { flex: none; display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 340px), 1fr)); gap: 16px 24px; align-items: start; }
.color-side { min-width: 0; display: flex; flex-direction: column; gap: 10px; }
.color-side h2 { font-size: var(--type-13); }
.color-sample { padding: 14px; border: var(--line) solid var(--borderControl); border-radius: var(--small-radius); overflow-wrap: anywhere; }
.color-sample strong { display: block; font-size: 24px; }
.levels { display: grid; grid-template-columns: 1fr auto; gap: 4px 12px; font-size: var(--type-13); }
.levels .notice { margin: 0; }
.tints { display: flex; flex-wrap: wrap; gap: 4px; }
.tints button { flex: 1 1 58px; min-width: 58px; max-width: 90px; height: 44px; text-align: center; border: var(--line) solid var(--borderControl); border-radius: var(--small-radius); font: 11px/1 "Cascadia Mono", Consolas, monospace; cursor: pointer; forced-color-adjust: none; }
`
const black: Color = {r: 0, g: 0, b: 0, a: 1}, white: Color = {r: 1, g: 1, b: 1, a: 1}
const ink = (color: Color) => contrast(white, {...color, a: 1}) >= contrast(black, {...color, a: 1}) ? '#fff' : '#000'

const tool: Tool = {
  id: 'dev.color',
  mount(root, context) {
    style(css)
    const {saved} = context
    let kind: Harmony = typeof saved.harmony === 'string' && saved.harmony in harmonies ? saved.harmony as Harmony : 'complement'
    const problem = errorLine(tr)
    const entry = (name: string, value: string) => {
      let color = readColor(value).color, clipped = false, good = true
      const swatch = h('input', {type: 'color', 'aria-label': tr('pick', {name}), title: tr('pick', {name}), oninput: () => take(swatch.value.toUpperCase())})
      const input = h('input', {type: 'text', class: 'field mono', 'aria-label': name, placeholder: tr('placeholder'), spellcheck: 'false', autocomplete: 'off', maxlength: 200, oninput: () => read()})
      const note = h('span', {class: 'notice danger', role: 'status', hidden: true})
      const read = () => {
        note.hidden = true
        good = false
        try {
          ({color, clipped} = readColor(input.value))
          good = true
          swatch.value = hex({...color, a: 1}).toLowerCase()
        } catch (error) {
          if (!(error instanceof ColorError)) throw error
          note.hidden = error.code === 'blank'
          note.replaceChildren(icon('ui.error', 14), tr('error.' + error.code))
        }
        input.setAttribute('aria-invalid', String(!note.hidden))
        show()
      }
      const take = (text: string) => { input.value = text; read() }
      input.value = value
      swatch.value = hex({...color, a: 1}).toLowerCase()
      const element = field(name, h('div', {}, swatch, input))
      element.classList.add('tint')
      element.append(note)
      return {element, input, take, read, color: () => color, clipped: () => clipped, good: () => good}
    }
    const stored = (value: unknown, other: string) => {
      try { readColor(String(value)); return String(value) } catch { return other }
    }
    const main = entry(tr('color'), stored(saved.color, '#7C4DFF')), back = entry(tr('background'), stored(saved.background, '#FFFFFF'))
    const rows = valueRows(context, tr('values'), problem.show), notes = h('div', {class: 'small muted', role: 'status'})
    const sample = h('div', {class: 'color-sample'}, h('strong', {}, tr('large')), tr('sample')), ratio = h('strong', {}), levels = h('div', {class: 'levels'})
    const fixes = line(), tints = h('div', {class: 'tints', role: 'group', 'aria-label': tr('shades')}), pairs = h('div', {class: 'tints', role: 'group', 'aria-label': tr('harmony')})
    const fixNote = h('span', {class: 'small muted', role: 'status'})
    const strip = (target: HTMLElement, colors: Color[]) => redraw(target, ...colors.map(color => {
      const text = hex(color), item = h('button', {type: 'button', 'aria-label': tr('take', {color: text}), title: tr('take', {color: text}), onclick: () => main.take(text)}, text.slice(1))
      item.style.background = text
      item.style.color = ink(color)
      return item
    }))
    const show = () => {
      if (!main.good() || !back.good()) return
      const color = main.color(), background = back.color()
      const list: ValueRow[] = formats.map(format => ({label: tr('format.' + format), value: writeColor(color, format)})).filter(row => row.value)
      if (!writeColor(color, 'name') && color.a === 1) list.push({label: tr('nearest'), value: nearestName(color)})
      rows.show(list)
      notes.textContent = [main.clipped() && tr('clipped'), tr('cmyk.note')].filter(Boolean).join(' ')
      sample.style.color = writeColor(color, 'rgb')
      sample.style.background = writeColor({...background, r: background.r * background.a + 1 - background.a, g: background.g * background.a + 1 - background.a, b: background.b * background.a + 1 - background.a, a: 1}, 'rgb')
      const value = contrast(color, background)
      ratio.textContent = tr('ratio', {n: contrastText(value)})
      levels.replaceChildren(...([['big', 3], ['aa', 4.5], ['aaa', 7]] as const).flatMap(([name, goal]) => {
        const good = value >= goal
        return [h('span', {}, tr('level.' + name)), h('span', {class: `notice ${good ? 'success' : 'warning'}`}, icon(good ? 'ui.check' : 'ui.warning', 14), good ? tr('passes') : tr('fails', {n: goal}))]
      }))
      fixNote.textContent = ''
      redraw(fixes, ...[4.5, 7].filter(goal => value < goal).map(goal => button(tr('fix', {n: goal}), () => {
        const next = readable(color, background, goal)
        if (next) main.take(hex(next))
        else fixNote.textContent = tr('fix.none')
      }, {small: true})), fixNote)
      strip(tints, shades(color))
      strip(pairs, harmony(color, kind))
      context.save({color: hex(color), background: hex(background), harmony: kind})
    }
    const head = (text: string, ...children: (HTMLElement | false)[]) => h('div', {class: 'area-head'}, h('h2', {}, text), ...children)
    root.append(page(
      fields(main.element, back.element, button(tr('swap'), () => { const first = main.input.value; main.input.value = back.input.value; back.input.value = first; back.read(); main.read() })),
      problem.element,
      h('div', {class: 'color-body'},
        h('section', {class: 'color-side'}, rows.element, notes),
        h('section', {class: 'color-side'}, head(tr('contrast'), ratio), sample, levels, fixes)),
      h('section', {class: 'color-side'}, head(tr('shades'), copyButton(context, () => shades(main.color()).map(hex).join('\n'), {label: tr('copy.list'), small: true})), tints),
      h('section', {class: 'color-side'}, head(tr('harmony'), select(tr('harmony'), (Object.keys(harmonies) as Harmony[]).map(id => [id, tr('harmony.' + id)]), kind, value => { kind = value as Harmony; show() }, 180)), pairs)
    ))
    show()
    if (context.text.trim()) main.take(context.text.trim().slice(0, 200))
    main.input.focus()
    main.input.select()
  }
}

export default tool
