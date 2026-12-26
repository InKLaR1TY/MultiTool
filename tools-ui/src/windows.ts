import {button, field, h, select, type Texts, type ToolContext} from './kit'

export interface OpenWindow {id: number, title: string, program: string, target: boolean}

export const windowName = ({title, program}: OpenWindow) => title.toLowerCase().includes(program.replace(/\.exe$/i, '').toLowerCase()) ? title : `${title} (${program})`

export function pickWindow(list: OpenWindow[], chosen: number | undefined): number | undefined {
  return (list.find(item => item.id === chosen) ?? list.find(item => item.target) ?? list[0])?.id
}

export function windowPicker<T extends {windows: OpenWindow[]}>(context: ToolContext, tr: Texts, changed: (id: number | undefined, answer: T) => void, failed: (error: unknown) => void) {
  let current: number | undefined, answer: T
  const place = h('div', {class: 'window-choice'})
  place.style.minWidth = '0'
  const refresh = async () => {
    try {
      answer = await context.call<T>('windows')
      const next = pickWindow(answer.windows, current)
      const control = select(tr('window'), answer.windows.length ? answer.windows.map(item => [String(item.id), windowName(item)]) : [['', tr('window.none')]], String(next ?? ''),
        value => { current = Number(value); changed(current, answer) })
      control.style.width = '100%'
      control.querySelector('select')!.disabled = !answer.windows.length
      if (!place.contains(document.activeElement)) place.replaceChildren(control)
      if (next !== current) changed(current = next, answer)
    } catch (error) {
      failed(error)
    }
  }
  const focused = () => void refresh()
  addEventListener('focus', focused)
  const label = field(tr('window'), place)
  label.style.flex = '1 1 200px'
  label.style.minWidth = '0'
  const element = h('div', {class: 'toolbar'}, label, button(tr('refresh'), focused))
  element.style.alignItems = 'flex-end'
  return {element, refresh, stop: () => removeEventListener('focus', focused)}
}
