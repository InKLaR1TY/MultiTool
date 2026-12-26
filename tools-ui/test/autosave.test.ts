import {afterEach, beforeEach, describe, expect, it, vi} from 'vitest'
import {autosave, type Draft} from '../src/autosave'

const setup = (reply: (draft: Draft) => Promise<{id: string, stamp: string, changed: number}>) => {
  const sent: Draft[] = [], states: string[] = []
  const saver = autosave({save: draft => { sent.push(draft); return reply(draft) }, changed: state => states.push(state), saved: () => {}})
  return {saver, sent, states}
}

describe('autosave', () => {
  beforeEach(() => { vi.useFakeTimers() })
  afterEach(() => { vi.useRealTimers() })

  it('writes the last text once and continues from its version', async () => {
    let version = 0
    const {saver, sent, states} = setup(async () => ({id: 'a', stamp: 'v' + ++version, changed: 0}))
    saver.edit('h'); saver.edit('he'); saver.edit('hey')
    await vi.advanceTimersByTimeAsync(600)
    saver.edit('hey!')
    await vi.advanceTimersByTimeAsync(600)
    expect(sent).toEqual([{id: '', text: 'hey', base: ''}, {id: 'a', text: 'hey!', base: 'v1'}])
    expect(states.at(-1)).toBe('saved')
    expect(saver.dirty()).toBe(false)
  })

  it('does not wait for the end of long typing', async () => {
    const {saver, sent} = setup(async () => ({id: 'a', stamp: 'v', changed: 0}))
    for (let i = 1; i <= 40; ++i) { saver.edit('x'.repeat(i)); await vi.advanceTimersByTimeAsync(100) }
    expect(sent.length).toBeGreaterThan(0)
  })

  it('never has two writes at once and keeps what was typed during a write', async () => {
    let running = 0, most = 0
    const {saver, sent} = setup(async () => {
      most = Math.max(most, ++running)
      await new Promise(resolve => setTimeout(resolve, 1000))
      --running
      return {id: 'a', stamp: 'v' + sent.length, changed: 0}
    })
    saver.edit('one')
    await vi.advanceTimersByTimeAsync(700)
    saver.edit('two')
    await vi.advanceTimersByTimeAsync(5000)
    expect(most).toBe(1)
    expect(sent.map(draft => [draft.id, draft.text])).toEqual([['', 'one'], ['a', 'two']])
  })

  it('stays unsaved after a refusal', async () => {
    const {saver, states} = setup(async () => { throw new Error('conflict') })
    saver.edit('mine')
    await vi.advanceTimersByTimeAsync(600)
    expect(states.at(-1)).toBe('failed')
    expect(saver.dirty()).toBe(true)
    expect(await saver.flush()).toBe(false)
    expect(saver.draft().text).toBe('mine')
  })
})
