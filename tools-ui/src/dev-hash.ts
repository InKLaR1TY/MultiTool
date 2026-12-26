import {base64Bytes, hexText} from './dev-encode'

export const algorithms = ['md5', 'sha1', 'sha256', 'sha384', 'sha512', 'crc32'] as const
export type AlgorithmId = typeof algorithms[number]
export const algorithmNames: Record<AlgorithmId, string> = {md5: 'MD5', sha1: 'SHA-1', sha256: 'SHA-256', sha384: 'SHA-384', sha512: 'SHA-512', crc32: 'CRC32'}
const sizes: Record<number, AlgorithmId> = {8: 'crc32', 32: 'md5', 40: 'sha1', 64: 'sha256', 96: 'sha384', 128: 'sha512'}
const labels: Record<string, AlgorithmId> = {md5: 'md5', sha1: 'sha1', sha256: 'sha256', sha384: 'sha384', sha512: 'sha512', sha2256: 'sha256', sha2384: 'sha384', sha2512: 'sha512', crc32: 'crc32'}
export type Values = Partial<Record<AlgorithmId, string>>
export interface Expected {algorithm: AlgorithmId, value: string, name: string}

export function readSums(text: string): Expected[] {
  const found: Expected[] = []
  for (const line of text.split(/\r?\n/)) {
    const integrity = [...line.matchAll(/\b(sha256|sha384|sha512)-([A-Za-z0-9+/]+={0,2})/g)]
    for (const [, algorithm, body] of integrity) {
      try {
        const value = hexText(base64Bytes(body))
        if (sizes[value.length] === algorithm) found.push({algorithm, value, name: ''})
      } catch {
        continue
      }
    }
    if (integrity.length) continue
    const tagged = /^\s*([a-z][a-z0-9/-]{1,20})\s*\((.*)$/i.exec(line), split = tagged?.[2].lastIndexOf(')') ?? -1
    const hash = split < 0 ? undefined : /^\s*=\s*([0-9a-f]+)\s*$/i.exec(tagged![2].slice(split + 1))?.[1].toLowerCase()
    if (hash) {
      const algorithm = labels[tagged![1].toLowerCase().replace(/[/-]/g, '')]
      if (algorithm && sizes[hash.length] === algorithm) found.push({algorithm, value: hash, name: tagged![2].slice(0, split).trim()})
      continue
    }
    const plain = /^\s*(?:[0-9a-f]{2}[\s:-]){3,}[0-9a-f]{2}\s*$/i.test(line) ? line.replace(/[\s:-]/g, '') : line
    const all = /(?<![0-9a-z])(?:0x)?([0-9a-f]{128}|[0-9a-f]{96}|[0-9a-f]{64}|[0-9a-f]{40}|[0-9a-f]{32}|[0-9a-f]{8})(?![0-9a-z])/gi
    const match = [...plain.matchAll(all)].reduce<RegExpExecArray | undefined>((best, next) => best && best[1].length >= next[1].length ? best : next, undefined)
    if (!match) continue
    const value = match[1].toLowerCase()
    const after = /^\s+\*?(\S.*)$/.exec(plain.slice(match.index + match[0].length))?.[1]
    found.push({algorithm: sizes[value.length], value, name: (after ?? '').trim()})
  }
  return found
}

export const baseName = (path: string) => path.split(/[\\/]/).at(-1) ?? path

export type Verdict = 'match' | 'mismatch' | 'absent' | 'unknown'

export function verdict(expected: Expected[], values: Values, name = ''): Verdict {
  if (!expected.length) return 'unknown'
  const named = expected.filter(item => item.name && baseName(item.name).toLowerCase() === name.toLowerCase())
  const list = named.length ? named : expected
  const known = list.filter(item => values[item.algorithm])
  if (known.some(item => values[item.algorithm] === item.value)) return 'match'
  return known.length ? 'mismatch' : 'absent'
}
