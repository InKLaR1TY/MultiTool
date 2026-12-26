import strings from '../i18n/help.stopwatch.json'
import {button, copyButton, h, page, style, table, texts, toolbar, type Tool} from '../kit'
import {clock, elapsed, lapRows, restore, toggled, withLap, type Lap, type Watch} from '../stopwatch'

const tr = texts(strings)
const css = `
.watch-time { flex: none; padding: 12px 0; text-align: center; font-size: 56px; line-height: 1.2; font-variant-numeric: tabular-nums; }
.watch-buttons { justify-content: center; }
.watch-hint { flex: none; text-align: center; }
`

const tool: Tool = {
  id: 'help.stopwatch',
  mount(root, context) {
    const now = () => Date.now()
    let watch = restore(context.saved, now())
    let frame = 0
    style(css)
    const time = h('div', {class: 'watch-time', role: 'timer', 'aria-label': tr('elapsed')})
    const laps = table<Lap>({
      label: tr('laps'), empty: tr('none'),
      columns: [
        {id: 'index', title: tr('number'), text: row => String(row.index), width: '64px', align: 'right', compare: (a, b) => a.index - b.index},
        {id: 'time', title: tr('time'), text: row => clock(row.time), align: 'right', compare: (a, b) => a.time - b.time},
        {id: 'total', title: tr('total'), text: row => clock(row.total), align: 'right', compare: (a, b) => a.total - b.total}
      ]
    })
    const main = button(tr('start'), () => apply(toggled(watch, now())), {kind: 'primary'})
    const lap = button(tr('lap'), () => apply(withLap(watch, now())))
    const reset = button(tr('reset'), () => apply({before: 0, since: null, laps: []}))
    const copy = copyButton(context, () => lapRows(watch).reverse().map(row => `${row.index}\t${clock(row.time)}\t${clock(row.total)}`).join('\r\n'), {label: tr('copy')})
    const tick = () => {
      time.textContent = clock(elapsed(watch, now()))
      frame = watch.since === null ? 0 : requestAnimationFrame(tick)
    }
    const show = () => {
      const running = watch.since !== null
      main.textContent = tr(running ? 'pause' : watch.before ? 'resume' : 'start')
      lap.disabled = !running
      reset.disabled = !running && !watch.before
      copy.disabled = !watch.laps.length
      laps.update(lapRows(watch))
      cancelAnimationFrame(frame)
      tick()
    }
    const apply = (next: Watch) => {
      watch = next
      context.save({...watch})
      show()
    }
    const keys = (event: KeyboardEvent) => {
      if (event.repeat || event.ctrlKey || event.altKey || event.metaKey || (event.target as Element).closest('button, input, textarea')) return
      if (event.code === 'Space') apply(toggled(watch, now()))
      else if (event.code === 'KeyL') apply(withLap(watch, now()))
      else return
      event.preventDefault()
    }
    addEventListener('keydown', keys)
    const buttons = toolbar(main, lap, reset, copy)
    buttons.classList.add('watch-buttons')
    root.append(page(time, buttons, laps.element, h('p', {class: 'small muted watch-hint'}, tr('keys'))))
    show()
    return () => {
      cancelAnimationFrame(frame)
      removeEventListener('keydown', keys)
    }
  }
}

export default tool
