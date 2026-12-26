import {itemPage, nameField, plain, shared, type EditorHost, type Item} from '../automation'
import {targetsFrom, usualParams, type ActionInfo, type Step, type Target} from '../chain'
import {typesOf} from '../commandline'
import strings from '../i18n/auto.triggers.json'
import {button, confirmDialog, currentLanguage, errorState, field, h, icon, segmented, style, texts, textInput, toggle, type Data, type Tool, type ToolContext} from '../kit'
import {CallError} from '../tool'
import {actionButton, chooseAction, longTitle, paramControl} from '../stepform'

const tr = texts(strings)
export type Kind = 'folder' | 'time' | 'device'
export interface Trigger extends Item {
  enabled: boolean, kind: Kind, action: string, params: Data, commandHash?: string | null
  folder?: {path: string, subfolders: boolean, types: string[]}
  time?: {at: string, days: number[]}
  device?: {event: string, type: string, label: string}
}
interface State {last: number, error: string}
const kinds: Kind[] = ['folder', 'time', 'device']
export const week = [1, 2, 3, 4, 5, 6, 7]
const css = `
.trigger-switch { display: flex; align-items: center; gap: 10px; }
.trigger-path { display: flex; gap: 8px; max-width: 640px; }
.trigger-path .field { flex: 1; min-width: 0; }
.trigger-days { display: flex; flex-wrap: wrap; gap: 6px; }
.trigger-days .button[aria-pressed=true] { background: var(--surfaceSelected); border-color: var(--accentText); color: var(--text); }
.trigger-form { display: flex; flex-direction: column; gap: 14px; }
.trigger-do { display: flex; flex-wrap: wrap; align-items: flex-end; gap: 8px 16px; }
.trigger-line { margin: 0; padding: 8px 10px; user-select: text; white-space: pre-wrap; overflow-wrap: anywhere; font: var(--type-12)/1.5 "Cascadia Mono", Consolas, monospace; background: var(--background); border: var(--line) solid var(--border); border-radius: var(--control-radius); }
`

export const blank = (): Trigger => ({title: '', enabled: true, kind: 'folder', action: '', params: {}})
export const suppliesFiles = (trigger: Pick<Trigger, 'kind' | 'device'>) => trigger.kind === 'folder' || trigger.kind === 'device' && trigger.device?.event !== 'remove'
export const actionsFor = (trigger: Pick<Trigger, 'kind' | 'device'>, actions: ActionInfo[]) => actions.filter(action => action.accepts !== 'files' || suppliesFiles(trigger))

export function daysText(days: number[]): string {
  const sorted = [...days].sort()
  if (sorted.length === 7) return tr('daily')
  if (sorted.join() === '1,2,3,4,5') return tr('workdays')
  if (sorted.join() === '6,7') return tr('weekend')
  return sorted.map(day => tr('day' + day)).join(', ')
}

export function eventText(trigger: Trigger): string {
  if (trigger.kind === 'time') return `${daysText(trigger.time?.days ?? week)}, ${trigger.time?.at ?? ''}`
  if (trigger.kind === 'folder') return tr('event.folder', {path: trigger.folder?.path ?? ''})
  const label = trigger.device?.label
  return tr(`event.${trigger.device?.event === 'remove' ? 'remove' : 'arrive'}${label ? '.label' : ''}`, {label: label ?? ''})
}

const tool: Tool = {
  id: 'auto.triggers',
  mount(root, context) {
    style(css)
    let stop: (() => void) | undefined, over = false
    const start = async () => {
      try {
        let {actions, targets} = await context.call<{actions: ActionInfo[], targets: Target[]}>('actions')
        if (over) return
        root.replaceChildren()
        const find = (id: string) => actions.find(action => action.id === id)
        const approved = new Map<string, string>()
        let states: Record<string, State> = {}, core = true
        const approve = async (item: Trigger): Promise<Trigger> => {
          if (!item.enabled || !item.action.startsWith('user.')) return item
          actions = (await context.call<{actions: ActionInfo[]}>('actions')).actions
          const action = find(item.action)
          if (!action?.hash || item.commandHash === action.hash) return item
          if (approved.get(action.id) !== action.hash) {
            const allowed = await confirmDialog({title: tr('allow.title'), text: tr('allow.text'), details: h('pre', {class: 'trigger-line'}, [action.line ?? '', action.folder && `${tr('allow.folder')}: ${action.folder}`].filter(Boolean).join('\n')), confirm: tr('allow')})
            if (!allowed) throw new CallError('auto.triggers.command_changed', '', tr('refused'))
            approved.set(action.id, action.hash)
          }
          return {...item, commandHash: action.hash}
        }
        const save = async (item: Trigger, change: boolean) => context.call<Trigger>('save', {item: plain(await approve(item)), change})
        const guarded: ToolContext = {...context, call: (async (operation: string, input?: Data, progress?: never, signal?: AbortSignal) =>
          operation === 'save' ? save(input!.item as unknown as Trigger, input!.change === true) : context.call(operation, input, progress, signal)) as ToolContext['call']}
        const stateText = (item: Trigger) => {
          if (!item.enabled) return tr('state.off')
          if (!core) return tr('state.offline')
          const state = states[item.id!]
          if (state?.error) return tr('state.error')
          return state?.last ? tr('state.last', {time: new Date(state.last * 1000).toLocaleString(currentLanguage(), {day: 'numeric', month: 'short', hour: '2-digit', minute: '2-digit'})}) : tr('state.waits')
        }
        stop = itemPage<Trigger>(root, guarded, {
          tr, blank, deleted: tr('deleted'),
          columns: [{id: 'event', title: tr('event'), width: 'minmax(0, 1.4fr)', text: eventText},
            {id: 'action', title: tr('action'), width: 'minmax(0, 1fr)', text: item => { const action = find(item.action); return action ? longTitle(action) : tr('action.gone') }},
            {id: 'state', title: tr('state'), width: '170px', text: stateText}],
          editor: (item, host) => editor(guarded, item, host, () => actions, targets),
          own: hands => {
            const words = h('span'), note = h('div', {class: 'notice danger', hidden: true}, icon('ui.error', 14), words)
            const turn = button(tr('turn.on'), () => void hands.attempt(async () => {
              const item = hands.chosen()!
              await save({...item, enabled: !item.enabled}, true)
              await hands.reload()
            }))
            const fetchStates = async () => {
              const next = await context.call<{core: boolean, states: Record<string, State>}>('states')
              const same = core === next.core && JSON.stringify(states) === JSON.stringify(next.states)
              core = next.core
              states = next.states
              return !same
            }
            const timer = setInterval(() => {
              if (turn.isConnected && !document.hidden) void fetchStates().then(fresh => { if (fresh && turn.isConnected) hands.redraw() }, () => {})
            }, 3000)
            return {
              buttons: [turn], notes: [note], refresh: async () => { await fetchStates() }, stop: () => clearInterval(timer),
              update: item => {
                turn.disabled = !item
                turn.textContent = tr(item?.enabled ? 'turn.off' : 'turn.on')
                const error = !core ? tr('offline') : item?.enabled ? states[item.id!]?.error : ''
                note.hidden = !error
                words.textContent = error ?? ''
              }
            }
          }
        })
      } catch (error) {
        if (!over) root.replaceChildren(errorState(error, {texts: tr, retry: () => void start()}))
      }
    }
    void start()
    return () => { over = true; stop?.() }
  }
}

function editor(context: ToolContext, source: Trigger, host: EditorHost, actions: () => ActionInfo[], targets: Target[]) {
  const trigger = source
  const folder = {path: '', subfolders: false, types: [], ...trigger.folder}
  const time = {at: '09:00', days: [...week], ...trigger.time}
  const device = {event: 'arrive', type: 'disk', label: '', ...trigger.device}
  const current = () => ({kind: trigger.kind, device})
  const value = (): Trigger => {
    const {folder: _, time: __, device: ___, ...rest} = structuredClone(trigger)
    const own = trigger.kind === 'folder' ? {folder: structuredClone(folder)} : trigger.kind === 'time' ? {time: structuredClone(time)} : {device: {...device}}
    const made = {...rest, ...own}
    return {...made, title: made.title.trim() || eventText(made).slice(0, 80)}
  }
  const when = h('div', {class: 'trigger-form'}), what = h('div', {class: 'trigger-form'})
  const on = toggle(tr('enabled'), trigger.enabled, next => { trigger.enabled = next; host.changed() })
  const name = nameField(trigger.title, next => { trigger.title = next; host.changed() })
  name.placeholder = tr('title.hint')

  const forget = () => {
    if (!trigger.action || actionsFor(current(), actions()).some(action => action.id === trigger.action)) return
    trigger.action = ''
    trigger.params = {}
    delete trigger.commandHash
  }
  const drawAction = () => {
    const list = actionsFor(current(), actions())
    const action = list.find(item => item.id === trigger.action)
    const pick = actionButton(tr('action'), action, tr(trigger.action ? 'action.gone' : 'action.choose'), anchor => chooseAction(anchor, list, chosen => {
      trigger.action = chosen.id
      trigger.params = usualParams(chosen)
      delete trigger.commandHash
      host.changed()
      drawAction()
      what.querySelector<HTMLElement>('.chain-action')?.focus()
    }))
    const step: Step = {action: trigger.action, params: trigger.params ?? {}}
    const type = trigger.kind === 'folder' && folder.types.length === 1 ? folder.types[0] : ''
    const formats = targetsFrom(targets, type).length ? type : ''
    what.replaceChildren(h('div', {class: 'trigger-do'}, field(tr('action'), pick), ...action?.params.map(param => paramControl(step, action, param, formats, targets, redraw => {
      trigger.params = step.params
      host.changed()
      if (redraw) drawAction()
    })) ?? []), ...action?.line ? [h('pre', {class: 'trigger-line'}, action.line)] : [])
    run.hidden = trigger.kind !== 'folder'
    go.disabled = !action
  }
  const drawWhen = () => {
    if (trigger.kind === 'folder') {
      const path = textInput(tr('path'), folder.path, next => { folder.path = next.trim(); host.changed() }, {mono: true, limit: 1000, placeholder: 'C:\\Downloads'}) as HTMLInputElement
      const choose = button(tr('choose'), () => {
        context.chooseFiles({folder: true}).then(([chosen]) => { if (chosen) { path.value = folder.path = chosen; host.changed() } }, host.fail)
      }, {icon: 'ui.folder'})
      when.replaceChildren(field(tr('path'), h('div', {class: 'trigger-path'}, path, choose)),
        field(tr('types'), textInput(tr('types'), folder.types.join(', '), next => { folder.types = typesOf(next) as never[]; host.changed() }, {width: 360, limit: 1000, placeholder: tr('types.hint')})),
        h('div', {class: 'trigger-switch'}, toggle(tr('subfolders'), folder.subfolders, next => { folder.subfolders = next; host.changed() }), tr('subfolders')),
        h('p', {class: 'small muted'}, tr('note.folder')))
    } else if (trigger.kind === 'time') {
      const at = h('input', {type: 'time', class: 'field', value: time.at, 'aria-label': tr('at')})
      at.style.width = '110px'
      at.addEventListener('change', () => { time.at = at.value; host.changed() })
      const days = h('div', {class: 'trigger-days', role: 'group', 'aria-label': tr('days')}, ...week.map(day => {
        const box: HTMLButtonElement = button(tr('day' + day), () => {
          time.days = time.days.includes(day) ? time.days.filter(other => other !== day) : [...time.days, day].sort()
          box.setAttribute('aria-pressed', String(time.days.includes(day)))
          host.changed()
        })
        box.setAttribute('aria-pressed', String(time.days.includes(day)))
        return box
      }))
      when.replaceChildren(field(tr('at'), at), field(tr('days'), days), h('p', {class: 'small muted'}, tr('note.time')))
    } else {
      when.replaceChildren(field(tr('disk'), segmented(tr('disk'), ['arrive', 'remove'].map(id => [id, tr(id)] as [string, string]), device.event, next => { device.event = next; host.changed(); forget(); drawAction() })),
        field(tr('label'), textInput(tr('label'), device.label, next => { device.label = next.trim(); host.changed() }, {width: 260, limit: 80, placeholder: tr('label.hint')})),
        h('p', {class: 'small muted'}, tr('note.device')))
    }
  }

  const outcome = h('span', {class: 'small muted', role: 'status'})
  const go = button(tr('run'), async () => {
    outcome.textContent = ''
    try {
      const id = await host.save()
      if (!id) return
      const {count} = await context.call<{count: number}>('preview', {id})
      if (!count) { outcome.textContent = tr('run.empty'); return }
      if (!await confirmDialog({title: tr('run.title'), text: tr('run.text', {n: count}), confirm: tr('run.confirm')})) return
      await context.call('run', {id, count})
      outcome.textContent = tr('run.started')
    } catch (error) {
      host.fail(error)
    }
  })
  const run = h('section', {class: 'auto-try'}, h('h3', {}, tr('run.section')), h('div', {class: 'tool-line'}, go, outcome), h('p', {class: 'small muted'}, tr('run.note')))
  const kind = segmented(tr('event'), kinds.map(id => [id, tr('kind.' + id)] as [Kind, string]), trigger.kind, next => {
    if (next === trigger.kind) return
    trigger.kind = next
    host.changed()
    drawWhen()
    forget()
    drawAction()
  })
  drawWhen()
  drawAction()
  return {
    element: h('div', {class: 'auto-form'}, field(shared('title'), name), h('div', {class: 'trigger-switch'}, on, tr('enabled')), field(tr('event'), kind), when, what, run),
    value, focus: () => name.focus()
  }
}

export default tool
