import {expect, it} from 'vitest'
import strings from '../src/i18n/file.lockers.json'
import {blockerText, changeText, consentText, contentKey, describeProgram, hint, isConsole, names, outcomeText, stateOf, windowsText, type Freed, type Program} from '../src/lockers'

const program = (change: Partial<Program> = {}): Program =>
  ({id: 5, started: '1', since: 1, name: 'Notes', exe: 'notes.exe', program: 'D:\\notes.exe', window: '', windows: 1, titles: [], memory: 1, files: [], held: 0, services: [], closable: true, protection: '', ...change})
const freed = (change: Partial<Freed>): Freed => ({state: 'done', closed: [], waiting: [], removed: [], failed: [], ...change})

it('tells what can be done with a program', () => {
  expect(stateOf(program())).toBe('closable')
  expect(stateOf(program({closable: false}))).toBe('forced')
  expect(stateOf(program({protection: 'service'}))).toBe('protected')
})

it('has a text for every protection and hint in both languages', () => {
  for (const kind of ['own', 'critical', 'guarded', 'system', 'service', 'stranger', 'explorer', 'elevated', 'unseen'])
    for (const language of ['ru', 'en'] as const) expect(strings[language]).toHaveProperty([`file.lockers.error.${kind}`])
  expect(hint('DllHost.exe')).toBeTruthy()
  expect(hint('javaw.exe')).toBe(hint('java.exe'))
  expect(hint('unknown.exe')).toBe('')
})

it('describes a program without empty facts', () => {
  const {facts, notes} = describeProgram(program({closable: false}), () => '12:00')
  expect(facts.split(' · ')).toHaveLength(3)
  expect(notes).toHaveLength(1)
})

it('says when programs were closed but the file stayed', () => {
  const failure = {path: 'D:\\a', key: 'files.error.in_use', detail: ''}
  expect(outcomeText(freed({removed: ['a']})).bad).toBe(false)
  const {text, bad} = outcomeText(freed({failed: [failure], closed: ['Notes']}))
  expect(bad).toBe(true)
  expect(text).toContain('Notes')
  expect(outcomeText(freed({state: 'waiting', waiting: [program({window: 'a'})]})).text).toContain('Notes: a')
  for (const state of ['new', 'changed', 'force', 'cancelled'] as const) expect(outcomeText(freed({state})).text).toBeTruthy()
})

it('names the program that stands in the way', () => {
  expect(blockerText({path: 'D:\\a', key: 'file.lockers.error.service', detail: '', name: 'Service', id: 7})).toContain('Service (7)')
  expect(blockerText({path: 'D:\\a.txt', key: 'file.lockers.error.gone', detail: ''})).toMatch(/^a\.txt/)
})

it('never cuts names and windows silently', () => {
  expect(names(['a', 'b', 'b'])).toBe('a, b')
  expect(names(['a', 'b', 'c', 'd', 'e', 'f', 'g', 'h'])).toMatch(/^a, b, c, d, e, f .*2$/)
  expect(windowsText(program({windows: 7, titles: ['1', '2', '3', '4', '5']}))).toMatch(/^7 .*: 1; 2; 3; 4; 5 .*2$/)
  expect(windowsText(program({windows: 0}))).toBe('')
})

it('warns about everything inside a console', () => {
  for (const exe of ['conhost.exe', 'OpenConsole.exe', 'WindowsTerminal.exe']) {
    expect(isConsole(program({exe}))).toBe(true)
    expect(hint(exe)).toBe(hint('conhost.exe'))
    expect(consentText(program({exe})).length).toBeGreaterThan(consentText(program()).length + 20)
  }
  expect(isConsole(program({exe: 'cmd.exe'}))).toBe(false)
})

it('notices everything but memory', () => {
  expect(contentKey([program({memory: 5})])).toBe(contentKey([program({memory: 9})]))
  expect(contentKey([program({window: 'a'})])).not.toBe(contentKey([program({window: 'b'})]))
})

it('says what changed', () => {
  for (const kind of ['new', 'changed', 'replaced', 'gone'] as const) expect(changeText({path: 'D:\\in\\a.txt', kind})).toContain('a.txt')
})
