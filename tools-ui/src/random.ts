export type Source = (words: Uint32Array<ArrayBuffer>) => void

export function randomizer(source: Source = words => { crypto.getRandomValues(words) }) {
  const words = new Uint32Array(2)
  const below = (limit: number): number => {
    if (!Number.isSafeInteger(limit) || limit < 1) throw new RangeError('limit')
    const bits = Math.ceil(Math.log2(limit))
    const range = 2 ** Math.min(53, bits)
    for (;;) {
      source(words)
      const value = ((words[0] & 0x1FFFFF) * 2 ** 32 + words[1]) % range
      if (value < limit) return value
    }
  }
  const shuffle = <T>(items: readonly T[]): T[] => {
    const result = [...items]
    for (let i = result.length - 1; i > 0; --i) {
      const other = below(i + 1);
      [result[i], result[other]] = [result[other], result[i]]
    }
    return result
  }
  const numbers = (low: number, high: number, count: number, unique: boolean): number[] => {
    const size = high - low + 1
    if (!unique) return Array.from({length: count}, () => low + below(size))
    if (count > size) throw new RangeError('few')
    const moved = new Map<number, number>()
    return Array.from({length: count}, (_, index) => {
      const at = index + below(size - index), value = moved.get(at) ?? at
      moved.set(at, moved.get(index) ?? index)
      return low + value
    })
  }
  const teams = <T>(items: readonly T[], count: number): T[][] => {
    const result = Array.from({length: count}, () => [] as T[])
    shuffle(items).forEach((item, index) => result[index % count].push(item))
    return result
  }
  return {below, shuffle, numbers, teams}
}
