const catalogs = import.meta.glob<Record<string, string>>('../../assets/i18n/*.json', {eager: true, import: 'default'})

const load = (code: string): Record<string, string> => Object.assign({}, ...Object.entries(catalogs)
  .filter(([path]) => path.endsWith(`/${code}.json`) || path.endsWith(`.${code}.json`)).map(([, catalog]) => catalog))
export const titles: Record<string, Record<string, string>> = {en: load('en'), ru: load('ru')}
let language: 'ru' | 'en' = 'ru'

export function selectLanguage(value: string) {
  language = value === 'en' ? 'en' : 'ru'
}

export const interfaceLanguage = (setting: unknown, system: string) => setting === 'system' ? system : String(setting)

export const currentLanguage = () => language

export const known = (key: string) => Object.hasOwn(titles[language], key) || Object.hasOwn(titles.en, key)

export function t(key: string, replacements: Record<string, string | number> = {}): string {
  const title = Object.hasOwn(titles[language], key) ? titles[language][key] : Object.hasOwn(titles.en, key) ? titles.en[key] : key
  return title.replace(/\{(\w+)\}/g, (match, name: string) => String(replacements[name] ?? match))
}

export const s = (key: string, replacements?: Record<string, string | number>) => t('studio.' + key, replacements)

export const decimal = (value: number, digits = 1) => value.toFixed(digits).replace('.', language === 'ru' ? ',' : '.')

export function plural(key: string, count: number): string {
  const rule = new Intl.PluralRules(language).select(count)
  return s(`${key}.${rule === 'one' || rule === 'few' ? rule : 'many'}`, {n: count})
}
