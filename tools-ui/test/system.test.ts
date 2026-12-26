import {describe, expect, it} from 'vitest'
import {isList, isSecret, joinPath, needsExpanding, moved, repeats, splitPath} from '../src/environment'
import {asBefore, flat, hostLine, hostsText, lineChanges, parseHosts, unended, validAddress, validName, withEndings, withLine, wrongLine} from '../src/hosts'
import dictionary from '../src/i18n/system.info.json'
import {asText, describe as describeInfo, duration, type Info} from '../src/info'
import {texts} from '../src/kit'
import {cleanHost, pingSummary} from '../src/network'
import {endpoint, findPorts, type Port} from '../src/ports'
import {closeEach, usage} from '../src/processes'
import {countdown, isLive, isSoon, savedPlan, minutes, nextTime} from '../src/shutdown'
import {kept, latest} from '../src/system'
import {pickWindow} from '../src/windows'
import {between, covers, layouts, step} from '../src/zones'

describe('zones', () => {
  it('fill the screen without overlaps', () => {
    for (const {id, zones} of layouts.filter(layout => layout.id !== 'centre')) {
      const {columns, rows} = zones[0]
      for (let index = 0; index < columns * rows; ++index) expect(zones.filter(zone => covers(zone, index)).length, id).toBe(1)
    }
  })

  it('make one area from two cells in any order', () => {
    const area = {columns: 4, rows: 3, column: 1, row: 0, column_span: 2, row_span: 3}
    expect(between(4, 3, 1, 10)).toEqual(area)
    expect(between(4, 3, 10, 1)).toEqual(area)
    expect(between(4, 3, 2, 9)).toEqual(area)
  })

  it('stay inside when moved with the arrows', () => {
    expect(step(4, 2, 3, 'ArrowRight')).toBe(3)
    expect(step(4, 2, 3, 'ArrowDown')).toBe(7)
    expect(step(4, 2, 4, 'ArrowLeft')).toBe(4)
  })
})

describe('windows', () => {
  const list = [{id: 1, title: 'a', program: 'a.exe', target: false}, {id: 2, title: 'b', program: 'b.exe', target: true}]

  it('keep the choice, then take the window in front', () => {
    expect(pickWindow(list, 1)).toBe(1)
    expect(pickWindow(list, 9)).toBe(2)
    expect(pickWindow([list[0]], undefined)).toBe(1)
    expect(pickWindow([], 1)).toBeUndefined()
  })
})

describe('latest', () => {
  it('skips values that are out of date', async () => {
    const seen: number[] = []
    const send = latest(async (value: number) => { seen.push(value); await new Promise(resolve => setTimeout(resolve, 5)) })
    void send(1)
    void send(2)
    void send(3)
    await new Promise(resolve => setTimeout(resolve, 30))
    expect(seen).toEqual([1, 3])
  })
})

describe('hosts', () => {
  const text = '# Copyright\r\n#      102.54.94.97     rhino.acme.com          # source server\r\n127.0.0.1\tlocalhost\r\n::1 localhost\r\nbad line\r\n'

  it('reads entries, notes and wrong lines and keeps the text', () => {
    const lines = parseHosts(text)
    expect(lines.map(line => line.kind)).toEqual(['other', 'entry', 'entry', 'entry', 'wrong', 'other'])
    expect(lines[1]).toMatchObject({enabled: false, address: '102.54.94.97', names: ['rhino.acme.com'], comment: 'source server'})
    expect(hostsText(lines)).toBe(text)
  })

  it('switches one line and leaves the others alone', () => {
    const lines = parseHosts(text)
    const next = hostLine({...lines[1], enabled: true}, lines[1].raw)
    expect(next.raw).toBe('102.54.94.97 rhino.acme.com # source server\r')
    expect(hostLine({...next, enabled: false}, next.raw)).toMatchObject({enabled: false, names: ['rhino.acme.com']})
  })

  it('adds a line before the last empty one', () => {
    const line = hostLine({enabled: true, address: '::1', names: ['a'], comment: ''})
    expect(hostsText(withLine(parseHosts('1.1.1.1 b\r\n'), line))).toBe('1.1.1.1 b\r\n::1 a\r\n')
    expect(hostsText(withLine(parseHosts('1.1.1.1 b'), line))).toBe('1.1.1.1 b\r\n::1 a\r\n')
    expect(hostsText(withLine(parseHosts('1.1.1.1 b\n2.2.2.2 c\n'), line))).toBe('1.1.1.1 b\n2.2.2.2 c\n::1 a\n')
  })

  it('keeps every line ending when the text is edited', () => {
    const mixed = '# a\r\nb 1\nc\rd\r\nlast'
    expect(withEndings(mixed, flat(mixed))).toBe(mixed)
    expect(withEndings(mixed, '# a\nb 1\nnew\nc\nd\nlast')).toBe('# a\r\nb 1\nnew\r\nc\rd\r\nlast')
    expect(withEndings(mixed, '# a\nc\nd\nlast\n')).toBe('# a\r\nc\rd\r\nlast\r\n')
    expect(withEndings('a\nb\n', 'a\nx\nb\n')).toBe('a\nx\nb\n')
    expect(withEndings('a\r\nb\r\n', 'z\nb\n')).toBe('z\r\nb\r\n')
    expect(withEndings('', 'a\nb')).toBe('a\r\nb')
  })

  it('has nothing unsaved after a change is taken back', () => {
    const original = parseHosts(text)
    const on = asBefore(hostLine({...original[1], enabled: true}, original[1].raw), 1, original)
    expect(on.raw).toBe('102.54.94.97 rhino.acme.com # source server\r')
    expect(asBefore(hostLine({...on, enabled: false}, on.raw), 1, original).raw).toBe(original[1].raw)
    const added = withLine(parseHosts('1.1.1.1 b'), hostLine({enabled: true, address: '::1', names: ['a'], comment: ''}))
    expect(unended(hostsText(added.filter(line => line.names[0] !== 'a')), '1.1.1.1 b')).toBe('1.1.1.1 b')
  })

  it('lets old odd lines stay but not new ones', () => {
    expect(wrongLine(parseHosts(text), text)).toBe(-1)
    expect(wrongLine(parseHosts(text + 'odd one\r\n'), text)).toBe(5)
  })

  it('checks addresses and names', () => {
    for (const good of ['0.0.0.0', '255.255.255.255', '::1', 'fe80::1:2', '::ffff:1.2.3.4']) expect(validAddress(good), good).toBe(true)
    for (const bad of ['', '1.2.3', '256.1.1.1', '01.1.1.1', ':::1', '::1%4', 'a.b', '1:2']) expect(validAddress(bad), bad).toBe(false)
    expect(validName('my-site_1.test')).toBe(true)
    for (const bad of ['', 'a..b', 'сайт', 'a/b', 'a'.repeat(64)]) expect(validName(bad), bad).toBe(false)
  })

  it('shows what will change', () => {
    expect(lineChanges('a\r\nb\nb\n', 'b\na\nc')).toEqual(['− b', '+ c'])
  })
})

describe('path', () => {
  it('is split with quotes and joined back', () => {
    expect(splitPath('C:\\a; "D:\\b;c" ;;E:\\d;')).toEqual(['C:\\a', '"D:\\b;c"', 'E:\\d'])
    expect(joinPath(['C:\\a', 'D:\\b;c', ' ', '"E:\\x;y"'])).toBe('C:\\a;"D:\\b;c";"E:\\x;y"')
  })

  it('finds repeated folders', () => {
    expect(repeats(['C:\\A\\', 'c:\\a', '"C:\\a"', 'C:\\b', '', ''])).toEqual([false, true, true, false, false, false])
  })

  it('is recognised by name or by content', () => {
    expect(isList({name: 'Path', value: '', kind: 'expand'})).toBe(true)
    expect(isList({name: 'X', value: 'C:\\a;%B%\\c', kind: 'text'})).toBe(true)
    expect(isList({name: 'CS', value: 'Server=a;User=b', kind: 'text'})).toBe(false)
  })

  it('moves a line inside the list only', () => {
    expect(moved([1, 2, 3], 0, 2)).toEqual([2, 3, 1])
    expect(moved([1, 2, 3], 0, -1)).toEqual([1, 2, 3])
  })
})

describe('variables', () => {
  it('with secrets are recognised by name or value', () => {
    for (const name of ['GITHUB_TOKEN', 'client_secret', 'DB_PASSWORD', 'MYSQL_PWD', 'OPENAI_API_KEY', 'AWS_ACCESS_KEY_ID', 'SSH_PRIVATE_KEY', 'GCP_CREDENTIALS', 'Db_Connection_String']) expect(isSecret(name, 'x'), name).toBe(true)
    for (const name of ['PWD', 'OLDPWD', 'Path', 'KEYBOARD', 'JAVA_HOME']) expect(isSecret(name, 'C:\\a', null), name).toBe(false)
    const letters = 'a1'.repeat(20)
    for (const value of [`ghp_${letters}`, `sk-${letters}`, 'AKIA' + 'A1'.repeat(8), 'postgres://user:word@host/db', 'redis://:word@host', 'Server=a;Password=b']) expect(isSecret('X', value), value).toBe(true)
    for (const value of ['https://site.test:8080/a@b', 'C:\\a;D:\\b', '1,2']) expect(isSecret('X', value), value).toBe(false)
    expect(isSecret('X', 'plain', 'postgres://user:word@host/db')).toBe(true)
  })

  it('keep their type until the user changes it', () => {
    const item = {name: 'A', value: 'x', kind: 'text'} as const
    expect(needsExpanding(item, '%TEMP%\\a')).toBe(true)
    for (const value of ['100%', 'plain', null]) expect(needsExpanding(item, value)).toBe(false)
    expect(needsExpanding({...item, kind: 'expand'}, '%TEMP%')).toBe(false)
    expect(needsExpanding({...item, value: '%A%'}, '%B%')).toBe(false)
  })
})

describe('processes', () => {
  it('count the load between two samples', () => {
    const at = (time: number, cpu: number) => ({time, cores: 4, cpu: new Map([['1:a', cpu]])})
    expect(usage(undefined, at(1000, 500), '1:a')).toBe(0)
    expect(usage(at(1000, 500), at(2000, 1500), '1:a')).toBe(25)
    expect(usage(at(1000, 500), at(1000, 900), '1:a')).toBe(0)
    expect(usage(at(1000, 500), at(2000, 9999), '1:b')).toBe(0)
  })

  it('are closed one by one even when some refuse', async () => {
    const seen: number[] = []
    const result = await closeEach([1, 2, 3, 4], async item => { seen.push(item); if (item % 2) throw new Error(String(item)); return item === 2 })
    expect(seen).toEqual([1, 2, 3, 4])
    expect([result.closed, result.open, result.failed.map(({item}) => item)]).toEqual([[2], [4], [1, 3]])
  })

  it('keep the same row object so that the selection stays', () => {
    const known = new Map<string, {id: string, value: number}>()
    const [first] = kept(known, [{id: 'a', value: 1}, {id: 'b', value: 1}], item => item.id)
    const next = kept(known, [{id: 'a', value: 2}], item => item.id)
    expect(next[0]).toBe(first)
    expect(first.value).toBe(2)
    expect(known.size).toBe(1)
  })
})

describe('ports', () => {
  const port = (port: number, name: string, state = 'listen', remote_port = 0): Port =>
    ({protocol: 'TCP', local: '::', port, remote: remote_port ? '1.2.3.4' : '', remote_port, state, pid: 80, name, path: '', started: '1'})
  const all = [port(80, 'web.exe'), port(8080, 'java.exe'), port(5000, 'chrome.exe', 'established', 80)]

  it('are found by the exact number or by the program', () => {
    expect(findPorts(all, '80', false).map(item => item.port)).toEqual([80, 5000])
    expect(findPorts(all, ':8080', true).map(item => item.port)).toEqual([8080])
    expect(findPorts(all, 'chrome', true)).toEqual([])
    expect(findPorts(all, 'CHROME', false).length).toBe(1)
    expect(endpoint('::1', 5)).toBe('[::1]:5')
  })
})

describe('shutdown', () => {
  const now = new Date(2026, 5, 10, 22, 0, 0)

  it('takes the nearest moment', () => {
    expect(nextTime('23:30', now)).toEqual(new Date(2026, 5, 10, 23, 30))
    expect(nextTime('7:05', now)).toEqual(new Date(2026, 5, 11, 7, 5))
    expect(nextTime('22:00', now)).toEqual(new Date(2026, 5, 11, 22, 0))
    for (const bad of ['', '24:00', '12:60', '12', 'ab:cd']) expect(nextTime(bad, now)).toBeUndefined()
  })

  it('checks minutes and writes the time left', () => {
    expect(minutes('1,5')).toBe(1.5)
    for (const bad of ['', '0', '-5', '99999', 'x']) expect(minutes(bad)).toBeUndefined()
    expect(countdown(59001)).toBe('01:00')
    expect(countdown(3725000)).toBe('1:02:05')
    expect(countdown(-5)).toBe('00:00')
  })

  it('keeps a plan until it is cancelled or the computer restarts', () => {
    const plan = {kind: 'shutdown', at: 2000, created: 500}
    expect(savedPlan(plan, 100)).toEqual(plan)
    expect(isLive(plan, 1000)).toBe(true)
    expect(isLive(plan, 3000)).toBe(false)
    expect(savedPlan(plan, 600)).toBeUndefined()
    expect(savedPlan({...plan, kind: 'lock'}, 100)).toBeUndefined()
    expect(savedPlan(null, 100)).toBeUndefined()
  })

  it('asks before a very near moment', () => {
    expect(isSoon(60999, 1000)).toBe(true)
    expect(isSoon(61000, 1000)).toBe(false)
  })
})

describe('network', () => {
  it('takes the host out of an address', () => {
    for (const [text, host] of [['https://site.test:8080/a?b', 'site.test'], [' site.test ', 'site.test'], ['[::1]:80', '::1'], ['fe80::1', 'fe80::1'], ['1.2.3.4', '1.2.3.4']]) expect(cleanHost(text)).toBe(host)
  })

  it('counts answers and losses', () => {
    expect(pingSummary([10, null, 21, 14])).toEqual({lost: 1, low: 10, middle: 15, high: 21})
    expect(pingSummary([null, null]).lost).toBe(2)
  })
})

describe('info', () => {
  const info: Info = {
    windows: {name: 'Windows 11', version: '25H2', build: '1.2', uptime: 90061}, processor: {name: 'CPU', cores: 4, threads: 8}, graphics: [], screens: [], memory: {installed: 0, total: 1024 ** 3, free: 0},
    disks: [], volumes: [], power: null, batteries: [], board: {maker: '', model: '', board_maker: '', board: 'B', bios: '', bios_date: ''}
  }
  const tr = texts(dictionary)

  it('leaves out what the computer does not have', () => {
    const sections = describeInfo(info, tr)
    expect(sections.map(section => section.title)).not.toContain(tr('battery'))
    expect(sections.at(-1)!.rows).toEqual([[tr('motherboard'), 'B']])
    expect(asText(sections)).toContain(duration(90061, tr))
  })

  it('shows the rest when a part could not be read', () => {
    const none = {windows: null, processor: null, graphics: null, screens: null, memory: null, disks: null, volumes: null, power: null, batteries: null, board: null}
    expect(describeInfo(none, tr)).toEqual([])
    expect(describeInfo({...none, windows: info.windows}, tr).map(section => section.title)).toEqual(['Windows'])
  })

  it('writes time without empty leading parts', () => {
    expect(duration(59, tr)).toBe(tr('minutes', {n: 0}))
    expect(duration(86400, tr)).toBe([tr('days', {n: 1}), tr('hours', {n: 0}), tr('minutes', {n: 0})].join(' '))
  })
})
