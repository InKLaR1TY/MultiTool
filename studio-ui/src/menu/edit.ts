import {actionNode, defaultTitle, newSubmenuKey, nodeTitle} from '../catalog'
import {t} from '../i18n'
import {canMove, children, copy, depth, locate, type Context, type Menus, type Node, type Root} from '../model'

export const maxLevel = 3
export const maxInList = 128
export const maxInMenu = 512

export const total = (nodes: Node[]): number => nodes.reduce((sum, node) => sum + 1 + total(node.children ?? []), 0)
const widest = (nodes: Node[]): number => Math.max(nodes.length, ...nodes.map(node => widest(node.children ?? [])))

export function fits(nodes: Node[], edit: (nodes: Node[]) => void): boolean {
  const trial = copy(nodes)
  edit(trial)
  return total(trial) <= maxInMenu && widest(trial) <= maxInList
}

export function tooDeep(nodes: Node[], id: string, key: string): boolean {
  const found = locate(nodes, id)
  const previous = found?.items[found.index - 1]
  return key === 'ArrowRight' && !!previous?.children && !canMove(nodes, id, previous.id, 'inside')
}

export function hasOverride(menus: Menus, context: Context, process: string): boolean {
  return !process || !!menus.overrides?.[process]?.[context]
}

export function editable(menus: Menus, context: Context, process: string): Node[] {
  if (!process) return children(menus[context])
  const all = menus.overrides ??= {}
  const own = all[process] ??= {}
  return children(own[context] ??= copy(menus[context]) as Root)
}

export function uniqueId(nodes: Node[], wanted: string): string {
  let id = wanted
  for (let n = 2; locate(nodes, id); n++) id = `${wanted}-${n}`
  return id
}

export function insert(nodes: Node[], node: Node, selected: string): Node {
  const added = {...node, id: uniqueId(nodes, node.id)}
  const found = locate(nodes, selected)
  if (!found) {
    nodes.push(added)
    return added
  }
  const target = found.path.at(-1)!
  const height = depth(added)
  if (target.children && found.path.length + height <= maxLevel && !added.children) {
    target.children.push(added)
    return added
  }
  let path = found.path
  while (path.length > 1 && path.length - 1 + height + Number(!!added.children) > maxLevel) path = path.slice(0, -1)
  const place = locate(nodes, path.at(-1)!.id)!
  place.items.splice(place.index + 1, 0, added)
  return added
}

export const addAction = (nodes: Node[], id: string, selected: string) => insert(nodes, actionNode(id), selected)

export const addSubmenu = (nodes: Node[], selected: string) =>
  insert(nodes, {id: 'menu.custom', titleKey: newSubmenuKey, icon: 'menu.misc', children: []}, selected)

export function remove(nodes: Node[], id: string): {node: Node, next: string} | undefined {
  const found = locate(nodes, id)
  if (!found) return
  const [node] = found.items.splice(found.index, 1)
  const neighbour = found.items[found.index] ?? found.items[found.index - 1] ?? found.path.at(-2)
  return {node, next: neighbour?.id ?? ''}
}

export function rename(node: Node, title: string): boolean {
  const next = title.trim(), before = node.titleKey, standard = defaultTitle(node)
  if (!next || next === t(standard)) node.titleKey = standard
  else if (next !== nodeTitle(node)) node.titleKey = next
  return node.titleKey !== before
}
