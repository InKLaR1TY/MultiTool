import {afterEach, beforeEach, expect, test, vi} from 'vitest'
import {bridge, type Host, type Reply} from '../src/host'
import {mockHost} from '../src/mock'
import {children, type Data} from '../src/model'
import {Store} from '../src/store'

let calls: [string, Data | undefined][]
let answers: Record<string, Reply>
let store: Store

beforeEach(async () => {
  vi.useFakeTimers()
  calls = []
  answers = {}
  const mock = mockHost()
  const host: Host = {
    call: (method, payload) => { calls.push([method, payload]); return answers[method] ? Promise.resolve(answers[method]) : mock.call(method, payload) },
    onClosing: () => {}
  }
  store = new Store(host)
  await store.load()
  calls = []
})
afterEach(() => { vi.useRealTimers() })

test('changes made close together are saved once after 300 ms', async () => {
  store.change(['theme', 'radius'], 3)
  await vi.advanceTimersByTimeAsync(200)
  store.change(['theme', 'radius'], 5)
  await vi.advanceTimersByTimeAsync(299)
  expect(calls).toEqual([])
  await vi.advanceTimersByTimeAsync(1)
  expect(calls).toEqual([['saveSettings', {patch: {theme: {radius: 5}}}]])
  expect(store.status.kind).toBe('saved')
})

test('a failed save keeps the change and can be retried', async () => {
  answers.saveSettings = {ok: false, error: 'studio.error.io', detail: 'disk'}
  store.change(['theme', 'radius'], 5)
  expect(await store.flush()).toBe(false)
  expect(store.status).toMatchObject({kind: 'error', detail: 'disk', retry: true})
  delete answers.saveSettings
  expect(await store.flush()).toBe(true)
  expect(calls.at(-1)).toEqual(['saveSettings', {patch: {theme: {radius: 5}}}])
})

test('menu edits are saved as a whole tree', async () => {
  children(store.menus.text).pop()
  store.changeMenus()
  await store.flush()
  expect(calls.map(([method]) => method)).toEqual(['saveMenus'])
})

test('a refused integration leaves the setting unchanged', async () => {
  answers.setShellMenu = {ok: false, error: 'studio.error.shell'}
  expect(await store.integrate('shellMenu', true)).toBe(false)
  expect(store.get('shellMenu')).toBe(false)
  delete answers.setShellMenu
  expect(await store.integrate('shellMenu', true)).toBe(true)
  store.change(['language'], 'en')
  await store.flush()
  expect(calls.at(-1)).toEqual(['saveSettings', {patch: {language: 'en'}}])
})

test('reset replaces the state and drops pending changes', async () => {
  store.change(['theme', 'radius'], 5)
  await store.replace('resetSection', {section: 'all'})
  await vi.advanceTimersByTimeAsync(1000)
  expect(store.get('theme', 'radius')).toBe(10)
  expect(calls.map(([method]) => method)).toEqual(['resetSection'])
})

test('the bridge pairs replies with calls and saves before closing', async () => {
  let listener = (_: MessageEvent) => {}
  const sent: {id: number}[] = []
  const finish = vi.fn()
  const host = bridge({postMessage: message => sent.push(message as {id: number}), addEventListener: (_, callback) => { listener = callback }}, finish)
  const post = (data: unknown) => listener({data} as MessageEvent)
  const first = host.call('getState'), second = host.call('exportAll')
  post({id: sent[1].id, ok: true, data: 2})
  post({id: sent[0].id, ok: true, data: 1})
  expect([(await first).data, (await second).data]).toEqual([1, 2])
  const saved = vi.fn(async () => {})
  host.onClosing(saved)
  post({event: 'closing'})
  await vi.advanceTimersByTimeAsync(0)
  expect(saved).toHaveBeenCalled()
  expect(finish).toHaveBeenCalled()
})
