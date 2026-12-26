import {button, segmented, select, slider, textInput, toggle} from '../controls'
import {colorButton} from '../color'
import {h, icon} from '../dom'
import {decimal, s, t} from '../i18n'
import type {Page, Row} from '../rows'
import type {Store} from '../store'
import {contrast, hex, isHex, lightMode, theme} from '../theme'

const accents = ['#7C4DFF', '#5B6CFF', '#2F8FDB', '#16A394', '#3E9C4B', '#C7871A', '#D9534F', '#C2479B']
const ready = {
  dark: {
    background: ['#15121C', '#121212', '#1B1B1F', '#0F172A', '#10201C', '#231815', '#000000'],
    surface: ['#1F1A2B', '#1E1E1E', '#26262B', '#1E293B', '#193029', '#33241F', '#111111'],
    text: ['#ECE8F5', '#FFFFFF', '#E6E6E6', '#E2E8F0', '#E3F1EB', '#F5E9E2', '#FFE9A8']
  },
  light: {
    background: ['#F5F3F9', '#FFFFFF', '#F3F3F3', '#EEF2F7', '#EFF6F1', '#FAF3EC', '#E4E4E8'],
    surface: ['#FFFFFF', '#FAFAFA', '#F5F3F9', '#F8FAFC', '#F7FBF8', '#FFFBF5', '#F0F0F3'],
    text: ['#1C1724', '#000000', '#222222', '#0F172A', '#12261F', '#2C1C15', '#3A3A44']
  }
}
let colorsOpen = true

const isColorPath = (path: string[]) => path[0] === 'theme'

function accentControl(store: Store) {
  const box = h('span', {class: 'accent'})
  const draw = () => {
    const current = String(store.get('theme', 'accent')).toUpperCase()
    const input = textInput(s('look.accent.hex'), current, value => {
      store.change(['theme', 'accent'], value.toUpperCase())
      own.show(value.toUpperCase())
      mark(value.toUpperCase())
    }, {width: 96, mono: true, limit: 7, valid: isHex}) as HTMLInputElement
    const mark = (value: string) => { for (const item of swatches) item.setAttribute('aria-checked', String(item.title === value)) }
    const own = colorButton(s('look.accent.own'), current, accents, value => {
      store.change(['theme', 'accent'], value)
      input.value = value
      input.setAttribute('aria-invalid', 'false')
      mark(value)
    })
    const swatches: HTMLElement[] = accents.map(color => {
      const item = h('button', {type: 'button', class: 'swatch', role: 'radio', 'aria-label': color, title: color, 'aria-checked': String(color === current),
        tabindex: color === current || !accents.includes(current) && color === accents[0] ? 0 : -1, onclick: () => pick(color)})
      item.style.background = color
      return item
    })
    const pick = (color: string) => {
      store.change(['theme', 'accent'], color)
      draw()
      box.querySelector<HTMLElement>('[aria-checked=true]')?.focus()
    }
    const group = h('span', {class: 'swatches', role: 'radiogroup', 'aria-label': s('look.accent')}, ...swatches)
    group.addEventListener('keydown', event => {
      const step = {ArrowRight: 1, ArrowDown: 1, ArrowLeft: -1, ArrowUp: -1}[event.key]
      if (!step) return
      event.preventDefault()
      pick(accents[(swatches.indexOf(event.target as HTMLElement) + step + accents.length) % accents.length])
    })
    box.replaceChildren(group, own.control, input)
  }
  draw()
  return box
}

const derived = () => h('div', {class: 'derived'}, ...(['surfaceHover', 'surfaceSelected', 'accentText'] as const).map(token => {
  const sample = h('span', {class: 'swatch'})
  sample.style.background = `var(--${token})`
  return h('span', {class: 'derived-item'}, sample, s('look.derived.' + token))
}))

function contrastLine(store: Store) {
  const line = h('span', {class: 'contrast'})
  const draw = () => {
    const tokens = theme(store.settings, store.info.systemLight)
    const ratio = Math.min(contrast(tokens.text, tokens.surface), contrast(tokens.text, tokens.background))
    const level = ratio >= 7 ? 'success' : ratio >= 4.5 ? 'warning' : 'danger'
    line.className = 'contrast ' + level
    line.replaceChildren(h('span', {}, s('look.contrast', {n: decimal(Math.floor(ratio * 10) / 10)})))
    if (level === 'danger') line.append(button(s('look.restore'), () => void store.replace('resetSection', {section: 'colors'}), {small: true}))
  }
  draw()
  store.watch(path => { if (isColorPath(path)) draw() })
  return line
}

function baseColors(store: Store) {
  const mode = lightMode(store.settings, store.info.systemLight) ? 'light' : 'dark'
  const tokens = theme(store.settings, store.info.systemLight)
  const row = (key: 'background' | 'surface' | 'text') => {
    const label = s('look.color.' + key)
    const input = textInput(label, hex(tokens[key]), value => {
      store.change(['theme', mode, key], value.toUpperCase())
      own.show(value.toUpperCase())
    }, {width: 96, mono: true, limit: 7, valid: isHex}) as HTMLInputElement
    const own = colorButton(label, hex(tokens[key]), ready[mode][key], value => {
      store.change(['theme', mode, key], value)
      input.value = value
      input.setAttribute('aria-invalid', 'false')
    })
    return h('div', {class: 'row compact'}, h('div', {class: 'row-text'}, label), h('div', {class: 'row-control'}, own.control, input))
  }
  return h('div', {class: 'inset', id: 'base-colors'}, row('background'), row('surface'), row('text'),
    h('div', {class: 'inset-foot'}, button(s('look.restore'), () => void store.replace('resetSection', {section: 'colors'}), {kind: 'ghost'})))
}

function colorsRow(store: Store): Row {
  return {
    label: s('look.colors'), help: s('look.colors.help'), words: ['background', 'surface', 'text'].map(key => s('look.color.' + key)).join(' ') + s('look.contrast', {n: ''}),
    control: () => {
      const toggle = h('button', {type: 'button', class: 'icon-button', 'aria-label': s('look.colors'), 'aria-expanded': String(colorsOpen)},
        icon(colorsOpen ? 'ui.chevron_down' : 'ui.chevron_right'))
      toggle.addEventListener('click', () => {
        colorsOpen = !colorsOpen
        toggle.setAttribute('aria-expanded', String(colorsOpen))
        toggle.replaceChildren(icon(colorsOpen ? 'ui.chevron_down' : 'ui.chevron_right'))
        const block = toggle.closest('.row-block')!
        if (colorsOpen) block.append(baseColors(store))
        else block.querySelector('.inset')?.remove()
      })
      return h('span', {class: 'buttons'}, contrastLine(store), toggle)
    },
    after: () => colorsOpen ? baseColors(store) : h('span', {hidden: true})
  }
}

function sample() {
  const row = (id: string, title: string, state: string) => h('div', {class: 'sample-row ' + state}, icon(id), t(title))
  return h('div', {class: 'sample', 'aria-hidden': 'true'}, row('text.layout', 'action.text.layout', ''), row('menu.case', 'menu.case', 'hot'), row('menu.clean', 'menu.clean', 'selected'),
    h('div', {class: 'sample-buttons'}, h('span', {class: 'button primary'}, s('look.primary')), h('span', {class: 'button secondary'}, s('look.secondary'))))
}

export function appearancePage(store: Store): Page {
  const save = (key: string) => (value: string | number | boolean) => store.change(['theme', key], value)
  return {
    id: 'appearance', title: s('page.appearance'), description: s('page.appearance.about'),
    groups: () => [
      {rows: [
        {label: s('look.mode'), control: () => segmented(s('look.mode'),
          [['purple-dark', s('look.mode.dark')], ['purple-light', s('look.mode.light')], ['system', s('look.mode.system')]],
          String(store.get('theme', 'mode')), value => { save('mode')(value); if (colorsOpen) store.onReload() })},
        {label: s('look.accent'), help: s('look.accent.help'), control: () => accentControl(store), after: derived},
        colorsRow(store),
        {label: s('look.radius'), control: () => slider(s('look.radius'), Number(store.get('theme', 'radius')), 0, 16, 'px', save('radius'))},
        {label: s('look.font'), control: () => select(s('look.font'), ['12', '13', '14', '15', '16'].map(size => [size, size]),
          String(store.get('theme', 'fontSize')), value => save('fontSize')(Number(value)), 80)},
        {label: s('look.density'), control: () => segmented(s('look.density'),
          [['0.85', s('look.density.compact')], ['1', s('look.density.normal')], ['1.15', s('look.density.wide')]],
          String(store.get('theme', 'density')), value => save('density')(Number(value)))},
        {label: s('look.animations'), help: s('look.animations.help'),
          control: () => toggle(s('look.animations'), store.get('theme', 'animations') !== false, save('animations'))}
      ]},
      {title: s('preview'), body: sample}
    ]
  }
}
