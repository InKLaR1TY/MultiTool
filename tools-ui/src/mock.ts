import type {Data} from '../../studio-ui/src/model'
import type {State, WebView} from './host'

export type Operations = Record<string, (input: Data, progress: (data: Data) => void) => unknown>

export function mockView(state: Partial<State> = {}, operations: Operations = {}): WebView & {sent: {id: number, method: string, payload: Data}[], emit(data: unknown): void} {
  let listener = (_: MessageEvent) => {}
  const emit = (data: unknown) => listener({data} as MessageEvent)
  const sent: {id: number, method: string, payload: Data}[] = []
  const answer = (id: number, data: unknown = null) => queueMicrotask(() => emit({id, ok: true, data}))
  const refuse = (id: number, key: string) => queueMicrotask(() => emit({id, ok: false, error: {key, text: '', detail: ''}}))
  return {
    sent, emit,
    addEventListener: (_, callback) => { listener = callback },
    postMessage(message) {
      const {id, method, payload} = structuredClone(message) as {id: number, method: string, payload: Data}
      sent.push({id, method, payload})
      if (method === 'getState') return answer(id, {tool: '', files: [], text: '', params: {}, saved: {}, settings: {}, ...state})
      if (method === 'chooseFiles' || method === 'chooseSave') return answer(id, {files: []})
      if (method !== 'call') return answer(id)
      const operation = operations[String(payload.operation)]
      if (operation) answer(id, operation(payload.input as Data, data => emit({event: 'progress', id, data})))
      else refuse(id, 'tools.error.unknown')
    }
  }
}

export function previewState(query: URLSearchParams): Partial<State> {
  return {
    tool: query.get('tool') ?? '', text: query.get('text') ?? '', files: query.getAll('file'),
    settings: {language: query.get('lang') ?? 'ru', theme: {mode: query.get('theme') ?? 'purple-dark'}}
  }
}
