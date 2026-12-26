import strings from '../i18n/dev.uuid.json'
import {button, copyButton, errorLine, field, h, page, segmented, table, texts, textInput, toggle, toolbar, type Tool} from '../kit'

const tr = texts(strings)
const limit = 10000
const validCount = (value: string) => /^\d{1,5}$/.test(value) && Number(value) >= 1 && Number(value) <= limit

const tool: Tool = {
  id: 'dev.uuid',
  mount(root, context) {
    const saved = context.saved
    const options = {
      count: validCount(String(saved.count)) ? Number(saved.count) : 1,
      version: saved.version === 7 ? 7 : 4,
      upper: saved.upper === true
    }
    let items: string[] = []
    const problem = errorLine(tr)
    const list = table<{index: number, value: string}>({
      label: tr('list'), select: 'many',
      columns: [
        {id: 'index', title: tr('number'), text: row => String(row.index), width: '64px', align: 'right', compare: (a, b) => a.index - b.index},
        {id: 'value', title: tr('value'), text: row => row.value, mono: true}
      ],
      onOpen: row => void context.copy(row.value).catch(problem.show)
    })
    const copy = copyButton(context, () => {
      const chosen = list.selected()
      return chosen.length ? chosen.map(row => row.value).join('\r\n') : items.join('\r\n')
    }, {label: tr('copy_all')})
    let order = 0
    const make = async () => {
      const mine = ++order
      problem.hide()
      try {
        const result = await context.call<{items: string[]}>('make', {...options})
        if (mine !== order) return
        items = result.items
        list.update(items.map((value, index) => ({index: index + 1, value})))
      } catch (error) {
        if (mine === order) problem.show(error)
      }
    }
    const change = () => { context.save({...options}); void make() }
    const count = textInput(tr('count'), String(options.count), value => { options.count = Number(value); change() },
      {width: 96, limit: 5, valid: validCount, message: tr('count.error')})
    root.append(page(
      toolbar(
        field(tr('count'), count),
        field(tr('version'), segmented(tr('version'), [['4', tr('v4')], ['7', tr('v7')]], String(options.version), value => { options.version = Number(value); change() })),
        field(tr('upper'), toggle(tr('upper'), options.upper, value => { options.upper = value; change() }))
      ),
      problem.element,
      list.element,
      h('div', {class: 'toolbar'}, button(tr('make'), () => void make(), {kind: 'primary'}), copy)
    ))
    void make()
  }
}

export default tool
