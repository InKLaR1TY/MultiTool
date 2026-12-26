import {alarmFeed, remaining, type Alarm} from '../alarms'
import strings from '../i18n/help.timer.json'
import {button, currentLanguage, errorLine, field, h, icon, iconButton, page, style, texts, textInput, toolbar, type Tool} from '../kit'
import {clockText, parseDuration} from '../time'

const tr = texts(strings)
const usual = [60, 180, 300, 600, 900, 1500, 1800, 3600]
const css = `
.timer-new { align-items: flex-start; }
.timer-new .button { margin-top: 20px; }
.timer-page > .button { align-self: flex-start; }
.timer-note { flex: none; }
.timer-presets { display: flex; flex-wrap: wrap; align-items: center; gap: 6px; }
.timer-preset { display: inline-flex; align-items: center; height: 28px; border: var(--line) solid var(--borderControl); border-radius: var(--control-radius); background: var(--field); }
.timer-preset:hover { background: var(--surfaceHover); }
.timer-preset > button { height: 100%; padding: 0 10px; border-radius: inherit; font-variant-numeric: tabular-nums; }
.timer-preset > button + button { padding: 0 6px 0 0; color: var(--textMuted); }
.timer-preset > button + button:hover { color: var(--text); }
.timer-list { flex: 1; min-height: 0; overflow-y: auto; border-top: var(--line) solid var(--border); }
.timer-row { display: grid; grid-template-columns: 124px minmax(0, 1fr) auto; align-items: center; gap: 4px 16px; padding: 10px 4px; border-bottom: var(--line) solid var(--border); }
.timer-time { font-size: 28px; line-height: 1.2; font-variant-numeric: tabular-nums; }
.timer-row.over .timer-time { color: var(--accentText); }
.timer-row.still .timer-time { color: var(--textMuted); }
.timer-name { width: 100%; height: 28px; border-color: transparent; background: none; padding: 0 6px; }
.timer-state { padding: 0 7px; }
.timer-buttons { display: flex; align-items: center; gap: 6px; }
.timer-track { grid-column: 1 / -1; height: 3px; border-radius: 2px; background: var(--border); overflow: hidden; }
.timer-track div { height: 100%; background: var(--accentFill); }
@media (max-width: 640px) { .timer-row { grid-template-columns: 124px minmax(0, 1fr); } .timer-buttons { grid-column: 1 / -1; } }
`

const tool: Tool = {
  id: 'help.timer',
  mount(root, context) {
    style(css)
    const saved = Array.isArray(context.saved.presets) ? (context.saved.presets as unknown[]).filter((item): item is number => Number.isInteger(item) && parseDuration(clockText(item as number)) === item) : usual
    let presets = saved.slice(0, 24)
    const problem = errorLine(tr)
    const run = (verb: string, input = {}) => void feed.run(verb, input).then(problem.hide, problem.show)
    const time = (seconds: number) => new Intl.DateTimeFormat(currentLanguage(), {hour: '2-digit', minute: '2-digit', second: '2-digit'}).format(seconds * 1000)

    const length = textInput(tr('length'), typeof context.saved.length === 'string' ? context.saved.length : '5', () => {}, {width: 132, limit: 40, placeholder: tr('length.hint')}) as HTMLInputElement
    const name = textInput(tr('name'), '', () => {}, {width: 200, limit: 100, placeholder: tr('name.hint')}) as HTMLInputElement
    const wrong = h('div', {class: 'notice danger', role: 'alert', hidden: true}, icon('ui.error', 14), tr('length.error'))
    const seconds = () => {
      const value = parseDuration(length.value)
      wrong.hidden = value !== undefined
      length.setAttribute('aria-invalid', String(value === undefined))
      if (value === undefined) length.focus()
      return value
    }
    const remember = () => context.save({presets, length: length.value})
    const add = (value: number | undefined) => {
      if (value === undefined) return
      run('add', {seconds: value, text: name.value.trim()})
      name.value = ''
      remember()
    }
    for (const input of [length, name]) input.addEventListener('keydown', event => { if (event.key === 'Enter') add(seconds()) })
    length.addEventListener('input', () => { wrong.hidden = true; length.setAttribute('aria-invalid', 'false') })

    const presetBox = h('div', {class: 'timer-presets', role: 'group', 'aria-label': tr('presets')})
    const drawPresets = () => presetBox.replaceChildren(
      ...presets.map(value => h('span', {class: 'timer-preset'},
        h('button', {type: 'button', onclick: () => add(value)}, clockText(value)),
        h('button', {type: 'button', 'aria-label': tr('preset.remove', {name: clockText(value)}), title: tr('preset.remove', {name: clockText(value)}), onclick: () => keep(presets.filter(item => item !== value))}, icon('ui.close', 12)))),
      button(tr('preset.add'), () => { const value = seconds(); if (value) keep([...new Set([...presets, value])].sort((a, b) => a - b).slice(0, 24)) }, {kind: 'ghost', small: true, icon: 'ui.plus'}),
      ...presets.join() === usual.join() ? [] : [button(tr('preset.reset'), () => keep(usual), {kind: 'ghost', small: true})])
    const keep = (next: number[]) => { presets = next; remember(); drawPresets() }
    drawPresets()

    const rows = new Map<string, {element: HTMLElement, update(alarm: Alarm): void, tick(now: number): void}>()
    const makeRow = (first: Alarm) => {
      let alarm = first
      const title = () => alarm.text || tr('untitled', {time: clockText(alarm.length)})
      const left = h('div', {class: 'timer-time', role: 'timer'})
      const label = h('input', {type: 'text', class: 'field timer-name', maxlength: 100, spellcheck: 'false', autocomplete: 'off'})
      label.addEventListener('change', () => run('rename', {id: alarm.id, text: label.value.trim()}))
      label.addEventListener('keydown', event => { if (event.key === 'Enter') label.blur() })
      const state = h('div', {class: 'small muted timer-state'})
      const bar = h('div', {})
      const main = button('', () => run(over() ? 'restart' : alarm.at > 0 ? 'pause' : 'resume', {id: alarm.id}), {small: true})
      const more = button(tr('more'), () => run('extend', {id: alarm.id, seconds: 60}), {small: true})
      const again = iconButton('ui.reset', tr('restart'), () => run('restart', {id: alarm.id}))
      const element = h('div', {class: 'timer-row', role: 'listitem'}, left, h('div', {}, label, state),
        h('div', {class: 'timer-buttons'}, main, more, again, iconButton('ui.trash', tr('remove'), () => run('remove', {id: alarm.id}))), h('div', {class: 'timer-track'}, bar))
      const over = () => remaining(alarm, Date.now()) <= 0
      let shown = ''
      const tick = (now: number) => {
        const rest = remaining(alarm, now), ended = rest <= 0
        left.textContent = clockText(rest)
        bar.style.width = Math.min(100, rest / Math.max(1, alarm.length) * 100) + '%'
        const next = ended ? 'over' : alarm.at > 0 ? 'going' : 'still'
        if (next === shown) return
        shown = next
        element.classList.toggle('over', ended)
        element.classList.toggle('still', next === 'still')
        main.textContent = tr(ended ? 'restart' : alarm.at > 0 ? 'pause' : 'resume')
        again.hidden = ended
        state.textContent = ended ? tr('done', {time: time(alarm.done || alarm.at)}) : alarm.at > 0 ? tr('until', {time: time(alarm.at)}) : tr('paused')
      }
      const update = (next: Alarm) => {
        alarm = next
        shown = ''
        label.placeholder = tr('untitled', {time: clockText(alarm.length)})
        label.setAttribute('aria-label', tr('rename', {name: title()}))
        if (document.activeElement !== label) label.value = alarm.text
        tick(Date.now())
      }
      update(first)
      return {element, update, tick}
    }
    const list = h('div', {class: 'timer-list', role: 'list', 'aria-label': tr('list')})
    const empty = h('div', {class: 'empty'}, tr('none'))
    const clear = button(tr('clear'), () => void (async () => {
      for (const alarm of current.filter(item => remaining(item, Date.now()) <= 0)) await feed.run('remove', {id: alarm.id})
    })().catch(problem.show), {small: true, kind: 'ghost'})
    let current: Alarm[] = []
    const feed = alarmFeed(context, {
      texts: tr, fail: problem.show,
      draw(alarms) {
        current = alarms
        const known = new Set(alarms.map(alarm => alarm.id))
        for (const [id, row] of rows) if (!known.has(id)) { row.element.remove(); rows.delete(id) }
        for (const alarm of alarms) {
          const row = rows.get(alarm.id)
          if (row) row.update(alarm)
          else {
            const made = makeRow(alarm)
            rows.set(alarm.id, made)
            list.prepend(made.element)
          }
        }
        empty.hidden = alarms.length > 0
      },
      tick(now) {
        for (const row of rows.values()) row.tick(now)
        clear.hidden = !current.some(alarm => remaining(alarm, now) <= 0)
      }
    })
    list.append(empty)
    const create = toolbar(field(tr('length'), length), field(tr('name'), name), button(tr('start'), () => add(seconds()), {kind: 'primary'}))
    create.classList.add('timer-new')
    const view = page(create, wrong, presetBox, problem.element, feed.warning, list, clear, h('p', {class: 'small muted timer-note'}, tr('note')))
    view.classList.add('timer-page')
    root.append(view)
    length.select()
    return feed.stop
  }
}

export default tool
