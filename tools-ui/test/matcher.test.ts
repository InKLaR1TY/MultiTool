import {afterEach, beforeEach, expect, it, vi} from 'vitest'
import {matcher, type Helper} from '../src/matcher'
import {plainOptions} from '../src/rename'

const helpers: (Helper & {stopped: boolean})[] = []
const spawn = () => {
  const helper = {onmessage: null, onerror: null, postMessage: () => {}, terminate: () => { helper.stopped = true }, stopped: false} as Helper & {stopped: boolean}
  helpers.push(helper)
  return helper
}
beforeEach(() => { helpers.length = 0; vi.useFakeTimers() })
afterEach(() => { vi.useRealTimers() })

it('keeps the helper between fast answers', async () => {
  const names = matcher(spawn, 100)
  for (const name of ['a', 'b']) {
    const answer = names.run([], plainOptions())
    helpers[0].onmessage!({data: [{name}]})
    expect(await answer).toEqual({names: [{name}]})
  }
  vi.advanceTimersByTime(1000)
  expect(helpers).toHaveLength(1)
  expect(helpers[0].stopped).toBe(false)
})

it('stops an expression that takes too long and starts afresh', async () => {
  const names = matcher(spawn, 100)
  const answer = names.run([], plainOptions())
  vi.advanceTimersByTime(100)
  expect(await answer).toEqual({error: 'slow'})
  expect(helpers[0].stopped).toBe(true)
  const next = names.run([], plainOptions())
  helpers[1].onerror!({})
  expect(await next).toEqual({error: 'failed'})
})

it('drops the previous expression when a new one arrives', async () => {
  const names = matcher(spawn, 100)
  const first = names.run([], plainOptions())
  const second = names.run([], plainOptions())
  expect(await first).toBeUndefined()
  expect(helpers[0].stopped).toBe(true)
  helpers[1].onmessage!({data: []})
  expect(await second).toEqual({names: []})
})
