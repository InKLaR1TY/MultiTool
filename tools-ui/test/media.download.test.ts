import {expect, test, vi} from 'vitest'
import type {ToolContext} from '../src/tool'
import tool, {validMediaAddress} from '../src/tools/media.download'

vi.mock('../src/kit', () => {
  class Element {
    children: unknown[]
    value = ''
    checked = false
    hidden = false
    disabled = false
    textContent = ''
    click = () => {}
    listeners = new Map<string, () => void>()
    constructor(readonly tag: string, attrs: object, children: unknown[]) {
      Object.assign(this, attrs)
      this.children = children
    }
    append(...children: unknown[]) { this.children.push(...children) }
    replaceChildren(...children: unknown[]) { this.children = children }
    addEventListener(name: string, listener: () => void) { this.listeners.set(name, listener) }
  }
  const h = (tag: string, attrs: object, ...children: unknown[]) => new Element(tag, attrs, children)
  return {
    h, page: (...children: unknown[]) => h('main', {}, ...children),
    button: (text: string, click: () => void) => h('button', {click}, text),
    field: (text: string, element: unknown) => h('label', {}, text, element),
    size: String, style: () => {}, icon: () => '',
    toggle: (label: string) => h('button', {label}),
    select: (_: string, options: [string, string][], value: string, change: (value: string) => void) => h('select', {value, change}, ...options.map(([id]) => id)),
    texts: (strings: {en: Record<string, string>}) => (key: string, values: Record<string, string> = {}) =>
      (strings.en[key] ?? key).replace(/\{(\w+)\}/g, (_, name) => values[name] ?? ''),
    errorLine: () => ({element: h('div', {}), show: vi.fn(), hide: vi.fn()}),
    progressLine: () => {
      let controller: AbortController
      return {element: h('progress', {}), show: vi.fn(), cancel: () => controller?.abort(),
        run: (task: (signal: AbortSignal) => Promise<unknown>) => {
          controller = new AbortController()
          return task(controller.signal)
        }}
    }
  }
})

type Node = {tag: string, children: unknown[], value: string, disabled: boolean, hidden: boolean, click(): void, change(value: string): void,
  listeners: Map<string, () => void>, append(...children: unknown[]): void}

const address = 'https://example.invalid/видео'
const preview = {title: 'Моё видео', duration: 42, uploader: 'Автор', heights: [1080, 720], size: 100, list: false}
const engine = {name: 'yt-dlp', installed: true, size: 100, host: 'github.com'}

function mount(text: string, answers: Record<string, unknown>) {
  const children: unknown[] = []
  const root = {append: (...nodes: unknown[]) => children.push(...nodes)}
  const call = vi.fn(async (method: string, ...args: unknown[]) => {
    const reply = answers[method]
    return typeof reply === 'function' ? reply(...args) : reply
  })
  const dispose = tool.mount(root as unknown as HTMLElement, {text, call} as unknown as ToolContext)
  const walk = (items: unknown[]): Node[] => items.flatMap(item => item && typeof item === 'object' && 'children' in item
    ? [item as Node, ...walk((item as Node).children)] : [])
  const nodes = () => walk(children)
  const button = (label: string) => nodes().find(item => item.tag === 'button' && item.children.includes(label))!
  return {button, nodes, call, dispose}
}

test('validates link text before prefilling it', () => {
  expect(validMediaAddress(address)).toBe(true)
  expect(validMediaAddress('HTTPS://example.invalid/item')).toBe(true)
  for (const value of ['--exec', 'file:///video', 'https://', 'https:///item', address + '\n', address + ' '.repeat(2048)])
    expect(validMediaAddress(value)).toBe(false)
  const page = mount('--exec', {engine_state: engine, folder: {folder: ''}})
  expect(page.nodes().find(item => item.tag === 'input')?.value).toBe('')
})

test('offers the engine and downloads it only after an explicit press', async () => {
  const page = mount(address, {engine_state: {...engine, installed: false}, engine_fetch: engine, folder: {folder: ''}})
  await vi.waitFor(() => expect(page.button('Check').disabled).toBe(true))
  expect(page.call.mock.calls.map(([method]) => method)).toEqual(['engine_state', 'folder'])
  page.button('Download the engine').click()
  await vi.waitFor(() => expect(page.button('Check').disabled).toBe(false))
  expect(page.call.mock.calls.filter(([method]) => method === 'engine_fetch')).toHaveLength(1)
})

test('previews selected text, blocks a list and sends download options for one item', async () => {
  const answers = {engine_state: engine, folder: {folder: 'D:\\Медиа папка'}, probe: {...preview, list: true}, start: {path: 'D:\\Медиа папка\\видео.mp4'}}
  const page = mount(address, answers)
  await vi.waitFor(() => expect(page.button('Check').disabled).toBe(false))
  page.button('Check').click()
  await vi.waitFor(() => expect(page.nodes().some(node => node.children.includes(preview.title))).toBe(true))
  expect(page.nodes().filter(node => node.tag === 'button' && node.children.includes('Download')).at(-1)?.disabled).toBe(true)
  answers.probe = preview
  page.button('Check').click()
  const start = page.nodes().filter(node => node.tag === 'button' && node.children.includes('Download')).at(-1)!
  await vi.waitFor(() => expect(start.disabled).toBe(false))
  page.nodes().find(node => node.tag === 'select')!.change('720')
  start.click()
  expect(page.call.mock.calls.find(([method]) => method === 'start')?.[1]).toEqual({
    address, quality: '720', folder: answers.folder.folder, subtitles: false
  })
  await vi.waitFor(() => expect(page.button('Show file')).toBeDefined())
})

test('aborts an active preview on unmount', async () => {
  let active: AbortSignal | undefined
  const page = mount(address, {engine_state: engine, folder: {folder: ''}, probe: (_: unknown, __: unknown, signal: AbortSignal) => {
    active = signal
    return new Promise(resolve => signal.addEventListener('abort', () => resolve(preview)))
  }})
  await vi.waitFor(() => expect(page.button('Check').disabled).toBe(false))
  page.button('Check').click()
  page.dispose?.()
  expect(active?.aborted).toBe(true)
})
