export interface JsonNode {
  kind: 'object' | 'array' | 'string' | 'number' | 'word'
  raw: string
  keys?: string[]
  items?: JsonNode[]
}

export class PlaceError extends Error {
  constructor(readonly code: string, readonly offset: number, readonly found = '') { super(code) }
}

export interface JsonStats {values: number, keys: number, depth: number, repeated: string[]}

const deepest = 1000
const space = (code: number) => code === 32 || code === 10 || code === 13 || code === 9
const wordStart = /[A-Za-z_$\p{L}]/u
const numberLike = /[-+.\w]*/y, wordLike = /[\p{L}\w$]*/uy

export function place(text: string, offset: number) {
  const before = text.slice(0, offset).split(/\r\n|\r|\n/)
  return {line: before.length, column: [...before.at(-1)!].length + 1}
}

class Reader {
  at = 0
  constructor(readonly text: string) {}

  skip() {
    while (this.at < this.text.length && space(this.text.charCodeAt(this.at))) ++this.at
    if (this.at === 0 && this.text.charCodeAt(0) === 0xFEFF) { ++this.at; this.skip() }
  }

  fail(code: string, offset = this.at): never {
    throw new PlaceError(code, offset, this.text.slice(offset, offset + 1))
  }

  match(pattern: RegExp): string {
    pattern.lastIndex = this.at
    return pattern.exec(this.text)![0]
  }

  string(): string {
    const start = this.at++
    for (;;) {
      const code = this.text.charCodeAt(this.at)
      if (Number.isNaN(code)) this.fail('string_end', start)
      if (code === 34) { ++this.at; return this.text.slice(start, this.at) }
      if (code < 32) this.fail(code === 10 || code === 13 ? 'string_line' : 'control')
      if (code === 92) {
        const next = this.text[this.at + 1]
        if (next === 'u') {
          if (!/^[0-9a-fA-F]{4}$/.test(this.text.slice(this.at + 2, this.at + 6))) this.fail('escape')
          this.at += 6
        } else if (next && '"\\/bfnrt'.includes(next)) this.at += 2
        else this.fail('escape')
      } else ++this.at
    }
  }

  value(depth: number): JsonNode {
    this.skip()
    if (depth > deepest) this.fail('deep')
    const first = this.text[this.at]
    if (first === undefined) this.fail('end')
    if (first === '{' || first === '[') return this.container(first === '{', depth)
    if (first === '"') return {kind: 'string', raw: this.string()}
    if (first === "'" || first === '“' || first === '”' || first === '«') this.fail('quote')
    if (first === '/' || first === '#') this.fail('comment')
    if (first === '-' || first === '+' || first === '.' || first >= '0' && first <= '9') {
      const raw = this.match(numberLike)
      if (!/^-?(0|[1-9]\d*)(\.\d+)?([eE][-+]?\d+)?$/.test(raw)) this.fail('number')
      this.at += raw.length
      return {kind: 'number', raw}
    }
    if (wordStart.test(first)) {
      const raw = this.match(wordLike)
      if (raw !== 'true' && raw !== 'false' && raw !== 'null') throw new PlaceError('word', this.at, raw)
      this.at += raw.length
      return {kind: 'word', raw}
    }
    this.fail('value')
  }

  container(named: boolean, depth: number): JsonNode {
    const start = this.at++, close = named ? '}' : ']'
    const keys: string[] = [], items: JsonNode[] = []
    const node: JsonNode = named ? {kind: 'object', raw: '', keys, items} : {kind: 'array', raw: '', items}
    this.skip()
    if (this.text[this.at] === close) { ++this.at; return node }
    for (;;) {
      this.skip()
      const next = this.text[this.at]
      if (next === undefined) this.fail('open', start)
      if (items.length && next === close) this.fail('trailing')
      if (next === ',') this.fail('comma_extra')
      if (named) {
        if (next === "'" || next === '“' || next === '”' || next === '«') this.fail('quote')
        if (next === '/' || next === '#') this.fail('comment')
        if (next !== '"') this.fail('key')
        keys.push(this.string())
        this.skip()
        if (this.text[this.at] !== ':') this.fail('colon')
        ++this.at
      }
      items.push(this.value(depth + 1))
      this.skip()
      const after = this.text[this.at]
      if (after === close) { ++this.at; return node }
      if (after === undefined) this.fail('open', start)
      if (after !== ',') this.fail(after === '/' || after === '#' ? 'comment' : after === '}' || after === ']' ? 'bracket' : 'comma')
      ++this.at
    }
  }
}

export function readJson(text: string): JsonNode {
  const reader = new Reader(text)
  const node = reader.value(0)
  reader.skip()
  if (reader.at < text.length) reader.fail(text[reader.at] === '/' || text[reader.at] === '#' ? 'comment' : 'extra')
  return node
}

export interface Document {node: JsonNode, lines: boolean}

export function readDocument(text: string): Document {
  let failure: unknown
  try {
    return {node: readJson(text), lines: false}
  } catch (error) {
    failure = error
  }
  const rows = text.split('\n')
  const filled = rows.filter(row => row.trim())
  if (filled.length < 2) throw failure
  const items: JsonNode[] = []
  let offset = 0
  for (const row of rows) {
    if (row.trim()) {
      try {
        items.push(readJson(row))
      } catch (error) {
        if (items.length && error instanceof PlaceError && /^\s*[[{]/.test(filled[0]) && /^\s*[[{]/.test(row))
          throw new PlaceError(error.code, error.offset + offset, error.found)
        throw failure
      }
    }
    offset += row.length + 1
  }
  return {node: {kind: 'array', raw: '', items}, lines: true}
}

export const decoded = (raw: string): string => JSON.parse(raw) as string

export function writeJson(node: JsonNode, indent: string, sort = false): string {
  const out: string[] = []
  const write = (item: JsonNode, pad: string) => {
    if (!item.items) { out.push(item.raw); return }
    const [open, close] = item.keys ? '{}' : '[]'
    if (!item.items.length) { out.push(open + close); return }
    const inner = pad + indent, line = indent && '\n'
    const order = item.items.map((_, index) => index)
    if (sort && item.keys) {
      const names = item.keys.map(decoded)
      order.sort((a, b) => names[a] < names[b] ? -1 : names[a] > names[b] ? 1 : a - b)
    }
    out.push(open)
    order.forEach((index, position) => {
      out.push(position ? ',' + line : line, indent && inner)
      if (item.keys) out.push(item.keys[index], indent ? ': ' : ':')
      write(item.items![index], inner)
    })
    out.push(line, indent && pad, close)
  }
  write(node, '')
  return out.join('')
}

export const writeLines = (node: JsonNode, sort = false) =>
  (node.kind === 'array' ? node.items! : [node]).map(item => writeJson(item, '', sort)).join('\n')

export function jsonStats(node: JsonNode): JsonStats {
  const stats: JsonStats = {values: 0, keys: 0, depth: 0, repeated: []}
  const repeated = new Set<string>()
  const visit = (item: JsonNode, depth: number) => {
    ++stats.values
    if (!item.items) return
    stats.depth = Math.max(stats.depth, depth + 1)
    if (item.keys) {
      stats.keys += item.keys.length
      const seen = new Set<string>()
      for (const raw of item.keys) {
        const name = decoded(raw)
        if (seen.has(name)) repeated.add(name)
        seen.add(name)
      }
    }
    for (const child of item.items) visit(child, depth + 1)
  }
  visit(node, 0)
  stats.repeated = [...repeated]
  return stats
}

export const step = (parent: JsonNode, index: number) => {
  if (!parent.keys) return `[${index}]`
  const name = decoded(parent.keys[index])
  return /^[A-Za-z_$][\w$]*$/.test(name) ? '.' + name : `[${JSON.stringify(name)}]`
}

export interface TreeRow {node: JsonNode, name: string, path: string, depth: number, open: boolean, parent: number, position: number, siblings: number}

export function treeRows(root: JsonNode, closed: ReadonlySet<JsonNode>): TreeRow[] {
  const rows: TreeRow[] = []
  const visit = (node: JsonNode, name: string, path: string, depth: number, parent: number, position: number, siblings: number) => {
    const open = !!node.items?.length && !closed.has(node)
    const mine = rows.length
    rows.push({node, name, path, depth, open, parent, position, siblings})
    if (open) node.items!.forEach((child, index) =>
      visit(child, node.keys ? decoded(node.keys[index]) : String(index), path + step(node, index), depth + 1, mine, index + 1, node.items!.length))
  }
  visit(root, '$', '$', 0, -1, 1, 1)
  return rows
}

export function farNodes(root: JsonNode, depth: number): Set<JsonNode> {
  const found = new Set<JsonNode>()
  const visit = (node: JsonNode, level: number) => {
    if (!node.items?.length) return
    if (level >= depth) found.add(node)
    node.items.forEach(child => visit(child, level + 1))
  }
  visit(root, 0)
  return found
}
