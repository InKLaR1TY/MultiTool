export interface Snippet {base?: string, id: string, name: string, group: string, text: string}

const pattern = /\{\{(?:date|time|clipboard|cursor|field:[^{}\n]+)\}\}|\{(date|time|clipboard|cursor|field:([^{}\n]+))\}/g

export function needs(text: string): {fields: string[], clipboard: boolean} {
  const fields = new Set<string>()
  let clipboard = false
  for (const [, name, field] of text.matchAll(pattern)) {
    if (field?.trim()) fields.add(field.trim())
    if (name === 'clipboard') clipboard = true
  }
  return {fields: [...fields], clipboard}
}

export function expand(text: string, values: {now: Date, language: string, clipboard?: string, fields?: Record<string, string>}): {text: string, left: number} {
  let result = '', from = 0, cursor = -1
  for (const found of text.matchAll(pattern)) {
    const [whole, name, field] = found
    result += text.slice(from, found.index)
    from = found.index + whole.length
    if (!name) result += whole.slice(1, -1)
    else if (name === 'date') result += new Intl.DateTimeFormat(values.language, {day: '2-digit', month: '2-digit', year: 'numeric'}).format(values.now)
    else if (name === 'time') result += new Intl.DateTimeFormat(values.language, {hour: '2-digit', minute: '2-digit'}).format(values.now)
    else if (name === 'clipboard') result += values.clipboard ?? ''
    else if (name === 'cursor') { if (cursor < 0) cursor = result.length }
    else result += values.fields && Object.hasOwn(values.fields, field.trim()) ? values.fields[field.trim()] : ''
  }
  result += text.slice(from)
  if (cursor < 0) return {text: result, left: 0}
  const after = result.slice(cursor).replace(/\r\n/g, '\n')
  return {text: result, left: [...new Intl.Segmenter(values.language).segment(after)].length}
}

export function matches(snippets: readonly Snippet[], query: string, group: string | undefined): Snippet[] {
  const words = query.toLowerCase().split(/\s+/).filter(Boolean)
  const rank = (item: Snippet) => {
    const name = item.name.toLowerCase(), all = `${name}\n${item.group}\n${item.text}`.toLowerCase()
    if (!words.every(word => all.includes(word))) return -1
    return words.length && name.startsWith(words[0]) ? 2 : words.every(word => name.includes(word)) ? 1 : 0
  }
  return snippets.filter(item => group === undefined || item.group === group).map(item => ({item, rank: rank(item)})).filter(entry => entry.rank >= 0)
    .sort((a, b) => b.rank - a.rank || a.item.name.localeCompare(b.item.name)).map(entry => entry.item)
}

export const groupsOf = (snippets: readonly Snippet[]) => [...new Set(snippets.map(item => item.group).filter(Boolean))].sort((a, b) => a.localeCompare(b))
export const suggestedName = (text: string) => (text.split('\n').map(line => line.trim()).find(Boolean) ?? '').slice(0, 60).trim()
