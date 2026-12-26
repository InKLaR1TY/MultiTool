import {dayOfYear, fromSerial, nextBirthday, offset, offsetText, read, serial, shift, span, week, weekday, workingDays, write, zoneMoment, zoneTime, type Day, type Local, type Span} from '../calendar'
import strings from '../i18n/help.dates.json'
import {button, copyButton, currentLanguage, errorLine, field, h, iconButton, number, page, segmented, select, style, texts, toggle, toolbar, type Data, type Tool} from '../kit'
import {validZone, zoneChoices, zoneName} from '../timezones'

type Tab = 'between' | 'shift' | 'about' | 'world'

const tr = texts(strings)
const parts = ['years', 'months', 'weeks', 'days', 'working'] as const
const css = `
.dates-body { flex: 1; min-height: 0; overflow-y: auto; display: flex; flex-direction: column; gap: 12px; padding: 2px; }
.dates-body > * { flex: none; }
.dates-body .toolbar { margin: 0; align-items: flex-end; }
.dates-body input[type=date], .dates-body input[type=datetime-local] { height: 32px; width: auto; }
.dates-number { width: 84px; height: 32px; }
.dates-main { font-size: 24px; line-height: 1.35; user-select: text; overflow-wrap: anywhere; }
.dates-facts { display: grid; grid-template-columns: max-content minmax(0, 1fr); gap: 8px 24px; margin: 0; }
.dates-facts dt { color: var(--textMuted); }
.dates-facts dd { margin: 0; user-select: text; }
.dates-check { display: flex; align-items: center; gap: 8px; min-height: 32px; }
.zone { display: flex; flex-direction: column; gap: 6px; padding: 8px 0; border-top: var(--line) solid var(--border); }
.zone-head { display: flex; align-items: baseline; gap: 10px; }
.zone-head > :nth-child(2) { flex: 1; }
.zone-head b { font-size: 18px; font-weight: 600; font-variant-numeric: tabular-nums; }
.zone-head .icon-button { align-self: center; }
.zone-hours { display: grid; grid-template-columns: repeat(24, minmax(0, 1fr)); gap: 1px; }
.zone-hour { height: 24px; padding: 0; text-align: center; font-size: 11px; font-variant-numeric: tabular-nums; color: var(--textMuted); background: var(--surface); }
.zone-hour:hover { background: var(--surfaceHover); }
.zone-hour.work { background: var(--surfaceSelected); color: var(--text); }
.zone-hour[aria-pressed=true] { box-shadow: inset 0 0 0 2px var(--accentText); }
`

const tool: Tool = {
  id: 'help.dates',
  mount(root, context) {
    style(css)
    const saved = context.saved, language = currentLanguage()
    const state: Record<string, unknown> = {...saved}
    const remember = () => context.save(state as Data)
    const now = () => { const date = new Date(); return {year: date.getFullYear(), month: date.getMonth() + 1, day: date.getDate()} }
    const long = (day: Day, more: Intl.DateTimeFormatOptions = {weekday: 'long'}) => {
      const text = new Intl.DateTimeFormat(language, {day: 'numeric', month: 'long', year: 'numeric', timeZone: 'UTC', ...more}).format(serial(day) * 86400000)
      return language === 'ru' ? text.replace(/ г\.$/, ' года') : text
    }
    const list = (texts: string[]) => new Intl.ListFormat(language).format(texts)
    const spoken = ({years, months, days}: Span) => {
      const texts = [years && tr.plural('year', years), months && tr.plural('month', months), days && tr.plural('day', days)].filter((text): text is string => !!text)
      return texts.length ? list(texts) : tr.plural('day', 0)
    }
    const problem = errorLine(tr)
    const complain = (key: string) => { problem.element.hidden = false; problem.element.querySelector('span')!.textContent = tr(key) }
    const body = h('div', {class: 'dates-body'})
    const dateInput = (label: string, value: string, change: () => void) => {
      const input = h('input', {type: 'date', class: 'field', 'aria-label': label, value, min: '0001-01-01', max: '9999-12-31'})
      input.addEventListener('input', change)
      return input
    }
    const facts = (rows: [string, string][]) => h('dl', {class: 'dates-facts'}, ...rows.flatMap(([name, value]) => [h('dt', {}, name), h('dd', {}, value)]))
    let main = '', timer: ReturnType<typeof setInterval> | undefined
    const mainLine = (text: string) => { main = text; return h('div', {class: 'dates-main', role: 'status'}, text) }

    const between = () => {
      const output = h('div', {class: 'dates-body'})
      const draw = () => {
        problem.hide()
        const a = read(from.value), b = read(to.value)
        if (!a || !b) { output.replaceChildren(); main = ''; complain('bad'); return }
        const back = serial(b) < serial(a)
        const [start, last] = back ? [b, a] : [a, b]
        const end = state.inclusive ? fromSerial(serial(last) + 1) : last
        const days = serial(end) - serial(start), working = workingDays(start, end)
        output.replaceChildren(mainLine(tr.plural('day', days)), ...(back ? [h('p', {class: 'small muted'}, tr('back'))] : []), facts([
          [tr('calendar'), spoken(span(start, end))],
          [tr('weeks'), list([tr.plural('week', Math.floor(days / 7)), ...(days % 7 ? [tr.plural('day', days % 7)] : [])])],
          [tr('working'), number(working)], [tr('weekend'), number(days - working)]
        ]), h('p', {class: 'small muted'}, tr('working.note')))
      }
      const from = dateInput(tr('from'), write(now()), draw), to = dateInput(tr('to'), write(now()), draw)
      const inclusive = toggle(tr('inclusive'), !!state.inclusive, value => { state.inclusive = value; remember(); draw() })
      body.replaceChildren(toolbar(field(tr('from'), from),
        h('button', {type: 'button', class: 'button secondary', 'aria-label': tr('swap'), title: tr('swap'), onclick: () => { [from.value, to.value] = [to.value, from.value]; draw() }}, '⇄'),
        field(tr('to'), to), h('div', {class: 'dates-check'}, inclusive, h('span', {}, tr('inclusive'))), copyButton(context, () => main, {label: tr('copy')})), output)
      draw()
      from.focus()
    }

    const moving = () => {
      const output = h('div', {class: 'dates-body'})
      let sign = 1
      const inputs = parts.map(part => {
        const input = h('input', {type: 'text', inputmode: 'numeric', class: 'field dates-number', 'aria-label': tr('unit.' + part), value: part === 'days' ? '30' : '', placeholder: '0', maxlength: 7})
        input.addEventListener('input', () => { input.value = input.value.replace(/\D/g, ''); draw() })
        return input
      })
      const draw = () => {
        problem.hide()
        const from = read(start.value)
        const result = from && shift(from, Object.fromEntries(parts.map((part, index) => [part, sign * Math.min(4000000, Number(inputs[index].value || 0))])))
        if (!from || !result) { output.replaceChildren(); main = ''; complain(from ? 'range' : 'bad'); return }
        output.replaceChildren(mainLine(long(result)), h('p', {class: 'small muted'}, tr('working.note')))
      }
      const start = dateInput(tr('date'), write(now()), draw)
      body.replaceChildren(toolbar(field(tr('date'), start), segmented(tr('sign'), [['add', tr('add')], ['subtract', tr('subtract')]], 'add', value => { sign = value === 'add' ? 1 : -1; draw() })),
        toolbar(...parts.map((part, index) => field(tr('unit.' + part), inputs[index]))), output, toolbar(copyButton(context, () => main, {label: tr('copy')})))
      draw()
      start.focus()
    }

    const about = () => {
      const output = h('div', {class: 'dates-body'})
      const draw = () => {
        problem.hide()
        const day = read(input.value)
        if (!day) { output.replaceChildren(); main = ''; complain('bad'); return }
        const today = now(), away = serial(day) - serial(today), {week: number, year} = week(day)
        const rows: [string, string][] = [
          [tr('week'), tr('week.value', {week: number, year})],
          [tr('year.day'), tr('year.value', {day: dayOfYear(day), total: dayOfYear({year: day.year, month: 12, day: 31})})],
          [tr('relative'), !away ? tr('same') : tr(away < 0 ? 'ago' : 'ahead', {text: tr.plural('day', Math.abs(away))})]
        ]
        if (away < 0) {
          const birthday = nextBirthday(day, today), left = serial(birthday) - serial(today)
          rows.push([tr('age'), spoken(span(day, today))], [tr('birthday'), `${long(birthday)}, ${left ? tr('ahead', {text: tr.plural('day', left)}) : tr('same')}`])
        }
        output.replaceChildren(mainLine(long(day)), facts(rows), h('p', {class: 'small muted'}, tr('week.iso')))
      }
      const input = dateInput(tr('date'), write(now()), draw)
      body.replaceChildren(toolbar(field(tr('date'), input), button(tr('today'), () => { input.value = write(now()); draw() }), copyButton(context, () => main, {label: tr('copy')})), output)
      draw()
      input.focus()
    }

    const world = () => {
      const own = Intl.DateTimeFormat().resolvedOptions().timeZone
      let zones = (Array.isArray(state.zones) ? state.zones as unknown[] : [own === 'Europe/Moscow' ? 'Asia/Yekaterinburg' : 'Europe/Moscow', 'Europe/London', 'America/New_York']).filter(validZone).filter(zone => zone !== own).slice(0, 12)
      let fixed: number | undefined, choice = 'Europe/Berlin'
      const output = h('div', {})
      const two = (value: number) => String(value).padStart(2, '0')
      const clock = (local: Local) => `${two(local.hour)}:${two(local.minute)}`
      const works = (local: Local) => local.hour >= 9 && local.hour < 18
      const input = h('input', {type: 'datetime-local', class: 'field', 'aria-label': tr('when')})
      input.addEventListener('input', () => {
        const date = read(input.value.slice(0, 10)), [hour, minute] = input.value.slice(11).split(':').map(Number)
        if (!date || Number.isNaN(minute)) return
        fixed = zoneMoment({...date, hour, minute}, own)
        draw()
      })
      let drawn = ''
      const draw = () => {
        const moment = fixed ?? Date.now(), here = zoneTime(moment, own)
        const text = `${write(here)}T${clock(here)}`
        if (document.activeElement !== input && input.value !== text) input.value = text
        const key = text + zones.join() + String(fixed)
        if (key === drawn) return
        drawn = key
        const kept = output.contains(document.activeElement) ? (document.activeElement as HTMLElement).dataset.place : undefined
        const hours = Array.from({length: 24}, (_, hour) => zoneMoment({...here, hour, minute: 0}, own))
        const everyone = [own, ...zones]
        const good = hours.flatMap((time, hour) => everyone.every(zone => works(zoneTime(time, zone)) && works(zoneTime(time + 59 * 60000, zone))) ? [hour] : [])
        const ranges: string[] = []
        for (let i = 0; i < good.length; ++i) {
          const first = good[i]
          while (good[i + 1] === good[i] + 1) ++i
          ranges.push(`${two(first)}:00–${two(good[i] + 1)}:00`)
        }
        const row = (zone: string, index: number) => {
          const local = zoneTime(moment, zone), name = zoneName(zone, language)
          return h('div', {class: 'zone', role: 'group', 'aria-label': name}, h('div', {class: 'zone-head'}, h('b', {}, clock(local)),
            h('span', {}, index ? name : tr('zone.own', {name})), h('span', {class: 'small muted'}, `${long(local, {weekday: 'short', month: 'short', year: undefined})}, ${offsetText(offset(moment, zone))}`),
            index ? iconButton('ui.close', tr('zone.remove', {name}), () => { zones = zones.filter(item => item !== zone); state.zones = zones; remember(); draw() }, 14) : ''),
          h('div', {class: 'zone-hours', role: 'group', 'aria-label': tr('hours')}, ...hours.map((time, hour) => {
            const there = zoneTime(time, zone)
            return h('button', {type: 'button', class: 'zone-hour' + (works(there) ? ' work' : ''), 'data-place': `${zone}-${hour}`, tabindex: index || hour !== here.hour ? -1 : 0, 'aria-label': `${long(there, {weekday: undefined, year: undefined})} ${clock(there)}`, 'aria-pressed': String(hour === here.hour),
              onclick: () => { fixed = time; draw() }}, there.minute ? clock(there).replace(':', '\u200b:') : String(there.hour))
          })))
        }
        output.replaceChildren(h('dl', {class: 'dates-facts', style: 'margin-bottom: 12px'}, h('dt', {}, tr('meeting')),
          h('dd', {}, zones.length ? ranges.join(', ') || tr('meeting.none') : tr('meeting.one'))), ...everyone.map(row), h('p', {class: 'small muted'}, tr('legend')))
        if (kept) output.querySelector<HTMLElement>(`[data-place="${kept}"]`)?.focus()
      }
      output.addEventListener('keydown', event => {
        const step = {ArrowLeft: -1, ArrowRight: 1}[event.key], cells = [...output.querySelectorAll<HTMLElement>('.zone:first-of-type .zone-hour')]
        const at = cells.indexOf(document.activeElement as HTMLElement)
        if (!step || at < 0) return
        event.preventDefault()
        const next = cells[at + step]
        if (next) { next.focus(); next.click() }
      })
      body.replaceChildren(toolbar(field(tr('when'), input), button(tr('now'), () => { fixed = undefined; draw() }),
        field(tr('zone'), select(tr('zone'), zoneChoices(language), choice, value => { choice = value }, 200)),
        button(tr('zone.add'), () => { if (choice !== own && !zones.includes(choice) && zones.length < 12) { zones = [...zones, choice]; state.zones = zones; remember(); draw() } }, {icon: 'ui.plus'})), output)
      draw()
      timer = setInterval(() => { if (!fixed) draw() }, 1000)
    }

    const views: Record<Tab, () => void> = {between, shift: moving, about, world}
    const open = (tab: Tab) => {
      clearInterval(timer)
      problem.hide()
      state.tab = tab
      remember()
      views[tab]()
    }
    const first: Tab = typeof saved.tab === 'string' && saved.tab in views ? saved.tab as Tab : 'between'
    const tabs = segmented(tr('tabs'), (['between', 'shift', 'about', 'world'] as Tab[]).map(id => [id, tr(id)]), first, open)
    root.append(page(h('div', {}, tabs), problem.element, body))
    open(first)
    return () => clearInterval(timer)
  }
}

export default tool
