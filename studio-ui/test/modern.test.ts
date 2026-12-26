import {expect, test} from 'vitest'
import type {Host} from '../src/host'
import {mockHost} from '../src/mock'
import {Store} from '../src/store'

test('a setting saved while the Windows 11 menu is being switched does not send the menu state back', async () => {
  const mock = mockHost(), patches: string[][] = []
  let finish = () => {}
  const held = new Promise<void>(resolve => { finish = resolve })
  const host: Host = {...mock, onEvent: mock.onEvent?.bind(mock), call: async (method, payload) => {
    if (method === 'saveSettings') {
      patches.push(Object.keys((payload as {patch: object}).patch))
      if (patches.length === 1) await held
    }
    return mock.call(method, payload)
  }}
  const store = new Store(host)
  await store.load()
  store.change(['doubleTapMs'], 310)
  const saving = store.flush()
  const switching = store.setModern(true)
  expect(store.modernPending).toBe(true)
  expect(await store.setModern(false)).toBe(false)
  expect(await switching).toBe(true)
  expect(store.modernPending).toBe(false)
  finish()
  await saving
  store.change(['doubleTapMs'], 320)
  await store.flush()
  expect(patches).toEqual([['doubleTapMs'], ['doubleTapMs']])
  expect(store.get('shellMenuModern')).toBe(true)
})
