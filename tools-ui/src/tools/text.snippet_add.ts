import strings from '../i18n/text.snippet_add.json'
import {button, errorLine, h, page, texts, toolbar, type Tool} from '../kit'
import {groupsOf, suggestedName, type Snippet} from '../snippet'
import {snippetForm} from '../snippet-form'

interface Answer {snippets: Snippet[], damaged: string}

const tr = texts(strings)

const tool: Tool = {
  id: 'text.snippet_add',
  mount(root, context) {
    const text = context.text.slice(0, 200000).replace(/\r\n/g, '\n')
    const problem = errorLine(tr)
    const complain = (key: string, values = {}) => { problem.element.hidden = false; problem.element.querySelector('span')!.textContent = tr(key, values) }
    const form = snippetForm(tr, {name: suggestedName(text), group: typeof context.saved.group === 'string' ? context.saved.group : '', text}, [])
    const status = h('span', {class: 'small', role: 'status'})
    const save = button(tr('save'), () => void submit(), {kind: 'primary'})
    const another = button(tr('another'), () => {
      form.name.value = form.text.value = ''
      status.textContent = ''
      save.hidden = false
      another.hidden = true
      form.name.focus()
    })
    another.hidden = true
    const submit = async () => {
      if (save.disabled || save.hidden) return
      problem.hide()
      const missing = form.missing()
      if (missing) { complain('missing'); missing.focus(); return }
      save.disabled = true
      try {
        const value = form.read()
        const answer = await context.call<Answer>('save', {...value})
        context.save({group: value.group})
        form.list(groupsOf(answer.snippets))
        status.textContent = tr('saved', {name: value.name})
        save.hidden = true
        another.hidden = false
        another.focus()
      } catch (error) { problem.show(error) } finally { save.disabled = false }
    }
    const view = page(...form.body, problem.element, toolbar(save, another, status))
    view.addEventListener('input', () => { save.hidden = false; another.hidden = true; status.textContent = '' })
    view.addEventListener('keydown', event => {
      if (event.key !== 'Enter' || event.isComposing || !(event.target as Element).matches('input') && !(event.ctrlKey && event.target === form.text)) return
      event.preventDefault()
      void submit()
    })
    root.append(view)
    form.name.focus()
    form.name.select()
    void context.call<Answer>('list').then(answer => {
      form.list(groupsOf(answer.snippets))
      if (answer.damaged) complain('damaged', {file: answer.damaged})
    }).catch(problem.show)
  }
}

export default tool
