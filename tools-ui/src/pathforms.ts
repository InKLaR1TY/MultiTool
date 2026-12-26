import {folderOf, nameOf, parts} from './filenames'

export interface Place {path: string, directory: boolean, exists: boolean, unc: string, short: string}
export const forms = ['windows', 'quoted', 'escaped', 'slash', 'unix', 'wsl', 'url', 'name', 'stem', 'folder', 'unc', 'short'] as const
export type Form = typeof forms[number]

const encoded = (path: string) => path.split('/').map((part, index) => index === 0 && /^[A-Za-z]:$/.test(part) ? part : encodeURIComponent(part)).join('/')

export function formed(place: Place, form: Form): string {
  const {path} = place, slash = path.replace(/\\/g, '/'), drive = /^([A-Za-z]):\/?(.*)$/.exec(slash)
  const inside = /^\/\/(?:wsl\$|wsl\.localhost)\/[^/]+(\/.*)?$/i.exec(slash)
  if (form === 'quoted') return `"${path}"`
  if (form === 'escaped') return JSON.stringify(path)
  if (form === 'slash') return slash
  if (form === 'unix') return drive ? `/${drive[1].toLowerCase()}/${drive[2]}` : slash
  if (form === 'wsl') return inside ? inside[1] || '/' : drive ? `/mnt/${drive[1].toLowerCase()}/${drive[2]}` : ''
  if (form === 'url') return slash.startsWith('//') ? 'file:' + encoded(slash) : 'file:///' + encoded(slash)
  if (form === 'name') return nameOf(path)
  if (form === 'stem') return place.directory ? nameOf(path) : parts(nameOf(path)).stem
  if (form === 'folder') return folderOf(path)
  if (form === 'unc' || form === 'short') return place[form]
  return path
}
