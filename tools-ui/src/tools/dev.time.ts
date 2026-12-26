import strings from '../i18n/dev.time.json'
import {inUnit, isoText, mailText, milliseconds, readTime, TimeError, weekOf, type Instant, type Unit} from '../dev-time'
import {fields, line, valueRows} from '../dev-view'
import {button, copyButton, errorLine, field, h, icon, page, select, style, texts, type Tool} from '../kit'
import {duration, moment, relative} from '../time-words'
import {knownZone, localZone, zoneChoices} from '../zone'

const tr = texts(strings)
const units: Unit[] = ['auto', 's', 'ms', 'us', 'ns']
const css = '.time-input { flex: 1 1 280px; } .time-input input { width: 100%; }'

const tool: Tool = {
  id: 'dev.time',
  mount(root, context) {
    style(css)
    const {saved} = context
    const options = {zone: typeof saved.zone === 'string' && knownZone(saved.zone) ? saved.zone : localZone(), unit: units.find(unit => unit === saved.unit) ?? 'auto'}
    const problem = errorLine(tr)
    const input = (label: string, placeholder: string) => h('input', {type: 'text', class: 'field mono', 'aria-label': label, placeholder, spellcheck: 'false', autocomplete: 'off', oninput: () => show()})
    const first = input(tr('input'), tr('placeholder')), second = input(tr('second'), tr('second.placeholder'))
    first.value = context.text.trim().slice(0, 200)
    const note = h('div', {class: 'small muted', role: 'status'}), result = valueRows(context, tr('result'), problem.show), difference = h('div', {class: 'tool-line', role: 'status'})
    const mark = (field: HTMLInputElement, bad: boolean) => field.setAttribute('aria-invalid', String(bad))
    const notice = (kind: string, text: string) => h('div', {class: `notice ${kind}`}, icon(kind === 'danger' ? 'ui.error' : 'ui.warning', 14), text)
    const read = (field: HTMLInputElement): Instant | undefined => {
      mark(field, false)
      return field.value.trim() ? readTime(field.value, options.zone, options.unit) : undefined
    }
    const explain = (error: unknown) => error instanceof TimeError ? tr('error.' + error.code) : tr.error(error)
    let base = 0n, words = ''
    const show = () => {
      const now = Date.now()
      let instant: Instant | undefined
      try {
        instant = read(first)
      } catch (error) {
        mark(first, true)
        note.replaceChildren(notice('danger', explain(error)))
        result.element.hidden = difference.hidden = true
        return
      }
      result.element.hidden = difference.hidden = false
      base = instant?.nanos ?? BigInt(now) * 1_000_000n
      const text = !instant ? tr('current') : tr('form.' + instant.form)
      if (instant?.note) note.replaceChildren(notice('warning', tr(instant.note)))
      else if (note.textContent !== text) note.textContent = text
      const time = milliseconds(base), {zone} = options, week = weekOf(base, zone)
      result.show([
        {label: tr('row.s'), value: inUnit(base, 's')}, {label: tr('row.ms'), value: inUnit(base, 'ms')}, {label: tr('row.us'), value: inUnit(base, 'us')},
        {label: tr('row.utc'), value: isoText(base, 'UTC')}, {label: tr('row.zone'), value: isoText(base, zone)}, {label: tr('row.mail'), value: mailText(base, zone)},
        {label: tr('row.text'), value: moment(time, zone), plain: true}, {label: tr('row.relative'), value: relative(time, now), plain: true}, {label: tr('row.week'), value: tr('week', {...week}), plain: true}
      ])
      try {
        const other = read(second)
        if (!other) { words = ''; difference.replaceChildren(); return }
        const distance = other.nanos - base, size = distance < 0n ? -distance : distance
        const amount = duration(Number(size / 1_000_000n)), fraction = Number(size % 1_000_000_000n) / 1e9
        words = !distance ? tr('same') : `${tr(distance > 0n ? 'later' : 'earlier', {text: amount})} (${tr('seconds', {n: String(size / 1_000_000_000n) + (fraction ? String(fraction).slice(1) : '')})})`
        difference.replaceChildren(h('span', {class: 'value'}, words), copy)
      } catch (error) {
        mark(second, true)
        difference.replaceChildren(notice('danger', explain(error)))
      }
    }
    const copy = copyButton(context, () => words, {small: true})
    const change = () => { context.save({...options}); show() }
    const wide = (label: string, control: HTMLElement) => {
      const element = field(label, control)
      element.classList.add('time-input')
      return element
    }
    root.append(page(
      fields(wide(tr('input'), first), button(tr('now'), () => { first.value = String(Math.floor(Date.now() / 1000)); show() })),
      fields(field(tr('zone'), select(tr('zone'), zoneChoices(), options.zone, value => { options.zone = value; change() }, 230)),
        field(tr('unit'), select(tr('unit'), units.map(unit => [unit, tr('unit.' + unit)]), options.unit, value => { options.unit = value as Unit; change() }, 160))),
      problem.element, note, result.element, fields(wide(tr('second'), second)), line(difference)
    ))
    show()
    first.focus()
    const timer = setInterval(() => { if (!first.value.trim()) show() }, 1000)
    return () => clearInterval(timer)
  }
}

export default tool
