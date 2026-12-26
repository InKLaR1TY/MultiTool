export interface DraftOptions<F> {
  store(id: string, text: string, file: F): Promise<unknown>
  forget(id: string): Promise<unknown>
  leave(id: string): Promise<unknown>
  unsaved(flag: boolean, store: () => Promise<boolean>): void
  problem(error?: unknown): void
  delay?(size: number): number
}

export const newDraftId = () => Array.from(crypto.getRandomValues(new Uint8Array(16)), byte => byte.toString(16).padStart(2, '0')).join('')

export function draftKeeper<F>(options: DraftOptions<F>) {
  const delay = options.delay ?? (size => size < 100000 ? 400 : size < 1000000 ? 1000 : 3000)
  let id = newDraftId(), value: {text: string, file: F} | undefined, stored = false
  let version = 0, written = 0, timer: ReturnType<typeof setTimeout> | undefined, busy: Promise<boolean> | undefined
  const step = async () => {
    const mine = version, state = value
    try {
      if (state) {
        stored = true
        await options.store(id, state.text, state.file)
      } else if (stored) {
        await options.forget(id)
        stored = false
      }
      written = mine
      if (mine === version) options.unsaved(false, flush)
      options.problem()
      return true
    } catch (error) {
      options.problem(error)
      return false
    }
  }
  const work = async () => {
    while (written !== version) if (!await step()) return false
    return true
  }
  const flush = (): Promise<boolean> => {
    clearTimeout(timer)
    if (busy) return busy
    if (written === version) return Promise.resolve(true)
    const mine = work().finally(() => { if (busy === mine) busy = undefined })
    return busy = mine
  }
  const start = (next: string, exists: boolean) => {
    clearTimeout(timer)
    if (stored && next !== id) void options.leave(id).catch(() => {})
    id = next
    stored = exists
    value = undefined
    version = written = 0
    options.unsaved(false, flush)
  }
  return {
    flush, start,
    id: () => id,
    change(text: string | undefined, file: F) {
      if (text === undefined && !value && !stored) return
      value = text === undefined ? undefined : {text, file}
      ++version
      options.unsaved(!!value, flush)
      clearTimeout(timer)
      timer = setTimeout(() => void flush(), delay(text?.length ?? 0))
    },
    stop: () => clearTimeout(timer)
  }
}
