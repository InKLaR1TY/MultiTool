import type {Draft, Saved} from './autosave'

export interface StoredDraft extends Draft {key: string}

export function remover(options: {current(): string, open(id: string): Promise<void>, discard(id: string): Promise<void>}) {
  let busy = false
  return async (id: string) => {
    if (busy || !id) return
    busy = true
    try {
      if (options.current() !== id) await options.open(id)
      if (options.current() === id) await options.discard(id)
    } finally { busy = false }
  }
}

export async function recoverDraft(draft: Draft, notes: {save(draft: Draft): Promise<Saved>, read(id: string): Promise<{text: string}>}): Promise<string> {
  try { return (await notes.save(draft)).id } catch (error) {
    if (!draft.id) throw error
    const there = await notes.read(draft.id).catch(() => undefined)
    return there?.text === draft.text ? draft.id : (await notes.save({id: '', text: draft.text, base: ''})).id
  }
}

export function draftKeeper(options: {save(draft: StoredDraft): Promise<unknown>, drop(key: string): Promise<unknown>, fail(error: unknown): void, key: string}) {
  let {key} = options, kept = false, queue = Promise.resolve()
  const next = (work: () => Promise<unknown>) => { queue = queue.then(work).then(() => {}, options.fail) }
  return {
    adopt: (own: string) => { key = own; kept = true },
    keep: (draft: Draft) => {
      const name = key
      kept = true
      next(() => options.save({...draft, key: name}))
    },
    drop: () => {
      if (!kept) return
      const name = key
      kept = false
      next(() => options.drop(name))
    },
    settled: () => queue
  }
}
