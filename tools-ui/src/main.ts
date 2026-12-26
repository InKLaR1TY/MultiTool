import '../../studio-ui/src/style.css'
import './style.css'
import {known, selectLanguage, t} from '../../studio-ui/src/i18n'
import {defaultSettings, merge, type Data} from '../../studio-ui/src/model'
import {applyTheme} from '../../studio-ui/src/theme'
import {Host, type State, type WebView} from './host'
import {emptyState, errorLine, errorState} from './kit'
import {mockView, previewState} from './mock'
import {CallError, type Tool} from './tool'

const root = document.querySelector<HTMLElement>('#content')!
const systemTheme = matchMedia('(prefers-color-scheme: light)')
const view = (window as {chrome?: {webview?: WebView}}).chrome?.webview ?? mockView(previewState(new URLSearchParams(location.search)))
const host = new Host(view, () => window.close())
const trouble = errorLine()
trouble.element.classList.add('state-error')
host.onSaved = error => error ? trouble.show(error) : trouble.hide()

async function load(id: string): Promise<Tool> {
  if (import.meta.env.DEV) {
    const sources = import.meta.glob<{default: Tool}>('./tools/*.ts')
    return (await sources[`./tools/${id}.ts`]()).default
  }
  const address = new URL(`tool/${id}.js`, document.baseURI).href
  return (await import(/* @vite-ignore */ address) as {default: Tool}).default
}

async function start() {
  let state: State
  try {
    state = await host.request<State>('getState')
  } catch (error) {
    root.replaceChildren(errorState(error, {retry: () => void start()}))
    return
  }
  const settings: Data = merge(defaultSettings, state.settings)
  const paint = () => applyTheme(settings, systemTheme.matches)
  selectLanguage(String(settings.language))
  document.documentElement.lang = String(settings.language)
  document.title = known('action.' + state.tool) ? t('action.' + state.tool) : 'MultiTool'
  paint()
  systemTheme.addEventListener('change', paint)
  addEventListener('resize', paint)
  let tool: Tool
  try {
    tool = await load(state.tool)
  } catch {
    root.replaceChildren(emptyState(t('tools.error.script')))
    return
  }
  try {
    root.replaceChildren()
    root.after(trouble.element)
    const leave = tool.mount(root, host.context({...state, settings}))
    if (leave) host.onClosing = leave
  } catch (error) {
    root.replaceChildren(errorState(error instanceof CallError ? error : new CallError('tools.error.failed', String(error))))
  }
}

for (const name of ['dragover', 'drop'] as const) addEventListener(name, event => {
  if (event.defaultPrevented) return
  event.preventDefault()
  if (event.dataTransfer) event.dataTransfer.dropEffect = 'none'
})
void start()
