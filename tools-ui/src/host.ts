import type {Data, Value} from '../../studio-ui/src/model'
import {CallError, type ToolContext} from './tool'

export interface State {tool: string, files: string[], text: string, params: Data, saved: Data, settings: Data}
interface Reply {id: number, ok: boolean, data?: unknown, error?: {key: string, text: string, detail: string}}
export interface WebView {
  postMessage(message: unknown): void
  postMessageWithAdditionalObjects?(message: unknown, objects: unknown): void
  addEventListener(name: 'message', callback: (event: MessageEvent) => void): void
}
interface Pending {resolve(data: unknown): void, reject(error: CallError): void, progress?: (data: Data) => void}

const saveDelay = 400

export class Host {
  private sequence = 0
  private waiting = new Map<number, Pending>()
  private unsaved: Data | undefined
  private timer: ReturnType<typeof setTimeout> | undefined
  private loose = false
  private store: (() => Promise<unknown>) | undefined
  onClosing = () => {}
  onSaved = (_error?: unknown) => {}

  constructor(private readonly view: WebView, private readonly finish: () => void) {
    view.addEventListener('message', ({data}) => this.receive(data))
  }

  private receive(data: Reply & {event?: string}) {
    if (data?.event === 'closing') {
      this.onClosing()
      void this.flush().finally(this.finish)
      return
    }
    if (data?.event === 'storing') {
      void this.settle()
      return
    }
    const pending = this.waiting.get(data?.id)
    if (!pending) return
    if (data.event === 'progress') { pending.progress?.(data.data as Data); return }
    this.waiting.delete(data.id)
    if (data.ok) pending.resolve(data.data)
    else pending.reject(new CallError(data.error?.key ?? 'tools.error.failed', data.error?.detail, data.error?.text))
  }

  request<T>(method: string, payload: Data = {}, options: {progress?: (data: Data) => void, signal?: AbortSignal, objects?: FileList} = {}): Promise<T> {
    const {signal, objects} = options
    if (signal?.aborted) return Promise.reject(new CallError('tools.error.cancelled'))
    const id = ++this.sequence
    const stop = () => { void this.request('cancel', {call: id}).catch(() => {}) }
    return new Promise<T>((resolve, reject) => {
      this.waiting.set(id, {resolve: data => resolve(data as T), reject, progress: options.progress})
      signal?.addEventListener('abort', stop, {once: true})
      try {
        const message = {id, method, payload} satisfies Record<string, Value>
        if (objects) this.view.postMessageWithAdditionalObjects!(message, objects)
        else this.view.postMessage(message)
      } catch (error) {
        this.waiting.delete(id)
        reject(new CallError('tools.error.request', String(error)))
      }
    }).finally(() => signal?.removeEventListener('abort', stop))
  }

  save(state: Data) {
    this.unsaved = state
    clearTimeout(this.timer)
    this.timer = setTimeout(() => void this.flush(), saveDelay)
  }

  async flush() {
    clearTimeout(this.timer)
    const state = this.unsaved
    this.unsaved = undefined
    if (!state) return
    try {
      await this.request('writeState', {state})
      this.onSaved()
    } catch (error) {
      this.unsaved ??= state
      this.onSaved(error)
    }
  }

  private async settle() {
    try { await this.store?.() } catch {}
    await this.flush()
    await this.request('setUnsaved', {unsaved: this.loose, settled: true}).catch(() => {})
  }

  setUnsaved(unsaved: boolean, store?: () => Promise<unknown>) {
    this.store = store
    if (unsaved === this.loose) return
    this.loose = unsaved
    void this.request('setUnsaved', {unsaved}).catch(() => {})
  }

  context(state: State): ToolContext {
    const {tool, files, text, params, saved, settings} = state
    const chosen = async (method: string, payload: object) => (await this.request<{files: string[]}>(method, payload as Data)).files
    return {
      files, text, params, saved, settings,
      call: (name, input = {}, progress, signal) =>
        this.request('call', {operation: name.startsWith(tool + '.') || name === 'media.download.engine_state' || name === 'media.download.engine_fetch' ? name : `${tool}.${name}`, input}, {progress, signal}),
      copy: async (value, secret) => { await this.request('copy', secret ? {text: value, secret} : {text: value}) },
      chooseFiles: (options = {}) => chosen('chooseFiles', options),
      chooseSave: async (options = {}) => (await chosen('chooseSave', options))[0],
      showFile: async path => { await this.request('showFile', {path}) },
      dropped: async list => list.length && this.view.postMessageWithAdditionalObjects
        ? (await this.request<{files: string[]}>('dropFiles', {}, {objects: list})).files : [],
      save: next => this.save(next),
      unsaved: (flag, store) => this.setUnsaved(flag, store)
    }
  }
}
