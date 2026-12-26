import strings from '../i18n/dev.json.json'
import {farNodes, jsonStats, place, PlaceError, readDocument, treeRows, writeJson, writeLines, type Document, type JsonNode, type TreeRow} from '../dev-json'
import {fields, lazy, line, showPlace, textSource} from '../dev-view'
import {button, copyButton, errorLine, field, h, icon, page, segmented, select, size, style, texts, textPair, toggle, uid, type Tool} from '../kit'
import {visibleRows} from '../window'

const tr = texts(strings)
const views = ['format', 'minify', 'lines', 'tree'] as const
type View = typeof views[number]
const indents: Record<string, string> = {2: '  ', 4: '    ', tab: '\t'}
const css = `
.json-tree { flex: 1; min-height: 96px; display: flex; flex-direction: column; border: var(--line) solid var(--borderControl); border-radius: var(--control-radius); overflow: hidden; }
.json-view { flex: 1; min-height: 0; overflow: auto; }
.json-space { position: relative; min-width: max-content; }
.json-row { height: 24px; display: flex; align-items: center; gap: 6px; padding-right: 10px; white-space: nowrap; font: var(--type-12)/1 "Cascadia Mono", Consolas, monospace; }
.json-row:hover { background: var(--surfaceHover); }
.json-row[aria-selected=true] { background: var(--surfaceSelected); }
.json-row .turn { width: 16px; height: 24px; display: inline-flex; align-items: center; justify-content: center; color: var(--textMuted); }
.json-row .turn .icon { width: 14px; height: 14px; }
.json-value { flex: none; overflow: hidden; text-overflow: ellipsis; max-width: 640px; }
.json-value.is-string { color: var(--success); }
.json-value.is-number { color: var(--accentText); }
.json-value.is-word { color: var(--warning); }
.json-path { flex: none; min-height: 32px; display: flex; flex-wrap: wrap; align-items: center; gap: 6px; padding: 4px 8px; border-top: var(--line) solid var(--border); background: var(--background); }
.json-path > .path { flex: 1 1 100%; }
`

const tool: Tool = {
  id: 'dev.json',
  mount(root, context) {
    const saved = context.saved
    const options = {
      view: views.includes(saved.view as View) ? saved.view as View : 'format',
      indent: String(saved.indent) in indents ? String(saved.indent) : '2',
      sort: saved.sort === true
    }
    let current: Document | undefined, offset = 0
    let closed = new Set<JsonNode>(), rows: TreeRow[] = [], active = 0
    style(css)
    const problem = errorLine(tr)

    const name = uid()
    const layer = h('div', {role: 'presentation'})
    const space = h('div', {class: 'json-space', role: 'presentation'}, layer)
    const view = h('div', {class: 'json-view', role: 'tree', tabindex: 0, 'aria-label': tr('tree')}, space)
    const path = h('span', {class: 'path mono'})
    const tree = h('div', {class: 'json-tree', hidden: true}, view, h('div', {class: 'json-path'}, path,
      copyButton(context, () => rows[active]?.path ?? '', {label: tr('copy_path'), small: true}),
      copyButton(context, () => rows[active] ? writeJson(rows[active].node, indents[options.indent], options.sort) : '', {label: tr('copy_value'), small: true})))
    const step = 24
    const drawTree = () => {
      const {first, last} = visibleRows(view.scrollTop, view.clientHeight, step, rows.length)
      space.style.height = rows.length * step + 'px'
      layer.style.transform = `translateY(${first * step}px)`
      layer.replaceChildren(...rows.slice(first, last).map((row, position) => {
        const index = first + position, {node} = row, full = !!node.items?.length
        const count = node.items ? tr.plural(node.keys ? 'keys' : 'items', node.items.length) : ''
        const element = h('div', {
          class: 'json-row', role: 'treeitem', id: `${name}-${index}`, 'data-index': index, 'aria-level': row.depth + 1, 'aria-selected': String(index === active),
          'aria-expanded': full ? String(row.open) : undefined, 'aria-posinset': row.position, 'aria-setsize': row.siblings
        }, h('span', {class: 'turn'}, full && icon(row.open ? 'ui.chevron_down' : 'ui.chevron_right', 14)), h('span', {}, row.name),
        node.items ? h('span', {class: 'muted'}, `${node.keys ? '{ }' : '[ ]'} ${count}`) : h('span', {class: `json-value is-${node.kind}`}, node.raw.slice(0, 400)))
        element.style.paddingLeft = 6 + row.depth * 16 + 'px'
        return element
      }))
      if (rows.length && active >= first && active < last) view.setAttribute('aria-activedescendant', `${name}-${active}`)
      else view.removeAttribute('aria-activedescendant')
      path.textContent = rows[active]?.path ?? ''
    }
    const arrange = () => {
      rows = current ? treeRows(current.node, closed) : []
      active = Math.max(0, Math.min(active, rows.length - 1))
      drawTree()
    }
    const pick = (index: number) => {
      active = Math.max(0, Math.min(rows.length - 1, index))
      const top = active * step
      if (top < view.scrollTop) view.scrollTop = top
      else if (top + step > view.scrollTop + view.clientHeight) view.scrollTop = top + step - view.clientHeight
      drawTree()
    }
    const turn = (row: TreeRow) => {
      if (!row.node.items?.length) return
      row.open ? closed.add(row.node) : closed.delete(row.node)
      arrange()
    }
    view.addEventListener('scroll', drawTree)
    view.addEventListener('click', event => {
      const target = event.target as Element, row = target.closest<HTMLElement>('.json-row')
      if (!row) return
      const index = Number(row.dataset.index)
      pick(index)
      if (target.closest('.turn')) turn(rows[index])
    })
    view.addEventListener('dblclick', event => {
      const row = (event.target as Element).closest<HTMLElement>('.json-row')
      if (row && !(event.target as Element).closest('.turn')) turn(rows[Number(row.dataset.index)])
    })
    view.addEventListener('keydown', event => {
      const row = rows[active]
      if (!row || event.ctrlKey || event.altKey) return
      const page = Math.max(1, Math.floor(view.clientHeight / step) - 1)
      const moves: Record<string, number> = {ArrowDown: active + 1, ArrowUp: active - 1, PageDown: active + page, PageUp: active - page, Home: 0, End: rows.length - 1}
      if (event.key in moves) pick(moves[event.key])
      else if (event.key === 'ArrowRight') row.node.items?.length && !row.open ? turn(row) : row.open && pick(active + 1)
      else if (event.key === 'ArrowLeft') row.open ? turn(row) : row.parent >= 0 && pick(row.parent)
      else if (event.key === 'Enter' || event.key === ' ') turn(row)
      else return
      event.preventDefault()
    })
    new ResizeObserver(drawTree).observe(view)

    const pair = textPair(context, {value: context.text, input: tr('source'), output: tr('result'), placeholder: tr('placeholder'), onInput: () => update()})
    pair.output.after(tree)
    const status = h('div', {class: 'small muted', role: 'status'})
    const locate = button(tr('show'), () => showPlace(pair.input, offset), {small: true})
    const foot = line(status, locate)
    locate.hidden = true
    const show = () => {
      const isTree = options.view === 'tree'
      tree.hidden = !isTree
      pair.output.hidden = isTree
      treeButtons.hidden = !isTree
      indent.hidden = options.view !== 'format' && !isTree
      if (!current) return
      const {node} = current
      pair.show(options.view === 'format' || isTree ? writeJson(node, indents[options.indent], options.sort)
        : options.view === 'minify' ? writeJson(node, '', options.sort) : writeLines(node, options.sort))
      if (isTree) arrange()
    }
    const read = () => {
      const text = pair.input.value
      current = undefined
      locate.hidden = true
      status.replaceChildren()
      if (!text.trim()) { rows = []; drawTree(); pair.show(''); return }
      try {
        current = readDocument(text)
      } catch (error) {
        rows = []
        drawTree()
        pair.show('')
        if (!(error instanceof PlaceError)) return pair.fail(tr.error(error))
        offset = error.offset
        locate.hidden = false
        pair.fail(tr('place', {...place(text, offset), text: tr('error.' + error.code, {found: error.found})}))
        return
      }
      const stats = jsonStats(current.node)
      closed = stats.values > 300 ? farNodes(current.node, stats.values > 20000 ? 1 : 2) : new Set()
      active = 0
      view.scrollTop = 0
      show()
      const bytes = new TextEncoder().encode(text).length
      status.append([tr(current.lines ? 'valid.lines' : 'valid'), current.lines && tr.plural('records', current.node.items!.length), tr.plural('keys', stats.keys), tr.plural('depth', stats.depth), size(bytes)].filter(Boolean).join(' · '))
      if (stats.repeated.length) status.append(h('div', {class: 'warning'}, tr('repeated', {names: stats.repeated.slice(0, 5).join(', ')})))
    }
    const update = lazy(read, () => pair.input.value.length)
    const change = () => { context.save({...options}); show() }
    const indent = field(tr('indent'), select(tr('indent'), Object.keys(indents).map(id => [id, tr('indent.' + id)]), options.indent, value => { options.indent = value; change() }, 130))
    const treeButtons = line(
      button(tr('open_all'), () => { closed = new Set(); arrange() }, {small: true}),
      button(tr('close_all'), () => { if (current) closed = farNodes(current.node, 1); arrange(); pick(0) }, {small: true}))
    root.append(page(
      fields(
        field(tr('view'), segmented(tr('view'), views.map(id => [id, tr('view.' + id)]), options.view, value => { options.view = value; change() })),
        indent,
        field(tr('sort'), toggle(tr('sort'), options.sort, value => { options.sort = value; change() })),
        textSource(pair.element, text => { pair.input.value = text; problem.hide(); update.now() }, problem.show)
      ),
      problem.element, treeButtons, pair.element, foot
    ))
    show()
    update.now()
    pair.input.focus()
    return update.stop
  }
}

export default tool
