export interface HostLine {raw: string, kind: 'entry' | 'other' | 'wrong', enabled: boolean, address: string, names: string[], comment: string}

const fourPart = /^(25[0-5]|2[0-4]\d|1\d\d|[1-9]?\d)$/

export function validAddress(text: string): boolean {
  const parts = text.split('.')
  if (parts.length === 4 && parts.every(part => fourPart.test(part))) return true
  if (!text.includes(':') || !/^[0-9a-f:.]+$/i.test(text)) return false
  return URL.canParse(`http://[${text}]/`)
}

export const validName = (name: string) => name.length <= 253 && name.split('.').every(part => /^[\w-]{1,63}$/.test(part))

function entry(body: string): Pick<HostLine, 'address' | 'names' | 'comment'> | undefined {
  const mark = body.indexOf('#')
  const words = (mark < 0 ? body : body.slice(0, mark)).trim().split(/\s+/)
  if (words.length < 2 || !validAddress(words[0]) || !words.slice(1).every(validName)) return
  return {address: words[0], names: words.slice(1), comment: mark < 0 ? '' : body.slice(mark + 1).trim()}
}

function parseLine(raw: string): HostLine {
  const text = raw.trim(), off = text.startsWith('#')
  const found = entry(off ? text.replace(/^#+/, '') : text)
  if (found) return {raw, kind: 'entry', enabled: !off, ...found}
  return {raw, kind: !text || off ? 'other' : 'wrong', enabled: false, address: '', names: [], comment: ''}
}

export const parseHosts = (text: string): HostLine[] => text.split('\n').map(parseLine)
export const hostsText = (lines: HostLine[]) => lines.map(line => line.raw).join('\n')

export function lineEnding(text: string): string {
  const windows = text.split('\r\n').length - 1, plain = text.replace(/\r\n/g, '').split('\n').length - 1
  return plain > windows ? '\n' : '\r\n'
}

export const flat = (text: string) => text.replace(/\r\n?/g, '\n')

export function withEndings(before: string, edited: string): string {
  if (flat(before) === flat(edited)) return before
  const old = [...before.matchAll(/([^\r\n]*)(\r\n|\r|\n|$)/g)].map(([, body, end]) => ({body, end}))
  if (old.length > 1 && !old.at(-1)!.body && !old.at(-2)!.end) old.pop()
  const next = flat(edited).split('\n'), ends: (string | undefined)[] = next.map(() => undefined), usual = lineEnding(before)
  let start = 0, tail = 0
  while (start < Math.min(old.length, next.length) && old[start].body === next[start]) { ends[start] = old[start].end; ++start }
  while (tail < Math.min(old.length, next.length) - start && old[old.length - 1 - tail].body === next[next.length - 1 - tail]) {
    ends[next.length - 1 - tail] = old[old.length - 1 - tail].end
    ++tail
  }
  let from = start
  for (let index = start; index < next.length - tail; ++index) {
    const same = old.findIndex((line, at) => at >= from && at < old.length - tail && line.body === next[index])
    if (same < 0) continue
    ends[index] = old[same].end
    from = same + 1
  }
  return next.map((body, index) => index === next.length - 1 ? body : body + (ends[index] || usual)).join('')
}

export function hostLine(line: Pick<HostLine, 'enabled' | 'address' | 'names' | 'comment'>, before = '\r'): HostLine {
  const raw = `${line.enabled ? '' : '# '}${line.address} ${line.names.join(' ')}${line.comment ? ` # ${line.comment}` : ''}${before.endsWith('\r') ? '\r' : ''}`
  return parseLine(raw)
}

export function asBefore(line: HostLine, index: number, original: HostLine[]): HostLine {
  const same = (other?: HostLine) => other?.kind === 'entry' && other.enabled === line.enabled && other.address === line.address && other.comment === line.comment && other.names.join(' ') === line.names.join(' ')
  return same(original[index]) ? original[index] : original.find(same) ?? line
}

export function withLine(lines: HostLine[], line: HostLine): HostLine[] {
  const windows = lineEnding(hostsText(lines)) === '\r\n', end = (text: string) => text.replace(/\r$/, '') + (windows ? '\r' : '')
  const added = parseLine(end(line.raw)), last = lines.at(-1)
  return last && !last.raw.trim() ? [...lines.slice(0, -1), added, last] : [...lines.slice(0, -1), ...last ? [parseLine(end(last.raw))] : [], added, parseLine('')]
}

export const unended = (text: string, original: string) => text.replace(/[\r\n]+$/, '') === original.replace(/[\r\n]+$/, '') ? original : text

export function wrongLine(lines: HostLine[], original: string): number {
  const known = new Set(flat(original).split('\n').map(line => line.trim()))
  return lines.findIndex(line => line.kind === 'wrong' && !known.has(line.raw.trim()))
}

export function lineChanges(before: string, after: string): string[] {
  const count = (text: string) => {
    const lines = new Map<string, number>()
    for (const line of text.split('\n').map(line => line.trim())) if (line) lines.set(line, (lines.get(line) ?? 0) + 1)
    return lines
  }
  const old = count(before), next = count(after)
  const extra = (from: Map<string, number>, to: Map<string, number>, mark: string) =>
    [...from].flatMap(([line, times]) => Array<string>(Math.max(0, times - (to.get(line) ?? 0))).fill(`${mark} ${line}`))
  return [...extra(old, next, '−'), ...extra(next, old, '+')]
}
