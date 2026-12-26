export const nameOf = (path: string) => path.slice(path.lastIndexOf('\\') + 1) || path

export function folderOf(path: string) {
  const slash = path.lastIndexOf('\\')
  return slash < 0 ? '' : slash === 2 && path[1] === ':' ? path.slice(0, 3) : path.slice(0, slash)
}

export const joined = (folder: string, name: string) => folder.endsWith('\\') ? folder + name : folder + '\\' + name

export function parts(name: string): {stem: string, extension: string} {
  const dot = name.lastIndexOf('.')
  return dot > 0 && dot < name.length - 1 ? {stem: name.slice(0, dot), extension: name.slice(dot + 1)} : {stem: name, extension: ''}
}

export function unique(paths: string[]) {
  const seen = new Set<string>()
  return paths.filter(path => {
    const key = path.toUpperCase()
    return !seen.has(key) && !!seen.add(key)
  })
}

const two = (value: number) => String(value).padStart(2, '0')

export function dateParts(time: Date, format: string) {
  const values: Record<string, string> = {
    YYYY: String(time.getFullYear()).padStart(4, '0'), YY: two(time.getFullYear() % 100), MM: two(time.getMonth() + 1), DD: two(time.getDate()),
    HH: two(time.getHours()), mm: two(time.getMinutes()), ss: two(time.getSeconds())
  }
  return format.replace(/YYYY|YY|MM|DD|HH|mm|ss/g, part => values[part])
}

const letters: Record<string, string> = {
  а: 'a', б: 'b', в: 'v', г: 'g', д: 'd', е: 'e', ё: 'yo', ж: 'zh', з: 'z', и: 'i', й: 'y', к: 'k', л: 'l', м: 'm', н: 'n', о: 'o', п: 'p', р: 'r',
  с: 's', т: 't', у: 'u', ф: 'f', х: 'kh', ц: 'ts', ч: 'ch', ш: 'sh', щ: 'shch', ъ: '', ы: 'y', ь: '', э: 'e', ю: 'yu', я: 'ya',
  і: 'i', ї: 'yi', є: 'ye', ґ: 'g', ў: 'u'
}

export function latin(text: string) {
  const source = [...text.normalize('NFC')]
  const upper = (letter: string | undefined) => !!letter && letter !== letter.toLowerCase()
  return source.map((letter, index) => {
    const plain = letters[letter.toLowerCase()]
    if (plain === undefined) return letter
    if (!upper(letter)) return plain
    return upper(source[index + 1]) || (upper(source[index - 1]) && !letters[source[index + 1]?.toLowerCase()]) ? plain.toUpperCase() : plain.slice(0, 1).toUpperCase() + plain.slice(1)
  }).join('')
}
