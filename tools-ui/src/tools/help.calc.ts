import {CalcError, display, evaluate, functions, inBase, pack, unpack, type Scope} from '../calc'
import strings from '../i18n/help.calc.json'
import {approximate, type Rational} from '../rational'
import {button, confirmButton, copyButton, currentLanguage, errorLine, h, iconButton, page, segmented, style, texts, toolbar, uid, type Tool} from '../kit'

interface Entry {text: string, value: Rational}

const tr = texts(strings)
const historyLimit = 200
const css = `
.calc-history { flex: 1; min-height: 80px; overflow-y: auto; border: var(--line) solid var(--border); border-radius: var(--control-radius); display: flex; flex-direction: column; }
.calc-history > .calc-row:first-child, .calc-history > .empty { margin-top: auto; }
.calc-row { flex: none; display: flex; align-items: baseline; gap: 12px; padding: 5px 6px 5px 12px; border-top: var(--line) solid var(--border); }
.calc-row:first-child { border-top: 0; }
.calc-row button { min-width: 0; overflow-wrap: anywhere; border-radius: var(--small-radius); }
.calc-row > button:hover { color: var(--accentText); }
.calc-text { flex: 1; color: var(--textMuted); }
.calc-value { flex: 0 1 auto; max-width: 65%; text-align: right; font-size: var(--type-14); font-variant-numeric: tabular-nums; }
.calc-row .icon-button { align-self: center; }
.calc-live { flex: none; min-height: 58px; display: flex; flex-direction: column; justify-content: flex-end; align-items: flex-end; gap: 2px; text-align: right; }
.calc-answer { max-height: 96px; overflow-y: auto; font-size: 28px; line-height: 1.4; font-variant-numeric: tabular-nums; overflow-wrap: anywhere; user-select: text; }
.calc-bases { user-select: text; overflow-wrap: anywhere; }
.calc-entry { flex: none; display: flex; align-items: flex-end; gap: 8px; }
.calc-entry .area { min-height: 38px; font-size: 16px; line-height: 20px; }
.calc-entry .button { height: 38px; }
.calc-keys { gap: 6px; }
.calc-keys .button { min-width: 34px; margin-left: 0; }
.calc-help { display: grid; grid-template-columns: 130px minmax(0, 1fr); gap: 8px 12px; margin: 16px 0 0; }
.calc-help dt { color: var(--textMuted); }
.calc-help dd { margin: 0; overflow-wrap: anywhere; user-select: text; }
`

const tool: Tool = {
  id: 'help.calc',
  mount(root, context) {
    style(css)
    const comma = currentLanguage() === 'ru'
    const saved = context.saved
    const history: Entry[] = (Array.isArray(saved.history) ? saved.history as unknown[] : []).flatMap(item => {
      const {text, value} = (item ?? {}) as {text?: unknown, value?: unknown}
      const number = unpack(value)
      return typeof text === 'string' && number ? [{text, value: number}] : []
    }).slice(-historyLimit)
    const scope: Scope = {values: new Map(), degrees: saved.degrees !== false, english: !comma}
    for (const [name, value] of Object.entries((saved.names ?? {}) as Record<string, unknown>)) { const number = unpack(value); if (number) scope.values.set(name, number) }
    const problem = errorLine(tr)
    const store = () => {
      const small = (value: Rational) => pack(value).length < 20000
      context.save({
        degrees: scope.degrees, history: history.slice(-historyLimit).filter(entry => small(entry.value)).map(entry => ({text: entry.text, value: pack(entry.value)})),
        names: Object.fromEntries([...scope.values].filter(([, value]) => small(value)).slice(-200).map(([name, value]) => [name, pack(value)]))
      })
    }
    const lines = (text: string) => text.split('\n').map(line => line.trim())
    const explain = (error: unknown, line: number, many: boolean) => {
      if (!(error instanceof CalcError)) return String(error)
      const text = tr(error.key, {detail: error.detail.slice(0, 40)})
      const place = ['empty', 'end'].includes(error.key) ? text : tr('error.at', {text, at: error.at + 1})
      return many ? tr('error.line', {line: line + 1, text: place}) : place
    }
    const run = (text: string): {entries: Entry[], values: Map<string, Rational>, error?: string} => {
      const own: Scope = {...scope, values: new Map(scope.values)}
      const entries: Entry[] = [], all = lines(text), many = all.filter(Boolean).length > 1
      for (const [index, line] of all.entries()) {
        if (!line) continue
        try {
          const {value, name} = evaluate(line, own)
          if (name) { own.values.delete(name); own.values.set(name, value) }
          own.values.set('ans', value)
          entries.push({text: line, value})
        } catch (error) { return {entries, values: own.values, error: explain(error, index, many)} }
      }
      return {entries, values: own.values}
    }

    const list = h('div', {class: 'calc-history', role: 'log', 'aria-label': tr('history'), tabindex: 0})
    const answer = h('div', {class: 'calc-answer', role: 'status'}), bases = h('div', {class: 'small muted calc-bases'})
    const input = h('textarea', {class: 'field area', rows: 1, 'aria-label': tr('expression'), placeholder: tr('placeholder'), spellcheck: 'false', autocomplete: 'off', maxlength: 20000})
    let shown: Rational | undefined, recalled = history.length, draft = ''
    const insert = (text: string) => {
      input.setRangeText(text, input.selectionStart, input.selectionEnd, 'end')
      input.focus()
      input.dispatchEvent(new Event('input'))
    }
    const fit = () => {
      input.style.height = 'auto'
      input.style.height = Math.min(158, input.scrollHeight + 2) + 'px'
    }
    const show = (value: Rational | undefined) => {
      shown = value
      answer.textContent = value ? display(value, {comma, groups: true, sign: true}) : ''
      answer.classList.remove('muted')
      bases.textContent = value && value.d === 1n && (value.n > 9n || value.n < -9n) ? ([16, 8, 2] as const).map(base => inBase(value, base)).filter(Boolean).join('   ') : ''
      copy.disabled = !value
    }
    const preview = () => {
      fit()
      if (!input.value.trim()) { show(history.at(-1)?.value); answer.classList.add('muted'); return }
      const {entries, error} = run(input.value)
      show(error ? undefined : entries.at(-1)?.value)
    }
    const row = (entry: Entry) => h('div', {class: 'calc-row'},
      h('button', {type: 'button', class: 'calc-text mono', title: tr('insert.expression'), onclick: () => insert(entry.text)}, entry.text),
      h('button', {type: 'button', class: 'calc-value', title: tr('insert.result'), onclick: () => insert(display(entry.value, {comma}))}, (approximate(entry.value) ? '' : '= ') + display(entry.value, {comma, groups: true, sign: true})),
      iconButton('ui.copy', tr('copy'), () => void context.copy(display(entry.value, {comma})).catch(problem.show), 14))
    const draw = () => {
      list.replaceChildren(...history.map(row))
      if (!history.length) list.append(h('div', {class: 'empty'}, tr('none')))
      list.scrollTop = list.scrollHeight
      clear.hidden = !history.length && !scope.values.size
    }
    const count = () => {
      const text = input.value
      const {entries, values, error} = run(text)
      if (error || !entries.length) {
        problem.element.hidden = false
        problem.element.querySelector('span')!.textContent = error ?? tr('empty')
        input.focus()
        return
      }
      problem.hide()
      history.push(...entries)
      history.splice(0, Math.max(0, history.length - historyLimit))
      scope.values = values
      recalled = history.length
      draft = ''
      input.value = ''
      store()
      draw()
      preview()
      input.focus()
    }
    const recall = (step: number) => {
      const next = Math.max(0, Math.min(history.length, recalled + step))
      if (next === recalled) return
      if (recalled === history.length) draft = input.value
      recalled = next
      input.value = history[next]?.text ?? draft
      input.setSelectionRange(input.value.length, input.value.length)
      preview()
    }
    input.addEventListener('input', () => { problem.hide(); preview() })
    input.addEventListener('keydown', event => {
      if (event.isComposing) return
      const single = !input.value.includes('\n')
      if (event.key === 'Enter' && !event.shiftKey) count()
      else if (event.key === 'ArrowUp' && single) recall(-1)
      else if (event.key === 'ArrowDown' && single) recall(1)
      else return
      event.preventDefault()
    })

    const copy = copyButton(context, () => shown ? display(shown, {comma}) : '', {label: tr('copy')})
    const clear = confirmButton(tr('clear'), tr('clear.ask'), tr('clear.yes'), () => {
      history.length = recalled = 0
      scope.values.clear()
      store()
      draw()
      preview()
    }, 'secondary')
    const help = () => {
      const title = uid()
      const rows = ['1', '2', '3', '4', '5', '6', '7', '8'].flatMap(id => [h('dt', {}, tr('help.' + id)), h('dd', {}, id === '3' ? Object.keys(functions).join(', ') : tr(`help.${id}.text`))])
      const dialog = h('dialog', {class: 'dialog', 'aria-labelledby': title}, h('h2', {id: title}, tr('help.title')), h('dl', {class: 'calc-help'}, ...rows),
        h('div', {class: 'dialog-buttons'}, button(tr('help.close'), () => dialog.close(), {kind: 'primary'})))
      dialog.addEventListener('close', () => { dialog.remove(); input.focus() })
      document.body.append(dialog)
      dialog.showModal()
    }
    const angle = segmented(tr('angle'), [['degrees', tr('degrees')], ['radians', tr('radians')]], scope.degrees ? 'degrees' : 'radians', value => {
      scope.degrees = value === 'degrees'
      store()
      preview()
    })
    const keys = toolbar(...['(', ')', '^', '√', '%', 'π', 'ans'].map(text => button(text, () => insert(text), {small: true})))
    keys.classList.add('calc-keys')
    root.append(page(list, h('div', {class: 'calc-live'}, answer, bases), problem.element,
      h('div', {class: 'calc-entry'}, input, button(tr('count'), count, {kind: 'primary'})), keys,
      toolbar(angle, copy, button(tr('help'), help), clear)))
    draw()
    preview()
    input.focus()
  }
}

export default tool
