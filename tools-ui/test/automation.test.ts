import {expect, it} from 'vitest'
import {copyTitle, fileName} from '../src/automation'
import {fitting, moved, readInt, targetsFrom, usualParams, type ActionInfo} from '../src/chain'
import {isScript, linesOf, shownCommand, throughShell, typesOf} from '../src/commandline'
import strings from '../src/automation-texts.json'

const action = (change: Partial<ActionInfo> = {}): ActionInfo =>
  ({id: 'image.resize', title: 'Size', group: 'image', accepts: 'files', together: false, fileTypes: ['png', 'jpg'], hint: '', params: [], ...change})

it('offers only the actions that take the type', () => {
  const list = [action(), action({id: 'archive.create', fileTypes: ['*']}), action({id: 'text.upper', accepts: 'text', fileTypes: []})]
  expect(fitting(list, 'files', 'pdf').map(item => item.id)).toEqual(['archive.create'])
  expect(fitting(list, 'files', '').length).toBe(2)
  expect(fitting(list, 'text', '').map(item => item.id)).toEqual(['text.upper'])
})

it('offers the formats a type can become and the type itself', () => {
  const targets = [{id: 'png', media: 'image', from: ['jpg']}, {id: 'mp4', media: 'video', from: ['avi']}]
  expect(targetsFrom(targets, 'jpg').map(item => item.id)).toEqual(['png'])
  expect(targetsFrom(targets, 'mp4').map(item => item.id)).toEqual(['mp4'])
  expect(targetsFrom(targets, '')).toHaveLength(2)
})

it('starts a step with the usual settings and moves steps', () => {
  const param = {id: 'size', type: 'choice', choices: ['1', '2'], value: '2', min: null, max: null, unit: '', required: false}
  expect(usualParams(action({params: [param, {...param, id: 'text', value: null}]}))).toEqual({size: '2'})
  expect(moved([1, 2, 3], 2, -1)).toEqual([1, 3, 2])
  expect(moved([1, 2], 0, -1)).toEqual([1, 2])
  expect(readInt('5', {min: 1, max: 9})).toBe(5)
  for (const bad of ['', '0', '10', '1.5', 'a']) expect(readInt(bad, {min: 1, max: 9})).toBeUndefined()
})

it('gives a copy a free name and a file a safe one', () => {
  expect(copyTitle('A', ['A'], 'copy')).toBe('A (copy)')
  expect(copyTitle('A', ['A (copy)'], 'copy')).toBe('A (copy 2)')
  expect(fileName('a/b: c?')).toBe('a b  c.json')
  expect(fileName('???')).toBe('action.json')
})

it('shows the command as it will be started', () => {
  expect(shownCommand('C:\\a b\\x.exe', ['{file}', '--n={stem}', '{unknown}'], {file: 'C:\\f f.png', stem: 'f'})).toBe('"C:\\a b\\x.exe" "C:\\f f.png" --n=f {unknown}')
  expect(linesOf('a\r\n\n b')).toEqual(['a', ' b'])
  expect(typesOf('*.PNG, .jpg;png')).toEqual(['png', 'jpg'])
  expect(throughShell('C:\\Windows\\System32\\CMD.exe') && throughShell('C:\\a.bat') && !throughShell('C:\\mycmd.exe')).toBe(true)
  expect(isScript('C:\\a.ps1') && !isScript('C:\\a.EXE')).toBe(true)
})

it('explains every setting in both languages', () => {
  expect(Object.keys(strings.ru)).toEqual(Object.keys(strings.en))
})
