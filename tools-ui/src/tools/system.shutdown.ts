import strings from '../i18n/system.shutdown.json'
import {button, confirmDialog, errorLine, field, h, page, segmented, select, style, texts, textInput, toggle, toolbar, type Tool} from '../kit'
import {countdown, isLive, isSoon, minutes, nextTime, savedPlan, type Plan} from '../shutdown'

const tr = texts(strings)
const kinds = ['shutdown', 'restart', 'sleep', 'hibernate', 'logoff', 'lock']
const bySystem = (kind: string) => kind === 'shutdown' || kind === 'restart'
const css = `
.off-time { padding: 12px 0; text-align: center; font-size: 56px; line-height: 1.2; font-variant-numeric: tabular-nums; }
.off-plan { display: flex; flex-direction: column; align-items: center; gap: 8px; padding-top: 24px; text-align: center; }
.off-form { display: flex; flex-direction: column; gap: 16px; }
.off-free { align-self: flex-start; }
`

const tool: Tool = {
  id: 'system.shutdown',
  mount(root, context) {
    const saved = context.saved
    const options = {
      kind: kinds.includes(String(saved.kind)) ? String(saved.kind) : 'shutdown',
      mode: saved.mode === 'at' ? 'at' : 'after',
      after: minutes(String(saved.after ?? '')) ? String(saved.after) : '60',
      at: nextTime(String(saved.at ?? ''), new Date()) ? String(saved.at) : '23:00'
    }
    let plan: Plan | undefined, overdue: Plan | undefined, force = false, able: Record<string, boolean> = {}
    let timer: ReturnType<typeof setInterval> | undefined, holding: AbortController | undefined
    const problem = errorLine(tr)
    const place = h('div', {})
    const note = h('p', {class: 'small muted', role: 'status'})
    const keep = () => context.save({...options, plan: plan && bySystem(plan.kind) ? {...plan} : overdue ? {...overdue} : null})
    const free = button(tr('free'), () => void cancel())
    free.classList.add('off-free')
    free.hidden = true
    const report = (error: unknown) => {
      problem.show(error)
      free.hidden = !overdue && !(error instanceof Object && 'key' in error && error.key === 'shutdown.planned')
    }
    const planned = () => {
      const {kind, at} = plan!
      const time = h('div', {class: 'off-time', role: 'timer', 'aria-label': tr('left')})
      const day = new Date(at).toDateString() === new Date().toDateString()
      const moment = new Intl.DateTimeFormat(tr('locale'), day ? {hour: '2-digit', minute: '2-digit'} : {weekday: 'long', hour: '2-digit', minute: '2-digit'}).format(at)
      const stop = button(tr('tools.cancel'), () => void cancel(), {kind: 'primary'})
      place.replaceChildren(h('div', {class: 'off-plan'}, h('h2', {}, tr('planned.' + kind, {time: moment})), time, stop, h('p', {class: 'small muted'}, tr(bySystem(kind) ? 'by.system' : 'by.page'))))
      const tick = () => { time.textContent = countdown(at - Date.now()) }
      clearInterval(timer)
      timer = setInterval(tick, 250)
      tick()
      stop.focus()
    }
    const finish = (text = '') => {
      clearInterval(timer)
      plan = undefined
      keep()
      note.textContent = text
      form()
    }
    const cancel = async () => {
      problem.hide()
      if (plan && !bySystem(plan.kind)) { holding?.abort(); return }
      try {
        const {cancelled} = await context.call<{cancelled: boolean}>('cancel')
        overdue = undefined
        free.hidden = true
        finish(tr(cancelled ? 'cancelled' : 'nothing'))
      } catch (error) {
        report(error)
      }
    }
    const start = async () => {
      problem.hide()
      const {kind, mode} = options, delay = (minutes(options.after) ?? 0) * 60000
      let now = Date.now()
      let at = mode === 'at' ? nextTime(options.at, new Date(now))?.getTime() : now + delay
      if (!at || at <= now) return
      if (isSoon(at, now)) {
        if (!await confirmDialog({title: tr('soon', {n: Math.ceil((at - now) / 1000)}), text: tr(kind), confirm: tr('start')})) return
        now = Date.now()
        if (mode === 'after') at = now + delay
      }
      free.hidden = !overdue
      note.textContent = ''
      if (bySystem(kind)) {
        try {
          const answer = await context.call<{at: number}>('schedule', {kind, seconds: Math.max(10, Math.round((at - now) / 1000)), force})
          plan = {kind, at: answer.at, created: now}
          overdue = undefined
          free.hidden = true
          keep()
          planned()
        } catch (error) {
          report(error)
        }
        return
      }
      const mine = holding = new AbortController()
      plan = {kind, at, created: now}
      planned()
      try {
        await context.call('hold', {kind, at}, undefined, mine.signal)
        finish()
      } catch (error) {
        finish(mine.signal.aborted ? tr('cancelled') : '')
        report(error)
      }
    }
    const form = () => {
      const go = button(tr('start'), () => void start(), {kind: 'primary'})
      const ready = () => { go.disabled = options.mode === 'at' ? !nextTime(options.at, new Date()) : !minutes(options.after) }
      const change = (next: Partial<typeof options>, redraw = true) => { Object.assign(options, next); keep(); if (redraw) form(); else ready() }
      const after = textInput(tr('minutes'), options.after, value => change({after: value}, false), {width: 96, limit: 6, valid: value => !!minutes(value), message: tr('wrong.minutes')})
      const at = textInput(tr('time'), options.at, value => change({at: value}, false), {width: 96, limit: 5, valid: value => !!nextTime(value, new Date()), message: tr('wrong.time')})
      place.replaceChildren(h('div', {class: 'off-form'},
        toolbar(field(tr('kind'), select(tr('kind'), kinds.filter(kind => able[kind] !== false || kind === options.kind).map(kind => [kind, tr(kind)]), options.kind, kind => change({kind}), 200)),
          field(tr('when'), segmented(tr('when'), [['after', tr('after')], ['at', tr('at')]], options.mode, mode => { if (mode !== options.mode) change({mode}) })),
          options.mode === 'at' ? field(tr('time'), at) : field(tr('minutes'), after)),
        options.mode === 'after' && h('div', {class: 'buttons'}, ...[15, 30, 60, 120].map(value => button(tr('preset.' + value), () => change({after: String(value)}), {small: true}))),
        bySystem(options.kind) && field(tr('force'), toggle(tr('force'), force, value => { force = value; form() })),
        bySystem(options.kind) && force && h('p', {class: 'notice warning'}, tr('force.warning')),
        h('p', {class: 'small muted'}, tr(bySystem(options.kind) ? 'by.system' : 'by.page')),
        h('div', {class: 'buttons'}, go)))
      ready()
    }
    style(css)
    root.append(page(problem.element, free, place, note))
    form()
    context.call<{sleep: boolean, hibernate: boolean, started: number}>('state').then(({sleep, hibernate, started}) => {
      able = {sleep, hibernate}
      if (able[options.kind] === false) options.kind = 'shutdown'
      if (plan) return
      const kept = savedPlan(saved.plan, started)
      if (isLive(kept, Date.now())) {
        plan = kept
        planned()
        return
      }
      overdue = kept
      form()
      if (!overdue) return
      free.hidden = false
      note.textContent = tr('overdue')
    }, report)
    return () => clearInterval(timer)
  }
}

export default tool
