import {alarmFeed, type Alarm} from '../alarms'
import {areaInput, formDialog} from '../forms'
import strings from '../i18n/help.reminders.json'
import {button, currentLanguage, errorLine, field, h, page, segmented, select, style, table, texts, textInput, toolbar, type Tool} from '../kit'
import {localText} from '../time'
import {parseWhen, type Repeat} from '../when'

const tr = texts(strings)
const repeats: Repeat[] = ['none', 'daily', 'weekdays', 'weekly', 'monthly', 'yearly']
const repeatName = (value: string) => tr(value === 'none' || !value ? 'none.repeat' : value)
const css = `
.remind-new { flex: none; display: flex; gap: 8px; }
.remind-new .field { flex: 1; min-width: 0; }
.remind-hint { flex: none; min-height: 16px; }
.remind-undo { flex: none; display: flex; align-items: center; gap: 12px; }
`

const tool: Tool = {
  id: 'help.reminders',
  mount(root, context) {
    style(css)
    const problem = errorLine(tr)
    let alarms: Alarm[] = [], past = false
    const spoken = (date: Date) => {
      const now = new Date()
      return new Intl.DateTimeFormat(currentLanguage(), {
        weekday: 'short', day: 'numeric', month: 'long', year: date.getFullYear() === now.getFullYear() ? undefined : 'numeric', hour: '2-digit', minute: '2-digit'
      }).format(date)
    }
    const moment = (alarm: Alarm) => new Date((alarm.at || alarm.done) * 1000)
    const run = async (verb: string, input = {}) => {
      try {
        await feed.run(verb, input)
        problem.hide()
        return true
      } catch (error) {
        problem.show(error)
        return false
      }
    }

    const phrase = textInput(tr('phrase'), '', () => {}, {limit: 1000, placeholder: tr('phrase.hint')}) as HTMLInputElement
    const hint = h('div', {class: 'small muted remind-hint', role: 'status'}, tr('examples'))
    const preview = (strict: boolean) => {
      const found = parseWhen(phrase.value, new Date())
      const good = !!found?.text
      hint.classList.toggle('danger', strict && !good)
      hint.classList.toggle('muted', !(strict && !good))
      hint.textContent = !phrase.value.trim() ? tr('examples') : !found ? tr(strict ? 'unclear' : 'examples')
        : [spoken(found.date), found.repeat !== 'none' && repeatName(found.repeat).toLowerCase(), found.text || strict && tr('nothing')].filter(Boolean).join(' · ')
      return good ? found : undefined
    }
    const add = async () => {
      const found = preview(true)
      if (!found) { phrase.focus(); return }
      if (!await run('save', {text: found.text, start: localText(found.date), repeat: found.repeat})) return
      phrase.value = ''
      preview(false)
      show(false)
    }
    phrase.addEventListener('input', () => preview(false))
    phrase.addEventListener('keydown', event => { if (event.key === 'Enter') void add() })

    const edit = (alarm?: Alarm) => {
      const draft = alarm ? undefined : parseWhen(phrase.value, new Date())
      const soon = new Date(Date.now() + 3600000)
      soon.setMinutes(0, 0, 0)
      const start = alarm ? alarm.at ? alarm.start : localText(soon) : localText(draft?.date ?? soon)
      let repeat = alarm?.repeat || draft?.repeat || 'none'
      const text = areaInput(tr('text'), alarm?.text ?? draft?.text ?? phrase.value, {rows: 3, limit: 1000})
      const date = h('input', {type: 'date', class: 'field', value: start.slice(0, 10), 'aria-label': tr('date'), required: true})
      const time = h('input', {type: 'time', class: 'field', value: start.slice(11, 16), 'aria-label': tr('time'), required: true})
      void formDialog({
        title: tr('edit.title'), texts: tr, confirm: tr('save'), focus: text,
        body: [field(tr('text'), text), toolbarOf(field(tr('date'), date), field(tr('time'), time)),
          field(tr('repeat'), select(tr('repeat'), repeats.map(id => [id, repeatName(id)]), repeat, value => { repeat = value }, 200))],
        async submit() {
          for (const input of [text, date, time]) if (!input.value.trim()) { input.setAttribute('aria-invalid', 'true'); input.focus(); return false }
          await feed.run('save', {...alarm && {id: alarm.id}, text: text.value.trim(), start: `${date.value}T${time.value.slice(0, 5)}`, repeat})
          if (!alarm) { phrase.value = ''; preview(false) }
          show(false)
          return true
        }
      })
    }
    const toolbarOf = (...children: HTMLElement[]) => { const line = toolbar(...children); line.style.margin = '0'; return line }

    const list = table<Alarm>({
      label: tr('upcoming'), select: 'many', empty: tr('none'),
      columns: [
        {id: 'when', title: tr('when'), text: alarm => spoken(moment(alarm)), width: 'minmax(160px, 220px)', compare: (a, b) => (a.at || a.done) - (b.at || b.done)},
        {id: 'text', title: tr('text'), text: alarm => alarm.text},
        {id: 'repeat', title: tr('repeat'), text: alarm => repeatName(alarm.repeat), width: 'minmax(80px, 132px)', cell: alarm => alarm.repeat === 'none' ? '' : repeatName(alarm.repeat)}
      ],
      onSelect: () => buttons(), onOpen: alarm => edit(alarm)
    })
    const change = button(tr('edit'), () => edit(list.selected()[0]))
    const undo = h('div', {class: 'small remind-undo', role: 'status', hidden: true})
    const remove = async () => {
      const chosen = list.selected()
      if (!chosen.length) return
      for (const alarm of chosen) if (!await run('remove', {id: alarm.id})) return
      const back = chosen.filter(alarm => alarm.at > 0)
      undo.hidden = !back.length
      undo.replaceChildren(h('span', {}, tr('deleted', {text: back.map(alarm => alarm.text).join(', ').slice(0, 80)})), button(tr('undo'), async () => {
        undo.hidden = true
        for (const {text, start, repeat} of back) await run('save', {text, start, repeat})
      }, {small: true}))
    }
    const discard = button(tr('delete'), () => void remove(), {icon: 'ui.trash'})
    const later = button(tr('later'), async () => { for (const alarm of list.selected()) await run('snooze', {id: alarm.id, minutes: 10}); show(false) })
    const buttons = () => {
      const count = list.selected().length
      change.disabled = count !== 1
      discard.disabled = later.disabled = !count
      later.hidden = !past
    }
    list.element.addEventListener('keydown', event => { if (event.key === 'Delete') void remove() })
    const show = (next: boolean) => {
      if (past !== next) (tabs.querySelector(`[data-value=${next ? 'past' : 'upcoming'}]`) as HTMLElement).click()
      else draw()
    }
    const draw = () => {
      list.update(alarms.filter(alarm => (alarm.at > 0) !== past))
      list.element.querySelector('.empty')!.textContent = tr(past ? 'none.past' : 'none')
      buttons()
    }
    const tabs = segmented(tr('when'), [['upcoming', tr('upcoming')], ['past', tr('past')]], 'upcoming', value => {
      past = value === 'past'
      list.choose([])
      list.sort('when', past)
      draw()
    })
    const feed = alarmFeed(context, {texts: tr, fail: problem.show, draw(next) {
      const chosen = new Set(list.selected().map(alarm => alarm.id))
      alarms = next
      draw()
      if (chosen.size) list.choose(list.rows().filter(alarm => chosen.has(alarm.id)))
    }})
    list.sort('when')
    root.append(page(h('div', {class: 'remind-new'}, phrase, button(tr('add'), () => void add(), {kind: 'primary'}), button(tr('new'), () => edit())), hint,
      problem.element, feed.warning, toolbar(tabs), list.element, undo, toolbar(change, later, discard), h('p', {class: 'small muted'}, tr('note'))))
    phrase.focus()
    return feed.stop
  }
}

export default tool
