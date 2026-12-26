export interface MarkNode {tag: string, attrs?: Record<string, string>, children: MarkChild[]}
export type MarkChild = MarkNode | string
type Align = 'left' | 'center' | 'right' | ''
interface Reference {url: string, title: string}
type References = Map<string, Reference>

const node = (tag: string, children: MarkChild[] = [], attrs?: Record<string, string>): MarkNode => attrs ? {tag, attrs, children} : {tag, children}
const deepest = 40, longest = 4000
const marks = '\\\\!"#$%&\'()*+,\\-./:;<=>?@\\[\\]^_`{|}~'
const escape = new RegExp(`\\\\([${marks}])`, 'g')
const names: Record<string, string> = {amp: '&', lt: '<', gt: '>', quot: '"', apos: '\'', nbsp: '\u00A0', copy: '©', reg: '®', trade: '™', mdash: '—', ndash: '–', hellip: '…', laquo: '«', raquo: '»', ldquo: '“', rdquo: '”', lsquo: '‘', rsquo: '’', bdquo: '„', times: '×', divide: '÷', plusmn: '±', deg: '°', euro: '€', pound: '£', sect: '§', para: '¶', middot: '·', bull: '•', larr: '←', rarr: '→', uarr: '↑', darr: '↓', shy: '\u00AD', le: '≤', ge: '≥', ne: '≠', infin: '∞'}
const entity = /&(?:#(\d{1,7})|#[xX]([0-9a-fA-F]{1,6})|([a-zA-Z]{2,8}));/g

const decode = (text: string) => text.replace(entity, (all, decimal, hex, name) => {
  if (name) return Object.hasOwn(names, name) ? names[name] : all
  const code = decimal ? Number(decimal) : parseInt(hex, 16)
  return !code || code > 0x10FFFF || code >= 0xD800 && code < 0xE000 ? '\uFFFD' : String.fromCodePoint(code)
})
const plain = (text: string) => decode(text.replace(escape, (_, sign: string) => `&#${sign.charCodeAt(0)};`))
const label = (text: string) => text.trim().replace(/\s+/g, ' ').toLowerCase()

export function safeLink(url: string): string | undefined {
  const text = [...url].filter(letter => letter > ' ' && letter !== '\u007F').join('')
  const scheme = /^([^/?#]*?):/.exec(text)?.[1]
  return scheme === undefined || /^(https?|mailto|tel|ftp)$/i.test(scheme) ? text : undefined
}

export const localPicture = (url: string) => /^data:image\/(png|jpeg|gif|webp|bmp);base64,[a-z0-9+/=]+$/i.test(url) ? url : undefined

interface Run {sign: string, size: number, open: boolean, close: boolean, at: number, whole: number}

class Inline {
  private readonly out: MarkChild[] = []
  private runs: Run[] = []
  private text = ''
  private misses = new Set<number>()

  constructor(private readonly source: string, private readonly references: References, private readonly depth: number, private readonly inLink: boolean) {}

  private flush() {
    if (this.text) this.out.push(this.text)
    this.text = ''
  }

  private push(child: MarkNode) {
    this.flush()
    this.out.push(child)
  }

  private inner(text: string, inLink = this.inLink) { return inline(text, this.references, this.depth + 1, inLink) }

  parse(): MarkChild[] {
    const {source} = this
    let at = 0
    while (at < source.length) {
      const sign = source[at]
      const next = sign === '\\' ? this.slash(at) : sign === '`' ? this.code(at) : sign === '*' || sign === '_' || sign === '~' ? this.run(at) : sign === '!' && source[at + 1] === '[' ? this.link(at, true)
        : sign === '[' ? this.link(at, false) : sign === '<' ? this.angle(at) : sign === '&' ? this.entity(at) : sign === '\n' ? this.newline(at) : !this.inLink && (sign === 'h' || sign === 'w') ? this.bare(at) : 0
      if (next) at = next
      else this.text += source[at++]
    }
    this.flush()
    return join(this.emphasis())
  }

  private slash(at: number) {
    const next = this.source[at + 1]
    if (next === '\n') { this.push(node('br')); return at + 2 }
    if (next === undefined || !/[!-/:-@[-`{-~]/.test(next)) return 0
    this.text += next
    return at + 2
  }

  private newline(at: number) {
    const hard = this.text.endsWith('  ')
    let last = this.text.length
    while (this.text[last - 1] === ' ') --last
    this.text = this.text.slice(0, last)
    if (hard) this.push(node('br'))
    else {
      this.text += '\n'
      this.flush()
    }
    let next = at + 1
    while (this.source[next] === ' ') ++next
    return next
  }

  private entity(at: number) {
    const found = entity.exec(this.source.slice(at, at + 12))
    entity.lastIndex = 0
    if (found?.index !== 0) return 0
    this.text += decode(found[0])
    return at + found[0].length
  }

  private fence(at: number) {
    let end = at
    while (this.source[end] === '`') ++end
    return end - at
  }

  private codeEnd(at: number, size: number) {
    if (this.misses.has(size)) return -1
    for (let next = this.source.indexOf('`', at); next >= 0;) {
      const length = this.fence(next)
      if (length === size) return next
      next = this.source.indexOf('`', next + length)
    }
    this.misses.add(size)
    return -1
  }

  private code(at: number) {
    const size = this.fence(at), end = this.codeEnd(at + size, size)
    if (end < 0) { this.text += '`'.repeat(size); return at + size }
    const text = this.source.slice(at + size, end).replace(/\n/g, ' ')
    this.push(node('code', [text.startsWith(' ') && text.endsWith(' ') && /[^ ]/.test(text) ? text.slice(1, -1) : text]))
    return end + size
  }

  private run(at: number) {
    const {source} = this, sign = source[at]
    let end = at
    while (source[end] === sign) ++end
    const size = end - at, before = source[at - 1] ?? ' ', after = source[end] ?? ' '
    if (sign === '~' && size > 2) { this.text += source.slice(at, end); return end }
    const space = /\s/, mark = /[\p{P}\p{S}]/u
    const left = !space.test(after) && (!mark.test(after) || space.test(before) || mark.test(before))
    const right = !space.test(before) && (!mark.test(before) || space.test(after) || mark.test(after))
    const under = sign === '_'
    this.flush()
    this.runs.push({sign, size, whole: size, open: left && (!under || !right || mark.test(before)), close: right && (!under || !left || mark.test(after)), at: this.out.length})
    this.out.push(sign.repeat(size))
    return end
  }

  private emphasis() {
    const {runs, out} = this
    if (!runs.length) return out
    const pieces: MarkChild[][] = out.map(child => [child])
    const jump = new Map<number, number>(), depths = new Map<number, number>()
    const alive: Run[] = []
    const floor = new Map<string, number>()
    for (const run of runs) {
      const key = `${run.sign}${run.whole % 3}${run.open}`
      while (run.close && run.size) {
        let index = alive.length - 1
        const low = floor.get(key) ?? 0
        for (; index >= low; --index) {
          const other = alive[index]
          if (other.sign !== run.sign) continue
          if (run.sign === '~' ? other.size === run.size : !((other.close || run.open) && (other.whole + run.whole) % 3 === 0 && (other.whole % 3 || run.whole % 3))) break
        }
        if (index < low) { floor.set(key, alive.length); break }
        const from = alive[index], size = run.sign === '~' ? run.size : from.size > 1 && run.size > 1 ? 2 : 1
        const content: MarkChild[] = [], start = from.at + 1
        let depth = 0
        for (let at = start; at < run.at; at = jump.get(at) ?? at + 1) depth = Math.max(depth, depths.get(at) ?? 0)
        if (depth >= deepest) { floor.set(key, alive.length); break }
        for (let at = start; at < run.at; at = jump.get(at) ?? at + 1) { content.push(...pieces[at]); pieces[at] = [] }
        if (start < run.at) jump.set(start, run.at)
        depths.set(start, depth + 1)
        alive.length = index + 1
        for (const [name, value] of floor) if (value > index) floor.set(name, index)
        from.size -= size
        run.size -= size
        pieces[from.at][0] = from.sign.repeat(from.size)
        pieces[run.at][0] = run.sign.repeat(run.size)
        pieces[start] = [node(run.sign === '~' ? 'del' : size === 2 ? 'strong' : 'em', join(content))]
        if (!from.size) alive.pop()
      }
      if (run.open && run.size) alive.push(run)
    }
    return pieces.flat()
  }

  private closing(at: number) {
    let depth = 0
    for (let next = at; next < this.source.length; ++next) {
      const sign = this.source[next]
      if (sign === '\\') ++next
      else if (sign === '`') {
        const size = this.fence(next), end = this.codeEnd(next + size, size)
        next = end < 0 ? next + size - 1 : end + size - 1
      } else if (sign === '[' && ++depth > 100) return -1
      else if (sign === ']' && !--depth) return next
    }
    return -1
  }

  private target(at: number): {end: number, url: string, title: string} | undefined {
    const {source} = this
    let next = at + 1, url = ''
    const skip = () => { while (/[ \n\t]/.test(source[next] ?? '')) ++next }
    skip()
    if (source[next] === '<') {
      const end = source.slice(next, next + longest).indexOf('>') + next
      if (end < next || source.slice(next, end).includes('\n')) return undefined
      url = source.slice(next + 1, end)
      next = end + 1
    } else {
      const from = next
      for (let depth = 0; next < source.length && !/\s/.test(source[next]); ++next) {
        if (source[next] === '\\' && next + 1 < source.length) ++next
        else if (source[next] === '(' && ++depth > 32 || next - from > longest) return undefined
        else if (source[next] === ')' && !depth--) break
      }
      url = source.slice(from, next)
    }
    const from = next
    skip()
    let title = ''
    const quote = {'"': '"', '\'': '\'', '(': ')'}[source[next]]
    if (quote && next > from) {
      const start = ++next
      while (next < source.length && next - start < longest && source[next] !== quote) {
        if (quote === ')' && source[next] === '(') return undefined
        next += source[next] === '\\' ? 2 : 1
      }
      title = source.slice(start, next++)
      skip()
    }
    return source[next] === ')' ? {end: next + 1, url: plain(url), title: plain(title)} : undefined
  }

  private link(at: number, picture: boolean) {
    const {source} = this, open = picture ? at + 1 : at
    if (this.depth > deepest || this.misses.has(-1)) return 0
    const close = this.closing(open)
    if (close < 0) { if (!source.includes(']', open)) this.misses.add(-1); return 0 }
    const text = source.slice(open + 1, close)
    let found = source[close + 1] === '(' ? this.target(close + 1) : undefined
    if (!found) {
      const second = source[close + 1] === '[' ? source.indexOf(']', close + 2) : -1
      const name = second > close + 2 ? source.slice(close + 2, second) : text, known = this.references.get(label(name))
      if (known) found = {...known, end: second > 0 ? second + 1 : close + 1}
    }
    if (!found) return 0
    const {url, title, end} = found
    if (picture) this.push(node('img', [], {src: url, alt: words(this.inner(text)), ...title && {title}}))
    else {
      if (this.inLink) return 0
      const children = this.inner(text, true), href = safeLink(url)
      if (href === undefined) { this.flush(); for (const child of children) this.out.push(child) } else this.push(node('a', children, {href, ...title && {title}}))
    }
    return end
  }

  private angle(at: number) {
    const found = /^<([a-z][a-z0-9+.-]{1,31}:[^\s<>]*)>/i.exec(this.source.slice(at, at + 2100)) ?? /^<([\w.!#$%&'*+/=?^`{|}~-]+@[a-z0-9-]+(?:\.[a-z0-9-]+)*)>/i.exec(this.source.slice(at, at + 330))
    if (!found || this.inLink) return 0
    const href = safeLink(found[1].includes('@') && !/^[a-z][a-z0-9+.-]*:/i.test(found[1]) ? 'mailto:' + found[1] : found[1])
    if (href === undefined) return 0
    this.push(node('a', [found[1]], {href}))
    return at + found[0].length
  }

  private bare(at: number) {
    if (at && !/[\s*_~(]/.test(this.source[at - 1])) return 0
    if (!/^(?:https?:\/\/|www\.)[^\s/?#<]/i.test(this.source.slice(at, at + 9))) return 0
    const found = /^(?:https?:\/\/|www\.)[^\s<]+/i.exec(this.source.slice(at, at + 2100))
    if (!found) return 0
    let text = found[0]
    for (;;) {
      const less = text.replace(/[?!.,:*_~'"]+$/, '').replace(/&[a-z0-9]+;$/i, '')
      const extra = less.endsWith(')') && (less.match(/\)/g)?.length ?? 0) > (less.match(/\(/g)?.length ?? 0) ? less.slice(0, -1) : less
      if (extra === text) break
      text = extra
    }
    if (!/^(?:https?:\/\/|www\.)[^\s/?#]*[^\s/?#.]/i.test(text)) return 0
    this.push(node('a', [text], {href: /^www/i.test(text) ? 'http://' + text : text}))
    return at + text.length
  }
}

function join(children: MarkChild[]): MarkChild[] {
  const result: MarkChild[] = []
  for (const child of children) {
    if (typeof child !== 'string') result.push(child)
    else if (child && typeof result.at(-1) === 'string') result[result.length - 1] += child
    else if (child) result.push(child)
  }
  return result
}

function inline(text: string, references: References, depth = 0, inLink = false): MarkChild[] {
  return new Inline(text, references, depth, inLink).parse()
}

export const words = (children: MarkChild[]): string => children.map(child => typeof child === 'string' ? child : child.attrs?.alt ?? words(child.children)).join('')

const indentOf = (text: string) => /^ */.exec(text)![0].length
const rule = /^ {0,3}([-*_])(?: *\1){2,} *$/
const item = /^( {0,3})([-+*]|\d{1,9}[.)])( +|$)/
const quote = /^ {0,3}> ?/

function headingOf(line: string): {level: number, text: string} | undefined {
  const found = /^ {0,3}(#{1,6})(?= |$)/.exec(line)
  if (!found) return undefined
  const text = line.slice(found[0].length).trim()
  let end = text.length
  while (text[end - 1] === '#') --end
  return {level: found[1].length, text: !end || text[end - 1] === ' ' ? text.slice(0, end).trimEnd() : text}
}

function fenceOf(line: string): {indent: number, mark: string, info: string} | undefined {
  const found = /^( {0,3})(`{3,}|~{3,})/.exec(line)
  if (!found) return undefined
  const info = line.slice(found[0].length).trim()
  return info.includes('`') ? undefined : {indent: found[1].length, mark: found[2], info}
}

function cells(source: string): string[] {
  const text = source.trim().replace(/^\|/, ''), list = ['']
  for (let at = 0; at < text.length; ++at) {
    if (text[at] === '\\' && text[at + 1] === '|') { list[list.length - 1] += '|'; ++at }
    else if (text[at] === '\\') { list[list.length - 1] += text[at] + (text[at + 1] ?? ''); ++at }
    else if (text[at] === '|') list.push('')
    else list[list.length - 1] += text[at]
  }
  if (list.length > 1 && !list.at(-1)!.trim()) list.pop()
  return list.map(cell => cell.trim())
}

function aligns(source: string | undefined): Align[] | undefined {
  if (!source || !source.includes('-') || !/^ {0,3}[|:\- ]+$/.test(source) || !/[|:]/.test(source)) return undefined
  const list = cells(source)
  return list.every(cell => /^:?-+:?$/.test(cell)) ? list.map(cell => cell.endsWith(':') ? cell[0] === ':' ? 'center' : 'right' : cell[0] === ':' ? 'left' : '') : undefined
}

function tabs(source: string): string {
  if (!/^[ >\-+*\d.)]*\t/.test(source)) return source
  let result = ''
  for (let at = 0; at < source.length; ++at) {
    if (source[at] === '\t') result += ' '.repeat(4 - result.length % 4)
    else if (/[ >\-+*\d.)]/.test(source[at])) result += source[at]
    else return result + source.slice(at)
  }
  return result
}

const definition = /^ {0,3}\[((?:[^[\]\\]|\\.){1,999})\]: *(?:<([^<>]*)>|(\S+))(?: +(?:"((?:[^"\\]|\\.)*)"|'((?:[^'\\]|\\.)*)'|\(((?:[^()\\]|\\.)*)\)))? *$/

class Fences {
  open = ''
  private last = ''

  add(line: string) {
    this.last = line
    const found = fenceOf(line)
    if (found && !this.open) this.open = found.mark
    else if (found && found.mark[0] === this.open[0] && found.mark.length >= this.open.length && !found.info) this.open = ''
  }

  get closed() {
    const {open, last} = this
    return !!open || !last.trim() || indentOf(last) >= 4 || !!headingOf(last) || rule.test(last) || !!fenceOf(last)
  }
}

interface Later {target: MarkNode, text: string}

class Blocks {
  readonly references: References = new Map()
  readonly later: Later[] = []

  private text(tag: string, text: string, attrs?: Record<string, string>) {
    const target = node(tag, [], attrs)
    this.later.push({target, text})
    return target
  }

  private starts(line: string) {
    const found = item.exec(line)
    return rule.test(line) || !!headingOf(line) || !!fenceOf(line) || quote.test(line) || !!found && found[3] !== '' && /^([-+*]|1[.)])$/.test(found[2])
  }

  parse(lines: string[], depth = 0, tight = false): MarkChild[] {
    const out: MarkChild[] = []
    if (depth > deepest) return lines.some(line => line.trim()) ? [this.text('p', lines.join('\n').trim())] : []
    for (let at = 0; at < lines.length;) {
      const line = lines[at]
      if (!line.trim()) { ++at; continue }
      if (indentOf(line) >= 4) {
        let end = at + 1
        while (end < lines.length && (!lines[end].trim() || indentOf(lines[end]) >= 4)) ++end
        let last = end
        while (!lines[last - 1].trim()) --last
        out.push(node('pre', [node('code', [lines.slice(at, last).map(text => text.slice(4)).join('\n') + '\n'])]))
        at = end
        continue
      }
      const code = fenceOf(line)
      if (code) {
        const stop = new RegExp(`^ {0,3}${code.mark[0]}{${code.mark.length},} *$`), body: string[] = []
        let end = at + 1
        for (; end < lines.length && !stop.test(lines[end]); ++end) body.push(lines[end].slice(Math.min(code.indent, indentOf(lines[end]))))
        const language = plain(code.info).split(/\s/)[0]
        out.push(node('pre', [node('code', body.length ? [body.join('\n') + '\n'] : [], language ? {class: 'language-' + language} : undefined)]))
        at = end + 1
        continue
      }
      const title = headingOf(line)
      if (title) { out.push(this.text('h' + title.level, title.text)); ++at; continue }
      if (rule.test(line)) { out.push(node('hr')); ++at; continue }
      if (quote.test(line)) {
        const body: string[] = [], fences = new Fences()
        for (; at < lines.length; ++at) {
          if (quote.test(lines[at])) body.push(lines[at].replace(quote, ''))
          else if (lines[at].trim() && !fences.closed && !this.starts(lines[at])) body.push(lines[at])
          else break
          fences.add(body.at(-1)!)
        }
        out.push(node('blockquote', this.parse(body, depth + 1)))
        continue
      }
      if (item.test(line)) { at = this.list(lines, at, depth, out); continue }
      const columns = line.includes('|') ? aligns(lines[at + 1]) : undefined, names = columns && cells(line)
      if (columns && names!.length === columns.length) {
        const row = (tag: string, list: string[]) => node('tr', columns.map((align, index) => this.text(tag, list[index] ?? '', align ? {align} : undefined)))
        const body: MarkNode[] = []
        for (at += 2; at < lines.length && lines[at].trim() && !this.starts(lines[at]); ++at) body.push(row('td', cells(lines[at])))
        out.push(node('table', [node('thead', [row('th', names!)]), ...body.length ? [node('tbody', body)] : []]))
        continue
      }
      const known = definition.exec(line)
      if (known && known[1].trim()) {
        const key = label(known[1])
        if (!this.references.has(key)) this.references.set(key, {url: plain(known[2] ?? known[3]), title: plain(known[4] ?? known[5] ?? known[6] ?? '')})
        ++at
        continue
      }
      const body = [line.trimStart()]
      let level = 0
      for (++at; at < lines.length && lines[at].trim(); ++at) {
        const under = /^ {0,3}(=+|-+) *$/.exec(lines[at])
        if (under) { level = under[1][0] === '=' ? 1 : 2; ++at; break }
        if (indentOf(lines[at]) < 4 && (this.starts(lines[at]) || lines[at].includes('|') && aligns(lines[at + 1]) && cells(lines[at]).length === aligns(lines[at + 1])!.length)) break
        body.push(lines[at].trimStart())
      }
      out.push(this.text(level ? 'h' + level : tight ? '' : 'p', body.join('\n').trimEnd()))
    }
    return out
  }

  private list(lines: string[], from: number, depth: number, out: MarkChild[]): number {
    const first = item.exec(lines[from])!, kind = first[2].at(-1)!, ordered = /\d/.test(first[2])
    const items: string[][] = []
    let at = from, loose = false, blank = false
    while (at < lines.length) {
      const found = item.exec(lines[at])
      if (!found || found[2].at(-1) !== kind || rule.test(lines[at])) break
      if (blank) loose = true
      const rest = lines[at].slice(found[0].length), gap = !rest.trim() || found[3].length > 4 ? 1 : found[3].length
      const width = found[1].length + found[2].length + gap, body = [lines[at].slice(width)], fences = new Fences()
      fences.add(body[0])
      blank = false
      for (++at; at < lines.length; ++at) {
        const line = lines[at]
        if (!line.trim()) {
          if (body.length === 1 && !body[0].trim()) { blank = true; break }
          blank = true
          body.push('')
        } else if (indentOf(line) >= width) {
          body.push(line.slice(width))
          blank = false
        } else if (!blank && !item.test(line) && !this.starts(line) && !fences.closed) body.push(line.trimStart())
        else break
        fences.add(body.at(-1)!)
      }
      while (body.length > 1 && !body.at(-1)) body.pop()
      items.push(body)
      if (this.gaps(body)) loose = true
      while (blank && at < lines.length && !lines[at].trim()) ++at
    }
    const number = parseInt(first[2], 10)
    out.push(node(ordered ? 'ol' : 'ul', items.map(body => {
      const task = /^\[([ xX])\] +(?=\S)/.exec(body[0])
      if (task) body[0] = body[0].slice(task[0].length)
      const children = this.parse(body, depth + 1, !loose)
      if (!task) return node('li', children)
      const box = node('input', [], {type: 'checkbox', disabled: '', ...task[1] !== ' ' && {checked: ''}})
      const head = children[0]
      return loose && typeof head === 'object' && head.tag === 'p' ? node('li', [node('p', [box, ' ', node('', [head])]), ...children.slice(1)], {class: 'task'}) : node('li', [box, ' ', ...children], {class: 'task'})
    }), ordered && number !== 1 ? {start: String(number)} : undefined))
    return at
  }

  private gaps(body: string[]) {
    let open = ''
    for (let at = 0; at < body.length; ++at) {
      const found = fenceOf(body[at])
      if (found && !open) open = found.mark
      else if (found && open && found.mark[0] === open[0] && found.mark.length >= open.length) open = ''
      else if (!open && !body[at].trim() && at && body[at + 1]?.trim() && indentOf(body[at + 1]) < 2 && !item.test(body[at + 1])) return true
    }
    return false
  }
}

function settle(children: MarkChild[]): MarkChild[] {
  const result: MarkChild[] = []
  children.forEach((child, index) => {
    if (typeof child === 'string') { result.push(child); return }
    child.children = settle(child.children)
    if (child.tag) { result.push(child); return }
    for (const inner of child.children) for (const part of typeof inner === 'object' && inner.tag === 'p' ? inner.children : [inner]) result.push(part)
    if (index < children.length - 1) result.push('\n')
  })
  return join(result)
}

export function parseMarkdown(source: string): MarkChild[] {
  const blocks = new Blocks()
  const tree = blocks.parse(source.replace(/^\uFEFF/, '').replace(/\r\n?/g, '\n').replace(/\0/g, '\uFFFD').split('\n').map(tabs))
  for (const {target, text} of blocks.later) target.children = inline(text, blocks.references)
  return settle(tree)
}

export const escapeHtml = (text: string) => text.replace(/[&<>"]/g, sign => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'})[sign]!)
const single = new Set(['br', 'hr', 'img', 'input'])
const breaks = new Set(['p', 'h1', 'h2', 'h3', 'h4', 'h5', 'h6', 'blockquote', 'ul', 'ol', 'li', 'pre', 'table', 'thead', 'tbody', 'tr', 'th', 'td', 'hr', 'br'])
const holders = new Set(['blockquote', 'ul', 'ol', 'table', 'thead', 'tbody', 'tr'])

export function toHtml(children: MarkChild[]): string {
  return children.map(child => {
    if (typeof child === 'string') return escapeHtml(child)
    const {tag} = child, source = {...child.attrs}
    if (tag === 'img' && !localPicture(source.src)) source.src = safeLink(source.src) ?? ''
    const attrs = Object.entries(source).map(([name, value]) => value || name === 'alt' || name === 'src' ? ` ${name}="${escapeHtml(value)}"` : ` ${name}`).join('')
    const end = breaks.has(tag) ? '\n' : ''
    return single.has(tag) ? `<${tag}${attrs}>${end}` : `<${tag}${attrs}>${holders.has(tag) ? '\n' : ''}${toHtml(child.children)}</${tag}>${end}`
  }).join('')
}

export const htmlPage = (title: string, language: string, children: MarkChild[]) =>
  `<!doctype html>\n<html lang="${language}">\n<head>\n<meta charset="utf-8">\n<meta name="viewport" content="width=device-width">\n<title>${escapeHtml(title)}</title>\n</head>\n<body>\n${toHtml(children)}</body>\n</html>\n`

export const firstHeading = (children: MarkChild[]): string => {
  for (const child of children) if (typeof child === 'object' && /^h[1-6]$/.test(child.tag)) return words(child.children).trim()
  return ''
}

export function counts(source: string): {words: number, letters: number} {
  let letters = 0
  for (let at = 0; at < source.length; ++at) {
    const code = source.charCodeAt(at)
    if (code !== 10 && !(code >= 0xDC00 && code < 0xE000 && (source.charCodeAt(at - 1) & 0xFC00) === 0xD800)) ++letters
  }
  return {words: source.match(/[\p{L}\p{N}]+(?:[-'’][\p{L}\p{N}]+)*/gu)?.length ?? 0, letters}
}
