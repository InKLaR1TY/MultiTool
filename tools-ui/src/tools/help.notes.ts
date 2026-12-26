import {autosave, type Draft, type Saved} from '../autosave'
import {draftKeeper, recoverDraft, remover, type StoredDraft} from '../notes'
import strings from '../i18n/help.notes.json'
import {button, CallError, confirmDialog, currentLanguage, errorLine, h, icon, number, page, segmented, style, texts, toolbar, type Data, type Tool} from '../kit'

interface Note {id: string, title: string, preview: string, changed: number}
interface Text {id: string, text: string, stamp: string}

const tr = texts(strings)
const css = `
.notes { flex: 1; min-height: 0; display: grid; grid-template-columns: minmax(180px, 260px) minmax(0, 1fr); gap: 16px; }
.notes-side, .notes-main { min-height: 0; min-width: 0; display: flex; flex-direction: column; gap: 8px; }
.notes-list { flex: 1; min-height: 0; overflow-y: auto; border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.note { width: 100%; display: block; padding: 8px 10px; border-bottom: var(--line) solid var(--border); }
.note:hover { background: var(--surfaceHover); }
.note[aria-selected=true] { background: var(--surfaceSelected); }
.note:focus-visible { outline-offset: -2px; }
.note span { display: block; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.note .small { margin-top: 2px; }
.notes-main .area { font: var(--type-14)/1.5 inherit; font-family: inherit; }
.notes-tools { margin: 0; gap: 8px; }
.notes-tools .notes-state { margin-left: auto; }
.notes-line { display: flex; flex-wrap: wrap; align-items: center; gap: 8px; }
.notes-line > span { flex: 1 1 200px; }
@media (max-width: 640px) { .notes { grid-template-columns: minmax(0, 1fr); grid-template-rows: minmax(0, 2fr) minmax(0, 3fr); } }
`

const tool: Tool = {
  id: 'help.notes',
  mount(root, context) {
    style(css)
    const problem = errorLine(tr)
    let notes: Note[] = [], trash = false, current = '', order = 0, opening = 0, query = '', inTrash = 0
    const state = h('span', {class: 'small muted notes-state', role: 'status'})
    const clash = h('div', {class: 'notice warning notes-line', role: 'alert', hidden: true})
    const editor = h('textarea', {class: 'field area', 'aria-label': tr('text'), placeholder: tr('placeholder'), maxlength: 1000000})
    const remember = () => context.save({current: trash ? '' : current} as Data)
    const save = (draft: Draft) => context.call<Saved>('save', {...draft})
    const drafts = draftKeeper({
      key: Date.now().toString(36) + '-' + Math.random().toString(36).slice(2, 10), save: draft => context.call('draft_save', {...draft}), drop: key => context.call('draft_drop', {key}), fail: error => problem.show(error)
    })
    const describe = (word: string) => { state.textContent = `${tr(word)} · ${tr('count', {count: number([...editor.value].length)})}` }

    const saver = autosave({
      save,
      changed(next, error) {
        describe(next)
        if (next !== 'failed') { if (next === 'saved') clash.hidden = true; return }
        drafts.keep(saver.draft())
        const key = error instanceof CallError ? error.key : ''
        if (key !== 'conflict' && key !== 'gone') { problem.show(error); return }
        clash.replaceChildren(icon('ui.warning', 14), h('span', {}, tr(key)), button(tr('keep'), () => void keep(), {small: true}),
          ...key === 'conflict' ? [button(tr('take'), () => void open(saver.draft().id, true), {small: true})] : [])
        clash.hidden = false
      },
      saved(_, created) {
        if (!saver.dirty()) drafts.drop()
        if (created) { current = saver.draft().id; remember() }
        void refresh()
      }
    })
    const keep = async () => {
      saver.open({id: '', text: '', base: ''})
      saver.edit(editor.value)
      if (await saver.flush()) clash.hidden = true
    }
    const leave = async () => {
      if (trash || await saver.flush()) return true
      editor.focus()
      return false
    }

    const list = h('div', {class: 'notes-list', role: 'listbox', 'aria-label': tr('notes')})
    const when = (time: number) => {
      const date = new Date(time), now = new Date()
      return new Intl.DateTimeFormat(currentLanguage(), date.toDateString() === now.toDateString() ? {hour: '2-digit', minute: '2-digit'}
        : {day: 'numeric', month: 'short', year: date.getFullYear() === now.getFullYear() ? undefined : 'numeric'}).format(date)
    }
    const draw = () => {
      const focused = document.activeElement?.closest<HTMLElement>('.note')?.dataset.id
      list.replaceChildren(...notes.map(note => h('button', {
        type: 'button', class: 'note', role: 'option', 'data-id': note.id, 'aria-selected': String(note.id === current), tabindex: note.id === current || !current && note === notes[0] ? 0 : -1,
        onclick: () => void open(note.id)
      }, h('span', {}, note.title || tr('empty.title')), h('span', {class: 'small muted'}, [when(note.changed), note.preview].filter(Boolean).join(' · ')))))
      if (!notes.length) list.append(h('div', {class: 'empty'}, tr(query ? 'none.found' : trash ? 'none.trash' : 'none')))
      if (focused) list.querySelector<HTMLElement>(`[data-id="${focused}"]`)?.focus()
      bin.lastElementChild!.firstElementChild!.textContent = inTrash ? tr('trash.count', {count: inTrash}) : tr('trash')
      const chosen = notes.some(note => note.id === current) || !!current
      editor.readOnly = trash
      editor.disabled = trash && !chosen
      editor.placeholder = tr(trash ? 'pick' : 'placeholder')
      remove.hidden = write.hidden = everything.hidden = create.hidden = trash
      remove.disabled = write.disabled = !current
      everything.disabled = !notes.length
      restore.hidden = empty.hidden = !trash
      restore.disabled = !current
      empty.disabled = !inTrash
    }
    const refresh = async () => {
      const mine = ++order
      try {
        const answer = await context.call<{notes: Note[], trash: number}>('list', {query, trash})
        if (mine !== order) return
        notes = answer.notes
        inTrash = answer.trash
        draw()
      } catch (error) { if (mine === order) problem.show(error) }
    }
    const show = (text: Text | undefined) => {
      current = text?.id ?? ''
      editor.value = text?.text ?? ''
      clash.hidden = true
      drafts.drop()
      saver.open({id: current, text: editor.value, base: text?.stamp ?? ''})
      describe('saved')
      if (!current) state.textContent = ''
      remember()
      draw()
    }
    const open = async (id: string, force = false) => {
      if (!force && (id === current || !await leave())) return
      const mine = ++opening
      try {
        const text = await context.call<Text>('read', {id, trash})
        if (mine !== opening) return
        problem.hide()
        show(text)
      } catch (error) { problem.show(error); void refresh() }
    }
    const fresh = async () => {
      if (!await leave()) return
      ++opening
      show(undefined)
      editor.focus()
    }
    const undo = h('div', {class: 'small notes-line', role: 'status', hidden: true})
    const tell = (text: string, action: string, act: () => void) => {
      undo.replaceChildren(h('span', {}, text), button(action, () => { undo.hidden = true; act() }, {small: true}))
      undo.hidden = false
    }
    const act = async (work: () => Promise<unknown>) => {
      try { await work(); problem.hide() } catch (error) { problem.show(error) }
      await refresh()
    }
    const discard = async (id: string) => {
      if (!await leave() || current !== id) return
      await act(async () => {
        await context.call('delete', {id})
        if (current === id) show(undefined)
        tell(tr('deleted'), tr('undo'), () => void act(async () => { await context.call('restore', {id}); if (!trash) await open(id) }))
      })
    }
    const throwAway = remover({current: () => current, open, discard})

    editor.addEventListener('input', () => { if (!trash) saver.edit(editor.value) })
    const search = h('input', {type: 'text', class: 'field', placeholder: tr('search'), 'aria-label': tr('search'), spellcheck: 'false', autocomplete: 'off'})
    let typing: ReturnType<typeof setTimeout> | undefined
    search.addEventListener('input', () => {
      clearTimeout(typing)
      typing = setTimeout(() => { query = search.value.trim(); void refresh() }, 150)
    })
    list.addEventListener('keydown', event => {
      const step = {ArrowDown: 1, ArrowUp: -1}[event.key]
      const rows = [...list.querySelectorAll<HTMLElement>('.note')]
      if (step) rows[Math.max(0, Math.min(rows.length - 1, rows.indexOf(document.activeElement as HTMLElement) + step))]?.focus()
      else if (event.key === 'Delete' && !trash) { if (!event.repeat) void throwAway((document.activeElement as HTMLElement).dataset.id ?? '') }
      else return
      event.preventDefault()
    })
    const create = button(tr('new'), () => void fresh(), {kind: 'primary', icon: 'ui.plus'})
    const bin = segmented(tr('notes'), [['notes', tr('notes')], ['trash', tr('trash')]], 'notes', value => void (async () => {
      const next = value === 'trash'
      if (next === trash) return
      if (!await leave()) { (bin.firstElementChild as HTMLElement).click(); return }
      trash = next
      notes = []
      undo.hidden = true
      show(undefined)
      await refresh()
    })())
    const remove = button(tr('delete'), () => void throwAway(current), {icon: 'ui.trash'})
    const types = [{title: tr('file'), patterns: ['*.txt']}]
    const write = button(tr('export'), () => void act(async () => {
      if (!await leave()) return
      const title = notes.find(note => note.id === current)?.title.replace(/[\\/:*?"<>|\u0000-\u001f]/g, ' ').trim().slice(0, 60)
      const path = await context.chooseSave({name: (title || tr('file.name')) + '.txt', types})
      if (path) { await context.call('export', {id: current, path}); tell(path, tr('show'), () => void context.showFile(path).catch(problem.show)) }
    }))
    const everything = button(tr('export_all'), () => void act(async () => {
      if (!await leave()) return
      const [path] = await context.chooseFiles({folder: true})
      if (!path) return
      const {count} = await context.call<{count: number}>('export_all', {path})
      tell(tr.plural('exported', count), tr('show'), () => void context.showFile(path).catch(problem.show))
    }))
    const restore = button(tr('restore'), () => void act(async () => { await context.call('restore', {id: current}); show(undefined) }))
    const empty = button(tr('purge'), () => void (async () => {
      if (await confirmDialog({title: tr('purge.title'), text: tr('purge.text'), confirm: tr('purge.confirm'), danger: true})) await act(async () => { await context.call('purge'); show(undefined) })
    })())
    const keys = (event: KeyboardEvent) => {
      if (!event.ctrlKey || event.altKey || event.shiftKey) return
      if (event.code === 'KeyN' && !trash) void fresh()
      else if (event.code === 'KeyF') search.select()
      else if (event.code === 'KeyS') void saver.flush()
      else return
      event.preventDefault()
    }
    addEventListener('keydown', keys)
    const back = () => {
      if (!trash && saver.dirty() && clash.hidden) void saver.flush()
      void refresh()
    }
    addEventListener('focus', back)

    const tools = toolbar(remove, write, everything, restore, empty, state)
    tools.classList.add('notes-tools')
    const top = toolbar(create, bin)
    root.append(page(top, problem.element, h('div', {class: 'notes'},
      h('div', {class: 'notes-side'}, search, list), h('div', {class: 'notes-main'}, clash, editor, undo, tools))))

    const recover = async () => {
      const {drafts: left} = await context.call<{drafts: StoredDraft[]}>('draft_list')
      let last = typeof context.saved.current === 'string' ? context.saved.current : ''
      for (const {key, ...draft} of left) {
        try { last = await recoverDraft(draft, {save, read: id => context.call<Text>('read', {id})}) } catch {
          if (saver.dirty()) continue
          drafts.adopt(key)
          current = draft.id
          editor.value = draft.text
          saver.open(draft, true)
          continue
        }
        await context.call('draft_drop', {key}).catch(problem.show)
      }
      return last
    }
    void (async () => {
      const wanted = await recover().catch(error => { problem.show(error); return '' })
      if (saver.dirty()) void saver.flush()
      await refresh()
      if (current || saver.dirty()) return
      const id = notes.some(note => note.id === wanted) ? wanted : notes[0]?.id
      if (id) await open(id)
      if (!saver.dirty()) editor.focus()
    })()
    return () => {
      removeEventListener('keydown', keys)
      removeEventListener('focus', back)
      saver.stop()
      if (!trash && saver.dirty()) drafts.keep(saver.draft())
    }
  }
}

export default tool
