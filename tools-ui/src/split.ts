export const units = {KB: 1024, MB: 1024 ** 2, GB: 1024 ** 3}
export type Unit = keyof typeof units
export const presets: Record<string, number> = {small: 10 * units.MB, mail: 25 * units.MB, hundred: 100 * units.MB, cd: 700 * units.MB, fat: 4 * units.GB - units.MB, dvd: 4700000000}

export function partSize(amount: string, unit: Unit): number {
  const value = Number(amount.trim().replace(',', '.'))
  return Number.isFinite(value) && value > 0 ? Math.max(1, Math.floor(value * units[unit])) : 0
}

export const partCount = (size: number, part: number) => part > 0 ? Math.ceil(size / part) : 0
