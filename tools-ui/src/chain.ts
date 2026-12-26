import type {Data, Value} from './kit'

export interface Step {action: string, params: Data}
export interface Param {id: string, type: string, choices: Value[] | null, value: Value, min: number | null, max: number | null, unit: string, required: boolean}
export interface ActionInfo {id: string, title: string, group: string, accepts: string, together: boolean, fileTypes: string[], hint: string, params: Param[], icon?: string, line?: string, folder?: string, hash?: string}
export interface Target {id: string, media: string, from: string[]}
export interface Verdict {step: number, key: string, text: string, detail: string, types: string[]}

export const takes = (action: ActionInfo, type: string) => !type || !action.fileTypes.length || action.fileTypes.includes('*') || action.fileTypes.includes(type)
export const fitting = (actions: ActionInfo[], accepts: string, type: string) => actions.filter(action => action.accepts === accepts && takes(action, type))
export const targetsFrom = (targets: Target[], type: string) => type ? targets.filter(target => target.from.includes(type) || target.id === type) : targets

export function usualParams(action: ActionInfo): Data {
  return Object.fromEntries(action.params.filter(param => param.value !== null).map(param => [param.id, param.value]))
}

export function moved<T>(items: T[], index: number, by: number): T[] {
  const to = index + by
  if (to < 0 || to >= items.length) return items
  const next = [...items]
  next.splice(to, 0, ...next.splice(index, 1))
  return next
}

export const readInt = (text: string, param: Pick<Param, 'min' | 'max'>): number | undefined => {
  if (!/^-?\d{1,9}$/.test(text.trim())) return undefined
  const value = Number(text)
  return (param.min === null || value >= param.min) && (param.max === null || value <= param.max) ? value : undefined
}
