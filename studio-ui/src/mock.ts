import {copy, defaultMenus, defaultSettings, get, merge, object, set, type Context, type Data, type Menus} from './model'
import type {Host, HostEvent, HostState, Reply} from './host'

const query = () => new URLSearchParams(typeof location === 'undefined' ? '' : location.search)

export function mockHost(): Host {
  const options = query()
  let settings = copy(defaultSettings)
  let menus = copy(defaultMenus)
  let revision = 1
  let notify = (_: HostEvent) => {}
  if (options.get('theme')) set(settings, ['theme', 'mode'], options.get('theme')!)
  if (options.get('accent')) set(settings, ['theme', 'accent'], '#' + options.get('accent'))
  if (options.get('style')) for (const key of ['styleHold', 'styleClick']) set(settings, ['menu', key], options.get('style')!)
  if (options.get('lang')) settings.language = options.get('lang')!
  const engine = () => options.has('ffmpeg') || get(settings, ['engines', 'ffmpeg'])
    ? {found: true, version: '7.1', path: 'C:\\Tools\\ffmpeg\\bin\\ffmpeg.exe'} : {found: false, version: '', path: ''}
  const probe = () => queueMicrotask(() => notify({event: 'engine', data: engine()}))
  const state = (): HostState => ({
    settings: copy(settings), menus: copy(menus), menusRevision: String(revision), portable: false, systemLight: false, systemLanguage: options.get('system') ?? 'ru', absent: options.get('absent')?.split(',') ?? [],
    own: options.has('own') ? [{id: 'user.0000000a', title: 'Для сайта', icon: 'auto.chains', accepts: 'files'}] : [],
    warnings: options.get('warning')?.split(',') ?? [], modernMenu: true, shellState: options.has('elsewhere') ? 'elsewhere' : settings.shellMenu ? 'installed' : 'none',
    processes: ['blender.exe', 'chrome.exe', 'Code.exe', 'explorer.exe', 'notepad.exe', 'Telegram.exe'],
    homePath: 'C:\\Users\\User\\MultiTool', dataPath: 'C:\\Users\\User\\MultiTool\\Data', programPath: '%LOCALAPPDATA%\\Programs\\MultiTool',
    logsPath: 'C:\\Users\\User\\MultiTool\\Data\\logs', ffmpeg: engine(),
    packs: [['pdfium', 'PDFium', 'chromium/8230'], ['qpdf', 'qpdf', '12.4.4'], ['imagemagick', 'ImageMagick', '7.1'], ['resvg', 'resvg', '0.45'], ['7zip-extra', '7-Zip', '25.01']]
      .map(([id, name, version]) => ({id, name, version, found: !options.has('nopacks') || id !== 'imagemagick'}))
  })
  const groups = [['text', 'text.layout', 'text.upper', 'text.lower'], ['pdf', 'pdf.merge', 'pdf.split', 'pdf.repair'], ['screen', 'screen.region', 'screen.scroll', 'screen.record']]
    .map(([id, ...items]) => ({id, items: items.map(item => ({id: item, size: id === 'pdf' ? 20 << 20 : 0}))}))
  let selected = groups.flatMap(group => group.items.map(item => item.id)).filter(id => id !== 'screen.scroll')
  const ok = (data: unknown = {}): Reply => ({ok: true, data})
  const answer = (method: string, payload: Data): Reply => {
    if (options.get('fail') === method) return {ok: false, error: 'studio.error.io', detail: 'mock'}
    switch (method) {
      case 'getState': probe(); return ok(state())
      case 'saveSettings':
        if (object(payload.patch)) {
          settings = merge(settings, payload.patch)
          if (payload.patch.engines) probe()
        }
        return ok({failedHotkeys: options.get('failed')?.split(',') ?? []})
      case 'saveMenus':
        if (payload.revision !== String(revision)) return {ok: false, error: 'studio.error.menu_conflict', data: state()}
        menus = copy(payload.menus as unknown as Menus)
        revision++
        return ok({menusRevision: String(revision)})
      case 'importAll': {
        if (!payload.confirm) {
          const next = merge(settings, {language: 'en', theme: {accent: '#16A394', radius: 4}, gesture: {holdMs: 240}, hotkeys: {'text.upper': 'Ctrl+Alt+U'}})
          return ok({import: {id: 1, file: 'multitool-settings.json', settings: next, menus: {...copy(menus), text: {id: 'text', children: []}}, dropped: ['engines.ffmpeg']}})
        }
        settings = merge(settings, {theme: {accent: '#16A394', radius: 4}})
        return ok(state())
      }
      case 'setAutostart': settings.autostart = payload.enabled; return ok()
      case 'setModernMenu':
        setTimeout(() => notify({event: 'modules', data: {modern: {enabled: payload.enabled === true, error: '', detail: ''}}}), 400)
        return ok()
      case 'setShellMenu': settings.shellMenu = payload.enabled; return ok({shellState: payload.enabled ? 'installed' : 'none'})
      case 'testHotkey': return payload.key === 'Win+V' ? {ok: false, error: 'studio.error.conflict', detail: 'Win+V'} : ok()
      case 'openDataFolder':
        return ok(payload.target === 'chooseFolder' ? 'D:\\Converted' : payload.target === 'chooseFfmpeg' ? 'C:\\Tools\\ffmpeg\\bin\\ffmpeg.exe' : {})
      case 'resetSection':
        if (payload.section === 'all') { settings = copy(defaultSettings); menus = copy(defaultMenus) }
        if (payload.section === 'colors') set(settings, ['theme'], {...settings.theme as Data, dark: copy(get(defaultSettings, ['theme', 'dark'])!), light: {}})
        if (payload.section === 'menu') {
          const context = payload.context as Context
          if (payload.process) menus.overrides![payload.process as string][context] = copy(menus[context])
          else menus[context] = copy(defaultMenus[context])
        }
        revision++
        return ok(state())
      case 'getModules': return ok({available: !options.has('nofiles'), groups: options.has('nosetup') ? [] : groups, selected})
      case 'measureModules': {
        const chosen = payload.selected as string[]
        const load = chosen.includes('screen.record') && options.has('load')
        return ok({disk: (14 + chosen.length) << 20, download: load ? 83 << 20 : 0, engines: load ? ['FFmpeg'] : []})
      }
      case 'applyModules':
        for (const [index, stage] of ['unpack', 'replace', 'finish'].entries()) setTimeout(() => notify({event: 'modules', data: {stage, percent: 40 + index * 30}}), index * 500)
        setTimeout(() => {
          selected = payload.selected as string[]
          notify({event: 'modules', data: {report: {ok: true, error: '', detail: ''}}})
        }, 1500)
        return ok()
      case 'chooseHome': return ok('D:\\MultiTool')
      default: return ok()
    }
  }
  return {
    call: async (method, payload: Data = {}) => copy(answer(method, payload)),
    onClosing: () => {},
    onEvent: callback => { notify = callback }
  }
}
