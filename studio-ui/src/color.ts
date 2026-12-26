import {textInput} from './controls'
import {h, icon} from './dom'
import {s} from './i18n'
import {popover} from './popover'
import {isHex} from './theme'

export interface Hsv {h: number, s: number, v: number}

export function toHsv(color: string): Hsv {
  const [r, g, b] = [1, 3, 5].map(at => Number.parseInt(color.slice(at, at + 2), 16) / 255)
  const high = Math.max(r, g, b), range = high - Math.min(r, g, b)
  const hue = !range ? 0 : high === r ? (g - b) / range : high === g ? (b - r) / range + 2 : (r - g) / range + 4
  return {h: (hue * 60 + 360) % 360, s: high ? range / high : 0, v: high}
}

export function fromHsv({h: hue, s: saturation, v: value}: Hsv): string {
  const channel = (n: number) => {
    const k = (n + hue / 60) % 6
    return Math.round((value - value * saturation * Math.max(0, Math.min(k, 4 - k, 1))) * 255)
  }
  return '#' + [5, 3, 1].map(n => channel(n).toString(16).padStart(2, '0')).join('').toUpperCase()
}

const clamp = (value: number) => Math.max(0, Math.min(1, value))

type Dropper = new () => {open: () => Promise<{sRGBHex: string}>}

function openPicker(anchor: HTMLElement, label: string, value: string, presets: string[], change: (value: string) => void) {
  let now = toHsv(value), shown = value
  const knob = h('span', {class: 'shade-knob'})
  const shade = h('div', {class: 'shade', role: 'slider', tabindex: 0, 'aria-label': s('color.shade'), 'aria-valuemin': 0, 'aria-valuemax': 100}, knob)
  const hue = h('input', {type: 'range', class: 'hue', min: 0, max: 359, step: 1, 'aria-label': s('color.hue')})
  const code = textInput(s('color.code'), value, next => take(next.toUpperCase()), {width: 96, mono: true, limit: 7, valid: isHex}) as HTMLInputElement
  const ready = presets.map(color => {
    const item = h('button', {type: 'button', class: 'swatch', 'aria-label': color, title: color, onclick: () => take(color)})
    item.style.background = color
    return item
  })
  const draw = () => {
    shade.style.backgroundColor = fromHsv({h: now.h, s: 1, v: 1})
    shade.setAttribute('aria-valuenow', String(Math.round(now.v * 100)))
    shade.setAttribute('aria-valuetext', s('color.shade.value', {s: Math.round(now.s * 100), v: Math.round(now.v * 100)}))
    knob.style.left = now.s * 100 + '%'
    knob.style.top = (1 - now.v) * 100 + '%'
    knob.style.background = shown
    hue.value = String(Math.round(now.h) % 360)
    if (document.activeElement !== code) {
      code.value = shown
      code.setAttribute('aria-invalid', 'false')
    }
    for (const item of ready) item.setAttribute('aria-pressed', String(item.title === shown))
  }
  const set = (next: string) => {
    if (next !== shown) change(shown = next)
    draw()
  }
  const take = (color: string) => {
    const next = toHsv(color)
    now = {h: next.s ? next.h : now.h, s: next.s, v: next.v}
    set(color)
  }
  const move = (next: Partial<Hsv>) => {
    now = {...now, ...next}
    set(fromHsv(now))
  }
  const point = (event: PointerEvent) => {
    const box = shade.getBoundingClientRect()
    move({s: clamp((event.clientX - box.left) / box.width), v: 1 - clamp((event.clientY - box.top) / box.height)})
  }
  shade.addEventListener('pointerdown', event => {
    if (event.button) return
    shade.setPointerCapture(event.pointerId)
    point(event)
  })
  shade.addEventListener('pointermove', event => { if (shade.hasPointerCapture(event.pointerId)) point(event) })
  shade.addEventListener('keydown', event => {
    const step = event.shiftKey ? .1 : .01
    const next = {ArrowLeft: {s: now.s - step}, ArrowRight: {s: now.s + step}, ArrowUp: {v: now.v + step}, ArrowDown: {v: now.v - step}}[event.key] as Partial<Hsv> | undefined
    if (!next) return
    event.preventDefault()
    move(next.s === undefined ? {v: clamp(next.v!)} : {s: clamp(next.s)})
  })
  hue.addEventListener('input', () => move({h: hue.valueAsNumber}))
  const Eye = (window as {EyeDropper?: Dropper}).EyeDropper
  const dropper = Eye && h('button', {type: 'button', class: 'icon-button', 'aria-label': s('color.pick'), title: s('color.pick'), onclick: () => {
    new Eye().open().then(result => { if (isHex(result.sRGBHex)) take(result.sRGBHex.toUpperCase()) }, () => {})
  }}, icon('ui.eyedropper'))
  const view = popover(anchor, label, h('div', {class: 'picker'}, shade, hue, h('div', {class: 'picker-ready'}, ...ready), h('div', {class: 'picker-foot'}, code, dropper)),
    {width: 264, align: 'right'})
  draw()
  view.place()
  shade.focus()
}

export function colorButton(label: string, value: string, presets: string[], change: (value: string) => void) {
  const control = h('button', {type: 'button', class: 'swatch color-button', 'aria-label': `${label}: ${value}`, title: s('color.open'), 'aria-haspopup': 'dialog'})
  const show = (next: string) => {
    value = next
    control.style.background = next
    control.setAttribute('aria-label', `${label}: ${next}`)
  }
  control.addEventListener('click', () => openPicker(control, label, value, presets, next => { show(next); change(next) }))
  show(value)
  return {control, show}
}
