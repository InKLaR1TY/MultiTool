import {actionTitle} from '../catalog'
import {iconButton, recorder} from '../controls'
import {h, icon} from '../dom'
import {s, t} from '../i18n'
import {defaultSettings, get, hotkeyText} from '../model'
import type {Store} from '../store'

export const hotkeyName = (value: string) => hotkeyText(value).join('+')
export const hotkeyTitle = (action: string) => action === 'menu' ? s('hotkey.menu') : action === 'text.layout' ? t('menu.layout') : actionTitle(action)
const fallback = (action: string) => String(get(defaultSettings, ['hotkeys', action]) ?? '')

export function hotkeyControl(store: Store, action: string, reset = true, changed = () => {}) {
  const box = h('span', {class: 'hotkey'})
  const test = async (key: string) => {
    const reply = await store.host.call('testHotkey', {action, key})
    if (reply.ok) return ''
    return reply.error === 'studio.error.conflict' ? s('hotkey.conflict', {key: hotkeyName(key)}) : t(reply.error ?? 'studio.error.io')
  }
  const save = (key: string) => {
    store.change(['hotkeys', action], key)
    changed()
  }
  const draw = (message = '') => {
    const control = recorder(hotkeyTitle(action), String(store.get('hotkeys', action) ?? ''), test, save)
    box.replaceChildren(control)
    if (reset) {
      box.append(iconButton('ui.reset', s('hotkey.reset', {name: hotkeyTitle(action)}), async () => {
        const next = fallback(action), failed = await test(next)
        if (!failed) save(next)
        draw(failed)
        box.querySelector<HTMLElement>('.icon-button')?.focus()
      }))
    }
    if (message) {
      const notice = control.querySelector<HTMLElement>('.notice')!
      notice.replaceChildren(icon('ui.error', 14), message)
      notice.hidden = false
      control.querySelector('.recorder')!.classList.add('invalid')
    }
  }
  const failed = () => store.failedHotkeys.includes(action)
    ? s('hotkey.failed', {key: hotkeyName(String(store.get('hotkeys', action) ?? ''))}) : ''
  draw(failed())
  store.watch(path => { if (path[0] === 'failedHotkeys') draw(failed()) })
  return box
}
