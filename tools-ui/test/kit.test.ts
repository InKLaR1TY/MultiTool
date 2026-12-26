import {beforeEach, describe, expect, it, vi} from 'vitest'
import modules from '../../assets/modules.json'
import {selectLanguage} from '../../studio-ui/src/i18n'
import type {Data} from '../../studio-ui/src/model'
import {Host, type State} from '../src/host'
import {mockView, previewState} from '../src/mock'
import {clock, elapsed, lapRows, restore, toggled, withLap} from '../src/stopwatch'
import {common, size, texts, type Strings} from '../src/texts'
import {CallError, type Tool} from '../src/tool'
import {range, visibleRows} from '../src/window'

const state: State = {tool: 'dev.uuid', files: [], text: '', params: {}, saved: {}, settings: {}}
const sources = import.meta.glob<{default: Tool}>('../src/tools/*.ts', {eager: true})
const dictionaries = import.meta.glob<{default: Strings}>('../src/i18n/*.json', {eager: true})
const base = (path: string) => path.replace(/^.*\//, '').replace(/\.\w+$/, '')
const settle = () => new Promise(resolve => setTimeout(resolve, 0))

beforeEach(() => selectLanguage('en'))

describe('host', () => {
  it('returns the answer of an operation and its progress', async () => {
    const view = mockView({}, {'dev.uuid.make': (input, progress) => { progress({done: 1}); return {got: input.count} }})
    const seen: Data[] = []
    const context = new Host(view, () => {}).context(state)
    expect(await context.call('make', {count: 3}, data => seen.push(data))).toEqual({got: 3})
    expect(await context.call('dev.uuid.make', {count: 4})).toEqual({got: 4})
    expect(seen).toEqual([{done: 1}])
  })

  it('turns a refusal into an error with a key', async () => {
    const context = new Host(mockView(), () => {}).context(state)
    const error = await context.call('missing').catch(problem => problem)
    expect(error).toBeInstanceOf(CallError)
    expect(error.key).toBe('tools.error.unknown')
  })

  it('cancels a running call by its number', async () => {
    const view = mockView()
    view.postMessage = message => { view.sent.push(message as never) }
    const controller = new AbortController()
    const answer = new Host(view, () => {}).context(state).call('make', {}, undefined, controller.signal).catch(problem => problem)
    controller.abort()
    expect(view.sent[1]).toMatchObject({method: 'cancel', payload: {call: view.sent[0].id}})
    view.emit({id: view.sent[0].id, ok: false, error: {key: 'tools.error.cancelled', text: '', detail: ''}})
    expect((await answer).cancelled).toBe(true)
    const late = await new Host(view, () => {}).context(state).call('make', {}, undefined, controller.signal).catch(problem => problem)
    expect(late.cancelled).toBe(true)
  })

  it('writes the last state once and also when the window closes', async () => {
    vi.useFakeTimers()
    const view = mockView()
    const finish = vi.fn()
    const host = new Host(view, finish)
    const context = host.context(state)
    context.save({a: 1})
    context.save({a: 2})
    vi.advanceTimersByTime(1000)
    expect(view.sent.map(item => item.payload)).toEqual([{state: {a: 2}}])
    context.save({a: 3})
    vi.useRealTimers()
    const leave = host.onClosing = vi.fn()
    view.emit({event: 'closing'})
    await settle()
    expect(view.sent.at(-1)!.payload).toEqual({state: {a: 3}})
    expect(leave).toHaveBeenCalledOnce()
    expect(finish).toHaveBeenCalledOnce()
  })
})

describe('texts', () => {
  it('uses own strings, then shared ones', () => {
    const tr = texts({ru: {hello: 'Привет, {name}'}, en: {hello: 'Hello, {name}'}})
    expect(tr('hello', {name: 'x'})).toBe('Hello, x')
    selectLanguage('ru')
    expect(tr('hello', {name: 'x'})).toBe('Привет, x')
    expect(tr('tools.copy')).not.toBe('tools.copy')
  })

  it('shows a readable error', () => {
    expect(common.error(new CallError('tools.error.input'))).not.toContain('tools.error')
    expect(common.error(new CallError('unknown.key', '5', 'Text of the host'))).toBe('Text of the host (5)')
    expect(common.error(new CallError('unknown.key'))).not.toContain('unknown.key')
  })

  it('writes sizes', () => {
    expect(size(0)).toBe('0 B')
    expect(size(1536)).toBe('1.5 KB')
    expect(size(1024 ** 3 * 250)).toBe('250 GB')
  })
})

describe('rows', () => {
  it('draws only the visible part of a large table', () => {
    expect(visibleRows(0, 320, 32, 100000)).toEqual({first: 0, last: 18})
    const middle = visibleRows(1600000, 320, 32, 100000)
    expect(middle.last - middle.first).toBeLessThan(40)
    expect(visibleRows(3200000, 320, 32, 100000).last).toBe(100000)
    expect(visibleRows(500, 320, 32, 0)).toEqual({first: 0, last: 0})
  })

  it('selects a range in both directions', () => {
    expect(range([1, 2, 3, 4], 2, 1)).toEqual([2, 3])
    expect(range([1, 2, 3, 4], 0, 3)).toEqual([1, 2, 3, 4])
  })
})

describe('stopwatch', () => {
  it('counts through pauses and laps', () => {
    let watch = toggled(restore({}, 0), 1000)
    watch = withLap(watch, 3000)
    watch = toggled(watch, 5000)
    expect(elapsed(watch, 90000)).toBe(4000)
    expect(withLap(watch, 90000)).toBe(watch)
    watch = withLap(toggled(watch, 10000), 11000)
    expect(lapRows(watch)).toEqual([{index: 2, time: 3000, total: 5000}, {index: 1, time: 2000, total: 2000}])
  })

  it('ignores a damaged state', () => {
    expect(restore({before: 'x', since: 50, laps: [1, 'x', -2]}, 10)).toEqual({before: 0, since: null, laps: [1]})
    expect(restore({before: 5, since: 5}, 10)).toEqual({before: 5, since: 5, laps: []})
  })

  it('writes time', () => {
    expect(clock(0)).toBe('00:00.00')
    expect(clock(61234)).toBe('01:01.23')
    expect(clock(3600000 * 12 + 999)).toBe('12:00:00.99')
  })
})

describe('tools', () => {
  const ids = Object.keys(sources).map(base)
  const known = modules.groups.flatMap(group => (group.items as (string | {id: string})[]).map(item => typeof item === 'string' ? item : item.id))

  it('are named after their action', () => {
    expect(ids.length).toBeGreaterThan(0)
    for (const [path, {default: tool}] of Object.entries(sources)) {
      expect(tool.id).toBe(base(path))
      expect(known).toContain(tool.id)
    }
  })

  it('have the same strings in both languages', () => {
    const places = (line: string) => line.match(/\{\w+\}/g)?.sort() ?? []
    for (const [path, {default: {ru, en}}] of Object.entries(dictionaries)) {
      expect(ids, path).toContain(base(path))
      expect(Object.keys(en).sort(), path).toEqual(Object.keys(ru).sort())
      for (const [key, line] of Object.entries(ru)) {
        expect(line.trim(), key).not.toBe('')
        expect(en[key].trim(), key).not.toBe('')
        expect(places(en[key]), key).toEqual(places(line))
      }
    }
  })

  it('read the preview address', () => {
    expect(previewState(new URLSearchParams('tool=dev.json&file=a&file=b&lang=en'))).toMatchObject({tool: 'dev.json', files: ['a', 'b'], settings: {language: 'en'}})
  })
})
