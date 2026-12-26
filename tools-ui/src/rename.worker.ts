import {renamed, type FileItem, type RenameOptions} from './rename'

self.onmessage = (event: MessageEvent<{items: FileItem[], options: RenameOptions}>) => self.postMessage(renamed(event.data.items, event.data.options))
