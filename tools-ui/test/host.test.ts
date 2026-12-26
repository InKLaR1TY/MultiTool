import {expect, test, vi} from 'vitest'
import type {Data} from '../../studio-ui/src/model'
import {Host, type State, type WebView} from '../src/host'

function world(refuse: (method: string) => boolean = () => false) {
  let listener = (_: MessageEvent) => {}
  const sent: {id: number, method: string, payload: Data}[] = []
  const emit = (data: unknown) => listener({data} as MessageEvent)
  const view = {
    addEventListener: (_: 'message', callback: (event: MessageEvent) => void) => { listener = callback },
    postMessage(message: unknown) {
      const request = message as {id: number, method: string, payload: Data}
      sent.push(request)
      queueMicrotask(() => emit(refuse(request.method) ? {id: request.id, ok: false, error: {key: 'tools.error.too_large', text: '', detail: ''}} : {id: request.id, ok: true}))
    }
  } satisfies WebView
  const finish = vi.fn()
  const host = new Host(view, finish)
  const state: State = {tool: 'dev.sample', files: [], text: '', params: {}, saved: {}, settings: {}}
  return {host, sent, emit, finish, context: host.context(state), of: (method: string) => sent.filter(item => item.method === method).map(item => item.payload)}
}

test('a refused state is reported and kept for the next attempt', async () => {
  let full = true
  const {host, context, of} = world(method => method === 'writeState' && full)
  const reports: unknown[] = []
  host.onSaved = error => reports.push(error)
  context.save({a: 1})
  await host.flush()
  expect(reports[0]).toMatchObject({key: 'tools.error.too_large'})
  full = false
  await host.flush()
  expect(reports[1]).toBeUndefined()
  expect(of('writeState')).toEqual([{state: {a: 1}}, {state: {a: 1}}])
})

test('the window learns about unsaved text once per change', async () => {
  const {context, of} = world()
  context.unsaved(true)
  context.unsaved(true)
  context.unsaved(false)
  expect(of('setUnsaved')).toEqual([{unsaved: true}, {unsaved: false}])
})

test('before closing the page stores the text and says what is left', async () => {
  const {context, emit, of} = world()
  context.unsaved(true, async () => { context.unsaved(false) })
  emit({event: 'storing'})
  await vi.waitFor(() => expect(of('setUnsaved').at(-1)).toEqual({unsaved: false, settled: true}))
  context.unsaved(true, async () => { throw new Error('full') })
  emit({event: 'storing'})
  await vi.waitFor(() => expect(of('setUnsaved').at(-1)).toEqual({unsaved: true, settled: true}))
})
