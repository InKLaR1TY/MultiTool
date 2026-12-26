import {formDialog} from '../forms'
import strings from '../i18n/text.snippets.json'
import {button, CallError, currentLanguage, errorLine, field, h, page, select, style, texts, toolbar, type Child, type Tool} from '../kit'
import {expand, groupsOf, matches, needs, type Snippet} from '../snippet'
import {snippetForm} from '../snippet-form'

interface Answer {snippets: Snippet[], damaged: string, insert: boolean}

const tr = texts(strings)
const css = `
.snippets-top { flex-wrap: nowrap; }
.snippets-top > .field { flex: 1; min-width: 100px; height: 32px; }
.snippets { flex: 1; min-height: 0; display: grid; grid-template-columns: minmax(180px, 280px) minmax(0, 1fr); gap: 16px; }
.snippets-list { min-height: 0; overflow-y: auto; border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.snippet { width: 100%; display: block; padding: 8px 10px; border-bottom: var(--line) solid var(--border); }
.snippet:hover { background: var(--surfaceHover); }
.snippet[aria-selected=true] { background: var(--surfaceSelected); }
.snippet span { display: block; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
.snippets-main { min-height: 0; min-width: 0; display: flex; flex-direction: column; gap: 8px; }
.snippets-text { flex: 1; min-height: 40px; margin: 0; padding: 10px 12px; overflow-y: auto; border: var(--line) solid var(--border); border-radius: var(--control-radius); white-space: pre-wrap; overflow-wrap: anywhere; font: inherit; user-select: text; }
.snippets-main .toolbar { flex: none; margin: 0; gap: 8px; }
.snippets-status { flex: none; display: flex; align-items: center; gap: 12px; min-height: 28px; overflow-wrap: anywhere; }
.snippets-note { flex: none; margin: 0; }
@media (max-width: 640px) { .snippets { grid-template-columns: minmax(0, 1fr); grid-template-rows: minmax(0, 1fr) minmax(0, 1fr); } }
`

const tool: Tool = {
  id: 'text.snippets',
  mount(root, context) {
    style(css)
    let all: Snippet[] = [], shown: Snippet[] = [], current = '', group: string | undefined, insertable = false, busy = false
    const problem = errorLine(tr)
    const complain = (text: string) => { problem.element.hidden = false; problem.element.querySelector('span')!.textContent = text }
    const status = h('div', {class: 'small snippets-status', role: 'status'})
    const tell = (...children: Child[]) => status.replaceChildren(...children as Node[])
    const search = h('input', {type: 'text', class: 'field', placeholder: tr('search'), 'aria-label': tr('search'), role: 'combobox', 'aria-expanded': 'true', autocomplete: 'off', spellcheck: 'false'})
    const filter = h('span', {})
    const list = h('div', {class: 'snippets-list', role: 'listbox', 'aria-label': tr('list'), id: 'snippets-list'})
    search.setAttribute('aria-controls', list.id)
    const text = h('pre', {class: 'snippets-text', tabindex: 0, 'aria-label': tr('text')})
    const note = h('p', {class: 'small muted snippets-note'})
    const chosen = () => shown.find(item => item.id === current)

    const draw = () => {
      shown = matches(all, search.value, group)
      if (!chosen()) current = shown[0]?.id ?? ''
      list.replaceChildren(...shown.map(item => h('button', {type: 'button', class: 'snippet', id: 'snippet-' + item.id, role: 'option', tabindex: -1, 'aria-selected': String(item.id === current),
        onclick: () => { current = item.id; draw(); search.focus() }, ondblclick: () => void use(insertable)},
        h('span', {}, item.name), h('span', {class: 'small muted'}, [item.group, item.text.replace(/\s+/g, ' ').slice(0, 120)].filter(Boolean).join(' · ')))))
      if (!shown.length) list.append(h('div', {class: 'empty'}, tr(all.length ? 'none.found' : 'none')))
      const item = chosen()
      if (item) search.setAttribute('aria-activedescendant', 'snippet-' + item.id)
      else search.removeAttribute('aria-activedescendant')
      list.querySelector('[aria-selected=true]')?.scrollIntoView({block: 'nearest'})
      text.textContent = item?.text ?? ''
      insert.hidden = !insertable
      copy.classList.toggle('primary', !insertable)
      copy.classList.toggle('secondary', insertable)
      for (const action of [insert, copy, edit, remove]) action.disabled = !item || busy
      write.disabled = !all.length
      note.textContent = insertable ? tr('keys', {action: tr('insert').toLowerCase()}) : tr('no.window')
    }
    const take = (answer: Answer) => {
      all = answer.snippets
      insertable = answer.insert
      const groups = groupsOf(all)
      if (group && !groups.includes(group)) group = undefined
      const choices: [string, string][] = [['*', tr('all')], ['', tr('group.none')], ...groups.map(name => [name, name] as [string, string])]
      filter.replaceChildren(...(groups.length ? [select(tr('group'), choices, group ?? '*', value => { group = value === '*' ? undefined : value; draw(); search.focus() }, 150)] : []))
      if (answer.damaged) complain(tr('damaged', {file: answer.damaged}))
      draw()
    }
    const run = async (work: () => Promise<void>) => {
      problem.hide()
      try { await work() } catch (error) { problem.show(error) }
    }

    const ask = async (names: string[]): Promise<Record<string, string> | undefined> => {
      if (!names.length) return {}
      const inputs = names.map(name => h('input', {type: 'text', class: 'field', 'aria-label': name, maxlength: 10000, autocomplete: 'off'}))
      const agreed = await formDialog({title: tr('fill.title'), body: names.map((name, index) => field(name, inputs[index])), confirm: tr(insertable ? 'insert' : 'copy'), texts: tr, focus: inputs[0], submit: () => true})
      return agreed ? Object.fromEntries(names.map((name, index) => [name, inputs[index].value])) : undefined
    }
    const use = (insertIt: boolean) => run(async () => {
      const item = chosen()
      if (!item || busy) return
      busy = true
      tell()
      draw()
      try {
        const wanted = needs(item.text)
        const fields = await ask(wanted.fields)
        if (!fields) return
        const clipboard = wanted.clipboard ? (await context.call<{text: string}>('clipboard')).text : ''
        const ready = expand(item.text, {now: new Date(), language: currentLanguage(), clipboard, fields})
        if (!ready.text) return
        if (insertIt) try {
          await context.call('insert', {text: ready.text, left: ready.left > 4096 ? 0 : ready.left})
          return
        } catch (error) {
          if (!(error instanceof CallError)) throw error
          const unsettled = error.key === 'error.platform.paste_pending'
          if (unsettled) throw error
          await context.copy(ready.text)
          complain(tr('refused', {reason: tr.error(error)}))
          return
        }
        await context.copy(ready.text)
        tell(h('span', {}, tr('copied')))
      } finally {
        busy = false
        draw()
      }
    })
    const change = async (item?: Snippet) => {
      const form = snippetForm(tr, item ?? {name: '', group: group ?? '', text: ''}, groupsOf(all))
      await formDialog({title: tr(item ? 'edit.title' : 'new.title'), body: form.body, confirm: tr('save'), texts: tr, focus: form.name, async submit() {
        const missing = form.missing()
        if (missing) { missing.focus(); throw new CallError('missing') }
        const known = new Set(all.map(other => other.id))
        let answer: Answer
        try { answer = await context.call<Answer>('save', {...item && {id: item.id, base: item.base ?? ''}, ...form.read()}) } catch (error) {
          if (error instanceof CallError && (error.key === 'conflict' || error.key === 'gone')) {
            const latest = await context.call<Answer>('list')
            take(latest)
            item = latest.snippets.find(other => other.id === item?.id)
          }
          throw error
        }
        current = item?.id ?? answer.snippets.find(other => !known.has(other.id))?.id ?? current
        if (!item) { search.value = ''; group = undefined }
        take(answer)
        return true
      }})
      search.focus()
    }
    const drop = () => run(async () => {
      const item = chosen()
      if (!item) return
      const next = shown[shown.indexOf(item) + 1] ?? shown[shown.indexOf(item) - 1]
      const answer = await context.call<Answer>('remove', {id: item.id, base: item.base ?? ''}).catch(async error => {
        if (error instanceof CallError && error.key === 'conflict') take(await context.call<Answer>('list'))
        throw error
      })
      current = next?.id ?? ''
      take(answer)
      tell(h('span', {}, tr('deleted', {name: item.name})), button(tr('undo'), () => void run(async () => {
        take(await context.call<Answer>('save', {name: item.name, group: item.group, text: item.text}))
        tell()
      }), {small: true}))
      search.focus()
    })
    const types = [{title: tr('file'), patterns: ['*.json']}]
    const insert = button(tr('insert'), () => void use(true), {kind: 'primary'})
    const copy = button(tr('copy'), () => void use(false), {icon: 'ui.copy'})
    const edit = button(tr('edit'), () => { const item = chosen(); if (item) void change(item) }, {icon: 'ui.edit'})
    const remove = button(tr('delete'), () => void drop(), {icon: 'ui.trash'})
    const load = button(tr('import'), () => void run(async () => {
      const [path] = await context.chooseFiles({types})
      if (!path) return
      const answer = await context.call<Answer & {added: number, same: number, wrong: number}>('import', {path})
      take(answer)
      tell(h('span', {}, tr('imported', {added: answer.added, same: answer.same, wrong: answer.wrong})))
    }))
    const write = button(tr('export'), () => void run(async () => {
      const path = await context.chooseSave({name: tr('file.name') + '.json', types})
      if (!path) return
      await context.call('export', {path})
      tell(h('span', {}, tr('exported', {path})), button(tr('show'), () => void context.showFile(path).catch(problem.show), {small: true}))
    }))
    search.addEventListener('input', () => { current = ''; draw() })
    search.addEventListener('keydown', event => {
      const step = {ArrowDown: 1, ArrowUp: -1, PageDown: 8, PageUp: -8}[event.key]
      if (event.isComposing) return
      if (step && shown.length) {
        current = shown[Math.max(0, Math.min(shown.length - 1, shown.findIndex(item => item.id === current) + step))].id
        draw()
      } else if (event.key === 'Enter') void use(insertable && !event.ctrlKey)
      else return
      event.preventDefault()
    })
    const top = toolbar(search, filter, button(tr('new'), () => void change(), {icon: 'ui.plus'}))
    top.classList.add('snippets-top')
    root.append(page(top, problem.element, h('div', {class: 'snippets'}, list, h('div', {class: 'snippets-main'}, text, toolbar(insert, copy, edit, remove))), status, toolbar(load, write), note))
    draw()
    search.focus()
    void run(async () => take(await context.call<Answer>('list')))
    const back = () => { if (!busy && !document.querySelector('dialog')) void context.call<Answer>('list').then(take).catch(problem.show) }
    addEventListener('focus', back)
    return () => removeEventListener('focus', back)
  }
}

export default tool
