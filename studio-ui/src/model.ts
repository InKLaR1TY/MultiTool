import defaults from '../../assets/defaults/settings.json'
import defaultTree from '../../assets/defaults/menus.json'

export type Value = null | boolean | number | string | Value[] | Data
export interface Data { [key: string]: Value }
export const contexts = ['none', 'text', 'files', 'tray'] as const
export type Context = typeof contexts[number]
export interface Node {
  id: string
  titleKey?: string
  icon?: string
  action?: string
  dynamic?: string
  params?: Data
  children?: Node[]
}
export type Root = Node | Node[]
export type Menus = Record<Context, Root> & {overrides?: Record<string, Partial<Record<Context, Root>>>}
export const defaultSettings: Data = {
  ...defaults,
  actionParams: {},
  converter: {destination: 'adjacent', folder: '', rememberFormat: true}
}
export const defaultMenus: Menus = defaultTree
export const copy = structuredClone

export function object(value: unknown): value is Data {
  return value !== null && typeof value === 'object' && !Array.isArray(value)
}

export function get(root: Data, path: string[]): Value | undefined {
  let value: Value | undefined = root
  for (const key of path) value = object(value) && Object.hasOwn(value, key) ? value[key] : undefined
  return value
}

export function set(root: Data, path: string[], value: Value): void {
  let destination = root
  for (const key of path.slice(0, -1)) {
    const child = Object.hasOwn(destination, key) ? destination[key] : undefined
    if (object(child)) destination = child
    else {
      const next: Data = {}
      Object.defineProperty(destination, key, {value: next, writable: true, enumerable: true, configurable: true})
      destination = next
    }
  }
  Object.defineProperty(destination, path.at(-1)!, {value, writable: true, enumerable: true, configurable: true})
}

export function merge(base: Data, patch: Data): Data {
  const result = copy(base)
  for (const [key, value] of Object.entries(patch)) {
    const before = Object.hasOwn(result, key) ? result[key] : undefined
    set(result, [key], object(before) && object(value) ? merge(before, value) : copy(value))
  }
  return result
}

export function diff(before: Data, after: Data): Data {
  const result: Data = {}
  for (const [key, next] of Object.entries(after)) {
    const previous = Object.hasOwn(before, key) ? before[key] : undefined
    if (object(previous) && object(next)) {
      const patch = diff(previous, next)
      if (Object.keys(patch).length) set(result, [key], patch)
    } else if (JSON.stringify(previous) !== JSON.stringify(next)) set(result, [key], next)
  }
  return result
}

export function children(root: Root): Node[] {
  return Array.isArray(root) ? root : (root.children ??= [])
}

export function tree(menus: Menus, context: Context, process: string): Node[] {
  return children((process && menus.overrides?.[process]?.[context]) || menus[context])
}

export function locate(nodes: Node[], id: string, path: Node[] = []): {items: Node[], index: number, path: Node[]} | undefined {
  for (const [index, item] of nodes.entries()) {
    const current = [...path, item]
    if (item.id === id) return {items: nodes, index, path: current}
    const nested = item.children && locate(item.children, id, current)
    if (nested) return nested
  }
}

export function depth(node: Node): number {
  return 1 + Math.max(0, ...(node.children ?? []).map(depth))
}

export type Placement = 'before' | 'inside' | 'after'
export function canMove(nodes: Node[], source: string, target: string, where: Placement): boolean {
  const from = locate(nodes, source), to = locate(nodes, target)
  if (!from || !to || to.path.some(node => node.id === source)) return false
  const item = from.items[from.index], destination = to.items[to.index]
  if (where === 'inside' && !destination.children) return false
  return to.path.length + depth(item) - (where === 'inside' ? 0 : 1) <= 3
}

export function move(nodes: Node[], source: string, target: string, where: Placement): boolean {
  if (!canMove(nodes, source, target, where)) return false
  const from = locate(nodes, source)!
  const [item] = from.items.splice(from.index, 1)
  const to = locate(nodes, target)!
  if (where === 'inside') to.items[to.index].children!.push(item)
  else to.items.splice(to.index + Number(where === 'after'), 0, item)
  return true
}

export function moveWithKey(nodes: Node[], id: string, key: string): boolean {
  const found = locate(nodes, id)
  if (!found) return false
  const parent = found.path.at(-2)
  const previous = found.items[found.index - 1]
  const next = found.items[found.index + 1]
  if (key === 'ArrowUp' && previous) return move(nodes, id, previous.id, 'before')
  if (key === 'ArrowDown' && next) return move(nodes, id, next.id, 'after')
  if (key === 'ArrowRight' && previous) return move(nodes, id, previous.id, 'inside')
  if (key === 'ArrowLeft' && parent) return move(nodes, id, parent.id, 'after')
  return false
}

export function hotkeyText(value: string): string[] {
  const double = /^Double(Ctrl|Shift|Alt)$/.exec(value)
  return double ? [`${double[1]} × 2`] : value.split('+').filter(Boolean)
}

export function recordKey(event: Pick<KeyboardEvent, 'key' | 'code' | 'ctrlKey' | 'altKey' | 'shiftKey' | 'metaKey'>): string {
  const modifiers = [event.ctrlKey && 'Ctrl', event.altKey && 'Alt', event.shiftKey && 'Shift', event.metaKey && 'Win'].filter(Boolean)
  const code = /^(Key([A-Z])|Digit([0-9]))$/.exec(event.code)
  const special = /^(F([1-9]|1\d|2[0-4])|Tab|Enter|Escape|Delete|Insert|Home|End|PageUp|PageDown|Arrow(Left|Right|Up|Down))$/
  const key = code?.[2] || code?.[3] || (event.code === 'Space' ? 'Space' : special.test(event.key) ? event.key.replace(/^Arrow/, '') : '')
  const strong = event.ctrlKey || event.altKey || event.metaKey || (event.shiftKey && /^F\d+$/.test(key))
  return strong && key ? [...modifiers, key].join('+') : ''
}

export type Trigger = 'styleHold' | 'styleClick' | 'styleTray'

export function previewContext(edited: Context, trigger: Trigger): Context {
  if (trigger === 'styleTray') return 'tray'
  return edited === 'tray' ? 'text' : edited
}
