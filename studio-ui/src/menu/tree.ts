import {nodeIcon, nodeTitle} from '../catalog'
import {h, icon} from '../dom'
import {plural, s} from '../i18n'
import {canMove, locate, type Node, type Placement} from '../model'

export interface TreeState {
  nodes: Node[]
  disabled: string[]
  selected: string
  renaming: string
  expanded: Set<string>
}

export interface TreeEvents {
  refused(): void
  select(id: string): void
  toggle(id: string, open?: boolean): void
  rename(id: string): void
  renamed(id: string, title: string | undefined): void
  remove(id: string): void
  move(source: string, target: string, where: Placement): void
  shift(id: string, key: string): void
}

interface Flat {node: Node, level: number, index: number, count: number}

export function flatten(nodes: Node[], expanded: Set<string>, level = 1): Flat[] {
  return nodes.flatMap((node, index) => [
    {node, level, index, count: nodes.length},
    ...(node.children && expanded.has(node.id) ? flatten(node.children, expanded, level + 1) : [])
  ])
}

export function dropPlace(node: Node, open: boolean, ratio: number): {id: string, where: Placement} {
  if (!node.children) return {id: node.id, where: ratio < .5 ? 'before' : 'after'}
  if (ratio >= 1 / 3 && ratio <= 2 / 3) return {id: node.id, where: 'inside'}
  if (ratio > 2 / 3 && open && node.children.length) return {id: node.children[0].id, where: 'before'}
  return {id: node.id, where: ratio < .5 ? 'before' : 'after'}
}

const indent = 20
const threshold = 4
const expandDelay = 400

export function renderTree(state: TreeState, events: TreeEvents): HTMLElement {
  const items = flatten(state.nodes, state.expanded)
  const tree = h('div', {class: 'tree', role: 'tree', 'aria-label': s('menu.tree')})
  const active = items.some(({node}) => node.id === state.selected) ? state.selected : items[0]?.node.id
  for (const {node, level, index, count} of items) tree.append(row(node, level, index, count))
  if (!items.length) tree.append(h('div', {class: 'tree-empty'}, s('menu.empty')))

  function row(node: Node, level: number, index: number, count: number) {
    const submenu = !!node.children, open = submenu && state.expanded.has(node.id), off = state.disabled.includes(node.action ?? '')
    const title = nodeTitle(node)
    const name = state.renaming === node.id ? renameInput(node, title) : h('span', {class: 'tree-title'}, title)
    const tag = off ? s('menu.off') : submenu ? s('menu.submenu_tag', {n: node.children!.length}) : node.dynamic ? s('menu.dynamic_tag') : node.action ?? ''
    const element = h('div', {
      class: `tree-row${off ? ' off' : ''}`, role: 'treeitem', 'data-id': node.id, 'aria-level': level, 'aria-posinset': index + 1, 'aria-setsize': count,
      'aria-selected': String(node.id === state.selected), 'aria-expanded': submenu ? String(open) : undefined, 'aria-label': `${title}, ${tag}`,
      tabindex: node.id === active ? 0 : -1
    },
      icon('ui.grip', 14, {class: 'icon grip'}),
      submenu ? h('span', {class: 'twist'}, icon(open ? 'ui.chevron_down' : 'ui.chevron_right', 14)) : h('span', {class: 'twist'}),
      icon(nodeIcon(node)), name,
      h('span', {class: `tree-tag${!off && !submenu && !node.dynamic ? ' mono' : ''}`}, tag),
      h('span', {class: 'tree-actions'}, action('ui.edit', s('menu.rename', {name: title}), () => events.rename(node.id)),
        action('ui.trash', s('menu.remove', {name: title}), () => events.remove(node.id))))
    element.style.paddingLeft = 4 + (level - 1) * indent + 'px'
    return element
  }

  function action(id: string, label: string, run: () => void) {
    return h('button', {type: 'button', class: 'icon-button', tabindex: -1, 'aria-label': label, title: label, onclick: event => { event.stopPropagation(); run() }}, icon(id))
  }

  function renameInput(node: Node, title: string) {
    const input = h('input', {type: 'text', class: 'field rename', value: title, maxlength: 80, 'aria-label': s('menu.name')})
    let done = false
    const finish = (value?: string) => {
      if (done) return
      done = true
      events.renamed(node.id, value)
    }
    input.addEventListener('keydown', event => {
      event.stopPropagation()
      if (event.key === 'Enter') finish(input.value)
      if (event.key === 'Escape') finish()
    })
    input.addEventListener('blur', () => { if (input.isConnected) finish(input.value) })
    return input
  }

  const idOf = (target: EventTarget | null) => (target as Element | null)?.closest<HTMLElement>('.tree-row')?.dataset.id
  let dragged = false
  tree.addEventListener('click', event => {
    const id = idOf(event.target)
    if (!id || dragged || (event.target as Element).closest('input')) return
    if ((event.target as Element).closest('.twist') && locate(state.nodes, id)!.path.at(-1)!.children) events.toggle(id)
    else events.select(id)
  })
  tree.addEventListener('dblclick', event => {
    const id = idOf(event.target)
    if (id && !(event.target as Element).closest('input, button, .twist')) events.rename(id)
  })
  tree.addEventListener('keydown', event => {
    if (event.target !== (event.target as Element).closest('.tree-row')) return
    const id = idOf(event.target)!
    const position = items.findIndex(({node}) => node.id === id)
    const current = items[position]
    if (event.altKey && event.key.startsWith('Arrow')) {
      event.preventDefault()
      events.shift(id, event.key)
      return
    }
    const go = (index: number) => events.select(items[Math.max(0, Math.min(items.length - 1, index))].node.id)
    const open = state.expanded.has(id)
    const commands: Record<string, () => void> = {
      ArrowDown: () => go(position + 1), ArrowUp: () => go(position - 1), Home: () => go(0), End: () => go(items.length - 1),
      ArrowRight: () => { if (current.node.children) open ? go(position + 1) : events.toggle(id, true) },
      ArrowLeft: () => {
        if (current.node.children && open) events.toggle(id, false)
        else if (current.level > 1) events.select(locate(state.nodes, id)!.path.at(-2)!.id)
      },
      Enter: () => current.node.children ? events.toggle(id) : events.select(id),
      ' ': () => events.select(id), F2: () => events.rename(id), Delete: () => events.remove(id)
    }
    if (!commands[event.key]) return
    event.preventDefault()
    commands[event.key]()
  })

  tree.addEventListener('pointerdown', event => {
    dragged = false
    const source = idOf(event.target)
    if (!source || event.button || (event.target as Element).closest('button, input, .twist')) return
    drag(source, event)
  })

  function drag(source: string, start: PointerEvent) {
    const controller = new AbortController()
    const {signal} = controller
    const origin = tree.querySelector<HTMLElement>(`[data-id="${CSS.escape(source)}"]`)!
    const line = h('div', {class: 'drop-line'})
    let ghost: HTMLElement | undefined
    let target: {id: string, where: Placement, allowed: boolean} | undefined
    let waiting: {id: string, timer: ReturnType<typeof setTimeout>} | undefined
    let pointer = {x: start.clientX, y: start.clientY}
    let frame = 0

    const wait = (id?: string) => {
      if (waiting?.id === id) return
      clearTimeout(waiting?.timer)
      waiting = id ? {id, timer: setTimeout(() => expand(id), expandDelay)} : undefined
    }
    const expand = (id: string) => {
      if (state.expanded.has(id)) return
      state.expanded.add(id)
      const parent = tree.querySelector<HTMLElement>(`[data-id="${CSS.escape(id)}"]`)!
      const level = Number(parent.getAttribute('aria-level'))
      const node = locate(state.nodes, id)!.path.at(-1)!
      parent.setAttribute('aria-expanded', 'true')
      parent.querySelector('.twist')!.replaceChildren(icon('ui.chevron_down', 14))
      const rows = flatten(node.children!, state.expanded, level + 1).map(item => row(item.node, item.level, item.index, item.count))
      parent.after(...rows)
      follow()
    }
    const mark = () => {
      for (const element of tree.querySelectorAll('.nesting, .refused')) element.classList.remove('nesting', 'refused')
      line.remove()
      if (!target) return
      const element = tree.querySelector<HTMLElement>(`[data-id="${CSS.escape(target.id)}"]`)!
      if (target.where === 'inside') { element.classList.add(target.allowed ? 'nesting' : 'refused'); return }
      line.classList.toggle('refused', !target.allowed)
      line.style.left = parseFloat(element.style.paddingLeft) + 'px'
      line.style.top = element.offsetTop + (target.where === 'after' ? element.offsetHeight : 0) - 1 + 'px'
      tree.append(line)
    }
    const follow = () => {
      ghost!.style.transform = `translate(${pointer.x + 14}px, ${pointer.y + 12}px)`
      const area = tree.getBoundingClientRect()
      const element = pointer.x >= area.left - 24 && pointer.x <= area.right + 24
        ? [...tree.querySelectorAll<HTMLElement>('.tree-row')].find(item => {
          const bounds = item.getBoundingClientRect()
          return pointer.y >= bounds.top && pointer.y < bounds.bottom
        }) : undefined
      const id = element?.dataset.id
      if (!element || !id || id === source) { target = undefined; wait(); mark(); return }
      const node = locate(state.nodes, id)!.path.at(-1)!
      const bounds = element.getBoundingClientRect()
      const open = !!node.children?.length && state.expanded.has(id)
      const place = dropPlace(node, open, (pointer.y - bounds.top) / bounds.height)
      target = place.id === source ? undefined : {...place, allowed: canMove(state.nodes, source, place.id, place.where)}
      wait(node.children && !open ? id : undefined)
      mark()
    }
    const scroll = () => {
      const view = document.querySelector('#content')!
      const bounds = view.getBoundingClientRect()
      const step = pointer.y < bounds.top + 32 ? -8 : pointer.y > bounds.bottom - 32 ? 8 : 0
      if (step) { view.scrollBy(0, step); follow() }
      frame = requestAnimationFrame(scroll)
    }
    const finish = (drop: boolean) => {
      controller.abort()
      cancelAnimationFrame(frame)
      wait()
      if (!ghost) return
      ghost.remove()
      line.remove()
      document.body.classList.remove('dragging')
      dragged = true
      setTimeout(() => { dragged = false })
      if (drop && target?.allowed) events.move(source, target.id, target.where)
      else {
        events.select(source)
        if (drop && target) events.refused()
      }
    }
    addEventListener('pointermove', event => {
      pointer = {x: event.clientX, y: event.clientY}
      if (!ghost) {
        if (Math.hypot(pointer.x - start.clientX, pointer.y - start.clientY) < threshold) return
        ghost = origin.cloneNode(true) as HTMLElement
        ghost.classList.add('drag-copy')
        ghost.setAttribute('aria-hidden', 'true')
        document.body.append(ghost)
        document.body.classList.add('dragging')
        frame = requestAnimationFrame(scroll)
      }
      follow()
    }, {signal})
    addEventListener('pointerup', () => finish(true), {signal})
    addEventListener('pointercancel', () => finish(false), {signal})
    addEventListener('blur', () => finish(false), {signal})
    addEventListener('keydown', event => {
      if (event.key === 'Escape' && ghost) { event.preventDefault(); event.stopPropagation(); finish(false) }
    }, {signal, capture: true})
  }

  return tree
}

export const removedText = (node: Node) => node.children
  ? `${s('menu.removed', {name: nodeTitle(node)})} ${plural('menu.items', node.children.length)}` : s('menu.removed', {name: nodeTitle(node)})
