import strings from '../i18n/media.download.json'
import {button, errorLine, field, h, icon, page, progressLine, select, size, style, texts, toggle, type Tool} from '../kit'

const tr = texts(strings)

type Preview = {title: string, duration: number, uploader: string, heights: number[], size: number, list: boolean}
type Engine = {name: string, size: number, host: string, installed: boolean}
const css = `
.download-link { display: flex; gap: 8px; max-width: 760px; }
.download-link .field { flex: 1; min-width: 0; }
.download-box { flex: none; display: flex; flex-direction: column; align-items: flex-start; gap: 6px; max-width: 760px; padding: 12px; background: var(--surface); border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.download-box p, .download-box h3 { margin: 0; overflow-wrap: anywhere; }
.download-box[hidden] { display: none; }
`
const choices = ['best', '1080', '720', '480', 'mp3', 'm4a'] as const

export function validMediaAddress(value: string) {
  return value.length <= 2048 && /^https?:\/\/[^/?#\s]+/iu.test(value) && !/[\u0000-\u0020\u007f-\u009f\\]/u.test(value)
}

function duration(seconds: number) {
  const whole = Math.floor(seconds)
  const minutes = Math.floor(whole / 60)
  const rest = String(whole % 60).padStart(2, '0')
  return minutes < 60 ? minutes + ':' + rest : [Math.floor(minutes / 60), String(minutes % 60).padStart(2, '0'), rest].join(':')
}

const tool: Tool = {
  id: 'media.download',
  mount(root, context) {
    style(css)
    const problem = errorLine(tr)
    const progress = progressLine()
    const selected = context.text.trim()
    const address = h('input', {type: 'text', class: 'field', placeholder: 'https://', 'aria-label': tr('address'), inputmode: 'url', maxlength: 2048, value: validMediaAddress(selected) ? selected : ''})
    let quality: string = choices[0], subtitles = false
    const qualityBox = select(tr('quality'), choices.map(value => [value, tr(value)]), quality, next => { quality = next }, 220)
    const output = h('input', {type: 'text', class: 'field mono', 'aria-label': tr('folder'), readonly: true})
    const subtitleBox = toggle(tr('subtitles'), subtitles, next => { subtitles = next })
    const enginePanel = h('div', {class: 'download-box', hidden: true})
    const previewPanel = h('div', {class: 'download-box', hidden: true})
    const result = h('div', {class: 'download-box', role: 'status', hidden: true})
    const clear = () => { result.hidden = true; result.replaceChildren() }
    let engine: Engine | undefined
    let preview: Preview | undefined
    let alive = true
    let busy = false

    const updates = (label: string) => (data: {percent?: number}) => {
      if (alive) progress.show(label, data.percent === undefined ? undefined : data.percent / 100)
    }
    const work = async (task: (signal: AbortSignal) => Promise<void>, label: string) => {
      busy = true
      refresh()
      problem.hide()
      try { await progress.run(task, label) }
      catch (error) { if (alive) problem.show(error) }
      finally { busy = false; if (alive) refresh() }
    }
    const load = button(tr('preview'), () => void work(async signal => {
      preview = undefined
      previewPanel.hidden = true
      clear()
      const found = await context.call<Preview>('probe', {address: address.value}, undefined, signal)
      if (!alive) return
      preview = found
      previewPanel.hidden = false
      previewPanel.replaceChildren(...[h('h3', {}, found.title),
        ...found.list ? [h('p', {class: 'notice danger'}, icon('ui.error', 14), tr('list'))] : [
          found.uploader && h('p', {class: 'small muted'}, tr('uploader', {name: found.uploader})),
          found.duration > 0 && h('p', {class: 'small muted'}, tr('duration', {time: duration(found.duration)})),
          found.heights.length > 0 && h('p', {class: 'small muted'}, tr('heights', {heights: found.heights.map(height => height + 'p').join(', ')})),
          found.size > 0 && h('p', {class: 'small muted'}, tr('estimate', {size: size(found.size)}))]].filter(part => part !== false && part !== ''))
    }, tr('check')))
    const start = button(tr('start'), () => void work(async signal => {
      clear()
      const {path} = await context.call<{path: string}>('start', {
        address: address.value, quality, folder: output.value, subtitles
      }, updates(tr('progress')), signal)
      if (!alive) return
      result.hidden = false
      result.replaceChildren(h('p', {}, tr('finished')), h('p', {class: 'small muted'}, path),
        button(tr('open'), () => void context.showFile(path).catch(problem.show)))
    }, tr('progress')), {kind: 'primary'})
    const fetch = button(tr('engine.get'), () => {
      if (!engine) return
      const label = tr('fetch', {name: engine.name})
      void work(async signal => { engine = await context.call<Engine>('engine_fetch', {}, updates(label), signal) }, label)
    }, {kind: 'primary'})
    const choose = button(tr('choose'), () => void context.chooseFiles({folder: true}).then(([folder]) => {
      if (alive && folder) output.value = folder
    }).catch(problem.show), {icon: 'ui.folder'})
    const engineText = h('p', {class: 'small muted'})
    enginePanel.append(h('p', {}, tr('engine.need')), engineText, fetch)

    function refresh() {
      const ready = engine?.installed === true
      address.disabled = busy
      load.disabled = busy || !ready || !validMediaAddress(address.value)
      start.disabled = busy || !ready || !preview || preview.list || !validMediaAddress(address.value)
      choose.disabled = busy
      for (const box of [qualityBox, subtitleBox]) box.inert = busy
      enginePanel.hidden = !engine || ready
      fetch.disabled = busy
      if (engine) engineText.textContent = tr('engine', {name: engine.name, host: engine.host, size: size(engine.size)})
    }
    address.addEventListener('input', () => {
      preview = undefined
      previewPanel.hidden = true
      clear()
      problem.hide()
      refresh()
    })
    address.addEventListener('keydown', event => { if ((event as KeyboardEvent).key === 'Enter' && !load.disabled) load.click() })
    root.append(page(enginePanel, field(tr('address'), h('div', {class: 'download-link'}, address, load)), previewPanel,
      field(tr('quality'), qualityBox), field(tr('folder'), h('div', {class: 'download-link'}, output, choose)),
      h('div', {class: 'tool-line'}, subtitleBox, tr('subtitles')),
      h('div', {class: 'tool-line'}, start), progress.element, problem.element, result, h('p', {class: 'small muted'}, tr('rights'))))
    refresh()
    void context.call<Engine>('engine_state').then(state => { if (alive) { engine = state; refresh() } }).catch(problem.show)
    void context.call<{folder: string}>('folder').then(state => { if (alive && !output.value) output.value = state.folder }).catch(problem.show)
    return () => { alive = false; progress.cancel() }
  }
}

export default tool
