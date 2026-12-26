import {actionIcon, actionTitle, findAction, installed, installedNodes, nodeIcon, nodeTitle, defaultTitle, sectionsFor} from '../catalog'
import {button, chooseProcess, confirmButton, iconButton, muted, segmented, slider, textInput, toggle} from '../controls'
import {h, icon} from '../dom'
import {fanEnd, metrics} from '../geometry'
import {s, t} from '../i18n'
import {addAction, addSubmenu, editable, fits, hasOverride, maxInList, maxInMenu, maxLevel, remove, rename, tooDeep} from '../menu/edit'
import {allIcons, renderPreview, type Style} from '../menu/preview'
import {removedText, renderTree} from '../menu/tree'
import {contexts, copy, locate, move, moveWithKey, previewContext, tree, type Context, type Node, type Trigger} from '../model'
import {chooser, popover} from '../popover'
import {renderRow, type Group, type Page, type Row} from '../rows'
import type {Store} from '../store'
import {paramRow} from './params'

const view = {context: 'text' as Context, process: '', selected: '', renaming: '', expanded: new Set<string>(), trigger: 'styleHold' as Trigger}
let undo: {text: string, apply: () => void, generation: number} | undefined

export function openMenu(context: Context, selected: string) {
  Object.assign(view, {context, selected, process: ''})
  followContext()
}

function followContext() {
  if (view.context === 'tray') view.trigger = 'styleTray'
  else if (view.trigger === 'styleTray') view.trigger = 'styleHold'
}

const styles = (): [Style, string][] => [['radial', s('style.radial')], ['list', s('style.list')], ['grid', s('style.grid')]]

function styleRows(store: Store): Row[] {
  return (['styleHold', 'styleClick', 'styleTray'] as const).map(key => ({
    label: s('menu.' + key),
    control: () => segmented(s('menu.' + key), styles(), store.get('menu', key) as Style, value => {
      view.trigger = key
      store.change(['menu', key], value)
    })
  }))
}

function sizeRows(store: Store): Row[] {
  const size = (key: string, low: number, high: number, unit: string): Row => ({
    label: s('menu.' + key), help: key === 'maxPerRing' ? s('menu.maxPerRing.help') : undefined,
    control: () => slider(s('menu.' + key), Number(store.get('menu', key)), low, high, unit, value => store.change(['menu', key], value))
  })
  const flag = (key: string): Row => ({
    label: s('menu.' + key), control: () => toggle(s('menu.' + key), store.get('menu', key) !== false, value => store.change(['menu', key], value))
  })
  return [size('innerRadius', 24, 60, 'px'), size('ringWidth', 56, 110, 'px'), size('outerRingWidth', 50, 100, 'px'),
    size('maxPerRing', 4, 12, ''), flag('labels'), flag('icons'), {
      label: s('menu.compatibility'), help: s('menu.compatibility.help'),
      control: () => toggle(s('menu.compatibility'), store.get('menu', 'compatibility') === true, value => store.change(['menu', 'compatibility'], value))
    }]
}

function editor(store: Store): HTMLElement {
  if (view.process && !store.menus.overrides?.[view.process]) view.process = ''
  const bar = h('div', {class: 'menu-bar'})
  const programs = h('div', {class: 'program-tabs'})
  const treeBox = h('div', {class: 'tree-box'})
  const tools = h('div', {class: 'tree-tools'})
  const notice = h('div', {class: 'tree-notice', role: 'status'})
  const details = h('div', {class: 'details'})
  const preview = h('div', {class: 'preview'})
  const columns = h('div', {class: 'menu-columns'})
  const current = () => tree(store.menus, view.context, view.process)
  const shown = (nodes = current()) => installedNodes(nodes, store.info.absent)
  const change = () => editable(store.menus, view.context, view.process)
  const disabled = () => (store.get('disabledActions') as string[]) ?? []

  const focusRow = () => treeBox.querySelector<HTMLElement>('.tree-row[tabindex="0"]')?.focus({preventScroll: false})
  const reveal = (id: string) => {
    for (const node of locate(current(), id)?.path.slice(0, -1) ?? []) view.expanded.add(node.id)
  }
  const select = (id: string, focus = true) => {
    view.selected = id
    reveal(id)
    drawTree()
    drawDetails()
    drawPreview()
    if (focus) focusRow()
  }
  const commit = (id: string, focus = true) => {
    undo = undefined
    refusal = ''
    select(id, focus)
    drawTools()
    store.changeMenus()
  }

  let refusal = ''
  const refuse = (text: string) => {
    refusal = text
    drawTools()
  }
  const limits = () => s('menu.limit.items', {list: maxInList, menu: maxInMenu})
  const levels = () => s('menu.limit.levels', {n: maxLevel})
  const add = (insert: (nodes: Node[]) => Node, focus = true) => {
    if (!fits(current(), insert)) return refuse(limits())
    const node = insert(change())
    if (!focus) view.renaming = node.id
    commit(node.id, focus)
  }
  const removeProgram = (process: string) => {
    const menus = store.menus, saved = menus.overrides![process], order = Object.keys(menus.overrides!), active = view.process === process
    const position = order.indexOf(process)
    delete menus.overrides![process]
    if (active) view.process = ''
    undo = {text: s('menu.program_removed', {name: process}), generation: store.generation, apply: () => {
      const kept = menus.overrides ?? {}
      menus.overrides = Object.fromEntries([...order.map(name => [name, name === process ? saved : kept[name]]), ...Object.entries(kept)]
        .filter(([, value]) => value))
      if (active) view.process = process
      undo = undefined
      store.changeMenus()
      open()
      focusProgram(position + 1)
    }}
    store.changeMenus()
    open()
    if (order.length > 1) focusProgram(position + 1)
    else notice.querySelector<HTMLElement>('button')?.focus()
  }
  const focusProgram = (index: number) => {
    const tabs = programs.querySelectorAll<HTMLElement>('.program-tab > button:first-child')
    tabs[Math.min(index, tabs.length - 1)]?.focus()
  }

  function drawBar() {
    const available = view.process ? contexts.filter(context => context !== 'tray') : contexts
    const add = button(s('menu.add_program'), () => chooseProcess(add, s('menu.add_program'), store.info.processes, name => {
      const known = Object.keys(store.menus.overrides ?? {}).find(key => key.toLowerCase() === name.toLowerCase())
      view.process = known ?? name
      if (view.context === 'tray') view.context = 'text'
      followContext()
      if (!known) { change(); store.changeMenus() }
      open()
    }), {kind: 'ghost', icon: 'ui.plus'})
    bar.replaceChildren(segmented(s('menu.context'), available.map(context => [context, s('context.' + context)]), view.context, value => {
      view.context = value
      view.selected = ''
      followContext()
      openContent()
    }), add)
    const names = Object.keys(store.menus.overrides ?? {})
    programs.hidden = !names.length
    const tab = (process: string) => h('span', {class: `program-tab${process === view.process ? ' active' : ''}`},
      h('button', {type: 'button', 'aria-pressed': String(process === view.process), class: process ? 'mono' : '', onclick: () => {
        view.process = process
        if (process && view.context === 'tray') view.context = 'text'
        followContext()
        open()
      }}, process || s('menu.all_programs')),
      process !== '' && iconButton('ui.close', s('remove_name', {name: process}), () => removeProgram(process), 14))
    programs.replaceChildren(...['', ...names].map(tab))
  }

  function drawTree() {
    const state = {nodes: shown(), disabled: disabled(), selected: view.selected, renaming: view.renaming, expanded: view.expanded}
    const events = {
      select,
      refused: () => refuse(levels()),
      toggle: (id: string, open?: boolean) => {
        if (open ?? !view.expanded.has(id)) view.expanded.add(id)
        else view.expanded.delete(id)
        const hidden = !locate(current(), view.selected)?.path.slice(0, -1).every(node => view.expanded.has(node.id))
        view.selected = hidden ? id : view.selected
        if (hidden) { drawDetails(); drawPreview() }
        drawTree()
        focusRow()
      },
      rename: (id: string) => {
        view.renaming = id
        select(id, false)
        const input = treeBox.querySelector<HTMLInputElement>('.rename')
        input?.focus()
        input?.select()
      },
      renamed: (id: string, title: string | undefined) => {
        view.renaming = ''
        const node = locate(change(), id)?.path.at(-1)
        if (node && title !== undefined && rename(node, title)) commit(id)
        else select(id)
      },
      remove: (id: string) => {
        const {context, process} = view
        const root = copy((process && store.menus.overrides?.[process]?.[context]) || store.menus[context])
        const removed = remove(change(), id)
        if (!removed) return
        commit(removed.next)
        undo = {text: removedText(removed.node), generation: store.generation, apply: () => {
          if (process) store.menus.overrides![process][context] = root
          else store.menus[context] = root
          Object.assign(view, {context, process, selected: id})
          drawBar()
          commit(id)
        }}
        drawTools()
      },
      move: (source: string, target: string, where: 'before' | 'inside' | 'after') => {
        if (!fits(current(), nodes => move(nodes, source, target, where))) refuse(limits())
        else if (move(change(), source, target, where)) commit(source)
      },
      shift: (id: string, key: string) => {
        if (tooDeep(current(), id, key)) refuse(levels())
        else if (!fits(current(), nodes => moveWithKey(nodes, id, key))) refuse(limits())
        else if (moveWithKey(copy(current()), id, key) && moveWithKey(change(), id, key)) commit(id)
      }
    }
    treeBox.replaceChildren(renderTree(state, events))
  }

  function drawTools() {
    const action = button(s('menu.add_action'), () => {
      const allowed = sectionsFor(view.context)
      const list = allowed.flatMap(section => installed(store.info.absent).filter(action => action.section === section).map(action => ({
        id: action.id, title: action.menuOnly ? t(action.id) : actionTitle(action.id), icon: actionIcon(action.id), group: s('section.' + section)
      })))
      chooser(action, s('menu.add_action'), list, id => add(nodes => addAction(nodes, id, view.selected)),
        {placeholder: s('actions.search'), empty: s('nothing')})
    }, {icon: 'ui.plus'})
    const submenu = button(s('menu.add_submenu'), () => {
      add(nodes => addSubmenu(nodes, view.selected), false)
      const input = treeBox.querySelector<HTMLInputElement>('.rename')
      input?.focus()
      input?.select()
    }, {icon: 'ui.plus'})
    const reset = confirmButton(s('menu.reset'), s('menu.reset.ask'), s('yes_reset'), () => {
      undo = undefined
      void store.replace('resetSection', {section: 'menu', context: view.context, process: view.process})
    }, 'ghost danger')
    tools.replaceChildren(action, submenu, reset)
    const inherited = !hasOverride(store.menus, view.context, view.process)
    const mine = undo?.generation === store.generation ? undo : undefined
    notice.replaceChildren(...refusal ? [h('span', {class: 'notice warning'}, icon('ui.warning', 14), refusal)]
      : mine ? [muted(mine.text), button(s('undo'), mine.apply, {kind: 'ghost', small: true})] : inherited ? [muted(s('menu.inherited', {name: view.process}))] : [])
  }

  function drawDetails() {
    const node = locate(current(), view.selected)?.path.at(-1)
    details.replaceChildren()
    if (!node) return
    const update = (edit: (node: Node) => void) => {
      const target = locate(change(), view.selected)?.path.at(-1)
      if (!target) return
      edit(target)
      undo = undefined
      drawTree()
      drawPreview()
      drawTools()
      store.changeMenus()
    }
    const standard = defaultTitle(node)
    const rows: Row[] = [{
      label: s('menu.name'), help: s('menu.name.help'),
      control: () => textInput(s('menu.name'), node.titleKey && node.titleKey !== standard ? nodeTitle(node) : '',
        value => update(target => rename(target, value)), {width: 180, placeholder: t(standard), limit: 80})
    }, {
      label: s('menu.icon'), control: () => {
        const choose = h('button', {type: 'button', class: 'button secondary icon-choice', 'aria-label': s('menu.icon'), 'aria-haspopup': 'dialog'},
          icon(nodeIcon(node)), icon('ui.chevron_down', 14))
        choose.addEventListener('click', () => iconPicker(choose, nodeIcon(node), id => {
          update(target => { target.icon = id })
          drawDetails()
        }))
        return choose
      }
    }]
    for (const param of findAction(node.action)?.params ?? []) {
      const shared = store.get('actionParams', node.action!, param.id)
      rows.push(paramRow(param, node.params?.[param.id] ?? shared, value => update(target => { target.params = {...target.params, [param.id]: value} })))
    }
    details.append(...rows.map(row => renderRow(row)))
  }

  function drawPreview() {
    const trigger = view.trigger, context = previewContext(view.context, trigger)
    const nodes = shown(context === view.context ? current() : tree(store.menus, context, context === 'tray' ? '' : view.process))
    const measured = metrics(store.settings), style = store.get('menu', trigger) as Style
    const wide = style === 'radial' ? 2 * (fanEnd(measured) + 8) : style === 'list' ? 536 : 428
    columns.style.setProperty('--preview-width', wide + 'px')
    const size = Math.max(280, Math.floor(Math.min(preview.clientWidth || 360, wide, Math.max(320, innerHeight - 140))))
    const {percent, element} = renderPreview({size,
      nodes, selected: context === view.context ? view.selected : '', disabled: disabled(), metrics: measured, style,
      click: trigger !== 'styleHold', context: s('context.' + context), pick: id => { if (context === view.context && locate(current(), id)) select(id) }
    })
    const frame = h('div', {class: 'preview-frame', role: 'img', 'aria-label': s('preview')}, element)
    frame.style.width = size + 'px'
    if (style === 'radial') frame.style.height = size + 'px'
    const caption = muted(s('preview.scale', {name: s('context.' + context), n: percent}))
    const old = preview.querySelector('.segmented')
    if (!old) {
      preview.replaceChildren(h('div', {class: 'preview-head'}, segmented<Trigger>(s('preview.trigger'),
        [['styleHold', s('preview.hold')], ['styleClick', s('preview.click')], ['styleTray', s('preview.tray')]], view.trigger,
        value => { view.trigger = value; drawPreview() })), frame, h('div', {class: 'preview-foot'}, caption))
    } else {
      preview.querySelector('.preview-frame')!.replaceWith(frame)
      preview.querySelector('.preview-foot > .muted')!.replaceWith(caption)
      for (const item of old.querySelectorAll<HTMLElement>('[role=radio]')) {
        const chosen = item.dataset.value === view.trigger
        item.setAttribute('aria-checked', String(chosen))
        item.tabIndex = chosen ? 0 : -1
      }
    }
  }

  function openContent() {
    refusal = ''
    if (!locate(shown(), view.selected)) view.selected = shown()[0]?.id ?? ''
    reveal(view.selected)
    drawTree()
    drawTools()
    drawDetails()
    drawPreview()
  }
  function open() {
    drawBar()
    openContent()
  }
  const hint = h('p', {class: 'small muted tree-hint'}, s('menu.hint'))
  columns.append(h('div', {class: 'menu-tree'}, treeBox, hint, details), preview)
  open()
  store.watch(path => { if (path[0] === 'menu') drawPreview() })
  let width = 0
  new ResizeObserver(() => {
    if (preview.clientWidth === width) return
    width = preview.clientWidth
    drawPreview()
  }).observe(preview)
  return h('div', {class: 'menu-page'}, bar, programs, tools, notice, columns,
    groupBlock(s('menu.sizes'), sizeRows(store)), groupBlock(s('menu.styles'), styleRows(store)))
}

const groupBlock = (title: string, rows: Row[]) => h('section', {class: 'group'}, h('h2', {}, title), ...rows.map(row => renderRow(row)))

function iconPicker(anchor: HTMLElement, current: string, pick: (id: string) => void) {
  const grid = h('div', {class: 'icon-grid', role: 'group'}, ...allIcons.map(id =>
    h('button', {type: 'button', 'aria-label': id, title: id, 'aria-pressed': String(id === current), onclick: () => { panel.close(true); pick(id) }}, icon(id))))
  const panel = popover(anchor, s('menu.icon'), grid, {width: 8 * 32 + 7 * 2 + 28, height: 320, align: 'right'})
  grid.addEventListener('keydown', event => {
    const step = {ArrowRight: 1, ArrowLeft: -1, ArrowDown: 8, ArrowUp: -8}[event.key]
    if (!step) return
    event.preventDefault()
    const items = [...grid.children] as HTMLElement[]
    items[items.indexOf(event.target as HTMLElement) + step]?.focus()
  })
  const chosen = grid.querySelector<HTMLElement>('[aria-pressed=true]') ?? grid.firstElementChild as HTMLElement
  chosen.focus()
}

export function menuPage(store: Store): Page {
  return {
    id: 'menu', title: s('page.menu'), description: s('page.menu.about'),
    groups: (): Group[] => [
      {title: s('menu.sizes'), rows: sizeRows(store)},
      {title: s('menu.styles'), rows: styleRows(store)}
    ],
    body: () => editor(store)
  }
}
