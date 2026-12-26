import {nodeIcon, nodeTitle} from '../catalog'
import {h, icon, iconPaths, svg} from '../dom'
import {
  arcPath, childrenAt, dockRadius, fanEnd, fanStart, innerEdge, labelLimit, layoutRadial, middle, nodeAt, openPathFor, paginate, pathTo, polar,
  ringPath, settingsAction, undocked, wrap, type Measure, type Metrics, type Sector
} from '../geometry'
import {s} from '../i18n'
import type {Node} from '../model'

export type Style = 'radial' | 'list' | 'grid'
export interface PreviewOptions {
  size: number
  nodes: Node[]
  selected: string
  disabled: string[]
  metrics: Metrics
  style: Style
  click: boolean
  context: string
  pick: (id: string) => void
}

const smallest = 10
const targets = ['PNG', 'JPG', 'BMP', 'TIFF', 'GIF', 'WEBP']

const canvas = document.createElement('canvas').getContext('2d')
const measure: Measure = (text, px, weight) => {
  if (!canvas) return text.length * px * .55
  canvas.font = `${weight} ${px}px "Segoe UI Variable Text", "Segoe UI", sans-serif`
  return canvas.measureText(text).width
}

const docked: Node = {id: settingsAction, titleKey: 'action.app.settings', icon: settingsAction, action: settingsAction}

export function visible(nodes: Node[], disabled: string[]): Node[] {
  return nodes.filter(node => !disabled.includes(node.action ?? '')).map(node => {
    if (node.dynamic === 'convert.targets') {
      return {...node, children: targets.map(name => ({id: 'format.' + name.toLowerCase(), titleKey: name, icon: 'format.image'}))}
    }
    return node.children ? {...node, children: visible(node.children, disabled)} : node
  })
}

const isSubmenu = (node: Node) => !!node.children || !!node.dynamic
const isFormat = (node: Node) => node.id.startsWith('format.')

function selection(options: PreviewOptions, nodes: Node[]): {path: number[], hover: boolean} {
  const direct = pathTo(nodes, options.selected)
  if (direct) return {path: direct, hover: true}
  const original = pathTo(options.nodes, options.selected)?.slice(0, -1) ?? []
  const parent = nodeAt(options.nodes, original)
  const path = parent && pathTo(nodes, parent.id)
  return {path: path ?? [], hover: false}
}

const isDock = (options: PreviewOptions) => options.nodes.some(node => node.action === settingsAction && node.id === options.selected)

function dockButton(options: PreviewOptions) {
  return h('div', {class: `mini-dock${isDock(options) ? ' selected' : ''}`, 'data-id': docked.id, onclick: () => options.pick(docked.id)},
    icon(nodeIcon(docked), 16), h('span', {}, nodeTitle(docked)))
}

function radialItem(node: Node, sector: Sector, options: PreviewOptions, fan: boolean, hot: boolean, open: boolean, scale: number) {
  const m = options.metrics
  const format = fan && isFormat(node)
  const group = svg('g', {class: `segment${open ? ' open' : hot ? ' hot' : ''}`, 'data-id': node.id, onclick: () => options.pick(node.id)})
  group.append(svg('title', {}, nodeTitle(node)), svg('path', {class: 'fill', d: ringPath(sector.inner, sector.outer, sector.start, sector.sweep)}))
  if (hot || open) group.append(svg('path', {class: 'accent', d: ringPath(sector.outer - 3, sector.outer, sector.start, sector.sweep)}))
  else if (isSubmenu(node) && !fan) {
    const sweep = 12 / (sector.outer - 5) * 180 / Math.PI
    group.append(svg('path', {class: 'tick', d: arcPath(sector.outer - 5, middle(sector) - sweep / 2, sweep)}))
  }
  const at = polar((sector.inner + sector.outer) / 2, middle(sector))
  const showLabel = m.labels || format
  const showIcon = m.icons && !format
  const iconSize = !showIcon ? 0 : !showLabel ? 24 : fan ? 16 : 20
  const base = format ? 13 : showIcon ? 11 : 12
  const px = Math.max(base, smallest / scale)
  const weight = format ? 600 : 400
  const line = (format ? 16 : fan ? 13 : showIcon ? 14 : 16) * px / base
  const limit = labelLimit(sector, m, fan)
  const lines = showLabel ? wrap(nodeTitle(node), format ? 1 : 2, text => measure(text, px, weight) <= limit * px / base) : []
  const gap = showIcon && showLabel ? 2 : 0
  const height = iconSize + gap + lines.length * line
  const top = at.y - height / 2
  if (showIcon) group.append(icon(nodeIcon(node), iconSize, {x: at.x - iconSize / 2, y: top}))
  lines.forEach((text, index) => group.append(svg('text', {
    x: at.x, y: top + iconSize + gap + line * (index + .5) + px * .36, 'font-size': px, 'font-weight': weight
  }, text)))
  if (!fan && options.click && sector.path.at(-1)! < 8) {
    const digit = polar(m.innerRadius + 8, middle(sector))
    const half = Math.max(iconSize / 2, ...lines.map(text => measure(text, px, weight) / 2))
    const clear = Math.abs(digit.x - at.x) >= half + 6 || digit.y + 7 <= top || digit.y - 7 >= top + height
    if (clear) group.append(svg('text', {class: 'digit', x: digit.x, y: digit.y + 4, 'font-size': Math.max(11, smallest / scale)}, String(sector.path.at(-1)! + 1)))
  }
  return group
}

function radial(options: PreviewOptions) {
  const m = options.metrics
  const nodes = visible(undocked(options.nodes), options.disabled)
  const tree = paginate(nodes, m.maxPerRing)
  const {path, hover} = selection(options, tree)
  const openPath = hover ? openPathFor(tree, path) : path
  const layout = layoutRadial(nodes, m, openPath)
  const {size} = options
  const scale = Math.min(1, (size / 2 - 7) / fanEnd(m))
  const drawing = svg('g', {})
  const item = (sector: Sector, fan: boolean) => {
    const joined = sector.path.join()
    const opened = !fan && layout.fan.length > 0 && joined === openPath.join()
    return radialItem(nodeAt(layout.tree, sector.path)!, sector, options, fan, hover && joined === path.join(), opened, scale)
  }
  drawing.append(...layout.inner.map(sector => item(sector, false)))
  if (layout.inner.length) drawing.append(svg('circle', {class: 'edge', r: innerEdge(m)}))
  drawing.append(...layout.fan.map(sector => item(sector, true)))
  if (layout.fan.length) {
    const start = layout.fan[0].start, sweep = layout.fan.length * layout.fan[0].sweep
    drawing.append(svg('path', {class: 'edge', d: arcPath(fanStart(m), start, sweep)}), svg('path', {class: 'edge', d: arcPath(fanEnd(m), start, sweep)}))
  }
  drawing.append(svg('circle', {class: 'centre', r: m.innerRadius - 4}),
    icon(layout.level.length ? 'ui.back' : 'ui.cancel', 16, {x: -8, y: -8, class: 'centre-icon'}))
  const half = size / 2 / scale
  const corner = Math.max(half - 1, fanEnd(m) + 8), r = dockRadius(m)
  const px = Math.max(11, smallest / scale)
  const label = m.labels && Math.hypot(measure(nodeTitle(docked), px, 400) / 2 + 1, 11) <= r - 2
  const dock = svg('g', {class: `segment dock${isDock(options) ? ' hot' : ''}`, 'data-id': docked.id, transform: `translate(${corner - r} ${corner - r - 6})`,
    onclick: () => options.pick(docked.id)}, svg('title', {}, nodeTitle(docked)), svg('circle', {class: 'fill', r: r - 1}),
  icon(nodeIcon(docked), label ? 18 : 20, label ? {x: -9, y: -20} : {x: -10, y: -10}))
  if (label) dock.append(svg('text', {x: 0, y: 10, 'font-size': px}, nodeTitle(docked)))
  drawing.append(dock)
  return {scale, element: svg('svg', {width: size, height: size, viewBox: `${-half} ${-half} ${2 * half} ${2 * half}`, class: 'radial'}, drawing)}
}

function panel(options: PreviewOptions) {
  const nodes = visible(undocked(options.nodes), options.disabled)
  const {path, hover} = selection(options, nodes)
  const level = hover ? path.slice(0, -1) : path
  const items = childrenAt(nodes, level)
  const names = level.map((_, index) => nodeTitle(nodeAt(nodes, level.slice(0, index + 1))!))
  const context = h('div', {class: 'mini-context'}, names.length > 0 && icon('ui.back', 14), [options.context, ...names].join(' › '))
  const active = hover ? path.at(-1)! : 0
  const list = options.style === 'list'
  const limit = list ? 10 : 12
  const first = list ? Math.max(0, Math.min(active - limit + 1, items.length - limit)) : 0
  const shown = list || items.length <= limit ? items.slice(first, first + limit)
    : [...items.slice(0, limit - 1), {id: 'ui.more', titleKey: 'studio.more', icon: 'ui.more', children: []}]
  const cells = shown.map((node, index) => {
    const position = first + index
    const digit = options.click && index < 9 && h('span', {class: 'mini-digit'}, String(index + 1))
    const chevron = isSubmenu(node) && icon('ui.chevron_right', list ? 14 : 12, {class: 'icon mini-more'})
    return h('div', {class: `mini-item${position === active || !list && position > 11 && index === 11 ? ' selected' : ''}`, 'data-id': node.id, onclick: () => options.pick(node.id)},
      icon(nodeIcon(node), list ? 16 : 24), h('span', {class: 'mini-title'}, nodeTitle(node)), digit, chevron)
  })
  const body = list
    ? [h('div', {class: 'mini-search'}, icon('ui.search', 16), s('preview.search')), context, h('div', {class: 'mini-rows'}, ...cells), h('div', {class: 'mini-foot'}, h('span', {}, s('preview.keys')), dockButton(options))]
    : [context, h('div', {class: 'mini-tiles'}, ...cells), dockButton(options)]
  const room = options.size - 16
  const scale = Math.min(1, list ? Math.max(room / 520, smallest / 11) : room / 412)
  const width = list ? Math.min(520, room / scale) : 412
  const box = h('div', {class: `mini ${options.style}`}, ...body)
  box.style.width = width + 'px'
  box.style.zoom = String(scale)
  box.style.setProperty('--least', smallest / scale + 'px')
  return {scale, element: box}
}

export function renderPreview(options: PreviewOptions) {
  const {scale, element} = options.style === 'radial' ? radial(options) : panel(options)
  return {percent: Math.round(scale * 100), element}
}

export const allIcons = Object.keys(iconPaths)
