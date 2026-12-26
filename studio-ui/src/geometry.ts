import {get, type Data, type Node} from './model'

export interface Metrics {innerRadius: number, ringWidth: number, outerRingWidth: number, maxPerRing: number, labels: boolean, icons: boolean}
export interface Point {x: number, y: number}
export interface Sector {path: number[], start: number, sweep: number, inner: number, outer: number}
export interface Layout {metrics: Metrics, tree: Node[], level: number[], inner: Sector[], fan: Sector[]}

const radians = Math.PI / 180
const maxFan = 8

export function metrics(settings: Data): Metrics {
  const value = (name: string) => get(settings, ['menu', name])
  return {
    innerRadius: Number(value('innerRadius')), ringWidth: Number(value('ringWidth')), outerRingWidth: Number(value('outerRingWidth')),
    maxPerRing: Number(value('maxPerRing')), labels: value('labels') !== false, icons: value('icons') !== false
  }
}

export const innerEdge = (m: Metrics) => m.innerRadius + m.ringWidth
export const fanStart = (m: Metrics) => innerEdge(m) + 4
export const fanEnd = (m: Metrics) => fanStart(m) + m.outerRingWidth
export const outerRadius = (m: Metrics) => fanEnd(m) + 8
export function dockRadius(m: Metrics): number {
  return Math.min(34, (Math.SQRT2 * outerRadius(m) - 6 / Math.SQRT2 - fanEnd(m) - 2) / (1 + Math.SQRT2))
}

export const middle = (sector: Sector) => sector.start + sector.sweep / 2

export const settingsAction = 'app.settings'

export const undocked = (nodes: Node[]) => nodes.filter(node => node.action !== settingsAction)

export function paginate(nodes: Node[], limit: number, childLimit = Math.min(maxFan, limit)): Node[] {
  const page = nodes.length > limit
    ? [...nodes.slice(0, limit - 1), {id: 'ui.more', titleKey: 'studio.more', icon: 'ui.more', children: nodes.slice(limit - 1)}]
    : nodes
  return page.map(node => node.children?.length ? {...node, children: paginate(node.children, childLimit, limit)} : node)
}

export function childrenAt(tree: Node[], path: number[]): Node[] {
  return path.reduce((nodes, index) => nodes[index]?.children ?? [], tree)
}

export function nodeAt(tree: Node[], path: number[]): Node | undefined {
  return path.length ? childrenAt(tree, path.slice(0, -1))[path.at(-1)!] : undefined
}

export function pathTo(nodes: Node[], id: string): number[] | undefined {
  for (const [index, node] of nodes.entries()) {
    if (node.id === id) return [index]
    const nested = node.children && pathTo(node.children, id)
    if (nested) return [index, ...nested]
  }
}

export function layoutRadial(nodes: Node[], m: Metrics, openPath: number[]): Layout {
  const tree = paginate(nodes, m.maxPerRing)
  const level = openPath.length % 2 ? openPath.slice(0, -1) : openPath
  const items = childrenAt(tree, level)
  const sweep = 360 / items.length
  const inner = items.map((_, index): Sector =>
    ({path: [...level, index], start: sweep * (index - .5), sweep, inner: m.innerRadius, outer: innerEdge(m)}))
  const open = openPath.length % 2 ? inner[openPath.at(-1)!] : undefined
  const fanItems = open ? childrenAt(tree, openPath) : []
  const step = Math.min(44, Math.max(32, 200 / fanItems.length))
  const fan = fanItems.map((_, index): Sector => ({
    path: [...openPath, index], start: middle(open!) + step * (index - fanItems.length / 2), sweep: step, inner: fanStart(m), outer: fanEnd(m)
  }))
  return {metrics: m, tree, level, inner, fan}
}

export function openPathFor(tree: Node[], path: number[]): number[] {
  return path.length % 2 && nodeAt(tree, path)?.children?.length ? path : path.slice(0, -1)
}

export const polar = (radius: number, angle: number): Point =>
  ({x: radius * Math.sin(angle * radians), y: -radius * Math.cos(angle * radians)})

const point = (radius: number, angle: number) => {
  const {x, y} = polar(radius, angle)
  return `${x.toFixed(2)} ${y.toFixed(2)}`
}

export function ringPath(inner: number, outer: number, start: number, sweep: number): string {
  if (sweep >= 359.99) {
    const circle = (r: number, turn: number) => `M${-r} 0A${r} ${r} 0 1 ${turn} ${r} 0A${r} ${r} 0 1 ${turn} ${-r} 0Z`
    return circle(outer, 1) + circle(inner, 0)
  }
  const inset = (radius: number) => Math.asin(1 / radius) / radians
  const end = start + sweep, a = inset(outer), b = inset(inner)
  const large = (gap: number) => Number(sweep - 2 * gap > 180)
  return `M${point(outer, start + a)}A${outer} ${outer} 0 ${large(a)} 1 ${point(outer, end - a)}` +
    `L${point(inner, end - b)}A${inner} ${inner} 0 ${large(b)} 0 ${point(inner, start + b)}Z`
}

export function arcPath(radius: number, start: number, sweep: number): string {
  return `M${point(radius, start)}A${radius} ${radius} 0 ${Number(sweep > 180)} 1 ${point(radius, start + sweep)}`
}

export function labelLimit(sector: Sector, m: Metrics, fan: boolean): number {
  if (fan) return (sector.sweep < 36 ? 60 : sector.sweep < 40 ? 66 : 72) * m.outerRingWidth / 76
  const count = Math.round(360 / sector.sweep)
  const base = count <= 4 ? 64 : count === 5 ? 60 : count === 6 ? 54 : count === 7 ? 50 : count === 8 ? 46 : 40
  return (base + (m.icons ? 0 : 6)) * m.ringWidth / 86
}

export type Measure = (text: string, size: number, weight: number) => number

export function ellipsize(text: string, fits: (text: string) => boolean): string {
  if (fits(text)) return text
  const letters = [...text]
  letters.pop()
  while (letters.length > 1 && !fits(letters.join('').trimEnd() + '…')) letters.pop()
  return letters.join('').trimEnd() + '…'
}

export function wrap(text: string, lines: number, fits: (text: string) => boolean): string[] {
  if (lines <= 1 || fits(text)) return [ellipsize(text, fits)]
  const words = text.split(' ')
  let count = 1
  while (count < words.length && fits(words.slice(0, count + 1).join(' '))) count++
  const first = words.slice(0, count).join(' ')
  if (count === words.length || !fits(first)) return [ellipsize(text, fits)]
  return [first, ...wrap(words.slice(count).join(' '), lines - 1, fits)]
}
