export const algorithms = ['md5', 'sha1', 'sha256', 'sha384', 'sha512'] as const
export type Algorithm = typeof algorithms[number]
export const titles: Record<Algorithm, string> = {md5: 'MD5', sha1: 'SHA-1', sha256: 'SHA-256', sha384: 'SHA-384', sha512: 'SHA-512'}
const lengths: Record<number, Algorithm> = {32: 'md5', 40: 'sha1', 64: 'sha256', 96: 'sha384', 128: 'sha512'}

export function pastedSum(text: string): {algorithm: Algorithm, sum: string} | undefined {
  for (const word of [text.replace(/[\s:-]/g, ''), ...text.split(/[^\p{L}\p{N}]+/u)]) {
    const algorithm = /^[0-9a-f]+$/i.test(word) ? lengths[word.length] : undefined
    if (algorithm) return {algorithm, sum: word.toLowerCase()}
  }
  return undefined
}

export const sumList = (path: string) => /\.(md5|sha1|sha256|sha384|sha512|md5sum|sha1sum|sha256sum|sha512sum)$/i.test(path)
