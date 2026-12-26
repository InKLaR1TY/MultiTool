import {button, h, icon, type Data, type Texts, type ToolContext} from './kit'

export interface Alarm {
  id: string, at: number, kind: string, text: string
  length: number, left: number, done: number
  start: string, repeat: string
  phase: 'work' | 'short' | 'long', finished: number, today: number, day: string
  work: number, short: number, long: number, every: number, auto: boolean
}
interface Answer {alarms: Partial<Alarm>[], connected: boolean, damaged: string}

export const remaining = (alarm: Pick<Alarm, 'at' | 'left'>, now: number) => alarm.at > 0 ? Math.max(0, alarm.at - now / 1000) : alarm.left ?? 0

export function alarmFeed(context: ToolContext, options: {texts: Texts, draw(alarms: Alarm[]): void, tick?(now: number): void, fail(error: unknown): void}) {
  const line = h('span', {style: 'flex: 1'})
  const dismiss = button(options.texts('damaged.hide'), () => void run('dismiss').catch(options.fail), {small: true})
  const warning = h('div', {class: 'notice warning', role: 'status', hidden: true}, icon('ui.warning', 14), line, dismiss)
  let alarms: Alarm[] = [], asked = 0, order = 0, closed = false
  const accept = (answer: Answer) => {
    alarms = answer.alarms as Alarm[]
    if (answer.damaged) line.textContent = options.texts('damaged', {file: answer.damaged})
    else line.textContent = options.texts('offline')
    dismiss.hidden = !answer.damaged
    warning.hidden = answer.connected && !answer.damaged
    options.draw(alarms)
    options.tick?.(Date.now())
  }
  const run = async (verb: string, input: Data = {}) => {
    const mine = ++order
    asked = Date.now()
    const answer = await context.call<Answer>(verb, input)
    if (mine === order && !closed) accept(answer)
  }
  const refresh = () => void run('list').catch(options.fail)
  const timer = setInterval(() => {
    const now = Date.now()
    options.tick?.(now)
    const due = alarms.some(alarm => alarm.at > 0 && alarm.at * 1000 + 1500 < now)
    if (now - asked > (due ? 3000 : 20000)) refresh()
  }, 250)
  addEventListener('focus', refresh)
  refresh()
  return {
    warning, run, refresh,
    stop: () => {
      closed = true
      clearInterval(timer)
      removeEventListener('focus', refresh)
    }
  }
}

