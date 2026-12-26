import {chooser} from '../../studio-ui/src/popover'
import {readInt, targetsFrom, type ActionInfo, type Param, type Step, type Target} from './chain'
import strings from './i18n/auto.chains.json'
import {field, h, icon, select, style, texts, textInput} from './kit'

const tr = texts(strings)
export const groups = ['user', 'auto', 'file', 'image', 'pdf', 'archive', 'video', 'audio', 'media', 'text']
const media = ['image', 'picture', 'document', 'table', 'data', 'video', 'audio', 'subtitle', 'archive', 'font', 'model']
const css = `
.chain-action { height: 32px; min-width: 180px; max-width: 100%; display: inline-flex; align-items: center; justify-content: space-between; gap: 8px; padding: 0 10px; background: var(--field); border: var(--line) solid var(--borderControl); border-radius: var(--control-radius); }
.chain-action:hover { border-color: var(--textMuted); }
`
export const paramName = (param: Pick<Param, 'id'>) => tr('param.' + param.id)
const choiceName = (param: Param, value: string) => {
  const own = `param.${param.id}.${value}`, line = tr(own)
  return line === own ? value : line
}
export const longTitle = (action: ActionInfo) => ['text', 'file', 'archive', 'media', 'auto', 'user'].includes(action.group) ? action.title : `${tr('group.' + action.group)}: ${action.title}`

export function actionButton(label: string, action: ActionInfo | undefined, fallback: string, open: (anchor: HTMLElement) => void) {
  style(css)
  const pick = h('button', {type: 'button', class: 'chain-action', 'aria-label': label}, action ? longTitle(action) : fallback, icon('ui.chevron_down', 14))
  pick.addEventListener('click', () => open(pick))
  return pick
}

export function chooseAction(anchor: HTMLElement, list: ActionInfo[], done: (action: ActionInfo) => void) {
  const fit = [...list].sort((a, b) => groups.indexOf(a.group) - groups.indexOf(b.group))
  chooser(anchor, tr('choose'), fit.map(action => ({id: action.id, title: action.title, group: tr('group.' + action.group), icon: action.icon ?? action.id, words: tr('group.' + action.group)})),
    id => done(fit.find(action => action.id === id)!), {width: 320, height: 360, placeholder: tr('search'), empty: tr('nothing')})
}

export function paramControl(step: Step, action: ActionInfo, param: Param, type: string, targets: Target[], changed: (redraw: boolean) => void) {
  const target = () => {
    const value = String(step.params.to ?? '')
    const open = h('button', {type: 'button', class: 'chain-action', 'aria-label': tr('param.to')}, value ? value.toUpperCase() : tr('choose.format'), icon('ui.chevron_down', 14))
    open.addEventListener('click', () => chooser(open, tr('param.to'), targetsFrom(targets, type).sort((a, b) => media.indexOf(a.media) - media.indexOf(b.media) || a.id.localeCompare(b.id))
      .map(({id, media}) => ({id, title: id.toUpperCase(), group: tr('media.' + media)})), id => { step.params = {...step.params, to: id}; changed(true) },
      {width: 240, height: 340, placeholder: tr('search'), empty: tr('nothing')}))
    return field(tr('param.to'), open)
  }
  if (param.id === 'to') return target()
  const label = paramName(param), value = step.params[param.id]
  const put = (next: string | number) => { step.params = {...step.params, [param.id]: next}; changed(false) }
  if (param.choices) return field(label, select(label, param.choices.map(choice => [String(choice), choiceName(param, String(choice))]), String(value ?? param.value ?? ''), put, 180))
  if (param.type === 'int') {
    const input = h('input', {type: 'text', inputmode: 'numeric', class: 'field', value: String(value ?? param.value ?? ''), 'aria-label': label, maxlength: 9})
    input.style.width = '96px'
    input.addEventListener('input', () => {
      const next = readInt(input.value, param)
      input.setAttribute('aria-invalid', String(next === undefined))
      put(next ?? input.value)
    })
    return field(label + (param.unit ? `, ${param.unit}` : ''), input)
  }
  const input = textInput(label, String(value ?? ''), () => {}, {width: 260, limit: 400, placeholder: action.hint}) as HTMLInputElement
  input.addEventListener('input', () => put(input.value.trim()))
  return field(label, input)
}
