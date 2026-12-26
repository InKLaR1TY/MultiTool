import {display, evaluate} from '../calc'
import strings from '../i18n/help.currency.json'
import {button, copyButton, currentLanguage, errorLine, field, h, icon, page, select, style, texts, toolbar, type Tool} from '../kit'
import {divide, multiply, parseDecimal, rational, round, type Rational} from '../rational'

interface Rates {date: string, problem?: string, rates: {code: string, name: string, nominal: string, value: string}[]}
interface Currency {code: string, name: string, rate: Rational}

const tr = texts(strings)
const css = `
.money-amount { width: 150px; height: 32px; }
.money-row { align-items: flex-end; margin: 0; }
.money-answer { flex: none; min-height: 40px; font-size: 26px; line-height: 1.4; overflow-wrap: anywhere; user-select: text; font-variant-numeric: tabular-nums; }
.money-all { flex: 1; min-height: 100px; overflow-y: auto; border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.money-item { width: 100%; display: flex; align-items: center; gap: 12px; padding: 6px 12px; border-bottom: var(--line) solid var(--border); text-align: left; }
.money-item:hover { background: var(--surfaceHover); }
.money-item:focus-visible { outline-offset: -2px; }
.money-item > :first-child { flex: none; width: 36px; }
.money-item > :nth-child(2) { flex: 1; min-width: 0; color: var(--textMuted); }
.money-item > :nth-child(3) { overflow-wrap: anywhere; text-align: right; font-variant-numeric: tabular-nums; }
.money-item .icon { flex: none; color: var(--textMuted); }
.money-note { flex: none; margin: 0; }
`
const first = ['RUB', 'USD', 'EUR', 'CNY']

const tool: Tool = {
  id: 'help.currency',
  mount(root, context) {
    style(css)
    const russian = currentLanguage() === 'ru', saved = context.saved
    const names = new Intl.DisplayNames(currentLanguage(), {type: 'currency', fallback: 'none'})
    const problem = errorLine(tr)
    let list: Currency[] = [], date = '', result: Rational | undefined
    let from = typeof saved.from === 'string' ? saved.from : 'USD', to = typeof saved.to === 'string' ? saved.to : 'RUB'
    const given = context.text.trim()
    const input = h('input', {type: 'text', class: 'field money-amount', 'aria-label': tr('amount'), inputmode: 'decimal', maxlength: 200, autocomplete: 'off', value: given.length < 60 && /^[\d\s.,]+$/.test(given) ? given : typeof saved.amount === 'string' ? saved.amount : '100'})
    const shown = (value: Rational, grouped = true) => {
      const small = value.n * 100n < value.d && value.n > 0n
      const text = round(value, small ? 6 : 2)
      return value.n > 0n && text.n === 0n ? display(value, {comma: russian, significant: 3}) : display(text, {comma: russian, groups: grouped})
    }
    const find = (code: string) => list.find(item => item.code === code)
    const amount = () => {
      try {
        const {value} = evaluate(input.value, {values: new Map(), degrees: true, english: !russian})
        return value.n >= 0n ? value : undefined
      } catch { return undefined }
    }
    const answer = h('div', {class: 'money-answer', role: 'status'}, tr('loading'))
    const controls = toolbar()
    controls.classList.add('money-row')
    const all = h('div', {class: 'money-all', role: 'group', 'aria-label': tr('all'), hidden: true})
    const note = h('p', {class: 'small muted money-note'}, tr('source'))
    const copy = copyButton(context, () => result ? shown(result, false) : '', {label: tr('copy')})
    const refresh = button(tr('refresh'), () => void load(true), {icon: 'ui.reset'})
    const remember = () => context.save({from, to, amount: input.value})
    const complain = (key: string, values = {}) => {
      problem.element.hidden = false
      problem.element.querySelector('span')!.textContent = tr(key, values)
    }
    const draw = () => {
      const value = amount(), source = find(from), target = find(to)
      result = value && source && target ? divide(multiply(value, source.rate), target.rate) : undefined
      if (list.length) answer.textContent = result ? `${shown(result)} ${to}` : ''
      copy.disabled = !result
      all.replaceChildren(...(value && source ? list.filter(item => item !== source) : []).map(item => {
        const sum = divide(multiply(value!, source!.rate), item.rate)
        return h('button', {type: 'button', class: 'money-item', title: tr('copy.one'), onclick: () => void context.copy(shown(sum, false)).catch(problem.show)},
          h('span', {}, item.code), h('span', {}, item.name), h('span', {}, shown(sum)), icon('ui.copy', 14))
      }))
      all.hidden = !all.childElementCount
    }
    const drawControls = () => {
      const choices = list.map(item => [item.code, `${item.code}, ${item.name}`] as [string, string])
      controls.replaceChildren(field(tr('from'), select(tr('from'), choices, from, code => { from = code; draw(); remember() }, 210)),
        h('button', {type: 'button', class: 'button secondary', 'aria-label': tr('swap'), title: tr('swap'), onclick: () => { [from, to] = [to, from]; drawControls(); draw(); remember() }}, '⇄'),
        field(tr('to'), select(tr('to'), choices, to, code => { to = code; draw(); remember() }, 210)))
    }
    const load = async (again: boolean) => {
      refresh.disabled = true
      problem.hide()
      try {
        const answered = await context.call<Rates>('rates', {refresh: again})
        date = new Intl.DateTimeFormat(currentLanguage(), {day: 'numeric', month: 'long', year: 'numeric', timeZone: 'UTC'}).format(new Date(answered.date)).replace(/\s*г\.$/, ' года')
        list = [{code: 'RUB', name: tr('ruble'), rate: rational(1n)}, ...answered.rates.map(item => ({
          code: item.code, name: russian ? item.name : names.of(item.code) ?? item.name, rate: divide(parseDecimal(item.value), parseDecimal(item.nominal))
        }))]
        const place = (item: Currency) => { const at = first.indexOf(item.code); return at < 0 ? first.length : at }
        list.sort((a, b) => place(a) - place(b) || a.name.localeCompare(b.name, currentLanguage()))
        if (!find(from)) from = 'USD'
        if (!find(to)) to = 'RUB'
        note.textContent = `${tr('date', {date})} ${tr('source')}`
        if (answered.problem) complain('old', {date})
        drawControls()
        draw()
      } catch (error) {
        if (!list.length) answer.textContent = ''
        problem.show(error)
      } finally { refresh.disabled = false }
    }
    input.addEventListener('input', () => {
      problem.hide()
      if (!amount() && input.value.trim()) complain('bad')
      draw()
      remember()
    })
    root.append(page(toolbar(field(tr('amount'), input), controls), problem.element, answer, toolbar(copy, refresh), all, note))
    draw()
    input.focus()
    input.select()
    void load(false)
  }
}

export default tool
