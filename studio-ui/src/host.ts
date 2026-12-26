import type {Data, Menus, Value} from './model'
import {mockHost} from './mock'

export interface Engine {found: boolean, version: string, path: string, pending?: boolean}
export interface OwnAction {id: string, title: string, icon: string, accepts: string}
export interface HostState {
  settings: Data
  menus: Menus
  menusRevision: string
  processes: string[]
  portable: boolean
  dataPath: string
  homePath: string
  absent: string[]
  own: OwnAction[]
  programPath: string
  logsPath: string
  systemLight: boolean
  ffmpeg: Engine
  packs: {id: string; name: string; version: string; found: boolean}[]
  systemLanguage: string
  modernMenu?: boolean
  shellState: 'none' | 'installed' | 'elsewhere'
  warnings: string[]
  failedHotkeys?: string[]
}
export interface Reply {ok: boolean, data?: unknown, error?: string, detail?: string}
export type Method = 'getState' | 'saveSettings' | 'saveMenus' | 'resetSection' | 'exportAll' | 'importAll' |
  'testHotkey' | 'setShellMenu' | 'setModernMenu' | 'setAutostart' | 'openDataFolder' |
  'getModules' | 'measureModules' | 'applyModules' | 'changeEngine' | 'chooseHome' | 'moveHome'
export interface OptionalEngine {id: string, name: string, size: number, host: string, installed: boolean, managed: boolean}
export interface ModuleList {optional?: OptionalEngine[], available: boolean, groups: {id: string, items: {id: string, size: number}[]}[], selected: string[]}
export interface ModuleSize {disk: number, download: number, engines: string[]}
export interface ModernStep {enabled: boolean, error: string, detail: string}
export interface ModuleStep {modern?: ModernStep, stage?: string, percent?: number, report?: {ok: boolean, cancelled?: boolean, error: string, detail: string, missingEngines?: string[]}}
export type HostEvent = {event: 'modules', data: ModuleStep} | {event: 'engine', data: Engine} | {event: 'changed', data: HostState}
export interface Host {
  call(method: Method, payload?: Data): Promise<Reply>
  onClosing(callback: () => Promise<void>): void
  onEvent?(callback: (event: HostEvent) => void): void
}

interface WebView {
  postMessage(message: unknown): void
  addEventListener(name: 'message', callback: (event: MessageEvent) => void): void
}

const patience = 15000
const interactive = (method: Method, payload: Data) => method === 'exportAll' || method === 'chooseHome' || method === 'importAll' && !('confirm' in payload) ||
  method === 'openDataFolder' && String(payload.target).startsWith('choose')

export function bridge(view: WebView, finish: () => void): Host {
  const waiting = new Map<number, (reply: Reply) => void>()
  let sequence = 0
  let closing = async () => {}
  let notify = (_: HostEvent) => {}
  view.addEventListener('message', ({data}) => {
    if (data?.event === 'closing') void closing().finally(finish)
    else if (data?.event) notify(data as HostEvent)
    waiting.get(data?.id)?.(data as Reply)
  })
  return {
    call: (method, payload: Data = {}) => new Promise(resolve => {
      const id = ++sequence
      let timer: ReturnType<typeof setTimeout> | undefined
      const answer = (reply: Reply) => {
        clearTimeout(timer)
        waiting.delete(id)
        resolve(reply)
      }
      waiting.set(id, answer)
      if (!interactive(method, payload)) timer = setTimeout(() => answer({ok: false, error: 'studio.error.timeout'}), patience)
      try {
        view.postMessage({id, method, payload} satisfies Record<string, Value>)
      } catch (error) {
        answer({ok: false, error: 'studio.error.schema', detail: String(error)})
      }
    }),
    onClosing: callback => { closing = callback },
    onEvent: callback => { notify = callback }
  }
}

const webview = typeof window === 'undefined' ? undefined : (window as {chrome?: {webview?: WebView}}).chrome?.webview
export const mocked = !webview
export const host: Host = webview ? bridge(webview, () => window.close()) : mockHost()
