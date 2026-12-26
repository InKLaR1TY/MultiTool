export interface Draft {id: string, text: string, base: string}
export interface Saved {id: string, stamp: string, changed: number}
export type SaveState = 'saved' | 'waiting' | 'failed'

export function autosave(options: {save(draft: Draft): Promise<Saved>, changed(state: SaveState, error?: unknown): void, saved(note: Saved, created: boolean): void, delay?: number, longest?: number}) {
  const delay = options.delay ?? 500, longest = options.longest ?? 3000
  let draft: Draft = {id: '', text: '', base: ''}
  let written: string | undefined = '', since = 0, timer: ReturnType<typeof setTimeout> | undefined, busy: Promise<boolean> | undefined
  const dirty = () => draft.text !== written
  const attempt = async (): Promise<boolean> => {
    const mine = draft, text = mine.text
    try {
      const note = await options.save({...mine})
      const created = !mine.id
      mine.id = note.id
      mine.base = note.stamp
      if (mine === draft) {
        written = text
        since = 0
        options.changed(dirty() ? 'waiting' : 'saved')
      }
      options.saved(note, created)
      return true
    } catch (error) {
      if (mine === draft) options.changed('failed', error)
      return false
    }
  }
  const flush = async (): Promise<boolean> => {
    clearTimeout(timer)
    while (busy) await busy
    while (dirty()) {
      busy = attempt()
      const good = await busy
      busy = undefined
      if (!good) return false
    }
    return true
  }
  return {
    flush, dirty,
    draft: () => ({...draft}),
    open: (next: Draft, unsaved = false) => {
      clearTimeout(timer)
      draft = {...next}
      written = unsaved ? undefined : next.text
      since = 0
    },
    edit: (text: string) => {
      draft.text = text
      clearTimeout(timer)
      if (!dirty()) return
      since ||= Date.now()
      options.changed('waiting')
      timer = setTimeout(() => void flush(), Math.max(0, Math.min(delay, since + longest - Date.now())))
    },
    stop: () => clearTimeout(timer)
  }
}
