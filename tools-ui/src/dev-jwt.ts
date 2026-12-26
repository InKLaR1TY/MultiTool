import {base64Bytes} from './dev-encode'
import {readJson, writeJson} from './dev-json'

export interface Token {header: string, payload: string, algorithm: string, type: string, signed: Uint8Array<ArrayBuffer>, signature: Uint8Array<ArrayBuffer>, claims: Record<string, unknown>}
export type KeyForm = 'text' | 'base64'
export class JwtError extends Error { constructor(readonly code: string, readonly found = '') { super(code) } }

const part = (text: string, name: string): Uint8Array<ArrayBuffer> => {
  if (/[^A-Za-z0-9_-]/.test(text)) throw new JwtError('part', name)
  try {
    return base64Bytes(text)
  } catch {
    throw new JwtError('part', name)
  }
}

function json(bytes: Uint8Array, name: string) {
  try {
    const text = new TextDecoder('utf-8', {fatal: true}).decode(bytes)
    const node = readJson(text)
    if (node.kind !== 'object') throw new JwtError('json', name)
    return {text: writeJson(node, '  '), value: JSON.parse(text) as Record<string, unknown>}
  } catch (error) {
    if (error instanceof JwtError) throw error
    throw new JwtError('json', name)
  }
}

export function readToken(source: string): Token {
  const text = source.trim().replace(/^(authorization:\s*)?bearer\s+/i, '').replace(/^["']|["']$/g, '').replace(/\s+/g, '')
  const parts = text.split('.')
  if (parts.length === 5) throw new JwtError('encrypted')
  if (parts.length !== 3 || !parts[0] || !parts[1]) throw new JwtError('shape')
  const header = json(part(parts[0], 'header'), 'header')
  if (header.value.b64 === false) throw new JwtError('unencoded')
  const payload = json(part(parts[1], 'payload'), 'payload')
  return {
    header: header.text, payload: payload.text, claims: payload.value, algorithm: String(header.value.alg ?? ''), type: String(header.value.typ ?? ''),
    signed: new TextEncoder().encode(parts[0] + '.' + parts[1]), signature: part(parts[2], 'signature')
  }
}

export interface Moment {claim: 'exp' | 'nbf' | 'iat' | 'auth_time', time: number, state: 'past' | 'future'}

export const moments = (claims: Record<string, unknown>, now: number): Moment[] =>
  (['iat', 'auth_time', 'nbf', 'exp'] as const).flatMap(claim => {
    const value = claims[claim]
    return typeof value === 'number' && Math.abs(value * 1000) <= 8.64e15 ? [{claim, time: value * 1000, state: value * 1000 <= now ? 'past' : 'future'} as Moment] : []
  })

interface Der {tag: number, at: number, start: number, end: number}

function der(bytes: Uint8Array, at: number): Der {
  const tag = bytes[at], first = bytes[at + 1]
  let size = first, start = at + 2
  if (first & 0x80) {
    const count = first & 0x7F
    if (!count || count > 3) throw new JwtError('key')
    size = 0
    for (let index = 0; index < count; ++index) size = size * 256 + bytes[start + index]
    start += count
  }
  if (!Number.isFinite(size) || start + size > bytes.length) throw new JwtError('key')
  return {tag, at, start, end: start + size}
}

const wrapped = (tag: number, ...parts: Uint8Array[]) => {
  const size = parts.reduce((sum, item) => sum + item.length, 0)
  const head = size < 128 ? [tag, size] : size < 256 ? [tag, 0x81, size] : [tag, 0x82, size >> 8, size & 255]
  const result = new Uint8Array(head.length + size)
  result.set(head)
  parts.reduce((offset, item) => { result.set(item, offset); return offset + item.length }, head.length)
  return result
}

const rsaIdentifier = Uint8Array.of(0x30, 0x0D, 0x06, 0x09, 0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01, 0x05, 0x00)

export function publicKeyBytes(pem: string): Uint8Array<ArrayBuffer> {
  if (/PRIVATE KEY/.test(pem)) throw new JwtError('private')
  const found = /-----BEGIN (PUBLIC KEY|RSA PUBLIC KEY|CERTIFICATE)-----([^-]*)-----END \1-----/.exec(pem)
  if (!found) throw new JwtError('key')
  let bytes: Uint8Array<ArrayBuffer>
  try {
    bytes = base64Bytes(found[2])
  } catch {
    throw new JwtError('key')
  }
  if (found[1] === 'PUBLIC KEY') return bytes
  if (found[1] === 'RSA PUBLIC KEY') return wrapped(0x30, rsaIdentifier, wrapped(0x03, Uint8Array.of(0), bytes))
  const body = der(bytes, der(bytes, 0).start)
  let item = der(bytes, body.start), skip = 6
  if (item.tag !== 0xA0) --skip
  for (; skip; --skip) item = der(bytes, item.end)
  if (item.tag !== 0x30) throw new JwtError('key')
  return bytes.slice(item.at, item.end)
}

const hashes: Record<string, string> = {256: 'SHA-256', 384: 'SHA-384', 512: 'SHA-512'}
const curves: Record<string, string> = {ES256: 'P-256', ES384: 'P-384', ES512: 'P-521'}
export const keyKind = (algorithm: string) => /^HS(256|384|512)$/.test(algorithm) ? 'secret' : /^([RP]S|ES)(256|384|512)$/.test(algorithm) ? 'public' : undefined

export async function verifyToken(token: Token, key: string, form: KeyForm = 'text'): Promise<boolean> {
  const {algorithm, signature, signed} = token, kind = keyKind(algorithm)
  if (!algorithm || algorithm.toLowerCase() === 'none') throw new JwtError('none')
  if (!kind) throw new JwtError('algorithm', algorithm)
  const hash = hashes[algorithm.slice(2)]
  if (kind === 'secret') {
    if (/-----BEGIN /.test(key)) throw new JwtError('mixed', algorithm)
    let bytes: Uint8Array<ArrayBuffer>
    try {
      bytes = form === 'base64' ? base64Bytes(key) : new TextEncoder().encode(key)
    } catch {
      throw new JwtError('secret')
    }
    if (!bytes.length) throw new JwtError('secret')
    const secret = await crypto.subtle.importKey('raw', bytes, {name: 'HMAC', hash}, false, ['verify'])
    return crypto.subtle.verify('HMAC', secret, signature, signed)
  }
  const curve = curves[algorithm]
  const scheme = curve ? {name: 'ECDSA', namedCurve: curve} : {name: algorithm[0] === 'R' ? 'RSASSA-PKCS1-v1_5' : 'RSA-PSS', hash}
  let ready: CryptoKey
  try {
    if (key.trim().startsWith('{')) {
      const {kty, crv, n, e, x, y, d} = JSON.parse(key) as JsonWebKey
      if (d) throw new JwtError('private')
      ready = await crypto.subtle.importKey('jwk', curve ? {kty, crv, x, y} : {kty, n, e}, scheme, false, ['verify'])
    } else ready = await crypto.subtle.importKey('spki', publicKeyBytes(key), scheme, false, ['verify'])
  } catch (error) {
    if (error instanceof JwtError) throw error
    throw new JwtError('key_kind', algorithm)
  }
  const way = curve ? {name: 'ECDSA', hash} : algorithm[0] === 'R' ? {name: 'RSASSA-PKCS1-v1_5'} : {name: 'RSA-PSS', saltLength: Number(algorithm.slice(2)) / 8}
  return crypto.subtle.verify(way, ready, signature, signed)
}

