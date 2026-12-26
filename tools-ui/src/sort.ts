import {dateParts, folderOf, joined, nameOf, parts} from './filenames'
import type {DateSource, FileItem} from './rename'

const groups: Record<string, string> = {
  pictures: 'jpg jpeg jpe png gif bmp webp avif heic heif tif tiff svg ico psd raw dng cr2 cr3 nef arw orf rw2 raf jxl',
  video: 'mp4 m4v mov mkv avi webm wmv flv mpg mpeg 3gp mts m2ts vob ogv',
  audio: 'mp3 m4a aac flac wav ogg oga opus wma aiff aif mid midi ape alac amr',
  documents: 'pdf doc docx docm dot dotx rtf odt txt md xls xlsx xlsm ods csv tsv ppt pptx pps ppsx odp epub fb2 mobi azw3 djvu xps pages numbers key',
  archives: 'zip 7z rar tar gz tgz bz2 xz zst cab iso img',
  programs: 'exe msi msix appx bat cmd ps1 jar apk'
}
const kindOf = new Map(Object.entries(groups).flatMap(([kind, list]) => list.split(' ').map(extension => [extension, kind] as const)))
export const fileKind = (name: string) => kindOf.get(parts(name).extension.toLowerCase()) ?? 'other'
export const dateFormats = ['YYYY', 'YYYY\\MM', 'YYYY-MM', 'YYYY-MM-DD', 'YYYY\\MM\\DD']

export interface SortOptions {by: 'type' | 'extension' | 'date', date: DateSource, format: string, names: Record<string, string>, none: string}

export function subfolder(item: FileItem, options: SortOptions) {
  const name = nameOf(item.path)
  if (options.by === 'type') return options.names[fileKind(name)]
  if (options.by === 'extension') return parts(name).extension.toUpperCase().trim() || options.none
  const taken = options.date === 'taken' && item.taken ? new Date(item.taken) : undefined
  return dateParts(taken ?? new Date(options.date === 'created' ? item.created : item.modified), options.format)
}

export function baseOf(path: string, roots: string[]) {
  const upper = path.toUpperCase()
  const root = roots.filter(item => upper.startsWith(joined(item, '').toUpperCase())).sort((a, b) => b.length - a.length)[0]
  return root ?? folderOf(path)
}
