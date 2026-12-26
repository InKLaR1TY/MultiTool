export interface Variable {name: string, value: string, kind: 'text' | 'expand'}

export function splitPath(value: string): string[] {
  const parts: string[] = []
  let part = '', quoted = false
  for (const letter of value) {
    if (letter === '"') quoted = !quoted
    if (letter === ';' && !quoted) { parts.push(part); part = '' }
    else part += letter
  }
  return [...parts, part].map(item => item.trim()).filter(Boolean)
}

export const joinPath = (parts: string[]) => parts.map(part => part.trim()).filter(Boolean)
  .map(part => part.includes(';') && !part.includes('"') ? `"${part}"` : part).join(';')

const same = (path: string) => path.replace(/"/g, '').replace(/[\\/]+$/, '').toLowerCase()

export function repeats(parts: string[]): boolean[] {
  const seen = new Set<string>()
  return parts.map(part => {
    const key = same(part)
    if (!key) return false
    const again = seen.has(key)
    seen.add(key)
    return again
  })
}

export const isList = ({name, value}: Variable) => /^(path|psmodulepath|pathext)$/i.test(name) || (value.includes(';') && splitPath(value).every(part => /^("?[a-z]:|%\w+%|\\\\)/i.test(part)))

export const moved = <T>(items: T[], index: number, to: number): T[] => {
  if (to < 0 || to >= items.length) return items
  const next = [...items]
  next.splice(to, 0, ...next.splice(index, 1))
  return next
}

const secretName = /TOKEN|SECRET|PASSWORD|PASSWD|PASSPHRASE|API_?KEY|ACCESS_?KEY|PRIVATE_?KEY|CREDENTIAL|CONNECTION_?STRING/i
const secretValue = [
  /\b(sk|rk|pk)[-_](live|test|proj|ant|or)[-_][\w-]{8,}/, /\bsk-[\w-]{20,}/, /\bgh[a-z]_\w{20,}/, /\bgithub_pat_\w{20,}/, /\bglpat-[\w-]{16,}/, /\bxox[a-z]-[\w-]{10,}/, /\b(AKIA|ASIA)[A-Z\d]{16}\b/,
  /\bAIza[\w-]{30,}/, /\bnpm_\w{30,}/, /\bhf_\w{20,}/, /\beyJ[\w-]+\.eyJ[\w-]+/, /-----BEGIN [A-Z ]*PRIVATE KEY/, /[a-z][a-z\d+.-]*:\/\/[^\s/:@]*:[^\s/@]+@/i, /\b(password|pwd|accountkey|sharedaccesskey)\s*=\s*[^;\s]/i
]

export const hiddenText = '••••••••'
export const isSecret = (name: string, ...values: (string | null)[]) =>
  secretName.test(name) || (/PWD/i.test(name) && !/^(OLD)?PWD$/i.test(name)) || values.some(value => value !== null && secretValue.some(kind => kind.test(value)))

export const needsExpanding = (item: Variable, value: string | null) => value !== null && item.kind === 'text' && /%[^%;]+%/.test(value) && !/%[^%;]+%/.test(item.value)
