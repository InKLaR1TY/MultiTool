import strings from '../i18n/system.info.json'
import {asText, describe, type Info, type Section} from '../info'
import {button, copyButton, errorLine, h, page, style, texts, toolbar, type Tool} from '../kit'

const tr = texts(strings)
const css = `
.facts { flex: 1; min-height: 0; overflow-y: auto; padding: 2px; }
.facts section + section { margin-top: 20px; }
.facts dl { margin: 6px 0 0; display: grid; grid-template-columns: minmax(120px, 200px) minmax(0, 1fr); gap: 4px 16px; }
.facts dt { color: var(--textMuted); overflow-wrap: anywhere; }
.facts dd { margin: 0; user-select: text; overflow-wrap: anywhere; }
`

const tool: Tool = {
  id: 'system.info',
  mount(root, context) {
    let sections: Section[] = []
    const problem = errorLine(tr)
    const facts = h('div', {class: 'facts', tabindex: 0, role: 'region', 'aria-label': tr('title')})
    const copy = copyButton(context, () => asText(sections), {label: tr('copy')})
    const read = async () => {
      problem.hide()
      try {
        sections = describe(await context.call<Info>('read'), tr)
        facts.replaceChildren(...sections.map(({title, rows}) => h('section', {}, h('h2', {}, title), h('dl', {}, ...rows.flatMap(([label, value]) => [h('dt', {}, label), h('dd', {}, value)])))))
        copy.disabled = false
      } catch (error) {
        problem.show(error)
      }
    }
    copy.disabled = true
    style(css)
    root.append(page(problem.element, facts, toolbar(copy, button(tr('refresh'), () => void read()), h('span', {class: 'small muted'}, tr('hint')))))
    void read()
  }
}

export default tool
