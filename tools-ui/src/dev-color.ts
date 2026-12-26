export interface Color {r: number, g: number, b: number, a: number}
export class ColorError extends Error { constructor(readonly code: string) { super(code) } }

const table = `aliceblue f0f8ff antiquewhite faebd7 aqua 00ffff aquamarine 7fffd4 azure f0ffff beige f5f5dc bisque ffe4c4 black 000000 blanchedalmond ffebcd blue 0000ff blueviolet 8a2be2 brown a52a2a burlywood deb887 cadetblue 5f9ea0 chartreuse 7fff00 chocolate d2691e coral ff7f50 cornflowerblue 6495ed cornsilk fff8dc crimson dc143c cyan 00ffff darkblue 00008b darkcyan 008b8b darkgoldenrod b8860b darkgray a9a9a9 darkgreen 006400 darkgrey a9a9a9 darkkhaki bdb76b darkmagenta 8b008b darkolivegreen 556b2f darkorange ff8c00 darkorchid 9932cc darkred 8b0000 darksalmon e9967a darkseagreen 8fbc8f darkslateblue 483d8b darkslategray 2f4f4f darkslategrey 2f4f4f darkturquoise 00ced1 darkviolet 9400d3 deeppink ff1493 deepskyblue 00bfff dimgray 696969 dimgrey 696969 dodgerblue 1e90ff firebrick b22222 floralwhite fffaf0 forestgreen 228b22 fuchsia ff00ff gainsboro dcdcdc ghostwhite f8f8ff gold ffd700 goldenrod daa520 gray 808080 green 008000 greenyellow adff2f grey 808080 honeydew f0fff0 hotpink ff69b4 indianred cd5c5c indigo 4b0082 ivory fffff0 khaki f0e68c lavender e6e6fa lavenderblush fff0f5 lawngreen 7cfc00 lemonchiffon fffacd lightblue add8e6 lightcoral f08080 lightcyan e0ffff lightgoldenrodyellow fafad2 lightgray d3d3d3 lightgreen 90ee90 lightgrey d3d3d3 lightpink ffb6c1 lightsalmon ffa07a lightseagreen 20b2aa lightskyblue 87cefa lightslategray 778899 lightslategrey 778899 lightsteelblue b0c4de lightyellow ffffe0 lime 00ff00 limegreen 32cd32 linen faf0e6 magenta ff00ff maroon 800000 mediumaquamarine 66cdaa mediumblue 0000cd mediumorchid ba55d3 mediumpurple 9370db mediumseagreen 3cb371 mediumslateblue 7b68ee mediumspringgreen 00fa9a mediumturquoise 48d1cc mediumvioletred c71585 midnightblue 191970 mintcream f5fffa mistyrose ffe4e1 moccasin ffe4b5 navajowhite ffdead navy 000080 oldlace fdf5e6 olive 808000 olivedrab 6b8e23 orange ffa500 orangered ff4500 orchid da70d6 palegoldenrod eee8aa palegreen 98fb98 paleturquoise afeeee palevioletred db7093 papayawhip ffefd5 peachpuff ffdab9 peru cd853f pink ffc0cb plum dda0dd powderblue b0e0e6 purple 800080 rebeccapurple 663399 red ff0000 rosybrown bc8f8f royalblue 4169e1 saddlebrown 8b4513 salmon fa8072 sandybrown f4a460 seagreen 2e8b57 seashell fff5ee sienna a0522d silver c0c0c0 skyblue 87ceeb slateblue 6a5acd slategray 708090 slategrey 708090 snow fffafa springgreen 00ff7f steelblue 4682b4 tan d2b48c teal 008080 thistle d8bfd8 tomato ff6347 turquoise 40e0d0 violet ee82ee wheat f5deb3 white ffffff whitesmoke f5f5f5 yellow ffff00 yellowgreen 9acd32`.split(' ')
export const names = new Map(Array.from({length: table.length / 2}, (_, index) => [table[index * 2], table[index * 2 + 1]]))

const clamp = (value: number, low = 0, high = 1) => Math.max(low, Math.min(high, value))
const turn = (value: number) => (value % 360 + 360) % 360

export function fromHsv(h: number, s: number, v: number, a = 1): Color {
  const channel = (n: number) => { const k = (n + turn(h) / 60) % 6; return v - v * s * Math.max(0, Math.min(k, 4 - k, 1)) }
  return {r: channel(5), g: channel(3), b: channel(1), a}
}

export function fromHsl(h: number, s: number, l: number, a = 1): Color {
  const v = l + s * Math.min(l, 1 - l)
  return fromHsv(h, v ? 2 * (1 - l / v) : 0, v, a)
}

export function toHsv({r, g, b}: Color): [number, number, number] {
  const high = Math.max(r, g, b), range = high - Math.min(r, g, b)
  const hue = range < 1e-9 ? 0 : high === r ? (g - b) / range : high === g ? (b - r) / range + 2 : (r - g) / range + 4
  return [turn(hue * 60), high ? range / high : 0, high]
}

export function toHsl(color: Color): [number, number, number] {
  const [h, s, v] = toHsv(color), l = v * (1 - s / 2)
  return [h, l < 1e-9 || l > 1 - 1e-9 ? 0 : (v - l) / Math.min(l, 1 - l), l]
}

const linear = (value: number) => value <= .04045 ? value / 12.92 : ((value + .055) / 1.055) ** 2.4
const curved = (value: number) => value <= .0031308 ? value * 12.92 : 1.055 * value ** (1 / 2.4) - .055

export function toOklch(color: Color): [number, number, number] {
  const r = linear(color.r), g = linear(color.g), b = linear(color.b)
  const l = Math.cbrt(.4122214708 * r + .5363325363 * g + .0514459929 * b), m = Math.cbrt(.2119034982 * r + .6806995451 * g + .1073969566 * b), s = Math.cbrt(.0883024619 * r + .2817188376 * g + .6299787005 * b)
  const light = .2104542553 * l + .793617785 * m - .0040720468 * s, x = 1.9779984951 * l - 2.428592205 * m + .4505937099 * s, y = .0259040371 * l + .7827717662 * m - .808675766 * s
  const chroma = Math.hypot(x, y)
  return [light, chroma < 1e-4 ? 0 : chroma, chroma < 1e-4 ? 0 : turn(Math.atan2(y, x) * 180 / Math.PI)]
}

function rawOklch(light: number, chroma: number, hue: number): [number, number, number] {
  const x = chroma * Math.cos(hue * Math.PI / 180), y = chroma * Math.sin(hue * Math.PI / 180)
  const l = (light + .3963377774 * x + .2158037573 * y) ** 3, m = (light - .1055613458 * x - .0638541728 * y) ** 3, s = (light - .0894841775 * x - 1.291485548 * y) ** 3
  return [curved(4.0767416621 * l - 3.3077115913 * m + .2309699292 * s), curved(-1.2684380046 * l + 2.6097574011 * m - .3413193965 * s), curved(-.0041960863 * l - .7034186147 * m + 1.707614701 * s)]
}

const inside = (channels: number[]) => channels.every(value => value > -.0005 && value < 1.0005)

export function fromOklch(light: number, chroma: number, hue: number, a = 1): {color: Color, clipped: boolean} {
  const make = ([r, g, b]: number[]): Color => ({r: clamp(r), g: clamp(g), b: clamp(b), a})
  if (light <= 0 || light >= 1) return {color: make(light <= 0 ? [0, 0, 0] : [1, 1, 1]), clipped: false}
  const first = rawOklch(light, chroma, hue)
  if (inside(first)) return {color: make(first), clipped: false}
  let low = 0, high = chroma
  for (let step = 0; step < 24; ++step) {
    const middle = (low + high) / 2
    if (inside(rawOklch(light, middle, hue))) low = middle
    else high = middle
  }
  return {color: make(rawOklch(light, low, hue)), clipped: true}
}

export function toCmyk({r, g, b}: Color): [number, number, number, number] {
  const k = 1 - Math.max(r, g, b)
  return k > 1 - 1e-9 ? [0, 0, 0, 1] : [(1 - r - k) / (1 - k), (1 - g - k) / (1 - k), (1 - b - k) / (1 - k), k]
}

export function readColor(source: string): {color: Color, clipped: boolean} {
  const text = source.trim().toLowerCase().replace(/;$/, '').trim(), named = names.get(text)
  const done = (color: Color, clipped = false) => ({color, clipped})
  if (!text) throw new ColorError('blank')
  if (text.length > 200) throw new ColorError('unknown')
  if (text === 'transparent') return done({r: 0, g: 0, b: 0, a: 0})
  const hex = named ?? /^(?:#|0x)?([0-9a-f]{3,4}|[0-9a-f]{6}|[0-9a-f]{8})$/.exec(text)?.[1]
  if (hex) {
    const full = hex.length < 6 ? [...hex].map(digit => digit + digit).join('') : hex
    const [r, g, b, a = 1] = full.match(/../g)!.map(pair => parseInt(pair, 16) / 255)
    return done({r, g, b, a})
  }
  const call = /^(rgba?|hsla?|hsva?|hsba?|oklch|cmyk|device-cmyk)\s*\(([^()]*)\)$/.exec(text) ?? /^()(\d{1,3}\s*[,\s]\s*\d{1,3}\s*[,\s]\s*\d{1,3})$/.exec(text)
  if (!call) throw new ColorError('unknown')
  const kind = call[1].replace('device-', '').replace(/^(rgb|hsl|hsv|hsb)a$/, '$1') || 'rgb', items = call[2].trim().split(/\s*[,/]\s*|\s+/)
  const parts = items.map(item => {
    const found = /^([+-]?(?:\d+\.?\d*|\.\d+))(%|deg|rad|turn|grad)?$/.exec(item)
    if (!found && item !== 'none') throw new ColorError('number')
    return {value: found ? Number(found[1]) : 0, unit: found?.[2] ?? ''}
  })
  const need = kind === 'cmyk' ? 4 : 3
  if (parts.length < need || parts.length > need + 1) throw new ColorError('count')
  const share = (index: number, whole = 100) => clamp(parts[index].unit === '%' ? parts[index].value / 100 : parts[index].value / whole)
  const hue = (index: number) => parts[index].value * ({rad: 180 / Math.PI, turn: 360, grad: .9}[parts[index].unit] ?? 1)
  const alpha = parts[need] ? share(need, 1) : 1
  if (kind === 'rgb') return done({r: share(0, 255), g: share(1, 255), b: share(2, 255), a: alpha})
  if (kind === 'hsl') return done(fromHsl(hue(0), share(1), share(2), alpha))
  if (kind === 'hsv' || kind === 'hsb') return done(fromHsv(hue(0), share(1), share(2), alpha))
  if (kind === 'oklch') return fromOklch(share(0, 1), Math.max(0, parts[1].unit === '%' ? parts[1].value / 100 * .4 : parts[1].value), hue(2), alpha)
  const k = share(3), channel = (index: number) => (1 - share(index)) * (1 - k)
  return done({r: channel(0), g: channel(1), b: channel(2), a: alpha})
}

const byte = (value: number) => Math.round(clamp(value) * 255)
const round = (value: number, digits: number) => String(Number(value.toFixed(digits)))
export const hex = ({r, g, b, a}: Color) => '#' + [r, g, b, ...a < 1 ? [a] : []].map(value => byte(value).toString(16).padStart(2, '0')).join('').toUpperCase()

export const formats = ['hex', 'rgb', 'hsl', 'hsv', 'oklch', 'cmyk', 'name'] as const
export type Format = typeof formats[number]

export function writeColor(color: Color, format: Format): string {
  const tail = color.a < 1 ? ` / ${round(color.a, 3)}` : '', percent = (value: number, digits = 1) => round(value * 100, digits) + '%'
  if (format === 'hex') return hex(color)
  if (format === 'rgb') return `rgb(${byte(color.r)} ${byte(color.g)} ${byte(color.b)}${tail})`
  if (format === 'hsl' || format === 'hsv') {
    const [h, s, l] = format === 'hsl' ? toHsl(color) : toHsv(color)
    return `${format}(${round(h, 1) === '360' ? 0 : round(h, 1)} ${percent(s)} ${percent(l)}${tail})`
  }
  if (format === 'oklch') { const [l, c, h] = toOklch(color); return `oklch(${percent(l, 2)} ${round(c, 4)} ${round(h, 2)}${tail})` }
  if (format === 'cmyk') return `cmyk(${toCmyk(color).map(value => percent(value, 0)).join(', ')})`
  const opaque = hex({...color, a: 1}).slice(1).toLowerCase()
  return color.a < 1 ? '' : [...names].find(([, value]) => value === opaque)?.[0] ?? ''
}

export function nearestName(color: Color): string {
  const lab = (item: Color) => { const [l, c, h] = toOklch(item), angle = h * Math.PI / 180; return [l, c * Math.cos(angle), c * Math.sin(angle)] }
  const mine = lab(color)
  let best = '', least = Infinity
  for (const name of names.keys()) {
    const other = lab(readColor(name).color), distance = Math.hypot(...mine.map((value, index) => value - other[index]))
    if (distance < least) { least = distance; best = name }
  }
  return best
}

export const luminance = ({r, g, b}: Color) => .2126 * linear(r) + .7152 * linear(g) + .0722 * linear(b)
export const over = (top: Color, under: Color): Color => ({r: top.r * top.a + under.r * (1 - top.a), g: top.g * top.a + under.g * (1 - top.a), b: top.b * top.a + under.b * (1 - top.a), a: 1})

export function contrast(text: Color, background: Color): number {
  const under = over(background, {r: 1, g: 1, b: 1, a: 1}), first = luminance(over(text, under)), second = luminance(under)
  return (Math.max(first, second) + .05) / (Math.min(first, second) + .05)
}

export const contrastText = (ratio: number) => (Math.floor(ratio * 100 + 1e-6) / 100).toFixed(2)

export function shades(color: Color): Color[] {
  const [, chroma, hue] = toOklch(color)
  return [.97, .93, .87, .79, .7, .61, .52, .44, .36, .28, .2].map(light => fromOklch(light, chroma * Math.min(1, 1.6 * Math.sin(Math.PI * Math.min(.97, light + .02))), hue).color)
}

export const harmonies = {complement: [180], analogous: [-30, 30], triad: [120, 240], split: [150, 210], square: [90, 180, 270]}
export type Harmony = keyof typeof harmonies

export function harmony(color: Color, kind: Harmony): Color[] {
  const [h, s, l] = toHsl(color)
  return [{...color, a: 1}, ...harmonies[kind].map(shift => fromHsl(h + shift, s, l))]
}

export function readable(text: Color, background: Color, goal: number): Color | undefined {
  const [light, chroma, hue] = toOklch(text)
  for (let step = 1; step <= 100; ++step) for (const next of [light - step / 100, light + step / 100]) {
    if (next < 0 || next > 1) continue
    const {color} = fromOklch(next, chroma, hue), exact = readColor(hex(color)).color
    if (contrast(exact, background) >= goal) return exact
  }
  return undefined
}
