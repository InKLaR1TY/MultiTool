import {PlaceError} from './dev-json'

export type XmlPart =
  | {kind: 'text' | 'comment' | 'cdata' | 'instruction' | 'declaration' | 'doctype', raw: string, at: number}
  | {kind: 'element', name: string, at: number, attributes: string[], items: XmlPart[], empty: boolean, keep: boolean}

export interface XmlOptions {indent: string, comments?: boolean}
export interface XmlStats {elements: number, attributes: number, depth: number}

const deepest = 1000
const nameLike = /[:A-Z_a-z\u00C0-\u00D6\u00D8-\u00F6\u00F8-\u02FF\u0370-\u037D\u037F-\u1FFF\u200C\u200D\u2070-\u218F\u2C00-\u2FEF\u3001-\uD7FF\uF900-\uFDCF\uFDF0-\uFFFD\u{10000}-\u{EFFFF}][-.\d\u00B7\u0300-\u036F\u203F\u2040:A-Z_a-z\u00C0-\u00D6\u00D8-\u00F6\u00F8-\u02FF\u0370-\u037D\u037F-\u1FFF\u200C\u200D\u2070-\u218F\u2C00-\u2FEF\u3001-\uD7FF\uF900-\uFDCF\uFDF0-\uFFFD\u{10000}-\u{EFFFF}]*/uy
const blank = /[ \t\r\n]*/y
const known = new Set(['amp', 'lt', 'gt', 'quot', 'apos'])
const blankOnly = (text: string) => /^[ \t\r\n]*$/.test(text)

class Reader {
  at = 0
  doctype = false
  constructor(readonly text: string) {}

  fail(code: string, at = this.at, found = ''): never { throw new PlaceError(code, at, found) }

  match(pattern: RegExp): string {
    pattern.lastIndex = this.at
    const found = pattern.exec(this.text)?.[0] ?? ''
    this.at += found.length
    return found
  }

  until(end: string, code: string): string {
    const start = this.at, stop = this.text.indexOf(end, start)
    if (stop < 0) this.fail(code, start)
    this.at = stop + end.length
    return this.text.slice(start, this.at)
  }

  references(raw: string, at: number) {
    for (const {0: found, index} of raw.matchAll(/&(?:(#x[0-9a-fA-F]+|#\d+|[^\s&;<>"'#]+);)?/g)) {
      const body = found.slice(1, -1)
      if (!body) this.fail('ampersand', at + index)
      if (body[0] !== '#') {
        if (!known.has(body) && !this.doctype) this.fail('entity', at + index, body)
        continue
      }
      const code = body[1] === 'x' ? parseInt(body.slice(2), 16) : Number(body.slice(1))
      if (!(code === 9 || code === 10 || code === 13 || code >= 32 && code < 0xD800 || code > 0xDFFF && code < 0xFFFE || code > 0xFFFF && code <= 0x10FFFF)) this.fail('character', at + index)
    }
  }

  doctypeEnd(): string {
    const start = this.at
    let inside = false
    while (this.at < this.text.length) {
      const rest = this.text[this.at]
      if (rest === '"' || rest === "'") {
        ++this.at
        const stop = this.text.indexOf(rest, this.at)
        if (stop < 0) this.fail('doctype', start)
        this.at = stop + 1
      } else if (this.text.startsWith('<!--', this.at)) this.until('-->', 'comment')
      else if (this.text.startsWith('<?', this.at)) this.until('?>', 'instruction')
      else {
        ++this.at
        if (rest === '[') inside = true
        else if (rest === ']') inside = false
        else if (rest === '>' && !inside) return this.text.slice(start, this.at)
      }
    }
    this.fail('doctype', start)
  }

  open(keep: boolean): Extract<XmlPart, {kind: 'element'}> {
    const at = this.at++
    const name = this.match(nameLike)
    if (!name) this.fail('tag_name', at)
    const attributes: string[] = [], seen = new Set<string>()
    for (;;) {
      const gap = this.match(blank)
      const next = this.text[this.at]
      if (next === undefined || next === '<') this.fail('tag_end', at, name)
      if (next === '>') { ++this.at; break }
      if (next === '/') {
        if (this.text[this.at + 1] !== '>') this.fail('tag_end', at, name)
        this.at += 2
        return {kind: 'element', name, at, attributes, items: [], empty: true, keep}
      }
      const start = this.at, attribute = this.match(nameLike)
      if (!attribute) this.fail('attribute_name')
      if (!gap) this.fail('attribute_gap', start)
      if (seen.has(attribute)) this.fail('attribute_twice', start, attribute)
      seen.add(attribute)
      this.match(blank)
      if (this.text[this.at] !== '=') this.fail('attribute_value', start, attribute)
      ++this.at
      this.match(blank)
      const quote = this.text[this.at]
      if (quote !== '"' && quote !== "'") this.fail('attribute_quote', start, attribute)
      const from = this.at + 1, stop = this.text.indexOf(quote, from)
      if (stop < 0) this.fail('attribute_end', start, attribute)
      const value = this.text.slice(from, stop), less = value.indexOf('<')
      if (less >= 0) this.fail('attribute_less', from + less, attribute)
      this.references(value, from)
      this.at = stop + 1
      attributes.push(`${attribute}=${quote}${value}${quote}`)
      if (attribute === 'xml:space') keep = value === 'preserve'
    }
    return {kind: 'element', name, at, attributes, items: [], empty: false, keep}
  }

  document(): XmlPart[] {
    const top: XmlPart[] = [], stack: Extract<XmlPart, {kind: 'element'}>[] = []
    let rooted = false
    if (this.text.charCodeAt(0) === 0xFEFF) ++this.at
    const start = this.at
    const bad = /[\0-\x08\x0B\x0C\x0E-\x1F\uFFFE\uFFFF]/.exec(this.text)
    if (bad) this.fail('character', bad.index)
    while (this.at < this.text.length) {
      const at = this.at, parent = stack.at(-1), items = parent?.items ?? top
      if (this.text[at] !== '<') {
        const stop = this.text.indexOf('<', at)
        this.at = stop < 0 ? this.text.length : stop
        const raw = this.text.slice(at, this.at)
        if (!parent) {
          if (!blankOnly(raw)) this.fail(rooted ? 'outside_after' : 'outside', at + raw.search(/[^ \t\r\n]/))
          continue
        }
        const wrong = raw.indexOf(']]>')
        if (wrong >= 0) this.fail('cdata_end', at + wrong)
        this.references(raw, at)
        items.push({kind: 'text', raw, at})
      } else if (this.text.startsWith('<!--', at)) {
        this.at += 4
        const body = this.until('-->', 'comment').slice(0, -3), dashes = body.indexOf('--')
        if (dashes >= 0 || body.endsWith('-')) this.fail('comment_dashes', at + 4 + (dashes >= 0 ? dashes : body.length - 1))
        items.push({kind: 'comment', raw: this.text.slice(at, this.at), at})
      } else if (this.text.startsWith('<![CDATA[', at)) {
        if (!parent) this.fail('outside', at)
        items.push({kind: 'cdata', raw: this.until(']]>', 'cdata'), at})
      } else if (this.text.startsWith('<?', at)) {
        const raw = this.until('?>', 'instruction'), first = /^<\?xml[\s?]/i.test(raw)
        if (first && at !== start) this.fail('declaration', at)
        items.push({kind: first ? 'declaration' : 'instruction', raw, at})
      } else if (this.text.startsWith('<!DOCTYPE', at)) {
        if (parent || rooted || this.doctype) this.fail('doctype', at)
        this.doctype = true
        items.push({kind: 'doctype', raw: this.doctypeEnd(), at})
      } else if (this.text[at + 1] === '/') {
        this.at += 2
        const name = this.match(nameLike)
        this.match(blank)
        if (this.text[this.at] !== '>') this.fail('tag_end', at, '/' + name)
        ++this.at
        if (!parent) this.fail('close_extra', at, name)
        if (parent.name !== name) this.fail('close_other', at, `</${parent.name}>`)
        stack.pop()
      } else {
        if (!parent && rooted) this.fail('second_root', at)
        rooted = true
        const element = this.open(parent?.keep ?? false)
        items.push(element)
        if (!element.empty) stack.push(element)
        if (stack.length > deepest) this.fail('deep', at)
      }
    }
    if (stack.length) this.fail('not_closed', stack.at(-1)!.at, stack.at(-1)!.name)
    if (!rooted) this.fail('no_root', 0)
    return top
  }
}

export const readXml = (text: string) => new Reader(text).document()

export function writeXml(parts: XmlPart[], {indent, comments = true}: XmlOptions): string {
  const out: string[] = []
  const line = indent && '\n'
  const kept = (items: XmlPart[]) => comments ? items : items.filter(item => item.kind !== 'comment')
  const head = (item: Extract<XmlPart, {kind: 'element'}>, end: string) => ['<' + item.name, ...item.attributes].join(' ') + end
  const plain = (item: XmlPart) => {
    if (item.kind !== 'element') { out.push(item.raw); return }
    const items = kept(item.items)
    if (item.empty) { out.push(head(item, '/>')); return }
    out.push(head(item, '>'))
    items.forEach(plain)
    out.push(`</${item.name}>`)
  }
  const write = (item: XmlPart, pad: string) => {
    if (item.kind !== 'element' || item.empty) return plain(item)
    const items = kept(item.items)
    const mixed = item.keep || items.some(child => child.kind === 'cdata' || child.kind === 'text' && !blankOnly(child.raw))
    const inside = mixed ? items : items.filter(child => child.kind !== 'text')
    if (mixed || !inside.length) return plain(item)
    out.push(head(item, '>'))
    for (const child of inside) {
      out.push(line, indent && pad + indent)
      write(child, pad + indent)
    }
    out.push(line, indent && pad, `</${item.name}>`)
  }
  kept(parts).forEach((item, index) => {
    if (index) out.push(line)
    write(item, '')
  })
  return out.join('')
}

export function xmlStats(parts: XmlPart[]): XmlStats {
  const stats: XmlStats = {elements: 0, attributes: 0, depth: 0}
  const visit = (items: XmlPart[], depth: number) => {
    for (const item of items) if (item.kind === 'element') {
      ++stats.elements
      stats.attributes += item.attributes.length
      stats.depth = Math.max(stats.depth, depth)
      visit(item.items, depth + 1)
    }
  }
  visit(parts, 1)
  return stats
}
