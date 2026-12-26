import {defaultMenus, contexts, children, type Context, type Node, type Value} from './model'
import {known, s, t, titles} from './i18n'
import type {OwnAction} from './host'

export type Section = 'text' | 'snippets' | 'file' | 'system' | 'dev' | 'help' | 'auto' | 'screen' | 'palette' | 'app'
export interface Param {id: string, label?: string, type: 'select' | 'int' | 'string', fallback: Value, choices?: string[], low?: number, high?: number}
export interface Action {id: string, section: Section, params?: Param[], locked?: boolean, menuOnly?: boolean}

const text = ('layout upper lower title sentence invert camel snake kebab translit slug trim join_lines typography plain_paste sort ' +
  'unique reverse number count diff extract_urls extract_emails extract_phones extract_numbers regex_test number_words money_words ' +
  'lorem search_web').split(' ').map(name => 'text.' + name)
const language: Param = {id: 'language', type: 'select', fallback: 'ru', choices: ['ru', 'en']}
const select = (id: string, ...choices: string[]): Param => ({id, type: 'select', fallback: choices[0], choices})
const whole = (id: string, fallback: number, low: number, high: number): Param => ({id, type: 'int', fallback, low, high})
const speed: Param = {...select('speed', '0.5', '0.75', '1.25', '1.5', '2', '4'), fallback: '1.5'}
const delay = select('delay', '0', '3', '5', '10')
const params: Record<string, Param[]> = {
  'text.translit': [{id: 'mode', type: 'select', fallback: 'gost', choices: ['gost', 'links']}],
  'text.number_words': [language],
  'text.money_words': [language],
  'text.lorem': [{id: 'paragraphs', type: 'int', fallback: 1, low: 1, high: 50}],
  'archive.create': [select('format', 'zip', '7z', 'tar', 'tgz', 'txz')],
  'archive.lock': [select('format', '7z', 'zip')],
  'pdf.split': [whole('every', 1, 1, 100)],
  'pdf.rotate': [select('angle', '90', '180', '270')],
  'pdf.compress': [whole('quality', 75, 20, 95)],
  'pdf.watermark': [whole('opacity', 25, 5, 100)],
  'pdf.number': [whole('first', 1, 0, 500)],
  'image.resize': [{...select('size', '640', '1280', '1920', '2560', '3840', '50%', '25%'), fallback: '1920'}],
  'image.compress': [whole('quality', 75, 20, 95)],
  'image.rotate': [select('turn', '90', '180', '270', 'mirror')],
  'video.compress': [{...select('strength', 'light', 'medium', 'strong'), fallback: 'medium'}, select('height', 'source', '1080', '720', '480')],
  'image.watermark': [select('place', 'corner', 'center'), whole('opacity', 60, 5, 100)],
  'image.join': [select('side', 'down', 'right')],
  'video.rotate': [select('turn', '90', '180', '270', 'mirror')],
  'video.subtitles': [select('way', 'track', 'burn')],
  'video.speed': [speed],
  'video.frames': [whole('seconds', 10, 1, 120)],
  'audio.speed': [speed],
  'image.background': [select('fill', 'none', 'white', 'black')],
  'media.transcribe': [select('result', 'txt', 'srt', 'vtt'), select('language', 'auto', 'ru', 'en'), select('model', 'auto', 'tiny', 'base', 'small', 'turbo')],
  'screen.region': [delay],
  'screen.window': [delay],
  'screen.full': [delay],
  'screen.record': [{...select('format', 'mp4', 'gif'), label: 'screen.record_format'}],
  'text.search_web': [{id: 'template', type: 'string', fallback: 'https://duckduckgo.com/?q={query}'}]
}
const tools = Object.entries({
  archive: 'extract create lock test',
  pdf: 'merge pictures split extract rotate compress images watermark number protect unprotect repair ocr',
  image: 'resize compress rotate crop clean watermark join background text',
  video: 'compress trim mute speed frames rotate join subtitles',
  audio: 'normalize trim speed',
  media: 'transcribe'
}).flatMap(([group, names]) => names.split(' ').map(name => `${group}.${name}`))
const windows = Object.entries({
  file: 'rename duplicates large empty_folders disk verify split join dates lockers paths listing sort rules encrypt decrypt clean_temp',
  window: 'topmost opacity zone monitor',
  system: 'awake shutdown audio volume mic_mute processes ports startup environment hosts info network wifi',
  dev: 'json xml sql encode jwt uuid password hash time cron radix color markdown server http',
  help: 'calc units currency dates timer stopwatch pomodoro reminders notes qr random'
}).flatMap(([group, names]) => names.split(' ').map(name => `${group}.${name}`))
const starting = (...groups: string[]) => windows.filter(id => groups.includes(id.split('.')[0]))
const captures = 'region window full text code color lens ruler scroll record pin'.split(' ').map(name => 'screen.' + name)
const make = (section: Section, ids: string[], extra: Partial<Action> = {}): Action[] =>
  ids.map(id => ({id, section, params: params[id], ...extra}))

export const actions: Action[] = [
  ...make('text', text),
  ...make('snippets', ['text.snippets', 'text.snippet_add']),
  ...make('file', ['file.convert', 'file.copy_path', 'file.copy_name', 'file.hash', 'file.open_terminal']),
  ...make('file', [...tools, ...starting('file')]),
  ...make('system', starting('window', 'system')),
  ...make('dev', starting('dev')),
  ...make('help', starting('help')),
  ...make('auto', ['auto.chains', 'auto.commands', 'auto.triggers', 'text.autolayout', 'media.download']),
  ...make('auto', ['menu.user'], {menuOnly: true}),
  ...make('screen', [...captures, 'clip.history', 'clip.next', 'clip.pause', 'clip.clear']),
  ...make('palette', ['palette.input', 'palette.calc', 'tray.actions']),
  ...make('palette', ['menu.recent', 'menu.pinned'], {menuOnly: true}),
  ...make('app', ['app.pause', 'app.tasks']),
  ...make('app', ['app.settings', 'app.quit'], {locked: true})
]
export const sections: Section[] = ['text', 'snippets', 'file', 'system', 'dev', 'help', 'auto', 'screen', 'palette', 'app']
let own: Action[] = [], ownIcons: Record<string, string> = {}
export function useOwnActions(list: OwnAction[]) {
  for (const language of Object.values(titles)) {
    for (const action of own) delete language['action.' + action.id]
    for (const action of list) language['action.' + action.id] = action.title
  }
  own = list.map(({id}) => ({id, section: 'auto'}))
  ownIcons = Object.fromEntries(list.map(({id, icon}) => [id, icon]))
}
export const actionIcon = (id: string) => ownIcons[id] ?? (id.startsWith('user.') ? 'auto.chains' : id)
export const findAction = (id = '') => [...actions, ...own].find(action => action.id === id)
export const installed = (absent: string[]) => [...actions, ...own].filter(action => !absent.includes(action.id))
export const groupInstalled = (absent: string[], ...prefixes: string[]) =>
  installed(absent).some(action => prefixes.some(prefix => action.id.startsWith(prefix)))
export const installedNodes = (nodes: Node[], absent: string[]): Node[] => !absent.length ? nodes : nodes.flatMap(node => {
  if (absent.includes(node.action ?? '')) return []
  if (!node.children?.length) return [node]
  const children = installedNodes(node.children, absent)
  return children.length ? [{...node, children}] : []
})
export const actionTitle = (id: string) => known('action.' + id) ? t('action.' + id) : id.startsWith('user.') ? s('own.gone') : t(id)

export function sectionsFor(context: Context): Section[] {
  if (context === 'text') return ['text', 'snippets', 'auto', 'dev', 'help', 'system', 'screen', 'palette', 'app']
  if (context === 'files') return ['file', 'auto', 'system', 'help', 'screen', 'palette', 'app']
  return ['screen', 'system', 'dev', 'help', 'auto', 'snippets', 'palette', 'app', 'text']
}

const templates = new Map<string, Node>()
function collect(nodes: Node[]) {
  for (const node of nodes) {
    if (!templates.has(node.id)) templates.set(node.id, node)
    collect(node.children ?? [])
  }
}
for (const context of contexts) collect(children(defaultMenus[context]))

export function actionNode(id: string): Node {
  const template = templates.get(id)
  if (template) return structuredClone(template)
  return {id, titleKey: 'action.' + id, icon: id, action: id}
}

export const newSubmenuKey = 'studio.menu.new_submenu'
export function defaultTitle(node: Node): string {
  if (node.action) return 'action.' + node.action
  const shipped = node.id.replace(/-\d+$/, '')
  return shipped.startsWith('menu.') && known(shipped) ? shipped : newSubmenuKey
}
export const nodeTitle = (node: Node) => (!node.titleKey || node.titleKey === 'action.' + node.action) && node.action?.startsWith('user.') ? actionTitle(node.action) : t(node.titleKey || defaultTitle(node))
export const nodeIcon = (node: Node) => actionIcon(node.icon || node.action || 'menu.misc')
