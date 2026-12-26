import type {Data} from '../../studio-ui/src/model'

export interface FileType {title: string, patterns: string[]}
export interface ChooseOptions {folder?: boolean, many?: boolean, types?: FileType[]}
export interface SaveOptions {name?: string, types?: FileType[]}

export interface ToolContext {
  readonly files: string[]
  readonly text: string
  readonly params: Data
  readonly settings: Data
  readonly saved: Data
  call<T = Data>(name: string, input?: Data, onProgress?: (data: Data) => void, signal?: AbortSignal): Promise<T>
  copy(text: string, secret?: boolean): Promise<void>
  chooseFiles(options?: ChooseOptions): Promise<string[]>
  chooseSave(options?: SaveOptions): Promise<string | undefined>
  showFile(path: string): Promise<void>
  dropped(files: FileList): Promise<string[]>
  save(state: Data): void
  unsaved(flag: boolean, store?: () => Promise<unknown>): void
}

export interface Tool {
  id: string
  mount(root: HTMLElement, context: ToolContext): void | (() => void)
}

export class CallError extends Error {
  constructor(readonly key: string, readonly detail = '', readonly text = '') {
    super(detail ? `${key} (${detail})` : key)
  }

  get cancelled() { return this.key === 'tools.error.cancelled' }
}
