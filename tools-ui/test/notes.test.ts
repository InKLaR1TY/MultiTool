import {describe, expect, it, vi} from 'vitest'
import {autosave, type Draft} from '../src/autosave'
import {draftKeeper, recoverDraft, remover} from '../src/notes'

const saved = (id: string) => ({id, stamp: 's', changed: 0})

describe('deleting a note', () => {
  it('deletes the note that was asked for or nothing', async () => {
    let current = 'a'
    const gone: string[] = []
    const remove = remover({current: () => current, open: async id => { if (id !== 'missing') current = id }, discard: async id => { gone.push(id); current = '' }})
    await remove('missing')
    expect([current, gone]).toEqual(['a', []])
    await remove('b')
    expect(gone).toEqual(['b'])
    await remove('')
    expect(gone).toEqual(['b'])
  })

  it('ignores a second call while the first one runs', async () => {
    let current = 'a', finish = () => {}
    const gone: string[] = []
    const remove = remover({current: () => current, open: async id => { current = id }, discard: async id => { gone.push(id); await new Promise<void>(resolve => { finish = resolve }); current = 'next' }})
    const first = remove('a')
    await remove('next')
    finish()
    await first
    expect(gone).toEqual(['a'])
    void remove('next')
    expect(gone).toEqual(['a', 'next'])
  })
})

describe('an unsaved text', () => {
  const draft: Draft = {id: 'n', text: 'mine', base: 'old'}

  it('goes to its note, or to a new one after a conflict', async () => {
    expect(await recoverDraft(draft, {save: async () => saved('n'), read: async () => ({text: ''})})).toBe('n')
    const save = vi.fn(async (next: Draft) => { if (next.id) throw new Error('conflict'); return saved('new') })
    expect(await recoverDraft(draft, {save, read: async () => ({text: 'other'})})).toBe('new')
    expect(await recoverDraft(draft, {save, read: async () => ({text: 'mine'})})).toBe('n')
    await expect(recoverDraft(draft, {save: async () => { throw new Error('disk') }, read: async () => { throw new Error('disk') }})).rejects.toThrow('disk')
  })

  it('stays unsaved in the editor until it is written', async () => {
    let works = false
    const saver = autosave({save: async () => { if (!works) throw new Error('disk'); return saved('n') }, changed: () => {}, saved: () => {}})
    saver.open(draft, true)
    expect(saver.dirty()).toBe(true)
    expect(await saver.flush()).toBe(false)
    expect(saver.draft()).toEqual(draft)
    works = true
    expect(await saver.flush()).toBe(true)
    expect(saver.dirty()).toBe(false)
  })

  it('is kept in order and dropped only when there is something to drop', async () => {
    const log: string[] = []
    const keeper = draftKeeper({key: 'k', save: async next => { await Promise.resolve(); log.push(next.key + ' ' + next.text) }, drop: async key => { log.push('drop ' + key) }, fail: () => {}})
    keeper.drop()
    keeper.keep(draft)
    keeper.drop()
    keeper.drop()
    keeper.adopt('old')
    keeper.drop()
    await keeper.settled()
    expect(log).toEqual(['k mine', 'drop k', 'drop old'])
  })
})
