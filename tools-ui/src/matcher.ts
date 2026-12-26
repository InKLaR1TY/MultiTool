import type {FileItem, Renamed, RenameOptions} from './rename'

export interface Helper {
  onmessage: ((event: {data: Renamed[]}) => void) | null
  onerror: ((event: {message?: string}) => void) | null
  postMessage(data: {items: FileItem[], options: RenameOptions}): void
  terminate(): void
}

export type Matched = {names: Renamed[]} | {error: 'slow' | 'failed'} | undefined

export function matcher(spawn: () => Helper, limit = 3000) {
  let helper: Helper | undefined, finish: ((result: Matched) => void) | undefined
  let timer: ReturnType<typeof setTimeout> | undefined
  const settle = (result: Matched, stop: boolean) => {
    clearTimeout(timer)
    if (stop) {
      helper?.terminate()
      helper = undefined
    }
    const done = finish
    finish = undefined
    done?.(result)
  }
  const cancel = () => settle(undefined, !!finish)
  return {
    cancel,
    stop: () => settle(undefined, true),
    run: (items: FileItem[], options: RenameOptions) => {
      cancel()
      return new Promise<Matched>(resolve => {
        finish = resolve
        try {
          helper ??= spawn()
          helper.onmessage = event => settle({names: event.data}, false)
          helper.onerror = () => settle({error: 'failed'}, true)
          timer = setTimeout(() => settle({error: 'slow'}, true), limit)
          helper.postMessage({items, options})
        } catch {
          settle({error: 'failed'}, true)
        }
      })
    }
  }
}
