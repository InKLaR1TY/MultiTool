export const placeholders: Record<string, string[]> = {
  files: ['{file}', '{files}', '{folder}', '{name}', '{stem}', '{ext}', '{date}', '{time}'],
  text: ['{text}', '{date}', '{time}'],
  none: ['{date}', '{time}']
}
export const linesOf = (text: string) => text.split(/\r?\n/).filter(line => line !== '')
export const typesOf = (text: string) => [...new Set(text.toLowerCase().split(/[\s,;]+/).map(type => type.replace(/^\*?\./, '')).filter(Boolean))]
export const throughShell = (program: string) => /(^|[\\/])cmd\.exe$|\.(bat|cmd)$/i.test(program)
export const isScript = (path: string) => !/\.(exe|com|bat|cmd)$/i.test(path)

const quoted = (value: string) => /[\s"]/.test(value) || !value ? `"${value.replace(/"/g, '\\"')}"` : value
export function shownCommand(program: string, args: string[], sample: Record<string, string>) {
  const fill = (value: string) => value.replace(/\{(file|files|folder|name|stem|ext|text|date|time)\}/g, (_, key: string) => sample[key] ?? '')
  return [program, ...args.map(fill)].map(quoted).join(' ')
}
