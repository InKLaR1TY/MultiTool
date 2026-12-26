import {exact, fits, floatBits, floatParts, group, pattern, RadixError, readFloat, readNumber, signed, smallest, widths, written, type Width} from '../dev-radix'
import {fields, redraw, valueRows, type ValueRow} from '../dev-view'
import strings from '../i18n/dev.radix.json'
import {errorLine, field, h, icon, page, segmented, select, slider, style, texts, type Tool} from '../kit'

const tr = texts(strings)
const css = `
.radix-input { flex: 1 1 240px; }
.radix-input input { width: 100%; font-size: var(--type-14); }
.bits { flex: none; display: flex; flex-wrap: wrap; gap: 8px 12px; }
.bits-group { display: grid; grid-template-columns: repeat(8, 22px); gap: 2px; }
.bits button { height: 28px; text-align: center; border: var(--line) solid var(--borderControl); border-radius: var(--small-radius); font: var(--type-13)/1 "Cascadia Mono", Consolas, monospace; color: var(--textMuted); }
.bits button:hover { background: var(--surfaceHover); }
.bits button[aria-checked=true] { background: var(--surfaceSelected); color: var(--text); font-weight: 600; }
.bits button.exponent { border-color: var(--warning); }
.bits button.sign { border-color: var(--danger); }
.bits small { grid-column: 1 / -1; display: flex; justify-content: space-between; font-size: 11px; color: var(--textMuted); }
`

const tool: Tool = {
  id: 'dev.radix',
  mount(root, context) {
    style(css)
    const {saved} = context, whole = (value: unknown, low: number, high: number): value is number => Number.isInteger(value) && Number(value) >= low && Number(value) <= high
    const options = {
      mode: saved.mode === 'float' ? 'float' : 'integer', base: whole(saved.base, 2, 36) ? saved.base : 0, width: widths.find(width => width === saved.width) ?? 0 as Width | 0,
      size: saved.size === 32 ? 32 : 64 as 32 | 64, own: whole(saved.own, 2, 36) ? saved.own : 36
    }
    let bits = 0n, shown: Width | 0 = 0, focus = 0
    const problem = errorLine(tr), controls = fields(), note = h('div', {class: 'small muted', role: 'status'})
    const input = h('input', {type: 'text', class: 'field mono', 'aria-label': tr('input'), spellcheck: 'false', autocomplete: 'off', oninput: () => show()})
    const given = context.text.trim().slice(0, 4200)
    input.value = given || '255'
    if (/^[+-]?\d+[.,]\d+(e[+-]?\d+)?$/i.test(given)) options.mode = 'float'
    const result = valueRows(context, tr('result'), problem.show)
    const grid = h('div', {class: 'bits', role: 'group', 'aria-label': tr('bits')}), keys = h('div', {class: 'small muted'}, tr('keys'))
    const flip = (index: number) => {
      bits ^= 1n << BigInt(index)
      focus = index
      if (options.mode === 'float') {
        const parts = floatParts(bits, options.size)
        input.value = parts.kind === 'nan' ? 'nan' : parts.kind === 'infinity' ? parts.sign ? '-inf' : 'inf' : Object.is(parts.value, -0) ? '-0' : options.size === 32 ? exact(parts, 32) : String(parts.value)
        show(bits)
      } else {
        const width = shown as Width, negative = input.value.trim().startsWith('-')
        options.width ||= width
        const base = options.base || current
        const value = negative ? signed(bits, width) : bits
        const text = written(value, base)
        const prefix = options.base ? '' : base === 16 ? '0x' : base === 2 ? '0b' : base === 8 ? '0o' : ''
        input.value = text.startsWith('-') ? '-' + prefix + text.slice(1) : prefix + text
        draw()
        show()
      }
    }
    let current = 10
    const drawBits = () => {
      const width = shown
      grid.hidden = keys.hidden = !width
      if (!width) return
      focus = Math.min(focus, width - 1)
      const kept = grid.contains(document.activeElement)
      const part = (index: number) => options.mode !== 'float' ? '' : index === width - 1 ? 'sign' : index >= (width === 32 ? 23 : 52) ? 'exponent' : 'fraction'
      grid.replaceChildren(...Array.from({length: width / 8}, (_, byte) => {
        const top = width - byte * 8 - 1
        return h('div', {class: 'bits-group', role: 'presentation'}, ...Array.from({length: 8}, (_, position) => {
          const index = top - position, value = String(bits >> BigInt(index) & 1n)
          return h('button', {type: 'button', role: 'switch', class: part(index), 'data-bit': index, tabindex: index === focus ? 0 : -1, 'aria-checked': String(value === '1'), 'aria-label': tr('bit', {n: index, value}), title: tr('bit', {n: index, value}), onclick: () => flip(index)}, value)
        }), h('small', {'aria-hidden': 'true'}, h('span', {}, String(top)), h('span', {}, String(top - 7))))
      }))
      if (kept) grid.querySelector<HTMLElement>(`[data-bit="${focus}"]`)?.focus()
    }
    grid.addEventListener('keydown', event => {
      const step = {ArrowLeft: 1, ArrowRight: -1, ArrowUp: 8, ArrowDown: -8}[event.key]
      if (!step) return
      event.preventDefault()
      const next = focus + step
      if (next < 0 || next >= shown) return
      grid.querySelector<HTMLElement>(`[data-bit="${focus}"]`)!.tabIndex = -1
      focus = next
      const target = grid.querySelector<HTMLElement>(`[data-bit="${focus}"]`)!
      target.tabIndex = 0
      target.focus()
    })
    const show = (exactBits?: bigint) => {
      input.setAttribute('aria-invalid', 'false')
      note.replaceChildren()
      result.element.hidden = false
      try {
        const rows: ValueRow[] = []
        if (options.mode === 'float') {
          const size = options.size, parts = floatParts(exactBits ?? floatBits(readFloat(input.value), size), size), {kind} = parts
          bits = parts.bits
          shown = size
          rows.push({label: tr('exact'), value: exact(parts, size)}, {label: tr('short'), value: String(parts.value)}, {label: tr('float.hex'), value: '0x' + written(bits, 16, size)},
            {label: tr('sign'), value: tr(`sign.${parts.sign}`), plain: true}, {label: tr('exponent'), value: kind === 'normal' || kind === 'subnormal' ? tr('exponent.value', {raw: parts.exponent, power: parts.power}) : String(parts.exponent), plain: true},
            {label: tr('fraction'), value: '0x' + parts.fraction.toString(16).toUpperCase()})
          note.textContent = tr('kind.' + kind)
        } else {
          const {value, base} = readNumber(input.value, options.base || 'auto')
          current = base
          const width = options.width || smallest(value)
          shown = width ?? 0
          bits = width ? pattern(value, width) : 0n
          if (width) {
            const low = signed(bits, width)
            if (low === bits) rows.push({label: tr('dec'), value: bits.toString()})
            else rows.push({label: tr('signed'), value: low.toString()}, {label: tr('unsigned'), value: bits.toString()})
          } else rows.push({label: tr('dec'), value: value.toString()})
          rows.push({label: tr('hex'), value: written(value, 16, width)}, {label: tr('oct'), value: written(value, 8, width)}, {label: tr('bin'), value: width ? group(written(value, 2, width), 4) : written(value, 2)}, {label: tr('row.own', {n: options.own}), value: written(value, options.own, width)})
          note.textContent = [tr('read', {n: base}), !width ? tr('large') : !fits(value, width) ? tr('narrow', {n: width}) : value < 0n && tr('code', {n: width})].filter(Boolean).join(' ')
        }
        result.show(rows)
      } catch (error) {
        shown = 0
        result.element.hidden = true
        if (!(error instanceof RadixError)) return problem.show(error)
        const blank = error.code === 'blank', text = tr('error.' + error.code, {found: error.found})
        input.setAttribute('aria-invalid', String(!blank))
        note.append(blank ? text : h('span', {class: 'notice danger'}, icon('ui.error', 14), text))
      } finally {
        drawBits()
      }
    }
    const change = () => { context.save({...options}); show() }
    const draw = () => {
      const float = options.mode === 'float'
      input.placeholder = tr(float ? 'placeholder.float' : 'placeholder')
      redraw(controls,
        field(tr('mode'), segmented(tr('mode'), [['integer', tr('mode.integer')], ['float', tr('mode.float')]], options.mode, value => { options.mode = value; draw(); change() })),
        !float && field(tr('base'), select(tr('base'), [['0', tr('base.auto')], ...Array.from({length: 35}, (_, index): [string, string] => [String(index + 2), tr('base.n', {n: index + 2})])], String(options.base), value => { options.base = Number(value); change() }, 130)),
        !float && field(tr('width'), segmented(tr('width'), [['0', tr('width.auto')], ...widths.map((width): [string, string] => [String(width), String(width)])], String(options.width), value => { options.width = Number(value) as Width | 0; change() })),
        float && field(tr('width'), segmented(tr('width'), [['32', 'float32'], ['64', 'float64']], String(options.size), value => { options.size = Number(value) as 32 | 64; change() })),
        !float && field(tr('own'), slider(tr('own'), options.own, 2, 36, '', value => { options.own = value; change() })))
    }
    const entry = field(tr('input'), input)
    entry.classList.add('radix-input')
    draw()
    root.append(page(fields(entry), controls, problem.element, note, result.element, grid, keys))
    show()
    input.focus()
    input.select()
  }
}

export default tool
