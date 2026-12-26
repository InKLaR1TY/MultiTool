import {hiddenText, isList, isSecret, joinPath, needsExpanding, moved, repeats, splitPath, type Variable} from '../environment'
import strings from '../i18n/system.environment.json'
import {button, confirmDialog, errorLine, field, h, iconButton, page, segmented, style, table, texts, toggle, toolbar, type Tool} from '../kit'
import {formDialog, lineList, matches, plainInput, searchInput} from '../system'

const tr = texts(strings)
type Scope = 'user' | 'machine'
interface Change {scope: Scope, name: string, before: string | null, after: string | null, time: number}
interface State {user: Variable[], machine: Variable[], last: Change | null}
const css = `
.path-rows { flex: 1; min-height: 0; overflow-y: auto; display: flex; flex-direction: column; gap: 4px; padding: 2px; }
.path-row { display: flex; align-items: center; gap: 8px; }
.path-row .field { flex: 1; min-width: 0; }
.path-mark { flex: none; width: 112px; }
.path-row .up svg { transform: rotate(180deg); }
`

const tool: Tool = {
  id: 'system.environment',
  mount(root, context) {
    let state: State = {user: [], machine: [], last: null}
    let scope: Scope = 'user', search = ''
    let revealed: Variable | undefined, hiding: ReturnType<typeof setTimeout> | undefined
    const secret = (item: Variable) => isSecret(item.name, item.value)
    const shown = (item: Variable) => item !== revealed && secret(item) ? hiddenText : item.value
    const problem = errorLine(tr)
    const status = h('span', {class: 'small muted', role: 'status'})
    const list = table<Variable>({
      label: tr('title'), select: 'one', empty: tr('empty'),
      columns: [
        {id: 'name', title: tr('name'), text: item => item.name, width: 'minmax(0, 1fr)'},
        {id: 'value', title: tr('value'), text: shown, mono: true, width: 'minmax(0, 2fr)'}
      ],
      onSelect: () => buttons(), onOpen: item => void edit(item)
    })
    const change = button(tr('edit'), () => void edit(list.selected()[0]))
    const remove = button(tr('remove'), () => void apply(list.selected()[0], null))
    const undo = button(tr('undo'), () => void revert())
    const conceal = () => {
      clearTimeout(hiding)
      if (!revealed) return
      revealed = undefined
      list.refresh()
    }
    const reveal = button(tr('reveal'), () => {
      const item = list.selected()[0], hide = revealed === item
      conceal()
      if (!hide) {
        revealed = item
        hiding = setTimeout(() => { conceal(); buttons() }, 60000)
        list.refresh()
      }
      buttons()
    })
    const copy = button(tr('copy'), async () => {
      const item = list.selected()[0]
      problem.hide()
      try {
        await context.copy(item.value, secret(item))
        status.textContent = tr('tools.copied')
      } catch (error) { problem.show(error) }
    })
    const buttons = () => {
      const item = list.selected()[0]
      if (revealed !== item) conceal()
      change.disabled = remove.disabled = copy.disabled = !item
      reveal.hidden = !item || !secret(item)
      reveal.textContent = tr(revealed ? 'conceal' : 'reveal')
    }
    const filter = () => { list.update(state[scope].filter(item => matches(search, item.name, secret(item) ? '' : item.value))); buttons() }
    const accept = (next: State) => {
      state = next
      undo.disabled = !state.last
      filter()
    }
    const call = async (name: string, input = {}) => {
      problem.hide()
      status.textContent = ''
      try {
        accept(await context.call<State>(name, input))
        return true
      } catch (error) {
        problem.show(error)
        return false
      }
    }
    const difference = (name: string, before: string | null, after: string | null) => {
      if (isSecret(name, before, after)) return lineList([before !== null && `− ${hiddenText}`, after !== null && `+ ${hiddenText}`].filter((line): line is string => line !== false))
      const old = splitPath(before ?? ''), next = splitPath(after ?? '')
      const lines = old.length > 1 || next.length > 1
        ? [...old.filter(part => !next.includes(part)).map(part => `− ${part}`), ...next.filter(part => !old.includes(part)).map(part => `+ ${part}`)]
        : [before !== null && `− ${before}`, after !== null && `+ ${after}`].filter((line): line is string => line !== false)
      return lineList(lines.length ? lines : [tr('order')])
    }
    const apply = async (item: Variable, value: string | null, fresh = false) => {
      if (!fresh && value === item.value) return true
      const before = fresh ? null : item.value
      let kind = fresh && value?.includes('%') ? 'expand' : item.kind
      const sure = await confirmDialog({title: tr(value === null ? 'ask.remove' : 'ask.change', {name: item.name}), text: tr(scope === 'machine' ? 'ask.machine' : 'ask.user'),
        details: h('div', {}, difference(item.name, before, value), !fresh && needsExpanding(item, value) && field(tr('expand'), toggle(tr('expand'), false, next => { kind = next ? 'expand' : 'text' }))), confirm: tr(value === null ? 'remove' : 'save'), danger: value === null})
      if (!sure) return false
      const done = await call('change', {scope, name: item.name, before, value, kind})
      if (done) status.textContent = tr('saved')
      return done
    }
    const revert = async () => {
      const last = state.last
      if (!last) return
      const sure = await confirmDialog({title: tr('ask.undo', {name: last.name}), text: tr(last.scope === 'machine' ? 'ask.machine' : 'ask.user'), details: difference(last.name, last.after, last.before), confirm: tr('undo')})
      if (sure && await call('undo')) status.textContent = tr('undone')
    }
    const edit = async (item: Variable) => {
      const covered = secret(item)
      if (isList(item) && !covered) return editList(item)
      const value = plainInput(tr('value'), item.value, {mono: true})
      const open = button(tr('reveal'), () => { value.type = 'text'; open.hidden = true; value.focus() }, {small: true})
      if (covered) {
        value.type = 'password'
        for (const name of ['copy', 'cut'] as const) value.addEventListener(name, event => {
          event.preventDefault()
          const text = value.value.slice(value.selectionStart ?? 0, value.selectionEnd ?? 0)
          if (!text || value.type === 'password') return
          void context.copy(text, true).then(() => { if (name === 'cut') value.setRangeText('') }, problem.show)
        })
      }
      if (await formDialog({title: item.name, confirm: tr('next'), cancel: tr('tools.cancel'), body: h('div', {class: 'tool-page'}, field(tr('value'), value), covered && h('div', {class: 'buttons'}, open)),
        check: () => value.value ? undefined : tr('wrong.value')})) await apply(item, value.value)
    }
    const add = async () => {
      const name = plainInput(tr('name'), ''), value = plainInput(tr('value'), '', {mono: true})
      const taken = () => state[scope].some(item => item.name.toLowerCase() === name.value.trim().toLowerCase())
      const good = await formDialog({title: tr(scope === 'user' ? 'add.user' : 'add.machine'), confirm: tr('next'), cancel: tr('tools.cancel'),
        body: h('div', {class: 'tool-page'}, field(tr('name'), name), field(tr('value'), value)),
        check: () => !name.value.trim() || name.value.includes('=') ? tr('environment.name') : taken() ? tr('taken') : value.value ? undefined : tr('wrong.value')})
      if (good) await apply({name: name.value.trim(), value: '', kind: 'text'}, value.value, true)
    }
    const editList = (item: Variable) => {
      let parts = splitPath(item.value), order = 0, focus = -1
      const rows = h('div', {class: 'path-rows', role: 'list', 'aria-label': item.name})
      const folders = !/^pathext$/i.test(item.name)
      const mark = async () => {
        const mine = ++order, again = repeats(parts)
        let states: string[] = []
        try { if (folders) states = (await context.call<{states: string[]}>('folders', {paths: parts})).states } catch (error) { problem.show(error) }
        if (mine !== order) return
        rows.querySelectorAll('.path-mark').forEach((element, index) => {
          element.className = `path-mark small ${states[index] === 'missing' ? 'danger' : 'muted'}`
          element.textContent = states[index] === 'missing' ? tr('missing') : again[index] ? tr('again') : ''
        })
      }
      const draw = () => {
        rows.replaceChildren(...parts.map((part, index) => {
          const input = h('input', {type: 'text', class: 'field mono', value: part, 'aria-label': `${item.name}, ${index + 1}`, spellcheck: 'false'})
          input.addEventListener('change', () => { parts[index] = input.value; void mark() })
          input.addEventListener('keydown', event => {
            const step = event.altKey && {ArrowUp: -1, ArrowDown: 1}[event.key]
            if (step) { event.preventDefault(); parts[index] = input.value; shift(index, index + step) }
          })
          const up = iconButton('ui.chevron_down', tr('up'), () => shift(index, index - 1))
          up.classList.add('up')
          return h('div', {class: 'path-row', role: 'listitem'}, input, h('span', {class: 'path-mark small'}), up,
            iconButton('ui.chevron_down', tr('down'), () => shift(index, index + 1)), iconButton('ui.trash', tr('remove'), () => { parts.splice(index, 1); focus = Math.min(index, parts.length - 1); draw() }))
        }))
        if (focus >= 0) rows.querySelectorAll('input')[focus]?.focus()
        focus = -1
        void mark()
      }
      const shift = (from: number, to: number) => {
        if (to < 0 || to >= parts.length) return
        parts = moved(parts, from, to)
        focus = to
        draw()
      }
      const append = (paths: string[]) => { parts.push(...paths); focus = parts.length - 1; draw() }
      const close = () => {
        ++order
        editor.replaceWith(main)
        main.insertBefore(problem.element, list.element)
        list.refresh()
      }
      const editor = page(
        h('h2', {}, `${item.name} (${tr(scope)})`), problem.element, rows,
        toolbar(folders && button(tr('add.folder'), async () => { try { append(await context.chooseFiles({folder: true})) } catch (error) { problem.show(error) } }, {icon: 'ui.folder'}),
          button(tr('add.line'), () => append(['']), {icon: 'ui.plus'}),
          folders && button(tr('tidy'), async () => {
            try {
              const {states} = await context.call<{states: string[]}>('folders', {paths: parts}), again = repeats(parts)
              parts = parts.filter((part, index) => part.trim() && states[index] !== 'missing' && !again[index])
              draw()
            } catch (error) { problem.show(error) }
          })),
        toolbar(button(tr('save'), async () => { if (await apply(item, joinPath(parts))) close() }, {kind: 'primary'}), button(tr('tools.cancel'), close)))
      main.replaceWith(editor)
      draw()
    }
    style(css)
    const main = page(
      toolbar(segmented(tr('scope'), [['user', tr('user')], ['machine', tr('machine')]], scope, value => { scope = value; filter() }), searchInput(tr('search'), value => { search = value; filter() })),
      problem.element, list.element,
      toolbar(button(tr('add'), () => void add(), {icon: 'ui.plus'}), change, remove, reveal, copy, undo, status),
      h('p', {class: 'small muted'}, tr('hint')))
    undo.disabled = true
    buttons()
    root.append(main)
    void call('read')
    return () => clearTimeout(hiding)
  }
}

export default tool
