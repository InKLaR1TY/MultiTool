import {PlaceError} from './dev-json'

export type Dialect = 'standard' | 'mysql' | 'tsql'
export type LetterCase = 'upper' | 'lower' | 'keep'
type Kind = 'word' | 'name' | 'string' | 'number' | 'param' | 'block' | 'line' | 'operator' | 'comma' | 'end' | 'open' | 'close' | 'raw'
export interface Token {kind: Kind, text: string, at: number, gap: boolean, rows: number, word: string}
export interface SqlOptions {dialect: Dialect, letters: LetterCase, indent: string}

const list = (text: string) => new Set(text.trim().split(/\s+/))
const reserved = list(`
ALL ALTER AND AS ASC BETWEEN BY CASE CHECK COLLATE COLUMN CONSTRAINT CREATE CROSS CURRENT_DATE CURRENT_TIME CURRENT_TIMESTAMP CURRENT_USER DEFAULT DELETE DESC DISTINCT DROP ELSE EXCEPT EXISTS FETCH FOR
FOREIGN FROM GRANT GROUP HAVING IN INNER INSERT INTERSECT INTO IS JOIN LEFT LIKE NOT NULL ON OR ORDER OUTER PRIMARY REFERENCES RIGHT SELECT SET TABLE THEN TO UNION UNIQUE UPDATE VALUES WHEN WHERE WITH`)
const own: Record<Dialect, Set<string>> = {
  standard: list('ANALYZE ANY CAST DEFERRABLE FULL ILIKE LATERAL LIMIT NATURAL RETURNING SIMILAR USING WINDOW'),
  mysql: list('ADD ANALYZE CASCADE DATABASE DECLARE DESCRIBE EXPLAIN GENERATED IF INDEX INTERVAL KEY LATERAL LIMIT NATURAL OVER PARTITION PROCEDURE RECURSIVE REGEXP RENAME REPLACE RESTRICT REVOKE SCHEMA TRIGGER USING WINDOW BIGINT CHAR DECIMAL INT INTEGER NUMERIC SMALLINT VARCHAR'),
  tsql: list('ADD ANY BEGIN CASCADE COMMIT DATABASE DECLARE END ESCAPE EXEC EXECUTE FULL FUNCTION IF INDEX KEY MERGE OVER PROCEDURE REVOKE ROLLBACK SCHEMA TOP TRANSACTION TRIGGER TRUNCATE VIEW')
}
const objects = 'CREATE DROP ALTER REPLACE TEMPORARY MATERIALIZED UNIQUE'
const types = 'BIGINT BOOLEAN CHAR DECIMAL INT INTEGER NUMERIC NVARCHAR SMALLINT VARCHAR'
const following = new Map<string, Set<string>>()
for (const [words, before] of [
  ['KEY', 'PRIMARY FOREIGN DUPLICATE'], ['VIEW FUNCTION PROCEDURE TRIGGER SEQUENCE SCHEMA DATABASE INDEX MATERIALIZED TEMPORARY', objects], ['RECURSIVE', 'WITH'], ['TRANSACTION', 'BEGIN START COMMIT ROLLBACK'],
  ['CONFLICT DUPLICATE', 'ON'], ['CASCADE RESTRICT', 'DELETE UPDATE'], ['ADD', 'TABLE'], ['REPLACE', 'OR'], ['OVER', 'FIRST LAST'], ['NULLS', 'ASC DESC'], ['INTERVAL', '+ - ,']
]) for (const word of words.split(' ')) following.set(word, list(before))
const leading = list('BEGIN COMMIT ROLLBACK MERGE TRUNCATE EXPLAIN DESCRIBE ANALYZE DECLARE EXEC EXECUTE REVOKE REPLACE')
const typeNames = list(types)
const spelled = new Set([...reserved, ...own.standard, ...own.mysql, ...own.tsql, ...following.keys(), ...leading, ...typeNames, ...list('DO END OFFSET MINUS TOP ESCAPE WITHOUT PARTITION')])
const beforeOpen = list('IN AS VALUES AND OR NOT ON WHERE FROM JOIN USING EXISTS OVER WHEN THEN ELSE BY SET SELECT UNION ALL ANY INTERSECT EXCEPT MINUS HAVING RETURNING CHECK KEY APPLY LATERAL CASE LIKE BETWEEN')
const afterAs = list('SELECT WITH NOT MATERIALIZED ON BEGIN')
const operators = ['->>', '#>>', '<=>', '!~*', '->', '#>', '<>', '!=', '<=', '>=', '||', '::', ':=', '=>', '==', '@>', '<@', '&&', '!~', '~*', '<<', '>>', '+=', '-=', '*=', '/=', '%=', '&=', '|=', '^=', '!<', '!>']
const compared = new Set(['=', '<>', '!=', '<=', '>=', '<', '>', '<=>', '==', ':=', '=>', '+=', '-=', '*=', '/='])
const phrases: [string, 'block' | 'inline' | 'join' | 'alone'][] = [
  ['ON DUPLICATE KEY UPDATE', 'block'], ['INSERT INTO', 'inline'], ['INSERT IGNORE INTO', 'inline'], ['REPLACE INTO', 'inline'], ['DELETE FROM', 'inline'], ['MERGE INTO', 'inline'],
  ['ON CONFLICT', 'inline'], ['GROUP BY', 'block'], ['ORDER BY', 'block'], ['UNION ALL', 'alone'], ['UNION DISTINCT', 'alone'], ['EXCEPT ALL', 'alone'], ['INTERSECT ALL', 'alone'],
  ['NATURAL LEFT JOIN', 'join'], ['NATURAL RIGHT JOIN', 'join'], ['NATURAL INNER JOIN', 'join'], ['NATURAL JOIN', 'join'], ['LEFT OUTER JOIN', 'join'], ['RIGHT OUTER JOIN', 'join'], ['FULL OUTER JOIN', 'join'],
  ['LEFT JOIN', 'join'], ['RIGHT JOIN', 'join'], ['FULL JOIN', 'join'], ['INNER JOIN', 'join'], ['CROSS JOIN', 'join'], ['CROSS APPLY', 'join'], ['OUTER APPLY', 'join'], ['STRAIGHT_JOIN', 'join'], ['JOIN', 'join'],
  ['SELECT DISTINCT', 'block'], ['SELECT ALL', 'block'], ['SELECT', 'block'], ['FROM', 'inline'], ['WHERE', 'block'], ['HAVING', 'block'], ['LIMIT', 'inline'], ['OFFSET', 'inline'], ['FETCH', 'inline'],
  ['UNION', 'alone'], ['INTERSECT', 'alone'], ['EXCEPT', 'alone'], ['MINUS', 'alone'], ['VALUES', 'block'], ['SET', 'block'], ['RETURNING', 'block'], ['WINDOW', 'inline'], ['QUALIFY', 'block']
]
const starts = new Map<string, {words: string[], shape: string}[]>()
for (const [phrase, shape] of phrases) {
  const words = phrase.split(' ')
  starts.set(words[0], [...starts.get(words[0]) ?? [], {words, shape}])
}
const wide = 72, deepest = 60

const signs = /[-+*/<>=~!@#%^&|?]+/y

function sign(text: string, at: number): string {
  if (text.startsWith('::', at) || text.startsWith(':=', at)) return text.slice(at, at + 2)
  signs.lastIndex = at
  let run = signs.exec(text)?.[0] ?? String.fromCodePoint(text.codePointAt(at)!)
  const stop = run.slice(1).search(/--|\/\*/)
  if (stop >= 0) run = run.slice(0, stop + 1)
  run = /^(=|<>|!=|<=|>=)[@#?%]/.exec(run)?.[1] ?? run
  if (run.length > 1 && run.endsWith('?') && run !== '@?') run = run.slice(0, -1)
  while (run.length > 1 && /[-+]$/.test(run) && !/[~!@#%^&|?]/.test(run)) run = run.slice(0, -1)
  return run
}

export function sqlTokens(text: string, dialect: Dialect): Token[] {
  const tokens: Token[] = []
  const blank = /\s*/y, word = dialect === 'tsql' ? /[\p{L}_#][\p{L}\p{N}_$#]*/uy : /[\p{L}_][\p{L}\p{N}_$]*/uy
  const number = /0[xX][\da-fA-F]+|(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][-+]?\d+)?/y
  const param = /[$#]\{[^}\n]{0,200}\}|:(?!:)[\p{L}_][\p{L}\p{N}_]*|@{1,2}[\p{L}_][\p{L}\p{N}_$#]*|\$\d+|%\([\w]+\)s|%s(?![\p{L}\p{N}_])/uy
  let at = text.charCodeAt(0) === 0xFEFF ? 1 : 0
  const read = (pattern: RegExp) => { pattern.lastIndex = at; return pattern.exec(text)?.[0] ?? '' }
  const quoted = (quote: string, slash: boolean) => {
    for (let end = at + 1; end < text.length; ++end) {
      if (slash && text[end] === '\\') ++end
      else if (text[end] === quote) {
        if (text[end + 1] !== quote) return text.slice(at, end + 1)
        ++end
      }
    }
    throw new PlaceError(quote === "'" ? 'string' : 'name', at)
  }
  let braces = true
  while (at < text.length) {
    const space = read(blank)
    at += space.length
    if (at >= text.length) break
    const gap = space !== '' || !tokens.length, rows = space.split('\n').length - 1
    const last = tokens.at(-1), prefix = !gap && last?.kind === 'word' ? last.word : ''
    const first = text[at], pair = text.slice(at, at + 2)
    let kind: Kind = 'operator', value = ''
    if (pair === '--' && (dialect !== 'mysql' || /^--(\s|$)/.test(text.slice(at, at + 3))) || first === '#' && dialect === 'mysql') {
      kind = 'line'
      value = read(/[^\r\n]*/y).trimEnd()
    } else if (pair === '/*') {
      kind = 'block'
      const edge = dialect === 'mysql' ? /\*\//g : /\/\*|\*\//g
      let depth = 1, end = at + 2
      while (depth) {
        edge.lastIndex = end
        const found = edge.exec(text)
        if (!found) throw new PlaceError('comment', at)
        depth += found[0] === '/*' ? 1 : -1
        end = edge.lastIndex
      }
      value = text.slice(at, end)
    } else if (first === "'") {
      kind = 'string'
      const bracket = {'[': ']', '(': ')', '{': '}', '<': '>'}[text[at + 1]] ?? text[at + 1]
      if (prefix === 'Q' && dialect === 'standard') {
        const end = text.indexOf(bracket + "'", at + 2)
        if (end < 0) throw new PlaceError('string', at)
        value = text.slice(at, end + 2)
      } else value = quoted("'", dialect === 'mysql' || prefix === 'E')
    } else if (first === '"' || first === '`') {
      kind = 'name'
      value = quoted(first, dialect === 'mysql' && first === '"')
    } else if (first === '[' && dialect === 'tsql') {
      kind = 'name'
      value = quoted(']', false)
    } else if (first === '$' && dialect === 'standard' && (value = read(/\$(?:[\p{L}_][\p{L}\p{N}_]*)?\$/uy))) {
      kind = 'string'
      const end = text.indexOf(value, at + value.length)
      if (end < 0) throw new PlaceError('dollar', at, value)
      value = text.slice(at, end + value.length)
    } else if (braces && pair === '{{') {
      const end = text.indexOf('}}', at + 2)
      braces = end >= 0
      kind = braces ? 'param' : 'operator'
      value = braces ? text.slice(at, end + 2) : '{'
    } else if (dialect === 'mysql' && (!last || rows > 0) && (value = read(/DELIMITER[ \t]+\S[^\n]*/iy))) {
      kind = 'raw'
      const back = /\n[ \t]*DELIMITER[ \t]+;[^\n]*/ig
      back.lastIndex = at
      value = text.slice(at, /^DELIMITER[ \t]+;/i.test(value) ? at + value.length : back.test(text) ? back.lastIndex : text.length).trimEnd()
    } else if (value = read(param)) kind = 'param'
    else if (value = read(word)) kind = 'word'
    else if (/[\d.]/.test(first) && (value = read(number)) && !(first === '.' && !gap && last && /word|name|close/.test(last.kind))) kind = 'number'
    else {
      value = dialect === 'standard' ? sign(text, at) : operators.find(item => text.startsWith(item, at)) ?? String.fromCodePoint(text.codePointAt(at)!)
      kind = value === ',' ? 'comma' : value === ';' ? 'end' : value === '(' ? 'open' : value === ')' ? 'close' : value === '?' ? 'param' : 'operator'
    }
    tokens.push({kind, text: value, at, gap, rows, word: kind === 'word' ? value.toUpperCase() : ''})
    at += value.length
  }
  const open: Token[] = []
  for (const token of tokens) {
    if (token.kind === 'open') open.push(token)
    else if (token.kind === 'close' && !open.pop()) throw new PlaceError('close', token.at)
  }
  if (open.length) throw new PlaceError('open', open.at(-1)!.at)
  return tokens
}

const comment = (token?: Token) => token?.kind === 'line' || token?.kind === 'block'

function neighbours(tokens: Token[]): {before: (Token | undefined)[], after: (Token | undefined)[]} {
  const before = new Array<Token | undefined>(tokens.length), after = new Array<Token | undefined>(tokens.length)
  let last: Token | undefined
  tokens.forEach((token, index) => { before[index] = last; if (!comment(token)) last = token })
  last = undefined
  for (let index = tokens.length - 1; index >= 0; --index) { after[index] = last; if (!comment(tokens[index])) last = tokens[index] }
  return {before, after}
}

function written(tokens: Token[], letters: LetterCase, dialect: Dialect): string[] {
  const casts: boolean[] = [], near = neighbours(tokens)
  let cases = 0
  const known = (token: Token, before: Token | undefined, next: Token | undefined) => {
    const {word} = token
    if (reserved.has(word) || own[dialect].has(word)) return true
    if (following.get(word)?.has(before?.word || before?.text || '')) return true
    if (leading.has(word)) return !before || before.kind === 'end' || before.word === 'AS' && word === 'BEGIN'
    if (word === 'END') return cases > 0 || !next || next.kind === 'end'
    if (word === 'DO') return /^(UPDATE|NOTHING)$/.test(next?.word ?? '') && before?.kind === 'close'
    if (word === 'OFFSET') return /^(number|param)$/.test(next?.kind ?? '') && !!before && !/^(SELECT|BY)$/.test(before.word) && before.kind !== 'comma'
    if (word === 'OVER') return before?.kind === 'close'
    if (word === 'MINUS') return /^(SELECT|ALL)$/.test(next?.word ?? '')
    if (word === 'PARTITION') return next?.word === 'BY'
    if (typeNames.has(word)) return casts.at(-1) || before?.text === '::' || before?.kind === 'name' || before?.kind === 'word' && !reserved.has(before.word)
    return false
  }
  return tokens.map((token, index) => {
    if (token.kind !== 'word' && token.kind !== 'open' && token.kind !== 'close') return token.text
    const before = near.before[index], next = near.after[index]
    if (token.kind === 'open') casts.push(/^(TRY_)?CAST$/.test(before?.word ?? ''))
    else if (token.kind === 'close') casts.pop()
    if (letters === 'keep' || token.kind !== 'word' || before?.text === '.' || next?.text === '.') return token.text
    const keyword = known(token, before, next)
    if (token.word === 'CASE') ++cases
    else if (token.word === 'END' && cases) --cases
    if (!keyword || before?.word === 'AS' && !casts.at(-1) && !afterAs.has(token.word)) return token.text
    return letters === 'upper' ? token.word : token.text.toLowerCase()
  })
}

function apart(before: Token | undefined, token: Token, beforeThat?: Token): boolean {
  if (!before || before.kind === 'open' || token.kind === 'comma' || token.kind === 'end' || token.kind === 'close') return false
  if (before.kind === 'comma' || before.kind === 'close' && token.kind === 'word') return true
  if (token.kind === 'open' && beforeOpen.has(before.word) && beforeThat?.text !== '.') return true
  if (token.kind === 'raw' || before.kind === 'raw') return true
  if (compared.has(token.text)) return before.kind !== 'operator' || token.gap
  if (compared.has(before.text)) return token.kind !== 'operator' || /^[-+*~]$/.test(token.text) || token.gap
  return token.gap
}

const batch = (tokens: Token[], index: number, dialect: Dialect): number => {
  if (dialect !== 'tsql' || tokens[index].word !== 'GO' || index && !tokens[index].rows) return 0
  let end = index + 1
  if (tokens[end]?.kind === 'number' && !tokens[end].rows) ++end
  if (tokens[end]?.kind === 'line' && !tokens[end].rows) ++end
  return end === tokens.length || tokens[end].rows ? end - index : 0
}

const split = (before: Token | undefined, token: Token, lines: boolean) => lines && token.kind === 'string' && before?.kind === 'string'

interface Level {shape: 'top' | 'inline' | 'block' | 'case', base: number, clause: string, between: boolean, table?: boolean}

export function formatSql(tokens: Token[], {dialect, letters, indent}: SqlOptions): string {
  const texts = written(tokens, letters, dialect)
  const out: string[] = []
  let levels: Level[] = [{shape: 'top', base: 0, clause: '', between: false}]
  let fresh = true, begins = true, statement = new Set<string>(), first = '', forced = false
  const line = (level: number, empty = false) => {
    const depth = Math.min(level, deepest)
    if (fresh && !empty) { if (out.length && /^[ \t]*$/.test(out.at(-1)!) && out.at(-1) !== '') out.pop(); if (depth) out.push(indent.repeat(depth)); return }
    if (!out.length) return
    out.push(empty ? '\n\n' : '\n')
    if (depth) out.push(indent.repeat(depth))
    fresh = true
  }
  const pairs = new Map<number, number>()
  const waiting: number[] = []
  tokens.forEach((token, index) => {
    if (token.kind === 'open') waiting.push(index)
    else if (token.kind === 'close') pairs.set(waiting.pop()!, index)
  })
  const sizes = [0], queries = [0], ends = new Map<number, number>(), cases: number[] = []
  tokens.forEach((token, index) => {
    sizes.push(sizes[index] + texts[index].length + 1)
    queries.push(queries[index] + Number(token.word === 'SELECT'))
    if (token.word === 'CASE') cases.push(index)
    else if (token.word === 'END' && cases.length) ends.set(cases.pop()!, index)
  })
  const length = (from: number, to: number) => sizes[to + 1] - sizes[from]
  const holds = (from: number, to: number) => queries[to] > queries[from]
  const after = (index: number) => { while (comment(tokens[index])) ++index; return tokens[index] }
  const phrase = (index: number) => {
    const word = tokens[index].word
    if (!word || tokens[index - 1]?.text === '.') return undefined
    const next = tokens[index + 1]
    const found = starts.get(word)?.find(item => item.words.every((part, shift) => tokens[index + shift]?.word === part))
    if (!found || next?.text === '.') return undefined
    const before = tokens[index - 1]?.word
    if (word === 'FROM' && before === 'DISTINCT' && /^(IS|NOT)$/.test(tokens[index - 2]?.word ?? '')) return undefined
    if (word === 'SET' && (!statement.has('UPDATE') || /^(NULL|DEFAULT)$/.test(next?.word ?? ''))) return undefined
    if (word === 'VALUES' && /^(KEY|DEFAULT)$/.test(before ?? '')) return undefined
    if (word === 'VALUES' && next?.kind === 'open' && statement.has('DUPLICATE')) return undefined
    return found
  }
  const depthOf = (level: Level) => level.base + (/^(block|table)$/.test(level.clause) || level.shape === 'case' ? 1 : 0)

  for (let index = 0; index < tokens.length; ++index) {
    const token = tokens[index], level = levels.at(-1)!
    const put = (count = 1) => {
      for (let shift = 0; shift < count; ++shift) {
        const at = index + shift
        if (split(tokens[at - 1], tokens[at], tokens[at].rows > 0)) line(depthOf(level))
        if (!fresh && (shift && tokens[at].kind === 'word' || apart(tokens[at - 1], tokens[at], tokens[at - 2]) || comment(tokens[at - 1]))) out.push(' ')
        out.push(texts[at])
        fresh = false
        if (tokens[at].word) {
          first ||= tokens[at].word
          statement.add(tokens[at].word)
        }
      }
      index += count - 1
      begins = false
    }
    if (forced && !fresh) line(depthOf(level))
    forced = false
    if (comment(token)) {
      if (token.rows && !fresh) line(depthOf(level))
      if (!fresh) out.push(' ')
      out.push(token.text)
      fresh = false
      forced = token.kind === 'line' || (tokens[index + 1]?.rows ?? 0) > 0 && token.rows > 0
      continue
    }
    const lot = token.kind === 'raw' ? 1 : batch(tokens, index, dialect)
    if (lot) {
      line(0)
      put(lot)
      forced = true
      levels = [{shape: 'top', base: 0, clause: '', between: false}]
      statement = new Set(), first = ''
      begins = true
      continue
    }
    if (token.kind === 'end') {
      put()
      levels = [{shape: 'top', base: 0, clause: '', between: false}]
      statement = new Set(), first = ''
      begins = true
      if (index + 1 < tokens.length) {
        if (tokens[index + 1].kind === 'line' && !tokens[index + 1].rows) {
          out.push(' ', tokens[++index].text)
          fresh = false
        }
        if (index + 1 < tokens.length) line(0, true)
      }
      continue
    }
    if (token.kind === 'open') {
      const next = after(index + 1), end = pairs.get(index)!
      const query = /^(SELECT|WITH)$/.test(next?.word ?? '')
      const table = level.shape === 'top' && first === 'CREATE' && statement.has('TABLE') && !level.table && !query
      const before = tokens[index - 1], grouped = before?.kind !== 'word' || beforeOpen.has(before.word)
      if (table) level.table = true
      put()
      if (query || table || level.shape !== 'inline' && (length(index, end) > wide || grouped && holds(index, end))) {
        const base = depthOf(level) + 1
        levels.push({shape: 'block', base, clause: '', between: false})
        line(base)
        begins = query
      } else levels.push({shape: 'inline', base: depthOf(level), clause: '', between: false})
      continue
    }
    if (token.kind === 'close') {
      while (levels.length > 2 && levels.at(-1)!.shape === 'case') levels.pop()
      const closed = levels.length > 1 ? levels.pop() : undefined
      if (closed?.shape === 'block') line(closed.base - 1)
      put()
      continue
    }
    if (token.kind === 'comma') {
      put()
      if (level.shape === 'block' && !level.clause || level.clause === 'block' || level.clause === 'with') line(level.clause === 'with' ? level.base : depthOf(level))
      continue
    }
    if (token.word === 'CASE') {
      const end = ends.get(index)
      put()
      if (end !== undefined) levels.push({shape: length(index, end) > wide ? 'case' : 'inline', base: depthOf(level), clause: 'case', between: false})
      continue
    }
    if (level.clause === 'case' && token.word === 'END') {
      if (level.shape === 'case') line(level.base)
      levels.pop()
      put()
      continue
    }
    if (level.shape === 'case' && /^(WHEN|ELSE)$/.test(token.word)) {
      line(depthOf(level))
      put()
      continue
    }
    if (token.word === 'BETWEEN') { level.between = true; put(); continue }
    if (token.word === 'AND' && level.between) { level.between = false; put(); continue }
    if (level.shape === 'inline' || level.shape === 'case') { put(); continue }
    if (token.word === 'AND' || token.word === 'OR') {
      if (level.clause === 'block' || level.shape === 'block') line(depthOf(level))
      else if (level.clause === 'join') line(level.base + 1)
      put()
      continue
    }
    if (begins && token.word === 'WITH') {
      level.clause = 'with'
      put()
      continue
    }
    const found = phrase(index)
    if (found) {
      line(level.base)
      put(found.words.length)
      level.clause = found.shape
      if (found.shape === 'block' && found.words[0] === 'SELECT' && tokens[index + 1]?.word === 'TOP') {
        const amount = tokens[index + 2], end = amount?.kind === 'open' ? pairs.get(index + 2)! : /^(number|param)$/.test(amount?.kind ?? '') ? index + 2 : -1
        if (end > 0 && !tokens.slice(index, end + 1).some(comment)) {
          ++index
          put(end - index + 1)
        }
      }
      if (found.shape === 'block') line(level.base + 1)
      if (found.shape === 'alone') forced = true, level.clause = ''
      continue
    }
    if (level.clause === 'with' && begins === false && /^(UPDATE|MERGE|INSERT|DELETE)$/.test(token.word)) {
      line(level.base)
      level.clause = 'inline'
    }
    put()
  }
  return out.join('')
}

const plainComment = (text: string) => text.replace(/^(--|#)/, '').replaceAll('*/', '* /').replaceAll('/*', '/ *')

export function minifySql(tokens: Token[], {dialect, letters}: Omit<SqlOptions, 'indent'>, comments: boolean): string {
  const texts = written(tokens, letters, dialect), near = neighbours(tokens), out: string[] = []
  let ended = true, before: Token | undefined, second: Token | undefined, removed = false, chain = false
  const add = (text: string) => { if (text) { out.push(text); ended = text.endsWith('\n') } }
  for (let index = 0; index < tokens.length; ++index) {
    const token = tokens[index]
    const lot = token.kind === 'raw' ? 1 : batch(tokens, index, dialect)
    if (lot) {
      if (!ended) add('\n')
      add(texts.slice(index, index + lot).filter((_, shift) => comments || !comment(tokens[index + shift])).join(' ') + '\n')
      index += lot - 1
      before = second = undefined
      removed = false
      continue
    }
    const noted = comment(token)
    if (noted && !comments && !/^(\/\*[!+]|--\+)/.test(token.text)) {
      removed = true
      chain ||= token.rows > 0 || token.kind === 'line'
      continue
    }
    let text = texts[index]
    if (token.kind === 'line') {
      const body = plainComment(token.text)
      if (near.before[index]?.kind === 'string' && near.after[index]?.kind === 'string') text = token.text + '\n'
      else text = body[0] === '+' ? `/*${body} */` : `/* ${body.trimStart()} */`
    }
    if (!ended && !noted && split(near.before[index], token, token.rows > 0 || chain)) add('\n')
    if (!ended && before && (noted || (comment(before) || removed) && !/^[,;)]$/.test(token.text) && before.kind !== 'open' || before.kind === 'end' || apart(before, token, second))) add(' ')
    add(text)
    second = before
    before = token
    removed = chain = false
  }
  return out.join('').trimEnd()
}

function essence(tokens: Token[], dialect: Dialect, comments: boolean): string[] {
  const result: string[] = []
  let before: Token | undefined, rows = false
  tokens.forEach((token, index) => {
    rows ||= token.rows > 0
    if (comment(token)) {
      if (comments) result.push((token.kind === 'line' ? `/*${plainComment(token.text)}*/` : token.text).replace(/\s+/g, ''))
      return
    }
    result.push(`${batch(tokens, index, dialect) ? 'batch' : token.kind} ${spelled.has(token.word) ? token.word : token.text}${split(before, token, rows) ? '\n' : ''}`)
    before = token
    rows = false
  })
  return result
}

export interface SqlLayout extends SqlOptions {minify: boolean, comments: boolean}

export function arrangeSql(text: string, options: SqlLayout): {output: string, tokens: Token[], kept: boolean} {
  const {dialect, minify, comments} = options, tokens = sqlTokens(text, dialect), noted = !minify || comments
  const output = minify ? minifySql(tokens, options, comments) : formatSql(tokens, options)
  return sameSql(tokens, output, dialect, noted) ? {output, tokens, kept: false} : {output: text, tokens, kept: true}
}

function sameSql(tokens: Token[], output: string, dialect: Dialect, comments: boolean): boolean {
  try {
    const before = essence(tokens, dialect, comments), after = essence(sqlTokens(output, dialect), dialect, comments)
    return before.length === after.length && before.every((item, index) => item === after[index])
  } catch {
    return false
  }
}
