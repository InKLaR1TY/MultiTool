import {areaInput} from '../forms'
import strings from '../i18n/help.random.json'
import {button, copyButton, currentLanguage, errorLine, field, h, page, segmented, select, style, texts, toggle, toolbar, type Child, type Data, type Tool} from '../kit'
import {randomizer} from '../random'

type Tab = 'numbers' | 'dice' | 'coin' | 'list'
interface Result {text: string, note?: string, groups?: [string, string[]][]}

const tr = texts(strings)
const css = `
.random-body { flex: none; display: flex; flex-direction: column; gap: 12px; }
.random-body .toolbar { margin: 0; align-items: flex-end; }
.random-number { width: 110px; height: 32px; }
.random-check { display: flex; align-items: center; gap: 8px; min-height: 32px; }
.random-result { flex: 1; min-height: 90px; overflow-y: auto; padding: 12px; border: var(--line) solid var(--border); border-radius: var(--control-radius); user-select: text; overflow-wrap: anywhere; white-space: pre-wrap; font-size: 24px; line-height: 1.4; font-variant-numeric: tabular-nums; }
.random-result.long { font-size: var(--type-14); }
.random-result .empty { font-size: var(--type-14); white-space: normal; }
.random-teams { display: grid; grid-template-columns: repeat(auto-fill, minmax(150px, 1fr)); gap: 16px; font-size: var(--type-14); }
.random-teams h3 { margin: 0 0 4px; }
.random-page p { flex: none; margin: 0; }
`

class Refusal extends Error { constructor(readonly key: string, readonly values: Record<string, string | number> = {}) { super(key) } }

const tool: Tool = {
  id: 'help.random',
  mount(root, context) {
    style(css)
    const random = randomizer(), saved = context.saved
    const given = context.text.trim()
    const text = (name: string, other: string) => typeof saved[name] === 'string' ? saved[name] as string : other
    const state: Record<string, string | boolean> = {
      tab: given ? 'list' : ['numbers', 'dice', 'coin', 'list'].includes(text('tab', '')) ? text('tab', '') : 'numbers',
      from: text('from', '1'), to: text('to', '100'), count: text('count', '1'), unique: saved.unique !== false, sort: saved.sort === true, sides: text('sides', '6'), dice: text('dice', '2'), coins: text('coins', '1'),
      mode: ['pick', 'shuffle', 'teams'].includes(text('mode', '')) ? text('mode', '') : 'pick', picks: text('picks', '1'), teams: text('teams', '2'), items: given ? given.slice(0, 100000) : text('items', '')
    }
    const remember = () => context.save(state as Data)
    const problem = errorLine(tr)
    const output = h('div', {class: 'random-result', role: 'status'})
    const note = h('p', {class: 'small muted'})
    const body = h('div', {class: 'random-body'})
    let result: Result | undefined
    const show = (next: Result | undefined) => {
      result = next
      const content: Child[] = !next ? [h('div', {class: 'empty'}, tr('empty'))]
        : next.groups ? [h('div', {class: 'random-teams'}, ...next.groups.map(([title, items]) => h('section', {}, h('h3', {}, title), items.join('\n'))))] : [next.text]
      output.classList.toggle('long', !!next && next.text.length > 200)
      output.replaceChildren(...content as Node[])
      note.textContent = next?.note ?? ''
      note.hidden = !next?.note
      copy.disabled = !next
    }
    const whole = (name: string) => {
      const value = String(state[name]).replace(/\s/g, '').replace('−', '-')
      if (!/^-?\d{1,15}$/.test(value)) throw new Refusal('bad')
      return Number(value)
    }
    const amount = (name: string, limit: number) => {
      const value = whole(name)
      if (value < 1 || value > limit) throw new Refusal('limit', {limit: limit.toLocaleString(currentLanguage())})
      return value
    }
    const make: Record<Tab, () => Result> = {
      numbers() {
        const low = whole('from'), high = whole('to'), count = amount('count', 10000)
        if (low > high) throw new Refusal('order')
        if (state.unique && count > high - low + 1) throw new Refusal('few')
        const values = random.numbers(low, high, count, !!state.unique)
        if (state.sort) values.sort((a, b) => a - b)
        return {text: values.join(count > 200 ? '\n' : ', ')}
      },
      dice() {
        const values = random.numbers(1, amount('sides', 1000), amount('dice', 1000), false)
        return {text: values.join('  '), note: values.length > 1 ? tr('sum', {sum: values.reduce((a, b) => a + b)}) : undefined}
      },
      coin() {
        const values = random.numbers(0, 1, amount('coins', 1000), false), heads = values.reduce((a, b) => a + b, 0)
        return {text: values.map(value => tr(value ? 'heads' : 'tails')).join(', '), note: values.length > 1 ? tr('coins.sum', {heads, tails: values.length - heads}) : undefined}
      },
      list() {
        const items = lines()
        if (!items.length) throw new Refusal('no.items')
        if (state.mode === 'shuffle') return {text: random.shuffle(items).join('\n')}
        const count = amount(state.mode === 'teams' ? 'teams' : 'picks', 1000)
        if (count > items.length) throw new Refusal('few.items', {count: items.length})
        if (state.mode === 'pick') return {text: random.numbers(0, items.length - 1, count, true).map(index => items[index]).join('\n')}
        const groups = random.teams(items, count).map((team, index) => [tr('team', {n: index + 1}), team] as [string, string[]])
        return {text: groups.map(([title, team]) => [title, ...team].join('\n')).join('\n\n'), groups}
      }
    }
    const lines = () => String(state.items).split('\n').map(line => line.trim()).filter(Boolean)
    const run = () => {
      problem.hide()
      try { show(make[state.tab as Tab]()) } catch (error) {
        if (!(error instanceof Refusal)) throw error
        show(undefined)
        problem.element.hidden = false
        problem.element.querySelector('span')!.textContent = tr(error.key, error.values)
      }
    }
    const input = (name: string, label: string) => {
      const control = h('input', {type: 'text', inputmode: 'numeric', class: 'field random-number', 'aria-label': tr(label), value: String(state[name]), maxlength: 20, autocomplete: 'off'})
      control.addEventListener('input', () => { state[name] = control.value; problem.hide(); remember() })
      return field(tr(label), control)
    }
    const check = (name: string) => h('div', {class: 'random-check'}, toggle(tr(name), !!state[name], value => { state[name] = value; remember() }), h('span', {}, tr(name)))
    const go = (label: string) => button(tr(label), run, {kind: 'primary'})
    const views: Record<Tab, () => Child[]> = {
      numbers: () => [toolbar(input('from', 'from'), input('to', 'to'), input('count', 'count'), go('make')), toolbar(check('unique'), check('sort'))],
      dice: () => {
        const sides = ['4', '6', '8', '10', '12', '20', '100']
        if (!sides.includes(String(state.sides))) state.sides = '6'
        return [toolbar(input('dice', 'dice.count'), field(tr('sides'), select(tr('sides'), sides.map(id => [id, id]), String(state.sides), value => { state.sides = value; remember() }, 90)), go('roll'))]
      },
      coin: () => [toolbar(input('coins', 'coins'), go('roll'))],
      list: () => {
        const area = areaInput(tr('items'), String(state.items), {rows: 6, placeholder: tr('items.placeholder'), limit: 100000})
        const count = h('span', {class: 'small muted'})
        const total = () => { count.textContent = tr('items.count', {count: lines().length}) }
        area.addEventListener('input', () => { state.items = area.value; problem.hide(); total(); remember() })
        total()
        return [field(tr('items'), area), toolbar(segmented(tr('mode'), [['pick', tr('pick')], ['shuffle', tr('shuffle')], ['teams', tr('teams')]], String(state.mode), value => { state.mode = value; remember(); draw() }),
          count), toolbar(...(state.mode === 'pick' ? [input('picks', 'pick.count')] : state.mode === 'teams' ? [input('teams', 'team.count')] : []), go(state.mode === 'shuffle' ? 'shuffle' : 'make'))]
      }
    }
    const draw = () => {
      problem.hide()
      body.replaceChildren(...views[state.tab as Tab]() as Node[])
      show(undefined)
    }
    body.addEventListener('keydown', event => {
      if (event.key !== 'Enter' || event.isComposing || !(event.target as Element).matches('input')) return
      event.preventDefault()
      run()
    })
    const copy = copyButton(context, () => result?.text ?? '', {label: tr('copy')})
    const view = page(h('div', {}, segmented(tr('tabs'), (['numbers', 'dice', 'coin', 'list'] as Tab[]).map(id => [id, tr(id)] as [string, string]), String(state.tab), value => { state.tab = value; remember(); draw() })),
      body, problem.element, output, note, toolbar(copy), h('p', {class: 'small muted'}, tr('note')))
    view.classList.add('random-page')
    root.append(view)
    draw()
    body.querySelector<HTMLElement>('input, textarea')?.focus()
  }
}

export default tool
