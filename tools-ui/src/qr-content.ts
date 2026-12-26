export interface Wifi {name: string, password: string, security: 'WPA' | 'WEP' | 'nopass', hidden: boolean}
export interface Contact {first: string, last: string, company: string, position: string, phone: string, mail: string, site: string, address: string}
export interface Mail {to: string, subject: string, text: string}

const wifiText = (text: string) => text.replace(/[\\;,:"]/g, '\\$&')
export const wifi = ({name, password, security, hidden}: Wifi) =>
  `WIFI:T:${security};S:${wifiText(name)};${security === 'nopass' ? '' : `P:${wifiText(password)};`}${hidden ? 'H:true;' : ''};`

const cardText = (text: string) => text.trim().replace(/[\\;,]/g, '\\$&').replace(/\r?\n/g, '\\n')
export function contact(card: Contact): string {
  const line = (name: string, value: string) => value.trim() ? [`${name}:${cardText(value)}`] : []
  const full = [card.first, card.last].map(part => part.trim()).filter(Boolean).join(' ') || card.company.trim()
  return ['BEGIN:VCARD', 'VERSION:3.0', `N:${cardText(card.last)};${cardText(card.first)};;;`, `FN:${cardText(full)}`, ...line('ORG', card.company), ...line('TITLE', card.position),
    ...line('TEL', card.phone), ...line('EMAIL', card.mail), ...line('URL', card.site), ...(card.address.trim() ? [`ADR:;;${cardText(card.address)};;;;`] : []), 'END:VCARD'].join('\r\n')
}

export function mail({to, subject, text}: Mail): string {
  const more = [subject && 'subject=' + encodeURIComponent(subject), text && 'body=' + encodeURIComponent(text.replace(/\r?\n/g, '\r\n'))].filter(Boolean).join('&')
  return `mailto:${encodeURIComponent(to.trim()).replaceAll('%40', '@').replaceAll('%2C', ',')}${more && '?' + more}`
}

const brightness = (colour: string) => {
  const [r, g, b] = [1, 3, 5].map(at => parseInt(colour.slice(at, at + 2), 16) / 255).map(value => value <= 0.04045 ? value / 12.92 : ((value + 0.055) / 1.055) ** 2.4)
  return 0.2126 * r + 0.7152 * g + 0.0722 * b
}
export const readable = (dark: string, light: string) => (brightness(light) + 0.05) / (brightness(dark) + 0.05) >= 3

export function svg(rows: boolean[][], options: {size: number, margin: number, dark: string, light: string}): string {
  const side = rows.length + options.margin * 2
  const path = rows.flatMap((row, y) => {
    const runs: string[] = []
    for (let x = 0; x < row.length; ++x) {
      if (!row[x]) continue
      const start = x
      while (row[x + 1]) ++x
      runs.push(`M${start + options.margin} ${y + options.margin}h${x - start + 1}v1H${start + options.margin}z`)
    }
    return runs
  }).join('')
  return `<svg xmlns="http://www.w3.org/2000/svg" width="${options.size}" height="${options.size}" viewBox="0 0 ${side} ${side}" shape-rendering="crispEdges"><path fill="${options.light}" d="M0 0h${side}v${side}H0z"/><path fill="${options.dark}" d="${path}"/></svg>\n`
}
