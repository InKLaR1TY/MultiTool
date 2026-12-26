export function nextTime(text: string, now: Date): Date | undefined {
  const found = /^(\d{1,2})[:. ](\d{2})$/.exec(text.trim())
  if (!found || Number(found[1]) > 23 || Number(found[2]) > 59) return
  const at = (days: number) => new Date(now.getFullYear(), now.getMonth(), now.getDate() + days, Number(found[1]), Number(found[2]))
  const today = at(0)
  return today.getTime() - now.getTime() >= 10000 ? today : at(1)
}

export function minutes(text: string): number | undefined {
  const value = Number(text.trim().replace(',', '.'))
  return text.trim() && Number.isFinite(value) && value >= 0.5 && value <= 7 * 24 * 60 ? value : undefined
}

export function countdown(milliseconds: number): string {
  const seconds = Math.max(0, Math.ceil(milliseconds / 1000))
  const two = (value: number) => String(value).padStart(2, '0')
  const hours = Math.floor(seconds / 3600)
  return `${hours ? hours + ':' : ''}${two(Math.floor(seconds / 60) % 60)}:${two(seconds % 60)}`
}

export interface Plan {kind: string, at: number, created: number}

export function savedPlan(saved: unknown, started: number): Plan | undefined {
  const plan = saved as Partial<Plan> | null
  if (!plan || typeof plan !== 'object' || !['shutdown', 'restart'].includes(String(plan.kind)) || typeof plan.at !== 'number' || typeof plan.created !== 'number') return
  return plan.created >= started ? plan as Plan : undefined
}

export const isLive = (plan: Plan | undefined, now: number) => !!plan && plan.at > now
export const isSoon = (at: number, now: number) => at - now < 60000
