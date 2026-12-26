import {actionTitle} from '../catalog'
import {button} from '../controls'
import {h, icon} from '../dom'
import {plural, s} from '../i18n'
import {total} from '../menu/edit'
import {children, contexts, defaultSettings, diff, hotkeyText, merge, object, type Context, type Data, type Menus, type Root, type Value} from '../model'
import type {ImportPreview, Store} from '../store'
import {hotkeyTitle} from './hotkeys'

export interface Change {label: string, before: string, after: string}

const labels: Record<string, string> = {
  language: 'general.language', autostart: 'general.autostart', shellMenu: 'triggers.shell', doubleTapMs: 'triggers.interval',
  disabledActions: 'import.disabled', 'text.exclude': 'triggers.text_exclude',
  'theme.mode': 'look.mode', 'theme.accent': 'look.accent', 'theme.radius': 'look.radius', 'theme.fontSize': 'look.font',
  'theme.density': 'look.density', 'theme.animations': 'look.animations',
  'gesture.enabled': 'triggers.gesture', 'gesture.button': 'triggers.button', 'gesture.holdMs': 'triggers.hold',
  'gesture.moveTolerance': 'triggers.tolerance', 'gesture.instantIn': 'triggers.instant', 'gesture.exclude': 'triggers.exclude',
  'converter.destination': 'converter.destination', 'converter.folder': 'converter.folder', 'converter.rememberFormat': 'converter.remember',
  'screen.folder': 'screen.folder', 'screen.recordFolder': 'screen.record_folder', 'screen.format': 'screen.format', 'screen.cursor': 'screen.cursor',
  'screen.colorFormat': 'screen.color', 'screen.fps': 'screen.fps', 'screen.recordCursor': 'screen.record_cursor',
  'clipboard.enabled': 'clipboard.enabled', 'clipboard.paused': 'clipboard.paused', 'clipboard.items': 'clipboard.items', 'clipboard.days': 'clipboard.days',
  'clipboard.megabytes': 'clipboard.megabytes', 'clipboard.images': 'clipboard.images', 'clipboard.files': 'clipboard.files', 'clipboard.exclude': 'clipboard.exclude'
}
const languages: Record<string, string> = {ru: 'Русский', en: 'English'}
const choices: Record<string, string> = {
  'theme.mode.purple-dark': 'look.mode.dark', 'theme.mode.purple-light': 'look.mode.light', 'theme.mode.system': 'look.mode.system',
  'converter.destination.adjacent': 'converter.adjacent', 'converter.destination.folder': 'converter.folder',
  'gesture.button.middle': 'triggers.button.middle', 'gesture.button.x1': 'triggers.button.x1', 'gesture.button.x2': 'triggers.button.x2'
}
const hidden = ['version', 'firstRunDone']

function leaves(value: Data, path: string[] = []): string[][] {
  return Object.entries(value).flatMap(([key, item]) =>
    object(item) && path[0] !== 'actionParams' ? leaves(item, [...path, key]) : [[...path, key]])
}

function label(path: string[]): string {
  const key = path.join('.')
  if (path[0] === 'hotkeys') return `${s('column.hotkey')}: ${hotkeyTitle(path[1])}`
  if (path[0] === 'actionParams') return s('actions.expand', {name: actionTitle(path[1])})
  if (path[0] === 'theme' && path.length === 3 && ['background', 'surface', 'text'].includes(path[2])) {
    return `${s('look.color.' + path[2])}, ${s('look.mode.' + path[1]).toLocaleLowerCase()}`
  }
  if (path[0] === 'menu') return s('menu.' + path[1])
  return labels[key] ? s(labels[key]) : key
}

function text(path: string[], value: Value | undefined): string {
  const choice = choices[`${path.join('.')}.${String(value)}`]
  if (choice) return s(choice)
  if (path[0] === 'language' && value === 'system') return s('general.language.system')
  if (path[0] === 'language') return languages[String(value)] ?? String(value)
  if (path[0] === 'menu' && path[1].startsWith('style')) return s('style.' + String(value))
  if (path[0] === 'hotkeys') return hotkeyText(String(value ?? '')).join('+') || s('hotkey.none')
  if (value === undefined || value === null || value === '' || Array.isArray(value) && !value.length) return s('import.nothing')
  if (typeof value === 'boolean') return s(value ? 'import.on' : 'import.off')
  if (Array.isArray(value)) return value.map(item => path[0] === 'disabledActions' ? actionTitle(String(item)) : String(item)).join(', ')
  return typeof value === 'object' ? JSON.stringify(value) : String(value)
}

const at = (root: Data, path: string[]) => path.reduce<Value | undefined>((value, key) => object(value) ? value[key] : undefined, root)

export function settingChanges(current: Data, next: Data): Change[] {
  const forward = leaves(diff(current, next)), backward = leaves(diff(next, current))
  const paths = new Map([...forward, ...backward].map(path => [JSON.stringify(path), path]))
  return [...paths.values()].filter(path => !hidden.includes(path[0]))
    .map(path => ({label: label(path), before: text(path, at(current, path)), after: text(path, at(next, path))}))
    .filter(change => change.before !== change.after)
}

export function menuChanges(current: Menus, next: Menus): Change[] {
  const size = (root?: Root) => root ? plural('import.items', total(children(structuredClone(root)))) : s('import.nothing')
  const compare = (label: string, before?: Root, after?: Root): Change[] =>
    JSON.stringify(before) === JSON.stringify(after) ? [] : [{label, before: size(before), after: size(after)}]
  const names = [...new Set([...Object.keys(current.overrides ?? {}), ...Object.keys(next.overrides ?? {})])]
  const title = (context: Context) => s('import.menu', {name: s('context.' + context)})
  return [...contexts.flatMap(context => compare(title(context), current[context], next[context])),
    ...names.flatMap(name => contexts.flatMap(context =>
      compare(`${title(context)}, ${name}`, current.overrides?.[name]?.[context], next.overrides?.[name]?.[context])))]
}

export async function importSettings(store: Store) {
  const preview = await store.chooseImport()
  if (preview) confirmImport(store, preview)
}

function confirmImport(store: Store, preview: ImportPreview) {
  const changes = [...settingChanges(store.settings, merge(defaultSettings, preview.settings)), ...menuChanges(store.menus, preview.menus)]
  const title = s('import.title', {name: preview.file})
  const cancel = button(s('cancel'), () => dialog.close())
  const dialog = h('dialog', {class: 'license import', 'aria-label': title}, h('h2', {}, title),
    ...preview.dropped.map(key => h('p', {class: 'notice warning'}, icon('ui.warning', 14), s('import.dropped.' + key.replace('.', '_')))),
    changes.length ? h('p', {class: 'small muted'}, s('import.about')) : h('p', {}, s('import.same')),
    changes.length > 0 && h('div', {class: 'import-list', role: 'table', tabindex: 0, 'aria-label': s('import.about')},
      ...changes.map(change => h('div', {class: 'import-row', role: 'row'}, h('span', {role: 'cell'}, change.label),
        h('span', {role: 'cell', class: 'small'}, h('span', {class: 'muted'}, change.before + ' → '), change.after)))),
    h('p', {class: 'small muted'}, s('import.backup')),
    h('div', {class: 'inset-foot buttons'}, cancel, button(s('import.apply'), () => {
      dialog.close()
      void store.replace('importAll', {confirm: preview.id})
    }, {kind: 'primary'})))
  dialog.addEventListener('close', () => dialog.remove())
  document.body.append(dialog)
  dialog.showModal()
  cancel.focus()
}
