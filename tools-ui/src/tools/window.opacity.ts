import strings from '../i18n/window.opacity.json'
import {button, errorLine, field, h, page, slider, texts, toolbar, type Tool} from '../kit'
import {latest} from '../system'
import {windowPicker, type OpenWindow} from '../windows'

const tr = texts(strings)
interface State {title: string, opacity: number, changed: boolean}

const tool: Tool = {
  id: 'window.opacity',
  mount(root, context) {
    let current: number | undefined
    const problem = errorLine(tr)
    const place = h('div', {})
    const reset = button(tr('reset'), () => void act('reset'))
    const act = async (name: string, input = {}) => {
      if (current === undefined) return
      const window = current
      problem.hide()
      try {
        const state = await context.call<State>(name, {window, ...input})
        if (window !== current) return
        reset.disabled = !state.changed
        if (name !== 'set') show(state.opacity)
      } catch (error) {
        if (window === current) problem.show(error)
      }
    }
    const set = latest((opacity: number) => act('set', {opacity}))
    const show = (value: number) => {
      const control = slider(tr('opacity'), Math.max(20, value), 20, 100, '%', next => void set(next))
      control.style.width = 'min(420px, 100%)'
      place.replaceChildren(control)
    }
    const picker = windowPicker<{windows: OpenWindow[]}>(context, tr, id => {
      current = id
      place.replaceChildren()
      reset.disabled = true
      void act('state')
    }, problem.show)
    reset.disabled = true
    root.append(page(picker.element, problem.element, field(tr('opacity'), place), toolbar(reset), h('p', {class: 'small muted'}, tr('hint'))))
    void picker.refresh()
    return picker.stop
  }
}

export default tool
