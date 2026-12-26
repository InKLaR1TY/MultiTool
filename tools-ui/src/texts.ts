import {currentLanguage, t} from '../../studio-ui/src/i18n'
import {CallError} from './tool'

export type Strings = {ru: Record<string, string>, en: Record<string, string>}
type Values = Record<string, string | number>

export function texts(strings: Strings) {
  const own = (key: string, values: Values = {}) => {
    const line = strings[currentLanguage()][key] ?? strings.en[key]
    return line === undefined ? t(key, values) : line.replace(/\{(\w+)\}/g, (match, name: string) => String(values[name] ?? match))
  }
  const plural = (key: string, count: number) => {
    const rule = new Intl.PluralRules(currentLanguage()).select(count)
    return own(`${key}.${rule === 'one' || rule === 'few' ? rule : 'many'}`, {n: number(count)})
  }
  const error = (problem: unknown) => {
    if (!(problem instanceof CallError)) return t('tools.error.failed') + ` (${String(problem)})`
    const line = own(problem.key)
    const text = line !== problem.key ? line : problem.text || t('tools.error.failed')
    if (text.includes('%1')) return text.replace('%1', () => problem.detail)
    return problem.detail ? `${text} (${problem.detail})` : text
  }
  return Object.assign(own, {plural, error})
}

export type Texts = ReturnType<typeof texts>

export const common = texts({ru: {}, en: {}})

export const number = (value: number, digits = 0) =>
  new Intl.NumberFormat(currentLanguage(), {maximumFractionDigits: digits}).format(value)

const units = {ru: ['Б', 'КБ', 'МБ', 'ГБ', 'ТБ'], en: ['B', 'KB', 'MB', 'GB', 'TB']}

export function size(bytes: number): string {
  const power = bytes < 1024 ? 0 : Math.min(4, Math.floor(Math.log2(bytes) / 10))
  const value = bytes / 1024 ** power
  return `${number(value, power && value < 100 ? 1 : 0)} ${units[currentLanguage()][power]}`
}
