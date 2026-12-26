import {afterEach, beforeEach, expect, test, vi} from 'vitest'
import {bridge, type Host, type HostEvent, type HostState, type Reply} from '../src/host'
import {fits, maxInList, tooDeep} from '../src/menu/edit'
import {mockHost} from '../src/mock'
import {children, copy, defaultMenus, defaultSettings, merge, type Data} from '../src/model'
import {enginePath} from '../src/pages/converter'
import {menuChanges, settingChanges} from '../src/pages/import'
import {Store} from '../src/store'
import {contrast, theme} from '../src/theme'

let answers: Record<string, Reply>
let calls: [string, Data | undefined][]
let send: (event: HostEvent) => void
let host: Host
let store: Store
const latest = async () => (await mockHost().call('getState')).data as HostState

beforeEach(async () => {
  vi.useFakeTimers()
  answers = {}
  calls = []
  const mock = mockHost()
  host = {
    call: (method, payload) => { calls.push([method, payload]); return answers[method] ? Promise.resolve(answers[method]) : mock.call(method, payload) },
    onClosing: () => {},
    onEvent: callback => { send = callback }
  }
  store = new Store(host)
  await store.load()
  store.onReload = vi.fn()
  calls = []
})
afterEach(() => { vi.useRealTimers() })

test('a change made elsewhere is shown and does not drop the pending edit', async () => {
  const outside = await latest()
  outside.settings = merge(outside.settings, {theme: {fontSize: 16}})
  store.change(['theme', 'radius'], 4)
  send({event: 'changed', data: outside})
  await vi.advanceTimersByTimeAsync(300)
  expect(store.onReload).toHaveBeenCalledOnce()
  expect(store.get('theme', 'fontSize')).toBe(16)
  expect(calls).toEqual([['saveSettings', {patch: {theme: {radius: 4}}}]])
})

test('an outside event without differences does not redraw', async () => {
  send({event: 'changed', data: await latest()})
  await vi.advanceTimersByTimeAsync(0)
  expect(store.onReload).not.toHaveBeenCalled()
})

test('a menu conflict loads the new menus and tells the user', async () => {
  const data = await latest()
  children(data.menus.text).splice(0)
  data.menusRevision = '9'
  answers.saveMenus = {ok: false, error: 'studio.error.menu_conflict', data}
  children(store.menus.text).pop()
  store.changeMenus()
  expect(await store.flush()).toBe(false)
  expect(children(store.menus.text)).toEqual([])
  expect(store.status).toMatchObject({kind: 'error', key: 'studio.error.menu_conflict', retry: false})
  delete answers.saveMenus
  expect(await store.flush()).toBe(true)
  expect(calls.map(([method]) => method)).toEqual(['saveMenus'])
})

test('hotkeys the program could not register are kept for the page', async () => {
  answers.saveSettings = {ok: true, data: {failedHotkeys: ['text.upper']}}
  const seen = vi.fn()
  store.watch(seen)
  store.change(['theme', 'radius'], 4)
  await store.flush()
  expect(store.failedHotkeys).toEqual(['text.upper'])
  expect(seen).toHaveBeenCalledWith(['failedHotkeys'])
})

test('a refused engine path is taken back and the rest is saved', async () => {
  const plain = host.call
  host.call = (method, payload) => (payload?.patch as Data)?.engines
    ? Promise.resolve({ok: false, error: 'studio.error.engine_path'}) : plain(method, payload)
  store.change(['engines', 'ffmpeg'], 'Z:\\ffmpeg.exe')
  store.change(['theme', 'radius'], 4)
  expect(await store.flush()).toBe(false)
  expect(store.get('engines', 'ffmpeg')).toBe('')
  expect(calls).toEqual([['saveSettings', {patch: {theme: {radius: 4}}}]])
  expect(store.status).toMatchObject({kind: 'error', key: 'studio.error.engine_path'})
})

test('a message without an answer ends with an error, a file dialog may take longer', async () => {
  const quiet = bridge({postMessage: () => {}, addEventListener: () => {}}, () => {})
  const dialog = vi.fn()
  void quiet.call('exportAll').then(dialog)
  const reply = quiet.call('saveMenus', {})
  await vi.advanceTimersByTimeAsync(15000)
  expect(await reply).toMatchObject({ok: false, error: 'studio.error.timeout'})
  expect(dialog).not.toHaveBeenCalled()
})

test('controls stay visible with an accent close to the surface', () => {
  for (const mode of ['purple-dark', 'purple-light']) for (const accent of ['#7C4DFF', '#201C2E', '#FFFFFF', '#F2F0F8', '#101010']) {
    const colors = theme(merge(defaultSettings, {theme: {mode, accent}}), false)
    expect(contrast(colors.accentEdge, colors.surface), mode + accent).toBeGreaterThanOrEqual(3)
  }
})

test('menu limits are checked before an edit', () => {
  const nodes = Array.from({length: maxInList}, (_, index) => ({id: 'n' + index, action: 'text.trim'}))
  expect(fits(nodes, list => { list.pop() })).toBe(true)
  expect(fits(nodes, list => { list.push({id: 'extra', action: 'text.trim'}) })).toBe(false)
  expect(nodes.length).toBe(maxInList)
  const deep = [{id: 'a', children: [{id: 'b', children: []}]}, {id: 'c', children: [{id: 'd', children: [{id: 'e', children: []}]}]}]
  expect(tooDeep(deep, 'c', 'ArrowRight')).toBe(true)
  expect(tooDeep(deep, 'c', 'ArrowUp')).toBe(false)
})

test('import lists what changes', () => {
  const changes = settingChanges(defaultSettings, merge(defaultSettings, {theme: {radius: 3}, language: 'en'}))
  expect(changes.map(change => change.after)).toEqual(expect.arrayContaining(['3', 'English']))
  expect(changes).toHaveLength(2)
  const menus = copy(defaultMenus)
  children(menus.text).pop()
  expect(menuChanges(defaultMenus, menus)).toHaveLength(1)
  expect(menuChanges(defaultMenus, defaultMenus)).toEqual([])
})

test('only a local ffmpeg.exe is an engine path', () => {
  for (const good of ['', 'C:\\a b\\ffmpeg.exe', 'd:/FFMPEG.EXE']) expect(enginePath(good), good).toBe(true)
  for (const bad of ['ffmpeg.exe', '\\\\host\\share\\ffmpeg.exe', 'C:\\cmd.exe', '//host/ffmpeg.exe']) expect(enginePath(bad), bad).toBe(false)
})
