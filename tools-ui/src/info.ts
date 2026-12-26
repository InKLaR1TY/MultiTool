import {number, size, type Texts} from './kit'

export interface Info {
  windows: {name: string, version: string, build: string, uptime: number} | null
  processor: {name: string, cores: number, threads: number} | null
  graphics: {name: string, memory: number}[] | null
  screens: {width: number, height: number, rate: number}[] | null
  memory: {installed: number, total: number, free: number} | null
  disks: {name: string, size: number}[] | null
  volumes: {drive: string, label: string, format: string, size: number, free: number}[] | null
  power: {charge: number, plugged: boolean, left: number} | null
  batteries: {health: number | null, full: number, designed: number, cycles: number}[] | null
  board: {maker: string, model: string, board_maker: string, board: string, bios: string, bios_date: string} | null
}
type Rows = [string, string][]
export interface Section {title: string, rows: [string, string][]}

export function duration(seconds: number, tr: Texts): string {
  const days = Math.floor(seconds / 86400), hours = Math.floor(seconds / 3600) % 24, minutes = Math.floor(seconds / 60) % 60
  return [days && tr('days', {n: days}), (days || hours) && tr('hours', {n: hours}), tr('minutes', {n: minutes})].filter(Boolean).join(' ')
}

export function describe(info: Info, tr: Texts): Section[] {
  const {windows, processor, graphics, screens, memory, disks, volumes, power, batteries, board} = info
  const share = (part: number, whole: number) => whole ? ` (${number(part / whole * 100)}\u00a0%)` : ''
  const sections: Section[] = [
    {title: 'Windows', rows: [...windows ? [[tr('edition'), windows.name], [tr('version'), [windows.version, windows.build].filter(Boolean).join(', ')], [tr('uptime'), duration(windows.uptime, tr)]] as Rows : []]},
    {title: tr('hardware'), rows: [
      ...processor ? [[tr('processor'), processor.name], [tr('cores'), `${processor.cores} / ${processor.threads}`]] as Rows : [],
      ...(graphics ?? []).map(({name, memory}): [string, string] => [tr('graphics'), memory > 256 * 1024 * 1024 ? `${name}, ${size(memory)}` : name]),
      ...(screens ?? []).map(({width, height, rate}): [string, string] => [tr('screen'), `${width} × ${height}${rate > 1 ? `, ${rate} ${tr('hertz')}` : ''}`]),
      ...memory ? [[tr('memory'), size(memory.installed || memory.total)], [tr('memory.free'), size(memory.free) + share(memory.free, memory.total)]] as Rows : []
    ]},
    {title: tr('storage'), rows: [
      ...(disks ?? []).map(({name, size: bytes}): [string, string] => [tr('disk'), [name, bytes > 0 && size(bytes)].filter(Boolean).join(', ')]),
      ...(volumes ?? []).map(({drive, label, format, size: bytes, free}): [string, string] => [label ? `${drive} ${label}` : drive, tr('volume', {free: size(free), size: size(bytes)}) + share(free, bytes) + `, ${format}`])
    ]},
    {title: tr('battery'), rows: [
      ...power ? [[tr('charge'), `${power.charge} %, ${tr(power.plugged ? 'plugged' : 'unplugged')}`] as [string, string]] : [],
      ...power?.left ? [[tr('left'), duration(power.left, tr)] as [string, string]] : [],
      ...(batteries ?? []).flatMap(({health, full, designed, cycles}): [string, string][] => [
        ...health === null ? [] : [[tr('health'), `${health} %${full && designed ? ` (${tr('capacity', {full: number(full / 1000, 1), designed: number(designed / 1000, 1)})})` : ''}`] as [string, string]],
        ...cycles ? [[tr('cycles'), number(cycles)] as [string, string]] : []
      ])
    ]},
    {title: tr('board'), rows: board ? [[tr('model'), [board.maker, board.model].filter(Boolean).join(' ')], [tr('motherboard'), [board.board_maker, board.board].filter(Boolean).join(' ')], ['BIOS', [board.bios, board.bios_date].filter(Boolean).join(', ')]] : []}
  ]
  return sections.map(section => ({...section, rows: section.rows.filter(([, value]) => value)})).filter(section => section.rows.length)
}

export const asText = (sections: Section[]) => sections.map(({title, rows}) => [title, ...rows.map(([label, value]) => `  ${label}: ${value}`)].join('\r\n')).join('\r\n\r\n')
