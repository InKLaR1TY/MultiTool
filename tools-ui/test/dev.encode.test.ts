import {describe, expect, it} from 'vitest'
import {base64Bytes, charsets, decode, detectKind, encode, kinds, knownFile, toBytes} from '../src/dev-encode'
import {PlaceError} from '../src/dev-json'

const plain = {charset: 'utf-8'} as const
const code = (work: () => unknown) => {
  try { work() } catch (error) { if (error instanceof PlaceError) return error.code }
  return undefined
}

describe('encode', () => {
  it.each(kinds)('%s returns the same text', kind => {
    const text = 'Привет, "мир" & <b>100%</b> + ёж №1\n\ttail'
    for (const charset of charsets) for (const all of [false, true]) for (const plus of [false, true]) {
      const options = {charset, all, plus}
      expect(decode(encode(text, kind, options), kind, options)).toBe(text)
    }
    expect(decode(encode('😀 𝄞', kind, {charset: 'utf-16le'}), kind, {charset: 'utf-16le'})).toBe('😀 𝄞')
  })

  it('gives the usual forms', () => {
    expect(encode('Привет', 'base64', plain)).toBe('0J/RgNC40LLQtdGC')
    expect(encode('Привет', 'base64url', plain)).toBe('0J_RgNC40LLQtdGC')
    expect(encode('a b&я', 'url', plain)).toBe('a%20b%26%D1%8F')
    expect(encode('a я', 'url', {charset: 'windows-1251', plus: true})).toBe('a+%FF')
    expect(encode('<a>', 'html', plain)).toBe('&lt;a&gt;')
    expect(encode('я😀', 'html', {...plain, all: true})).toBe('&#1103;&#128512;')
    expect(encode('Яz', 'unicode', plain)).toBe('\\u042fz')
    expect(encode('Яz', 'hex', plain)).toBe('d0 af 7a')
  })

  it('reads loose input', () => {
    expect(decode('0J_RgNC4\r\n0LLQtdGC', 'base64', plain)).toBe('Привет')
    expect(decode('data:text/plain;base64,YQ==', 'base64', plain)).toBe('a')
    expect(decode('0x41, 0x42', 'hex', plain)).toBe('AB')
    expect(decode('\\x41\\x42', 'hex', plain)).toBe('AB')
    expect(decode('U+1F600 \\u{1F600} \\ud83d\\ude00 %u042F', 'unicode', plain)).toBe('😀 😀 😀 Я')
    expect(decode('&nbsp;&#x42f;&unknown;&#0;', 'html', plain)).toBe('\u00A0Я&unknown;\uFFFD')
    expect(decode('&#150;&#128;&#x9F;&#129;&#xD800;&#1114112;&amp;lt;', 'html', plain)).toBe('–€Ÿ\u0081\uFFFD\uFFFD&lt;')
  })

  it('keeps backslashes and other text that looks encoded', () => {
    for (const text of ['C:\\u0041\\x41', '%u0041 U+0041 u+0041', '\\', '\\\\я\\', '100% U+', '\\u{41}\\U00000041'])
      for (const all of [false, true]) expect(decode(encode(text, 'unicode', {...plain, all}), 'unicode', plain)).toBe(text)
    expect(JSON.parse(`"${encode('C:\\new', 'unicode', plain)}"`)).toBe('C:\\new')
  })

  it('stays fast on megabytes', () => {
    const size = 3_000_000, start = Date.now()
    const many = (part: string) => part.repeat(size / part.length)
    expect(detectKind(many('41 ').trim())).toBe('hex')
    expect(detectKind(many('\\x41'))).toBe('hex')
    expect(detectKind(many('41'))).toBe('hex')
    expect(detectKind(many('QUJD'))).toBe('base64')
    for (const text of ['a' + many(' ') + '!', many('=') + 'a', many('a\n') + ' b', many('a '), many('%41'), many('&#x'), many('\\u'), 'a' + many('=')]) detectKind(text)
    expect(code(() => decode(many('=') + 'a', 'base64', plain))).toBe('base64')
    expect(decode(many('41 '), 'hex', plain).length).toBe(1_000_000)
    expect(decode(many('%D0%9F'), 'url', plain).length).toBe(500_000)
    expect(Date.now() - start).toBeLessThan(15000)
  }, 40000)

  it('refuses what cannot be converted', () => {
    expect(code(() => encode('日', 'base64', {charset: 'windows-1251'}))).toBe('absent')
    expect(code(() => encode('\uD800', 'base64', plain))).toBe('surrogate')
    expect(code(() => decode('a*b', 'base64', plain))).toBe('base64')
    expect(code(() => decode('abcde', 'base64', plain))).toBe('length')
    expect(code(() => decode('/w==', 'base64', plain))).toBe('charset')
    expect(code(() => decode('100%', 'url', plain))).toBe('percent')
    expect(code(() => decode('abc', 'hex', plain))).toBe('hex_length')
    expect(code(() => decode('xy', 'hex', plain))).toBe('hex')
  })

  it.each([
    ['0J/RgNC40LLQtdGC', 'base64'], ['SGVsbG8sIHdvcmxk', 'base64'], ['eyJhIjoxfV-_', undefined], ['a%20b', 'url'], ['&lt;b&gt;', 'html'], ['\\u041f', 'unicode'], ['d0 af 7a', 'hex'], ['deadbeef01', 'hex'],
    ['hello', undefined], ['Hello world', undefined], ['100%', undefined], ['internationalization', undefined], ['', undefined], ['data:image/png;base64,iVBORw0KGgo=', 'base64']
  ])('recognises %s', (text, kind) => expect(detectKind(text)).toBe(kind))

  it('handles megabytes and names a file', () => {
    const bytes = new Uint8Array(3_000_000).map((_, index) => index * 7)
    expect(base64Bytes(encode(new TextDecoder('utf-16le').decode(toBytes('я'.repeat(500000), 'utf-16le')), 'base64', {charset: 'utf-16le'})).length).toBe(1000000)
    expect(bytes.length).toBe(3_000_000)
    expect(knownFile(base64Bytes('iVBORw0KGgo='))).toBe('PNG')
  })
})
