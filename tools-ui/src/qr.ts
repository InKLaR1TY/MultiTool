export type QrLevel = 'L' | 'M' | 'Q' | 'H'

const levels: Record<QrLevel, {row: number, bits: number}> = {L: {row: 0, bits: 1}, M: {row: 1, bits: 0}, Q: {row: 2, bits: 3}, H: {row: 3, bits: 2}}
const correction = [
  [7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30],
  [10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28],
  [13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30],
  [17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30]
]
const blockCount = [
  [1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25],
  [1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49],
  [1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68],
  [1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81]
]

const letters = '0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ $%*+-./:'
type Mode = 0 | 1 | 2
const modeBits = [1, 2, 4]
const lengthBits = [[10, 12, 14], [9, 11, 13], [8, 16, 16]]
const bandOf = (version: number) => version <= 9 ? 0 : version <= 26 ? 1 : 2
interface Segment {mode: Mode, text: string}

const encoder = new TextEncoder()
const power = new Uint8Array(510), log = new Uint8Array(256)
for (let i = 0, value = 1; i < 255; ++i) {
  power[i] = power[i + 255] = value
  log[value] = i
  value = value << 1 ^ (value & 128 ? 0x11D : 0)
}
const multiply = (a: number, b: number) => a && b ? power[log[a] + log[b]] : 0

export function errorCodewords(data: number[], count: number): number[] {
  let divisor = [1]
  for (let i = 0; i < count; ++i) {
    const next = [...divisor, 0]
    divisor.forEach((value, index) => { next[index + 1] ^= multiply(value, power[i]) })
    divisor = next
  }
  const rest = new Array<number>(count).fill(0)
  for (const byte of data) {
    const factor = byte ^ rest.shift()!
    rest.push(0)
    for (let i = 0; i < count; ++i) rest[i] ^= multiply(divisor[i + 1], factor)
  }
  return rest
}

function rawModules(version: number): number {
  let result = (16 * version + 128) * version + 64
  if (version >= 2) {
    const marks = Math.floor(version / 7) + 2
    result -= (25 * marks - 10) * marks - 55
    if (version >= 7) result -= 36
  }
  return result
}

export const dataCodewords = (version: number, level: QrLevel) => {
  const {row} = levels[level]
  return Math.floor(rawModules(version) / 8) - correction[row][version - 1] * blockCount[row][version - 1]
}

function split(text: string, band: number): Segment[] {
  const characters = [...text]
  const costs = [[0, 0, 0]], origins: Mode[][] = []
  for (const character of characters) {
    const before = costs.at(-1)!
    const own = [/^\d$/.test(character) ? 20 : Infinity, letters.includes(character) ? 33 : Infinity, encoder.encode(character).length * 48]
    const first = costs.length === 1
    const cost: number[] = [], origin: Mode[] = []
    for (const mode of [0, 1, 2] as const) {
      let best = Infinity, from: Mode = mode
      for (const previous of [mode, 0, 1, 2] as Mode[]) {
        const head = first || previous !== mode ? (4 + lengthBits[mode][band]) * 6 : 0
        const value = (first ? 0 : previous === mode ? before[previous] : Math.ceil(before[previous] / 6) * 6) + head + own[mode]
        if (value < best) { best = value; from = previous }
      }
      cost.push(best)
      origin.push(from)
    }
    costs.push(cost)
    origins.push(origin)
  }
  if (!characters.length) return []
  const last = costs.at(-1)!
  let mode = last.indexOf(Math.min(...last)) as Mode
  const segments: Segment[] = []
  for (let i = characters.length - 1; i >= 0; --i) {
    const current = segments[0]
    if (current?.mode === mode) current.text = characters[i] + current.text
    else segments.unshift({mode, text: characters[i]})
    mode = origins[i][mode]
  }
  return segments
}

function write(segments: Segment[], version: number): number[] | undefined {
  const bits: number[] = []
  const put = (value: number, count: number) => { for (let i = count - 1; i >= 0; --i) bits.push(value >>> i & 1) }
  for (const {mode, text} of segments) {
    const bytes = mode === 2 ? encoder.encode(text) : undefined
    const count = bytes?.length ?? text.length, width = lengthBits[mode][bandOf(version)]
    if (count >= 2 ** width) return undefined
    put(modeBits[mode], 4)
    put(count, width)
    if (bytes) for (const byte of bytes) put(byte, 8)
    else if (mode === 0) for (let i = 0; i < count; i += 3) {
      const part = text.slice(i, i + 3)
      put(Number(part), part.length * 3 + 1)
    } else for (let i = 0; i < count; i += 2) {
      if (i + 1 < count) put(letters.indexOf(text[i]) * 45 + letters.indexOf(text[i + 1]), 11)
      else put(letters.indexOf(text[i]), 6)
    }
  }
  return bits
}

export function codewords(text: string, level: QrLevel): {version: number, data: number[]} {
  let band = -1, segments: Segment[] = []
  for (let version = 1; version <= 40; ++version) {
    if (bandOf(version) !== band) segments = split(text, band = bandOf(version))
    const bits = write(segments, version), size = dataCodewords(version, level) * 8
    if (!bits || bits.length > size) continue
    bits.push(...new Array<number>(Math.min(4, size - bits.length)).fill(0))
    while (bits.length % 8) bits.push(0)
    const data: number[] = []
    for (let i = 0; i < bits.length; i += 8) data.push(parseInt(bits.slice(i, i + 8).join(''), 2))
    for (let pad = 0xEC; data.length < size / 8; pad ^= 0xEC ^ 0x11) data.push(pad)
    return {version, data}
  }
  throw new RangeError('qr.too_long')
}

function interleave(data: number[], version: number, level: QrLevel): number[] {
  const {row} = levels[level]
  const blocks = blockCount[row][version - 1], extra = correction[row][version - 1]
  const total = Math.floor(rawModules(version) / 8)
  const short = Math.floor(total / blocks) - extra, shortBlocks = blocks - total % blocks
  const parts: number[][] = []
  for (let i = 0, place = 0; i < blocks; ++i) {
    const size = short + (i < shortBlocks ? 0 : 1)
    parts.push(data.slice(place, place += size))
  }
  const checks = parts.map(part => errorCodewords(part, extra))
  const result: number[] = []
  for (let i = 0; i <= short; ++i) for (const part of parts) if (i < part.length) result.push(part[i])
  for (let i = 0; i < extra; ++i) for (const check of checks) result.push(check[i])
  return result
}

function marks(version: number): number[] {
  if (version === 1) return []
  const count = Math.floor(version / 7) + 2
  const step = version === 32 ? 26 : Math.ceil((version * 4 + 4) / (count * 2 - 2)) * 2
  const result = [6]
  for (let place = version * 4 + 10; result.length < count; place -= step) result.splice(1, 0, place)
  return result
}

const masks: ((x: number, y: number) => boolean)[] = [
  (x, y) => (x + y) % 2 === 0,
  (_, y) => y % 2 === 0,
  x => x % 3 === 0,
  (x, y) => (x + y) % 3 === 0,
  (x, y) => (Math.floor(x / 3) + Math.floor(y / 2)) % 2 === 0,
  (x, y) => x * y % 2 + x * y % 3 === 0,
  (x, y) => (x * y % 2 + x * y % 3) % 2 === 0,
  (x, y) => ((x + y) % 2 + x * y % 3) % 2 === 0
]

function linePenalty(line: Uint8Array): number {
  const size = line.length
  let result = 0
  for (let start = 0, i = 1; i <= size; ++i) {
    if (i < size && line[i] === line[start]) continue
    if (i - start >= 5) result += i - start - 2
    start = i
  }
  const dark = (i: number) => i >= 0 && i < size && line[i] === 1
  for (let i = 0; i + 7 <= size; ++i) {
    if (!(line[i] && !line[i + 1] && line[i + 2] && line[i + 3] && line[i + 4] && !line[i + 5] && line[i + 6])) continue
    if (![1, 2, 3, 4].some(step => dark(i - step))) result += 40
    if (![7, 8, 9, 10].some(step => dark(i + step))) result += 40
  }
  return result
}

export function penalty(grid: Uint8Array[]): number {
  const size = grid.length
  let result = 0, dark = 0
  for (let i = 0; i < size; ++i) result += linePenalty(grid[i]) + linePenalty(Uint8Array.from(grid, row => row[i]))
  for (let y = 0; y < size; ++y) for (let x = 0; x < size; ++x) {
    dark += grid[y][x]
    if (x && y && grid[y][x] === grid[y - 1][x] && grid[y][x] === grid[y][x - 1] && grid[y][x] === grid[y - 1][x - 1]) result += 3
  }
  return result + Math.floor(Math.abs(dark * 20 - size * size * 10) / (size * size)) * 10
}

function draw(words: number[], version: number, level: QrLevel): Uint8Array[] {
  const size = version * 4 + 17
  const empty = () => Array.from({length: size}, () => new Uint8Array(size))
  const grid = empty(), fixed = empty()
  const set = (x: number, y: number, dark: boolean) => {
    if (x < 0 || y < 0 || x >= size || y >= size) return
    grid[y][x] = Number(dark)
    fixed[y][x] = 1
  }
  for (let i = 0; i < size; ++i) { set(6, i, i % 2 === 0); set(i, 6, i % 2 === 0) }
  for (const [cx, cy] of [[3, 3], [size - 4, 3], [3, size - 4]]) for (let dy = -4; dy <= 4; ++dy) for (let dx = -4; dx <= 4; ++dx) {
    const ring = Math.max(Math.abs(dx), Math.abs(dy))
    set(cx + dx, cy + dy, ring !== 2 && ring !== 4)
  }
  const places = marks(version), last = places.at(-1)
  for (const cx of places) for (const cy of places) {
    if ((cx === 6 && (cy === 6 || cy === last)) || (cx === last && cy === 6)) continue
    for (let dy = -2; dy <= 2; ++dy) for (let dx = -2; dx <= 2; ++dx) set(cx + dx, cy + dy, Math.max(Math.abs(dx), Math.abs(dy)) !== 1)
  }
  const format = (mask: number) => {
    const data = levels[level].bits << 3 | mask
    let rest = data
    for (let i = 0; i < 10; ++i) rest = rest << 1 ^ (rest >>> 9) * 0x537
    const code = (data << 10 | rest) ^ 0x5412
    const bit = (i: number) => (code >>> i & 1) === 1
    for (let i = 0; i < 6; ++i) set(8, i, bit(i))
    set(8, 7, bit(6))
    set(8, 8, bit(7))
    set(7, 8, bit(8))
    for (let i = 9; i < 15; ++i) set(14 - i, 8, bit(i))
    for (let i = 0; i < 8; ++i) set(size - 1 - i, 8, bit(i))
    for (let i = 8; i < 15; ++i) set(8, size - 15 + i, bit(i))
    set(8, size - 8, true)
  }
  format(0)
  if (version >= 7) {
    let rest = version
    for (let i = 0; i < 12; ++i) rest = rest << 1 ^ (rest >>> 11) * 0x1F25
    const code = version << 12 | rest
    for (let i = 0; i < 18; ++i) {
      const dark = (code >>> i & 1) === 1, a = size - 11 + i % 3, b = Math.floor(i / 3)
      set(a, b, dark)
      set(b, a, dark)
    }
  }
  let place = 0
  for (let right = size - 1; right >= 1; right -= 2) {
    if (right === 6) right = 5
    for (let step = 0; step < size; ++step) for (let side = 0; side < 2; ++side) {
      const x = right - side, y = (right + 1 & 2) === 0 ? size - 1 - step : step
      if (fixed[y][x] || place >= words.length * 8) continue
      grid[y][x] = words[place >>> 3] >>> 7 - place % 8 & 1
      ++place
    }
  }
  const flip = (mask: number) => {
    for (let y = 0; y < size; ++y) for (let x = 0; x < size; ++x) if (!fixed[y][x] && masks[mask](x, y)) grid[y][x] ^= 1
  }
  let best = 0, least = Infinity
  for (let mask = 0; mask < 8; ++mask) {
    flip(mask)
    format(mask)
    const value = penalty(grid)
    if (value < least) { best = mask; least = value }
    flip(mask)
  }
  flip(best)
  format(best)
  return grid
}

export function encodeQr(text: string, level: QrLevel = 'M'): boolean[][] {
  const {version, data} = codewords(text, level)
  return draw(interleave(data, version, level), version, level).map(row => Array.from(row, value => value === 1))
}
