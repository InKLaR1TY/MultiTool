import {get, type Data} from './model'

export const hex = (value: number) => '#' + value.toString(16).padStart(6, '0').toUpperCase()
export const isHex = (value: string) => /^#[\da-f]{6}$/i.test(value)

function channels(value: number): number[] {
  return [16, 8, 0].map(shift => (value >> shift) & 255)
}

export function mix(from: number, to: number, percent: number): number {
  const target = channels(to)
  return channels(from).reduce((color, channel, i) =>
    (color << 8) | Math.floor((channel * (100 - percent) + target[i] * percent + 50) / 100), 0)
}

function luminance(color: number): number {
  const [r, g, b] = channels(color).map(value => {
    const srgb = value / 255
    return srgb <= .04045 ? srgb / 12.92 : ((srgb + .055) / 1.055) ** 2.4
  })
  return .2126 * r + .7152 * g + .0722 * b
}

export function contrast(a: number, b: number): number {
  const x = luminance(a) + .05, y = luminance(b) + .05
  return Math.max(x, y) / Math.min(x, y)
}

export function lightMode(settings: Data, system: boolean): boolean {
  const mode = get(settings, ['theme', 'mode'])
  return mode === 'purple-light' || (mode === 'system' && system)
}

export function theme(settings: Data, system: boolean) {
  const light = lightMode(settings, system)
  const base = light ? 'light' : 'dark'
  const color = (path: string[], fallback: number) => {
    const value = get(settings, ['theme', ...path])
    return typeof value === 'string' && isHex(value) ? Number.parseInt(value.slice(1), 16) : fallback
  }
  const white = 0xFFFFFF, dark = 0x15121C
  const accent = color(['accent'], 0x7C4DFF)
  const background = color([base, 'background'], light ? 0xF5F3F9 : dark)
  const surface = color([base, 'surface'], light ? white : 0x1F1A2B)
  const text = color([base, 'text'], light ? 0x1C1724 : 0xECE8F5)
  const surfaceHover = mix(surface, accent, light ? 10 : 16)
  const surfaceSelected = mix(surface, accent, light ? 18 : 28)
  const field = light ? surface : background
  const backgrounds = [background, surface, surfaceHover, surfaceSelected]
  const readable = (fg: number) => backgrounds.every(bg => contrast(fg, bg) >= 4.5)
  let borderControl = text, textMuted = text, accentText = light ? text : white, accentFill = accent
  for (let n = 40; n <= 100; n++) {
    const token = mix(surface, text, n)
    if (contrast(token, surface) >= 3 && contrast(token, field) >= 3) { borderControl = token; break }
  }
  for (let n = 50; n >= 0; n--) {
    const token = mix(text, surface, n)
    if (readable(token)) { textMuted = token; break }
  }
  if (contrast(white, accent) < 4.5 && contrast(dark, accent) < 4.5) {
    for (let n = 2; n <= 100; n += 2) {
      accentFill = mix(accent, 0, n)
      if (contrast(white, accentFill) >= 4.5) break
    }
  }
  const onAccent = contrast(white, accentFill) >= 4.5 ? white : dark
  const shade = onAccent === white ? 0 : white
  for (let n = 0; n <= 100; n += 2) {
    const token = mix(accent, light ? text : white, n)
    if (readable(token)) { accentText = token; break }
  }
  const accentEdge = contrast(accentFill, surface) < 3 || contrast(accentFill, background) < 3 ? borderControl : accentFill
  return {
    background, surface, text, surfaceHover, surfaceSelected, field, borderControl, textMuted, accentFill, accentEdge, onAccent, accentText,
    border: mix(surface, text, 14), textDisabled: mix(text, surface, 62),
    accentFillHover: mix(accentFill, shade, 10), accentFillPressed: mix(accentFill, shade, 20),
    danger: light ? 0xB42030 : 0xFF7A85, dangerFill: 0xC93545,
    success: light ? 0x1D7A4C : 0x5CD49A, warning: light ? 0x8A5800 : 0xF0B64E
  }
}

export function applyTheme(settings: Data, system: boolean) {
  const style = document.documentElement.style
  for (const [key, value] of Object.entries(theme(settings, system))) style.setProperty('--' + key, hex(value))
  const {accentEdge, accentFill} = theme(settings, system)
  style.setProperty('--track-edge', accentEdge === accentFill ? 'transparent' : hex(accentEdge))
  const radius = Number(get(settings, ['theme', 'radius']))
  const size = Number(get(settings, ['theme', 'fontSize']))
  const density = Number(get(settings, ['theme', 'density']))
  style.setProperty('--control-radius', Math.round(radius / 2) + 'px')
  style.setProperty('--small-radius', Math.round(radius * .4) + 'px')
  style.setProperty('--key-radius', (radius ? 3 : 0) + 'px')
  for (const token of [11, 12, 13, 14, 16, 20]) style.setProperty('--type-' + token, Math.round(token * size / 7) / 2 + 'px')
  for (const height of [4, 8, 12, 26, 32, 34, 40, 44, 56]) style.setProperty('--v-' + height, Math.round(height * density) + 'px')
  style.setProperty('--animation', get(settings, ['theme', 'animations']) ? '1' : '0')
  style.setProperty('--line', window.devicePixelRatio >= 1.75 ? (2 / window.devicePixelRatio) + 'px' : (1 / window.devicePixelRatio) + 'px')
  style.colorScheme = lightMode(settings, system) ? 'light' : 'dark'
}
