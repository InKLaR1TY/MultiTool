import {expect, test, vi} from 'vitest'
import {draftKeeper, newDraftId} from '../src/drafts'

function world() {
  const disk = new Map<string, string>()
  const state = {fail: false, unsaved: false, error: undefined as unknown, left: [] as string[]}
  const keeper = draftKeeper<{path: string}>({
    store: async (id, text) => { await Promise.resolve(); if (state.fail) throw new Error('full'); disk.set(id, text) },
    forget: async id => { disk.delete(id) },
    leave: async id => { state.left.push(id) },
    unsaved: flag => { state.unsaved = flag },
    problem: error => { state.error = error },
    delay: () => 5
  })
  return {disk, state, keeper}
}

const file = {path: ''}

test('ids are long and different', () => {
  expect(newDraftId()).toMatch(/^[0-9a-f]{32}$/)
  expect(newDraftId()).not.toBe(newDraftId())
})

test('text is unsaved until its draft is written', async () => {
  const {disk, state, keeper} = world()
  keeper.change('one', file)
  expect(state.unsaved).toBe(true)
  await vi.waitFor(() => expect(state.unsaved).toBe(false))
  expect([...disk.values()]).toEqual(['one'])
  keeper.change(undefined, file)
  expect(state.unsaved).toBe(false)
  expect(await keeper.flush()).toBe(true)
  expect(disk.size).toBe(0)
})

test('changes made while writing are written too', async () => {
  const {disk, state, keeper} = world()
  keeper.change('one', file)
  const first = keeper.flush()
  keeper.change('two', file)
  expect(await first).toBe(true)
  expect([...disk.values()]).toEqual(['two'])
  expect(state.unsaved).toBe(false)
})

test('a failed draft leaves the text unsaved and is tried again', async () => {
  const {disk, state, keeper} = world()
  state.fail = true
  keeper.change('one', file)
  expect(await keeper.flush()).toBe(false)
  expect(state.unsaved).toBe(true)
  expect(state.error).toBeInstanceOf(Error)
  state.fail = false
  expect(await keeper.flush()).toBe(true)
  expect(state.unsaved).toBe(false)
  expect(state.error).toBeUndefined()
  expect([...disk.values()]).toEqual(['one'])
})

test('another document never touches the previous draft', async () => {
  const {disk, state, keeper} = world()
  keeper.change('one', file)
  await keeper.flush()
  const first = keeper.id()
  keeper.start(newDraftId(), false)
  expect(state.left).toEqual([first])
  keeper.change('two', file)
  await keeper.flush()
  keeper.change(undefined, file)
  await keeper.flush()
  expect([...disk]).toEqual([[first, 'one']])
  keeper.start(first, true)
  keeper.change(undefined, file)
  await keeper.flush()
  expect(disk.size).toBe(0)
})

test('nothing is written for an untouched document', async () => {
  const {disk, keeper} = world()
  keeper.change(undefined, file)
  expect(await keeper.flush()).toBe(true)
  expect(disk.size).toBe(0)
})
