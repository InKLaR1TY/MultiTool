export interface Copy {path: string, modified: number, created: number}
export interface Group {size: number, files: Copy[]}
export type KeepRule = 'newest' | 'oldest' | 'shortest'

const natural = new Intl.Collator(undefined, {numeric: true, sensitivity: 'base'})

export function kept(group: Group, rule: KeepRule): Copy {
  const better = (a: Copy, b: Copy) => (rule === 'shortest' ? a.path.length - b.path.length : rule === 'newest' ? b.modified - a.modified : a.modified - b.modified)
    || a.path.length - b.path.length || natural.compare(a.path, b.path)
  return group.files.reduce((best, file) => better(file, best) < 0 ? file : best)
}

export const chooseCopies = (groups: Group[], rule: KeepRule) => new Set(groups.flatMap(group => {
  const stays = kept(group, rule)
  return group.files.filter(file => file !== stays).map(file => file.path)
}))

export function keepOne(groups: Group[], chosen: Set<string>) {
  let fixed = 0
  for (const group of groups) {
    if (group.files.some(file => !chosen.has(file.path))) continue
    chosen.delete(kept(group, 'newest').path)
    ++fixed
  }
  return fixed
}

export function removal(groups: Group[], chosen: Set<string>) {
  const side = (group: Group, remove: boolean) => group.files.filter(file => chosen.has(file.path) === remove).map(file => ({path: file.path, size: group.size, modified: file.modified}))
  return groups.map(group => ({keep: side(group, false), remove: side(group, true)})).filter(group => group.remove.length)
}

export function without(groups: Group[], removed: Iterable<string>): Group[] {
  const gone = new Set(removed)
  return groups.map(group => ({...group, files: group.files.filter(file => !gone.has(file.path))})).filter(group => group.files.length > 1)
}
