export const sets = {lower: 'abcdefghijklmnopqrstuvwxyz', upper: 'ABCDEFGHIJKLMNOPQRSTUVWXYZ', digits: '0123456789', symbols: '!#$%&()*+,-./:;<=>?@[]^_{|}~'}
export type SetName = keyof typeof sets
export const setNames = Object.keys(sets) as SetName[]
const alike = /[Il1|O0oB8S5Z2]/g

export type Fill = (values: Uint32Array<ArrayBuffer>) => void
const secure: Fill = values => { crypto.getRandomValues(values) }

export function below(limit: number, fill: Fill = secure): number {
  if (!Number.isInteger(limit) || limit < 1 || limit > 2 ** 32) throw new RangeError('limit')
  const last = Math.floor(2 ** 32 / limit) * limit
  const value = new Uint32Array(1)
  do fill(value)
  while (value[0] >= last)
  return value[0] % limit
}

export interface PasswordOptions {length: number, chosen: SetName[], distinct: boolean}

export const letters = ({chosen, distinct}: Pick<PasswordOptions, 'chosen' | 'distinct'>) =>
  chosen.map(name => distinct ? sets[name].replace(alike, '') : sets[name])

export function makePassword(options: PasswordOptions, fill: Fill = secure): string {
  const groups = letters(options), all = groups.join('')
  if (!all || options.length < groups.length) throw new RangeError('options')
  for (;;) {
    const password = Array.from({length: options.length}, () => all[below(all.length, fill)]).join('')
    if (groups.every(group => [...password].some(letter => group.includes(letter)))) return password
  }
}

const bits = (count: bigint) => {
  if (count <= 0n) return 0
  const digits = count.toString(2)
  return digits.length - 53 > 0 ? Math.log2(Number(BigInt('0b' + digits.slice(0, 53)))) + digits.length - 53 : Math.log2(Number(count))
}

export function passwordBits(options: PasswordOptions): number {
  const groups = letters(options).map(group => group.length), total = groups.reduce((sum, size) => sum + size, 0)
  let count = 0n
  for (let mask = 0; mask < 1 << groups.length; ++mask) {
    let rest = total, sign = 1n
    groups.forEach((size, index) => { if (mask >> index & 1) { rest -= size; sign = -sign } })
    count += sign * BigInt(rest) ** BigInt(options.length)
  }
  return bits(count)
}

export interface PhraseOptions {count: number, separator: string, capital: boolean, digit: boolean}

export function makePhrase(words: string[], {count, separator, capital, digit}: PhraseOptions, fill: Fill = secure): string {
  const chosen = Array.from({length: count}, () => words[below(words.length, fill)]).map(word => capital ? word[0].toUpperCase() + word.slice(1) : word)
  if (digit) chosen[below(count, fill)] += below(10, fill)
  return chosen.join(separator)
}

export const phraseBits = (words: number, {count, digit}: Pick<PhraseOptions, 'count' | 'digit'>) => count * Math.log2(words) + (digit ? Math.log2(count * 10) : 0)

export const strength = (value: number) => value < 45 ? 'weak' : value < 65 ? 'fair' : value < 100 ? 'good' : 'great'
