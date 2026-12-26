import {currentLanguage} from '../../../studio-ui/src/i18n'
import {cronWords} from '../cron-words'
import {CronError, nextRuns, readCron, type Run} from '../dev-cron'
import {fields, redraw} from '../dev-view'
import strings from '../i18n/dev.cron.json'
import {button, copyButton, errorLine, field, h, icon, number, page, select, slider, style, table, texts, type Tool} from '../kit'
import {duration, moment} from '../time-words'
import {knownZone, localZone, zoneChoices} from '../zone'

const tr = texts(strings)
const kinds = ['own', 'minutes', 'hourly', 'daily', 'weekly', 'monthly'] as const
type Kind = typeof kinds[number]
const steps = ['1', '2', '3', '5', '10', '15', '20', '30']
const css = `
.cron-input { flex: 1 1 260px; }
.cron-input input { width: 100%; font-size: var(--type-14); }
.cron-words { flex: none; font-size: var(--type-20); line-height: 1.4; user-select: text; overflow-wrap: anywhere; }
.cron-days { display: flex; flex-wrap: wrap; gap: 4px; }
.cron-days .button { padding: 0 9px; }
.cron-days .button[aria-pressed=true] { background: var(--surfaceSelected); border-color: var(--accentText); }
.tool-page > .cron-runs { min-height: 180px; }
input[type=time] { color-scheme: inherit; }
`

const tool: Tool = {
  id: 'dev.cron',
  mount(root, context) {
    style(css)
    const {saved} = context
    let zone = typeof saved.zone === 'string' && knownZone(saved.zone) ? saved.zone : localZone()
    let kind: Kind = 'own'
    const build = {every: '15', minute: 0, time: '09:00', days: [1, 2, 3, 4, 5], date: 1}
    const problem = errorLine(tr)
    const input = h('input', {type: 'text', class: 'field mono', 'aria-label': tr('expression'), placeholder: tr('placeholder'), spellcheck: 'false', autocomplete: 'off', maxlength: 400, oninput: () => { kind = 'own'; draw(); change() }})
    input.value = context.text.trim().slice(0, 400) || (typeof saved.text === 'string' ? saved.text : '0 9 * * 1-5')
    const words = h('div', {class: 'cron-words', role: 'status'}), notes = h('div', {class: 'stack'})
    const list = table<Run & {index: number}>({
      label: tr('runs'), select: 'many',
      columns: [
        {id: 'index', title: tr('number'), text: row => String(row.index), width: '40px', align: 'right', compare: (a, b) => a.index - b.index},
        {id: 'when', title: tr('when'), text: row => moment(row.time, zone), width: 'minmax(0, 2fr)', compare: (a, b) => a.time - b.time},
        {id: 'left', title: tr('left'), text: row => duration(row.time - Date.now(), 2), compare: (a, b) => a.time - b.time},
        {id: 'note', title: tr('note'), text: row => row.note ? tr('repeat') : '', width: 'minmax(0, .6fr)'}
      ]
    })
    list.element.classList.add('cron-runs')
    const controls = fields()
    const note = (kind: string, text: string) => h('div', {class: `notice ${kind}`}, icon(kind === 'danger' ? 'ui.error' : kind === 'warning' ? 'ui.warning' : 'ui.info', 14), h('span', {}, text))
    const show = () => {
      notes.replaceChildren()
      input.setAttribute('aria-invalid', 'false')
      try {
        const cron = readCron(input.value), {day, weekday} = cron.fields
        words.textContent = cronWords(cron, currentLanguage())
        const {runs, skipped, ended} = nextRuns(cron, Date.now(), zone)
        list.update(runs.map((run, index) => ({...run, index: index + 1})))
        list.element.hidden = !runs.length
        if (cron.reboot) notes.append(note('muted', tr('reboot')))
        else if (ended) notes.append(note('warning', tr(runs.length ? 'last' : 'never')))
        if (cron.seconds) notes.append(note('muted', tr('seconds')))
        if (!day.star && !weekday.star) notes.append(note('muted', tr('either')))
        else if (runs.length && day.values.length === 1 && day.values[0] > 28 && cron.fields.month.any) notes.append(note('muted', tr('short', {n: day.values[0]})))
        if (skipped.length) notes.append(note('warning', tr('skipped', {times: skipped.slice(0, 3).map(wall => new Date(wall).toISOString().slice(0, 16).replace('T', ' ')).join(', ')})))
      } catch (error) {
        words.textContent = ''
        list.update([])
        list.element.hidden = true
        if (!(error instanceof CronError)) return problem.show(error)
        const blank = error.code === 'blank'
        input.setAttribute('aria-invalid', String(!blank))
        notes.append(note(blank ? 'muted' : 'danger', tr('error.' + error.code, {found: error.found, field: error.field && tr('field.' + error.field)})))
      }
    }
    const change = () => { context.save({zone, text: input.value}); show() }
    const compose = () => {
      const [hour, minute] = build.time.split(':').map(Number)
      if (kind === 'own') return
      input.value = kind === 'minutes' ? build.every === '1' ? '* * * * *' : `*/${build.every} * * * *` : kind === 'hourly' ? `${build.minute} * * * *`
        : kind === 'daily' ? `${minute} ${hour} * * *` : kind === 'weekly' ? `${minute} ${hour} * * ${dayList()}` : `${minute} ${hour} ${build.date} * *`
      change()
    }
    const dayList = () => {
      const days = build.days.map(day => day || 7).sort((a, b) => a - b)
      return days.length > 2 && days.at(-1)! - days[0] === days.length - 1 ? `${days[0]}-${days.at(-1)}` : days.map(day => day % 7).join(',')
    }
    const time = () => {
      const control = h('input', {type: 'time', class: 'field', 'aria-label': tr('time'), value: build.time, oninput: () => { if (control.value) { build.time = control.value.slice(0, 5); compose() } }})
      return field(tr('time'), control)
    }
    const days = () => field(tr('days'), h('div', {class: 'cron-days', role: 'group', 'aria-label': tr('days')}, ...[1, 2, 3, 4, 5, 6, 0].map(day => {
      const control = button(tr('day.' + day), () => {
        const next = build.days.includes(day) ? build.days.filter(item => item !== day) : [...build.days, day]
        if (!next.length) return
        build.days = next
        control.setAttribute('aria-pressed', String(next.includes(day)))
        compose()
      })
      control.setAttribute('aria-pressed', String(build.days.includes(day)))
      return control
    })))
    const draw = () => redraw(controls,
      field(tr('builder'), select(tr('builder'), kinds.map(id => [id, tr('build.' + id)]), kind, value => { kind = value as Kind; draw(); compose() }, 210)),
      kind === 'minutes' && field(tr('every'), select(tr('every'), steps.map(id => [id, number(Number(id))]), build.every, value => { build.every = value; compose() }, 90)),
      kind === 'hourly' && field(tr('minute'), slider(tr('minute'), build.minute, 0, 59, '', value => { build.minute = value; compose() })),
      (kind === 'daily' || kind === 'weekly' || kind === 'monthly') && time(), kind === 'weekly' && days(),
      kind === 'monthly' && field(tr('date'), slider(tr('date'), build.date, 1, 31, '', value => { build.date = value; compose() })),
      field(tr('zone'), select(tr('zone'), zoneChoices(), zone, value => { zone = value; change() }, 210)))
    draw()
    const expression = field(tr('expression'), input)
    expression.classList.add('cron-input')
    root.append(page(fields(expression, copyButton(context, () => input.value.trim())), controls, problem.element, words, notes, list.element))
    show()
    input.focus()
    const timer = setInterval(() => { if (!document.hidden) show() }, 30000)
    return () => clearInterval(timer)
  }
}

export default tool
