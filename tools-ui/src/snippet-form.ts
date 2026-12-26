import {areaInput} from './forms'
import {button, field, h, uid, type Texts} from './kit'

const words = ['{date}', '{time}', '{clipboard}', '{cursor}']

export function snippetForm(tr: Texts, value: {name: string, group: string, text: string}, groups: string[]) {
  const known = uid()
  const name = h('input', {type: 'text', class: 'field', 'aria-label': tr('name'), value: value.name, maxlength: 100, autocomplete: 'off'})
  const group = h('input', {type: 'text', class: 'field', 'aria-label': tr('group'), value: value.group, maxlength: 100, autocomplete: 'off', list: known, placeholder: tr('group.none')})
  const text = areaInput(tr('text'), value.text, {rows: 7, limit: 200000})
  const put = (word: string) => {
    text.setRangeText(word, text.selectionStart, text.selectionEnd, 'end')
    text.focus()
  }
  const marks = h('div', {class: 'toolbar'}, ...words.map(word => button(word, () => put(word), {small: true})), button(tr('field'), () => put(`{field:${tr('field.name')}}`), {small: true}))
  marks.style.cssText = 'margin: 0; gap: 6px'
  for (const mark of marks.children as HTMLCollectionOf<HTMLElement>) mark.style.marginLeft = '0'
  const names = h('div', {}, field(tr('name'), name), field(tr('group'), group))
  names.style.cssText = 'display: grid; grid-template-columns: repeat(auto-fit, minmax(160px, 1fr)); gap: 12px'
  const list = (items: string[]) => choices.replaceChildren(...items.map(item => h('option', {value: item})))
  const choices = h('datalist', {id: known})
  list(groups)
  return {
    name, text, list,
    body: [names, choices, field(tr('text'), text), marks, h('p', {class: 'small muted', style: 'margin: 0'}, tr('marks'))],
    read: () => ({name: name.value.trim(), group: group.value.trim(), text: text.value}),
    missing: () => !name.value.trim() ? name : !text.value ? text : undefined
  }
}
