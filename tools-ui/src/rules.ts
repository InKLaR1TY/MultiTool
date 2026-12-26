import {nameOf} from './filenames'
import type {FileItem} from './rename'
import type {Value} from './kit'

export type Action = 'move' | 'copy' | 'recycle'
export interface Rule {name: string, on: boolean, folder: string, nested: boolean, masks: string, older: number, larger: number, action: Action, target: string}
export const plainRule = (): Rule => ({name: '', on: true, folder: '', nested: false, masks: '', older: 0, larger: 0, action: 'move', target: ''})

const text = (value: unknown) => typeof value === 'string' ? value : ''
const amount = (value: unknown) => typeof value === 'number' && Number.isFinite(value) && value > 0 ? value : 0
export function readRules(value: Value | undefined): Rule[] {
  if (!Array.isArray(value)) return []
  return value.filter(item => item && typeof item === 'object' && !Array.isArray(item)).map(item => {
    const rule = item as Record<string, unknown>
    const action = rule.action === 'copy' || rule.action === 'recycle' ? rule.action : 'move'
    return {name: text(rule.name), on: rule.on !== false, folder: text(rule.folder), nested: rule.nested === true, masks: text(rule.masks), older: amount(rule.older), larger: amount(rule.larger), action, target: text(rule.target)}
  })
}

const plain = (path: string) => path.replace(/\\+$/, '').toUpperCase()
export function ruleProblem(rule: Rule): '' | 'folder' | 'target' | 'same' | 'condition' {
  if (!rule.folder) return 'folder'
  if (rule.action === 'recycle') return maskList(rule.masks).length || rule.older || rule.larger ? '' : 'condition'
  if (!rule.target) return 'target'
  return plain(rule.target) === plain(rule.folder) ? 'same' : ''
}

const maskList = (masks: string) => masks.split(/[;,\n]/).map(mask => mask.trim()).filter(Boolean)

export function maskFits(name: string, mask: string) {
  const letters = [...name.toUpperCase()], marks = [...mask.toUpperCase()]
  let at = 0, mark = 0, star = -1, kept = 0
  while (at < letters.length) {
    if (mark < marks.length && marks[mark] === '*') { star = mark++; kept = at }
    else if (mark < marks.length && (marks[mark] === '?' || marks[mark] === letters[at])) { at++; mark++ }
    else if (star >= 0) { mark = star + 1; at = ++kept }
    else return false
  }
  while (marks[mark] === '*') mark++
  return mark === marks.length
}

export function ruleFits(rule: Rule, item: FileItem, now: number) {
  const masks = maskList(rule.masks), name = nameOf(item.path)
  return !item.directory && !item.hidden && (!masks.length || masks.some(mask => maskFits(name, mask)))
    && (!rule.older || now - Math.max(item.modified, item.created) >= rule.older * 86400000) && (!rule.larger || item.size > rule.larger * 1024 ** 2)
}

export function matched(rules: Rule[], lists: FileItem[][], now: number) {
  const seen = new Set<string>()
  const found: {rule: number, item: FileItem}[] = []
  rules.forEach((rule, index) => {
    const target = rule.action === 'recycle' ? '' : plain(rule.target) + '\\'
    for (const item of lists[index] ?? []) {
      const key = item.path.toUpperCase()
      if (seen.has(key) || target && key.startsWith(target) || !ruleFits(rule, item, now)) continue
      seen.add(key)
      found.push({rule: index, item})
    }
  })
  return found
}
