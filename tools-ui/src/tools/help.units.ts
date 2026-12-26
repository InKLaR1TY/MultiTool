import {display} from '../calc'
import strings from '../i18n/help.units.json'
import {copyButton, currentLanguage, errorLine, field, h, icon, page, select, style, texts, toolbar, type Tool} from '../kit'
import {rational, type Rational} from '../rational'
import {convert, groups, mismatched, parsePhrase, readNumber, unit, units, type Unit} from '../units'

const tr = texts(strings)
const css = `
.units-phrase { font-size: 16px; height: 38px; width: 100%; }
.units-row { align-items: flex-end; }
.units-answer { flex: none; min-height: 40px; font-size: 26px; line-height: 1.4; overflow-wrap: anywhere; user-select: text; font-variant-numeric: tabular-nums; }
.units-all { flex: 1; min-height: 100px; overflow-y: auto; border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.units-item { width: 100%; display: flex; align-items: center; gap: 12px; padding: 6px 12px; border-bottom: var(--line) solid var(--border); text-align: left; }
.units-item:hover { background: var(--surfaceHover); }
.units-item:focus-visible { outline-offset: -2px; }
.units-item > :first-child { flex: 1; min-width: 0; color: var(--textMuted); }
.units-item > :nth-child(2) { overflow-wrap: anywhere; text-align: right; font-variant-numeric: tabular-nums; }
.units-item .icon { flex: none; color: var(--textMuted); }
`

const tool: Tool = {
  id: 'help.units',
  mount(root, context) {
    style(css)
    const russian = currentLanguage() === 'ru', language = russian ? 0 : 1
    const saved = context.saved
    let from = unit(String(saved.from ?? '')) ?? unit('mi')!, to = unit(String(saved.to ?? '')) ?? unit('km')!
    if (from.group !== to.group) to = units.find(item => item.group === from.group && item !== from)!
    let value: Rational | undefined = rational(1n), result: Rational | undefined
    const problem = errorLine(tr)
    const shown = (number: Rational, groups = true) => display(number, {comma: russian, groups})
    const sign = (item: Unit) => item.signs[language]
    const title = (item: Unit) => `${item.titles[language]}, ${sign(item)}`
    const input = h('input', {type: 'text', class: 'field units-phrase', 'aria-label': tr('phrase'), placeholder: tr('placeholder'), value: context.text.trim().slice(0, 200) || String(saved.text ?? ''), maxlength: 200, spellcheck: 'false', autocomplete: 'off'})
    const answer = h('div', {class: 'units-answer', role: 'status'})
    const controls = toolbar()
    controls.classList.add('units-row')
    const all = h('div', {class: 'units-all', role: 'group', 'aria-label': tr('all')})
    const remember = () => context.save({from: from.id, to: to.id, text: input.value.slice(0, 200)})
    const copy = copyButton(context, () => result ? shown(result, false) : '', {label: tr('copy')})
    const complain = (key: string) => {
      problem.element.hidden = false
      problem.element.querySelector('span')!.textContent = tr(key)
    }

    const drawControls = () => {
      const choices = units.filter(item => item.group === from.group).map(item => [item.id, title(item)] as [string, string])
      const pick = (side: 'from' | 'to') => (id: string) => {
        if (side === 'from') from = unit(id)!
        else to = unit(id)!
        rewrite()
      }
      controls.replaceChildren(
        field(tr('group'), select(tr('group'), groups.map(id => [id, tr(id)]), from.group, id => {
          [from, to] = units.filter(item => item.group === id)
          rewrite()
        }, 170)),
        field(tr('from'), select(tr('from'), choices, from.id, pick('from'), 190)),
        h('button', {type: 'button', class: 'button secondary', 'aria-label': tr('swap'), title: tr('swap'), onclick: () => { [from, to] = [to, from]; rewrite() }}, '⇄'),
        field(tr('to'), select(tr('to'), choices, to.id, pick('to'), 190)), copy)
    }
    const draw = () => {
      result = value && convert(value, from, to)
      answer.textContent = value && result ? `${shown(result)} ${sign(to)}` : ''
      copy.disabled = !result
      all.replaceChildren(...(value ? units.filter(item => item.group === from.group && item !== from) : []).flatMap(item => {
        const number = convert(value!, from, item)
        return number ? [h('button', {type: 'button', class: 'units-item', title: tr('copy.one'), onclick: () => void context.copy(shown(number, false)).catch(problem.show)},
          h('span', {}, item.titles[language]), h('span', {}, `${shown(number)} ${sign(item)}`), icon('ui.copy', 14))] : []
      }))
      all.hidden = !all.childElementCount
      if (value && !result) complain('impossible')
    }
    const rewrite = () => {
      const number = value ?? rational(1n)
      input.value = `${shown(number, false)} ${sign(from)} ${russian ? 'в' : 'to'} ${sign(to)}`
      value = number
      problem.hide()
      drawControls()
      draw()
      remember()
    }
    const read = () => {
      problem.hide()
      const text = input.value.trim()
      const phrase = parsePhrase(text), number = readNumber(text)
      if (phrase) {
        value = phrase.value
        const before = from.group
        from = phrase.from
        if (phrase.to) to = phrase.to
        else if (before !== from.group || to === from) to = units.find(item => item.group === from.group && item !== from)!
      } else {
        value = number
        if (!number && text) complain(mismatched(text) ? 'mismatch' : 'unknown')
      }
      if (to.group !== from.group) to = units.find(item => item.group === from.group && item !== from)!
      drawControls()
      draw()
      remember()
    }
    input.addEventListener('input', read)
    root.append(page(input, problem.element, controls, answer, all))
    if (!input.value) rewrite()
    else read()
    input.focus()
    input.select()
  }
}

export default tool
