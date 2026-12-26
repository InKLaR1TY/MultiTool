const unit = (word: string): number => /^(ч|h)/i.test(word) ? 3600 : /^(м|m)/i.test(word) ? 60 : 1

export const longestTimer = 100 * 3600 - 1

export function parseDuration(text: string): number | undefined {
  const value = text.trim().toLowerCase()
  let seconds: number | undefined
  if (/^\d+([.,]\d+)?$/.test(value)) seconds = Number(value.replace(',', '.')) * 60
  else if (/^\d{1,3}(:\d{1,2}){1,2}$/.test(value)) {
    const parts = value.split(':').map(Number)
    if (parts.slice(1).some(part => part > 59)) return undefined
    seconds = parts.reduce((total, part) => total * 60 + part, 0)
  } else if (/^(\d+([.,]\d+)?\s*(ч|час|часа|часов|h|hr|hours?|м|мин|минута|минуты|минут|минуту|m|min|minutes?|с|сек|секунда|секунды|секунд|секунду|s|sec|seconds?)\.?\s*)+$/.test(value)) {
    seconds = 0
    for (const [, amount, , word] of value.matchAll(/(\d+([.,]\d+)?)\s*([a-zа-я]+)/g)) seconds += Number(amount.replace(',', '.')) * unit(word)
  }
  if (seconds === undefined) return undefined
  seconds = Math.round(seconds)
  return seconds >= 1 && seconds <= longestTimer ? seconds : undefined
}

export function clockText(seconds: number): string {
  const two = (value: number) => String(value).padStart(2, '0')
  const total = Math.max(0, Math.ceil(seconds))
  const hours = Math.floor(total / 3600)
  return `${hours ? hours + ':' : ''}${hours ? two(Math.floor(total / 60) % 60) : Math.floor(total / 60)}:${two(total % 60)}`
}

export function localText(date: Date): string {
  const two = (value: number) => String(value).padStart(2, '0')
  return `${String(date.getFullYear()).padStart(4, '0')}-${two(date.getMonth() + 1)}-${two(date.getDate())}T${two(date.getHours())}:${two(date.getMinutes())}:${two(date.getSeconds())}`
}
