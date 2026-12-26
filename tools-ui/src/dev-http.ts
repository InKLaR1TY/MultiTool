import {base64, toBytes} from './dev-encode'

export interface Header {name: string, value: string}
export interface HttpRequest {method: string, url: string, headers: Header[], body: string, follow?: boolean, timeout?: number}
export class HttpError extends Error { constructor(readonly code: string, readonly found = '') { super(code) } }

export const methods = ['GET', 'POST', 'PUT', 'PATCH', 'DELETE', 'HEAD', 'OPTIONS']
const basic = (text: string) => 'Basic ' + base64(toBytes(text, 'utf-8'))
const unescaped = (text: string) => { try { return decodeURIComponent(text) } catch { return text } }

export function readAddress(source: string): {url: string, user?: string} {
  const text = source.trim()
  if (!text) throw new HttpError('address.blank')
  const local = /^(localhost|127\.|\[::1\]|10\.|192\.168\.|[^/?#]*\.localhost)/i.test(text)
  let url: URL
  try {
    url = new URL(/^[a-z][a-z0-9+.-]*:\/\//i.test(text) ? text : `${local ? 'http' : 'https'}://${text}`)
  } catch {
    throw new HttpError('address')
  }
  if (!/^https?:$/.test(url.protocol) || !url.hostname) throw new HttpError('address')
  const user = url.username || url.password ? `${unescaped(url.username)}:${unescaped(url.password)}` : undefined
  url.username = url.password = url.hash = ''
  return {url: url.href, user}
}

export const secretPart = (part: string) => /^bot\d/i.test(part) || /[:=][^/]{8}/.test(part) || /^(?=.*\d)[0-9a-f-]{32,}$/i.test(part) ||
  part.split(/[-._~ ]/).some(piece => piece.length >= 24 || piece.length >= 16 && /\d/.test(piece) && /\p{L}/u.test(piece))

export const withoutSecrets = (address: string): string => {
  const {url} = readAddress(address), parsed = new URL(url)
  return parsed.origin + parsed.pathname.split('/').map(part => secretPart(unescaped(part)) ? '***' : part).join('/')
}

export function readHeaders(text: string): Header[] {
  const result: Header[] = []
  for (const line of text.split(/\r?\n/)) {
    if (!line.trim()) continue
    const at = line.indexOf(':'), name = line.slice(0, at).trim(), value = line.slice(at + 1).trim()
    if (at < 1 || !/^[!#$%&'*+\-.^_`|~\w]+$/.test(name)) throw new HttpError('header', line.trim().slice(0, 60))
    if (/[^\t\x20-\x7E]/.test(value)) throw new HttpError('header_value', name)
    result.push({name, value})
  }
  return result
}

export const headerText = (headers: Header[]) => headers.map(({name, value}) => `${name}: ${value}`).join('\n')
export const findHeader = (headers: Header[], name: string) => headers.find(header => header.name.toLowerCase() === name)?.value

export function prepare(request: HttpRequest): HttpRequest {
  const {url, user} = readAddress(request.url), headers = [...request.headers]
  if (user !== undefined && findHeader(headers, 'authorization') === undefined) headers.push({name: 'Authorization', value: basic(user)})
  if (request.body && findHeader(headers, 'content-type') === undefined) headers.push({name: 'Content-Type', value: /^\s*[[{]/.test(request.body) ? 'application/json' : 'text/plain; charset=utf-8'})
  return {...request, url, headers}
}

function shellWords(source: string): string[] {
  const text = source.replace(/\r\n/g, '\n'), cmd = /\^\n|\^"/.test(text), result: string[] = []
  let word = '', open = false
  const push = () => { if (open) result.push(word); word = ''; open = false }
  for (let at = 0; at < text.length; ++at) {
    const sign = text[at]
    if (/\s/.test(sign)) { push(); continue }
    if (cmd && sign === '^') {
      ++at
      if (text[at] === '\n' || text[at] === undefined) continue
      if (text[at] !== '"') { word += text[at]; open = true; continue }
      open = true
      for (++at; at < text.length && !(text[at] === '^' && text[at + 1] === '"'); ++at) {
        if (text[at] === '^' && text[at + 1] === '\\' && text[at + 2] === '^' && text[at + 3] === '"') { word += '"'; at += 3 }
        else if (text[at] === '\\' && text[at + 1] === '^' && text[at + 2] === '"') { word += '"'; at += 2 }
        else if (text[at] === '^' && at + 1 < text.length) { word += text[at + 1] === '\n' ? '' : text[at + 1]; ++at }
        else word += text[at]
      }
      if (at >= text.length) throw new HttpError('curl.quote')
      ++at
      continue
    }
    if (sign === '\\' || sign === '`' && text[at + 1] === '\n') {
      ++at
      if (text[at] === '\n' || text[at] === undefined) continue
      word += text[at]
      open = true
      continue
    }
    if (/[;|&<>]/.test(sign) || !open && sign === '#') {
      if (/[<>]/.test(sign) && /^\d$/.test(word)) open = false
      break
    }
    open = true
    if (sign === '\'' || sign === '$' && text[at + 1] === '\'') {
      const special = sign === '$'
      if (special) ++at
      let closed = false
      for (++at; at < text.length; ++at) {
        if (text[at] === '\'') { closed = true; break }
        if (!special || text[at] !== '\\') { word += text[at]; continue }
        const code = /^(?:u([\da-f]{1,4})|U([\da-f]{1,8})|x([\da-f]{1,2})|([0-7]{1,3}))/i.exec(text.slice(at + 1, at + 10))
        if (code) {
          const value = code[4] ? parseInt(code[4], 8) : parseInt(code[1] ?? code[2] ?? code[3], 16)
          word += value > 0x10FFFF ? '\uFFFD' : String.fromCodePoint(value)
          at += code[0].length
        } else {
          ++at
          word += {n: '\n', r: '\r', t: '\t', a: '\x07', b: '\b', f: '\f', v: '\v', e: '\x1B'}[text[at]] ?? text[at] ?? ''
        }
      }
      if (!closed) throw new HttpError('curl.quote')
    } else if (sign === '"') {
      let closed = false
      for (++at; at < text.length; ++at) {
        if (text[at] === '"') { closed = true; break }
        if (text[at] === '\\' && /["\\$`\n]/.test(text[at + 1] ?? '')) { ++at; if (text[at] !== '\n') word += text[at] } else word += text[at]
      }
      if (!closed) throw new HttpError('curl.quote')
    } else word += sign
  }
  push()
  return result
}

const long: Record<string, string> = {
  request: 'X', header: 'H', data: 'd', 'data-ascii': 'd', 'data-raw': 'raw', 'data-binary': 'binary', 'data-urlencode': 'encode', json: 'json', user: 'u', 'user-agent': 'A', referer: 'e', cookie: 'b', head: 'I', get: 'G', location: 'L', 'max-time': 'm', url: 'url',
  form: 'F', 'form-string': 'F', 'upload-file': 'T', insecure: 'k', output: 'o', proxy: 'x', cert: 'E', key: 'key', cacert: 'cacert', 'connect-timeout': 'quiet', 'max-redirs': 'quiet', retry: 'quiet', 'retry-delay': 'quiet', 'write-out': 'w', 'cookie-jar': 'c', 'dump-header': 'D', config: 'K', range: 'r', resolve: 'resolve', 'oauth2-bearer': 'bearer'
}
const valued = new Set(['X', 'H', 'd', 'raw', 'binary', 'encode', 'json', 'u', 'A', 'e', 'b', 'm', 'url', 'F', 'T', 'o', 'x', 'E', 'key', 'cacert', 'quiet', 'w', 'c', 'D', 'K', 'r', 'resolve', 'bearer', 'C', 'y', 'Y', 'z', 'P', 'Q', 't'])
const silent = new Set(['s', 'S', 'v', 'i', 'f', 'N', '#', 'compressed', 'silent', 'show-error', 'verbose', 'include', 'fail', 'no-buffer', 'globoff', 'g', 'progress-bar', 'http1.1', 'http2', 'fail-with-body', 'o', 'w', 'quiet', 'D', 'c', 'O', 'remote-name', 'no-progress-meter', 'ssl-no-revoke', 'tlsv1.2', 'tlsv1.3', '4', '6', 'ipv4', 'ipv6', '0', '1', '2'])

export function readCurl(source: string): {request: HttpRequest, ignored: string[]} {
  const words = shellWords(source.trim().replace(/^[$>]\s+/, ''))
  if (!/^(?:.*[\\/])?curl(?:\.exe)?$/i.test(words[0] ?? '')) throw new HttpError('curl.start')
  const headers: Header[] = [], data: string[] = [], ignored: string[] = []
  let method = '', url = '', head = false, get = false, follow = false, timeout: number | undefined, user: string | undefined, json = false, given = false, form = false, upload = false
  const set = (name: string, value: string) => { if (findHeader(headers, name.toLowerCase()) === undefined) headers.push({name, value}) }
  const option = (id: string, shown: string, value: string) => {
    const file = value.startsWith('@')
    if (id === 'X') method = value.toUpperCase()
    else if (id === 'H') {
      const at = value.indexOf(':')
      if (file) ignored.push(shown)
      else if (at > 0 && value.slice(at + 1).trim()) headers.push({name: value.slice(0, at).trim(), value: value.slice(at + 1).trim()})
      else if (/;\s*$/.test(value) && at < 0) headers.push({name: value.replace(/;\s*$/, '').trim(), value: ''})
    } else if (id === 'd' || id === 'raw' || id === 'binary' || id === 'json' || id === 'encode') {
      given = true
      if (file && id !== 'raw') { ignored.push(`${shown} ${value}`); return }
      if (id === 'encode') {
        const at = value.indexOf('=')
        if (at < 0 && value.includes('@')) { ignored.push(`${shown} ${value}`); return }
        data.push(at > 0 ? value.slice(0, at + 1) + encodeURIComponent(value.slice(at + 1)) : encodeURIComponent(value.slice(at + 1)))
      } else if (id === 'json') {
        json = true
        data.push((data.pop() ?? '') + value)
      } else data.push(id === 'd' ? value.replace(/[\r\n]/g, '') : value)
    } else if (id === 'u') user = value.includes(':') ? value : value + ':'
    else if (id === 'bearer') headers.push({name: 'Authorization', value: 'Bearer ' + value})
    else if (id === 'A') headers.push({name: 'User-Agent', value})
    else if (id === 'e') headers.push({name: 'Referer', value: value.replace(/;auto$/, '')})
    else if (id === 'r') headers.push({name: 'Range', value: 'bytes=' + value})
    else if (id === 'b') { if (value.includes('=')) headers.push({name: 'Cookie', value}); else ignored.push(shown) }
    else if (id === 'I') head = true
    else if (id === 'G') get = true
    else if (id === 'L') follow = true
    else if (id === 'm') timeout = Math.max(1, Math.min(600, Math.ceil(Number(value)) || 30))
    else if (id === 'url') url ||= value
    else if (!silent.has(id)) {
      form ||= id === 'F'
      upload ||= id === 'T'
      ignored.push(shown)
    }
  }
  for (let at = 1; at < words.length; ++at) {
    const word = words[at]
    if (word.startsWith('--') && word.length > 2) {
      const name = word.slice(2), id = long[name] ?? name
      option(id, word, valued.has(id) ? words[++at] ?? '' : '')
    } else if (word.startsWith('-') && word.length > 1) {
      for (let index = 1; index < word.length; ++index) {
        const id = word[index], rest = word.slice(index + 1)
        if (!valued.has(id)) { option(id, '-' + id, ''); continue }
        option(id, '-' + id, rest || (words[++at] ?? ''))
        break
      }
    } else if (!url) url = word
    else ignored.push(word)
  }
  if (!url) throw new HttpError('curl.address')
  let body = data.join('&')
  if (get && body) {
    url = url.replace(/#.*$/, '')
    url += (url.includes('?') ? '&' : '?') + body
    body = ''
  }
  if (json) { set('Content-Type', 'application/json'); set('Accept', 'application/json') }
  else if (given && !get && !form) set('Content-Type', 'application/x-www-form-urlencoded')
  if (user !== undefined) set('Authorization', basic(user))
  if (!/^[a-z][a-z0-9+.-]*:\/\//i.test(url)) url = 'http://' + url
  const own = headers.filter(({name}) => !/^(content-length|transfer-encoding|connection|expect|upgrade)$/i.test(name) && !name.startsWith(':'))
  return {request: {method: method || (head ? 'HEAD' : upload ? 'PUT' : (given || form) && !get ? 'POST' : 'GET'), url, headers: own, body, follow, ...timeout !== undefined && {timeout}}, ignored}
}

const quoted = (text: string) => /^[\w@%+=:,./-]+$/.test(text) ? text : `'${text.replace(/'/g, `'\\''`)}'`

export function writeCurl(source: HttpRequest): string {
  const {method, url, headers, body, follow, timeout} = prepare(source)
  const parts = ['curl']
  if (method === 'HEAD') parts[0] += ' --head'
  else if (method !== (body ? 'POST' : 'GET')) parts[0] += ` -X ${quoted(method)}`
  if (follow) parts[0] += ' -L'
  if (timeout) parts[0] += ` --max-time ${timeout}`
  parts[0] += ' ' + quoted(url)
  for (const {name, value} of headers) parts.push(`-H ${quoted(value ? `${name}: ${value}` : `${name};`)}`)
  if (body) parts.push(`--data-raw ${quoted(body)}`)
  return parts.join(' \\\n  ')
}

export function readAnswerHeaders(raw: string): Header[] {
  return raw.split(/\r?\n/).slice(1).filter(line => line.includes(':')).map(line => ({name: line.slice(0, line.indexOf(':')).trim(), value: line.slice(line.indexOf(':') + 1).trim()}))
}

export function bodyText(bytes: Uint8Array, type: string): string | undefined {
  const charset = /charset\s*=\s*"?([\w.:-]+)/i.exec(type)?.[1]
  const textual = /^\s*(text\/|application\/([\w.+-]*\+)?(json|xml|javascript|x-www-form-urlencoded|graphql|yaml))/i.test(type)
  if (!textual && !charset) {
    if (/^\s*(image|audio|video|font)\//i.test(type) && !/svg/i.test(type)) return undefined
    if (bytes.subarray(0, 4096).some(byte => byte < 9 || byte > 13 && byte < 32 && byte !== 27)) return undefined
  }
  try {
    return new TextDecoder(charset ?? 'utf-8', {fatal: !charset}).decode(bytes)
  } catch {
    return textual || charset ? new TextDecoder('utf-8').decode(bytes) : undefined
  }
}

export interface Visit {method: string, url: string}
export function remember(history: Visit[], method: string, address: string): Visit[] {
  const visit = {method, url: withoutSecrets(address)}
  return [visit, ...history.filter(item => item.method !== visit.method || item.url !== visit.url)].slice(0, 30)
}
