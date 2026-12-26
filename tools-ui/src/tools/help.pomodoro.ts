import {alarmFeed, remaining, type Alarm} from '../alarms'
import strings from '../i18n/help.pomodoro.json'
import {button, currentLanguage, errorLine, field, h, page, style, texts, textInput, toggle, toolbar, type Tool} from '../kit'
import {clockText, localText} from '../time'

const tr = texts(strings)
const limits = {work: 180, short: 60, long: 120, every: 12}
type Option = keyof typeof limits
const css = `
.focus { flex: 1 0 auto; display: flex; flex-direction: column; align-items: center; justify-content: center; gap: 10px; padding: 16px 0; }
.focus-phase { font-size: var(--type-20); font-weight: 600; }
.focus-phase.rest { color: var(--success); }
.focus-time { font-size: 72px; line-height: 1.1; font-variant-numeric: tabular-nums; }
.focus-track { width: min(360px, 100%); height: 4px; border-radius: 2px; background: var(--border); overflow: hidden; }
.focus-track div { height: 100%; background: var(--accentFill); }
.focus-dots { display: flex; gap: 8px; height: 12px; }
.focus-dots span { width: 12px; height: 12px; border-radius: 50%; border: var(--line) solid var(--borderControl); }
.focus-dots .full { background: var(--accentFill); border-color: var(--accentEdge); }
.focus-buttons { justify-content: center; }
.focus-options { padding-top: 12px; border-top: var(--line) solid var(--border); align-items: flex-start; }
`
const blank: Alarm = {
  id: 'pomodoro', at: 0, kind: 'pomodoro', text: '', length: 1500, left: 1500, done: 0, start: '', repeat: '', phase: 'work', finished: 0, today: 0, day: '',
  work: 25, short: 5, long: 15, every: 4, auto: true
}

const tool: Tool = {
  id: 'help.pomodoro',
  mount(root, context) {
    style(css)
    let state = blank, built = false
    const problem = errorLine(tr)
    const run = (verb: string, input = {}) => void feed.run(verb, input).then(problem.hide, problem.show)
    const phase = h('div', {class: 'focus-phase', role: 'status'})
    const time = h('div', {class: 'focus-time', role: 'timer'})
    const bar = h('div', {})
    const note = h('div', {class: 'small muted'})
    const dots = h('div', {class: 'focus-dots', role: 'img'})
    const today = h('div', {class: 'small muted'})
    const main = button(tr('start'), () => press(), {kind: 'primary'})
    const press = () => run(state.at > 0 ? 'pause' : 'start')
    const reset = button(tr('reset'), () => run('reset'))
    const options = toolbar()
    options.classList.add('focus-options')
    const buttons = toolbar(main, button(tr('skip'), () => run('skip')), reset)
    buttons.classList.add('focus-buttons')
    const build = () => {
      built = true
      const number = (name: Option, title: string) => field(title, textInput(title, String(state[name]), value => run('configure', {[name]: Number(value)}),
        {width: 104, limit: 3, live: false, valid: value => /^\d+$/.test(value) && Number(value) >= 1 && Number(value) <= limits[name], message: tr('range', {high: limits[name]})}))
      options.replaceChildren(number('work', tr('minutes.work')), number('short', tr('minutes.short')), number('long', tr('minutes.long')), number('every', tr('every')),
        field(tr('auto'), toggle(tr('auto'), state.auto, value => run('configure', {auto: value}))))
    }
    const tick = (now: number) => {
      const rest = remaining(state, now)
      time.textContent = clockText(rest)
      bar.style.width = Math.min(100, rest / Math.max(1, state.length) * 100) + '%'
    }
    const feed = alarmFeed(context, {
      texts: tr, fail: problem.show, tick,
      draw(alarms) {
        state = {...blank, ...alarms[0]}
        if (!built) build()
        const fresh = state.left === state.length
        phase.textContent = tr(state.phase)
        phase.classList.toggle('rest', state.phase !== 'work')
        main.textContent = tr(state.at > 0 ? 'pause' : fresh ? 'start' : 'resume')
        note.textContent = state.at > 0 ? tr('until', {time: new Intl.DateTimeFormat(currentLanguage(), {hour: '2-digit', minute: '2-digit'}).format(state.at * 1000)}) : tr(fresh ? 'waiting' : 'paused')
        reset.disabled = fresh && !state.finished && state.phase === 'work' && state.at <= 0
        const done = state.phase === 'long' ? state.every : state.finished % state.every
        dots.setAttribute('aria-label', tr('set', {done, every: state.every}))
        dots.title = tr('set', {done, every: state.every})
        dots.replaceChildren(...Array.from({length: state.every}, (_, index) => h('span', {class: index < done ? 'full' : ''})))
        today.textContent = tr('today', {count: state.day === localText(new Date()).slice(0, 10) ? state.today : 0})
      }
    })
    const keys = (event: KeyboardEvent) => {
      if (event.code !== 'Space' || event.repeat || event.ctrlKey || event.altKey || event.metaKey || (event.target as Element).closest('button, input')) return
      event.preventDefault()
      press()
    }
    addEventListener('keydown', keys)
    root.append(page(problem.element, feed.warning,
      h('div', {class: 'focus'}, phase, time, h('div', {class: 'focus-track'}, bar), note, dots, today, buttons), options, h('p', {class: 'small muted'}, tr('keys'))))
    return () => { feed.stop(); removeEventListener('keydown', keys) }
  }
}

export default tool
