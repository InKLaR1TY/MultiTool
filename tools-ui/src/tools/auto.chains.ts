import {acceptsField, itemPage, nameField, plain, shared, type EditorHost, type Item} from '../automation'
import {fitting, moved, usualParams, type ActionInfo, type Step, type Target, type Verdict} from '../chain'
import {actionButton, chooseAction, longTitle, paramControl} from '../stepform'
import {areaInput} from '../forms'
import strings from '../i18n/auto.chains.json'
import {button, copyButton, errorState, field, h, icon, iconButton, progressLine, style, texts, type Tool, type ToolContext} from '../kit'

const tr = texts(strings)
interface Chain extends Item {accepts: string, steps: Step[]}
const maxSteps = 20
const css = `
.chain-steps { display: flex; flex-direction: column; margin: 0; padding: 0; list-style: none; border-top: var(--line) solid var(--border); }
.chain-step { display: grid; grid-template-columns: 24px minmax(0, 1fr) auto; column-gap: 8px; padding: 10px 0; border-bottom: var(--line) solid var(--border); }
.chain-number { line-height: 32px; color: var(--textMuted); font-variant-numeric: tabular-nums; }
.chain-body { min-width: 0; display: flex; flex-wrap: wrap; align-items: flex-end; gap: 8px 16px; }
.chain-body > .notice { flex-basis: 100%; }
.chain-tools { display: flex; align-items: center; height: 32px; }
.chain-tools .up { transform: rotate(180deg); }
.chain-tools :disabled { opacity: .35; }
`
const summary = (step: Step, action?: ActionInfo) => {
  const kind = step.params.to ?? step.params.format
  return (action ? longTitle(action) : step.action) + (typeof kind === 'string' && kind ? ' ' + kind.toUpperCase() : '')
}

const tool: Tool = {
  id: 'auto.chains',
  mount(root, context) {
    style(css)
    let stop: (() => void) | undefined, over = false
    const start = async () => {
      try {
        const {actions, targets} = await context.call<{actions: ActionInfo[], targets: Target[]}>('actions')
        if (over) return
        root.replaceChildren()
        const byId = new Map(actions.map(action => [action.id, action]))
        stop = itemPage<Chain>(root, context, {
          tr, blank: () => ({title: '', accepts: 'files', steps: []}),
          columns: [{id: 'steps', title: tr('steps'), width: 'minmax(0, 2fr)', text: chain => chain.steps.map(step => summary(step, byId.get(step.action))).join(' → ')}],
          editor: (chain, host) => editor(context, chain, host, actions, targets)
        })
      } catch (error) {
        if (!over) root.replaceChildren(errorState(error, {texts: tr, retry: () => void start()}))
      }
    }
    void start()
    return () => { over = true; stop?.() }
  }
}

function editor(context: ToolContext, source: Chain, host: EditorHost, actions: ActionInfo[], targets: Target[]) {
  const chain = source
  const find = (id: string) => actions.find(action => action.id === id)
  let verdict: Verdict | undefined, version = 0, timer: ReturnType<typeof setTimeout> | undefined
  const steps = h('ol', {class: 'chain-steps'})
  const status = h('div', {class: 'small muted', role: 'status'})
  const typeBefore = (index: number) => chain.accepts === 'text' || !index ? '' : verdict?.types[index - 1] ?? ''

  const check = async () => {
    const mine = ++version
    if (!chain.steps.length) {
      verdict = undefined
      status.textContent = tr('empty')
      return
    }
    try {
      const next = await context.call<Verdict>('check', {item: plain({...chain, title: chain.title || '-'})})
      if (mine !== version) return
      verdict = next
    } catch (error) {
      if (mine !== version) return
      verdict = undefined
      host.fail(error)
    }
    showVerdict()
  }
  const showVerdict = () => {
    steps.querySelectorAll('.chain-problem').forEach(element => element.remove())
    const bad = verdict?.step ?? 0
    const together = chain.accepts === 'files' && chain.steps.some(step => find(step.action)?.together)
    status.textContent = bad ? tr('problem', {n: bad}) : tr(chain.accepts === 'text' ? 'ready.text' : together ? 'ready.together' : 'ready.each')
    if (!bad) return
    const detail = verdict!.key.endsWith('step_params') ? tr('param.' + verdict!.detail) : verdict!.key.endsWith('step_type') ? verdict!.detail.toUpperCase() : verdict!.detail
    steps.children[bad - 1]?.querySelector('.chain-body')?.append(h('div', {class: 'notice danger chain-problem'}, icon('ui.error', 14), verdict!.text.replace('%1', () => detail)))
  }
  const changed = (redraw = true) => {
    host.changed()
    if (redraw) draw()
    clearTimeout(timer)
    timer = setTimeout(() => void check(), redraw ? 0 : 250)
  }
  const choose = (anchor: HTMLElement, index: number) => chooseAction(anchor, fitting(actions, chain.accepts, typeBefore(index)), action => {
    const step = {action: action.id, params: usualParams(action)}
    if (index < chain.steps.length) chain.steps[index] = step
    else chain.steps.push(step)
    changed()
    steps.children[index]?.querySelector<HTMLElement>('.chain-action')?.focus()
  })
  const draw = () => {
    steps.replaceChildren(...chain.steps.map((step, index) => {
      const action = find(step.action)
      const pick = actionButton(tr('step', {n: index + 1}), action, step.action, anchor => choose(anchor, index))
      const shift = (by: number) => {
        chain.steps = moved(chain.steps, index, by)
        changed()
        steps.children[index + by]?.querySelector<HTMLElement>('.chain-action')?.focus()
      }
      const up = iconButton('ui.chevron_down', tr('up', {n: index + 1}), () => shift(-1), 14), down = iconButton('ui.chevron_down', tr('down', {n: index + 1}), () => shift(1), 14)
      up.classList.add('up')
      up.disabled = !index
      down.disabled = index === chain.steps.length - 1
      return h('li', {class: 'chain-step'}, h('span', {class: 'chain-number'}, String(index + 1)),
        h('div', {class: 'chain-body'}, field(tr('do'), pick), ...action?.params.map(param => paramControl(step, action, param, typeBefore(index), targets, changed)) ?? []),
        h('div', {class: 'chain-tools'}, up, down, iconButton('ui.trash', tr('remove', {n: index + 1}), () => { chain.steps.splice(index, 1); changed(); add.focus() }, 14)))
    }))
    add.disabled = chain.steps.length >= maxSteps
    showTry()
  }
  const add: HTMLButtonElement = button(tr('add'), () => choose(add, chain.steps.length), {icon: 'ui.plus'})

  const line = progressLine(), outcome = h('div', {class: 'small', role: 'status'})
  const sample = areaInput(tr('try.text'), '', {rows: 3, limit: 100000, placeholder: tr('try.hint')})
  const answer = h('textarea', {class: 'field area', readonly: true, 'aria-label': tr('try.result'), rows: 3, hidden: true})
  const copy = copyButton(context, () => answer.value, {small: true})
  copy.hidden = true
  const run = async () => {
    outcome.textContent = ''
    try {
      if (chain.accepts === 'text') {
        const {text} = await line.run(signal => context.call<{text: string}>('try', {item: plain({...chain, title: chain.title || '-'}), text: sample.value}, undefined, signal))
        answer.value = text
        answer.hidden = copy.hidden = false
        return
      }
      const files = await context.chooseFiles({many: true})
      if (!files.length) return
      const id = await host.save()
      if (!id) return
      await context.call('try', {item: plain({...chain, id}), files})
      outcome.textContent = tr('try.started')
    } catch (error) {
      host.fail(error)
    }
  }
  const trial = h('section', {class: 'auto-try'})
  const showTry = () => {
    const text = chain.accepts === 'text'
    const go = button(tr(text ? 'try' : 'try.files'), () => void run(), {disabled: !chain.steps.length})
    trial.replaceChildren(h('h3', {}, tr('try.title')), ...text ? [sample, h('div', {class: 'tool-line'}, go, copy), answer] : [h('div', {class: 'tool-line'}, go, outcome), h('p', {class: 'small muted'}, tr('try.note'))], line.element)
  }

  const name = nameField(chain.title, value => { chain.title = value; host.changed() })
  const accepts = acceptsField(['files', 'text'], chain.accepts, value => {
    if (value === chain.accepts) return
    chain.accepts = value
    chain.steps = []
    changed()
  })
  draw()
  void check()
  return {
    element: h('div', {class: 'auto-form'}, field(shared('title'), name), field(shared('accepts'), accepts), h('div', {class: 'tool-field'}, h('h3', {}, tr('steps')), steps, h('div', {class: 'tool-line'}, add, status)), trial),
    value: () => structuredClone(chain),
    focus: () => name.focus(),
    stop: () => { ++version; clearTimeout(timer); line.cancel() }
  }
}

export default tool
