import {button, segmented, textInput, toggle} from '../controls'
import {h, icon} from '../dom'
import {s} from '../i18n'
import type {Page} from '../rows'
import type {Store} from '../store'

function destination(store: Store) {
  const box = h('span', {class: 'stack end'})
  const choose = async () => {
    const reply = await store.command('openDataFolder', {target: 'chooseFolder'})
    if (typeof reply.data === 'string' && reply.data) {
      store.change(['converter', 'folder'], reply.data)
      store.change(['converter', 'destination'], 'folder')
    }
    draw()
  }
  const draw = () => {
    const mode = String(store.get('converter', 'destination')), path = String(store.get('converter', 'folder'))
    box.replaceChildren(segmented(s('converter.destination'), [['adjacent', s('converter.adjacent')], ['folder', s('converter.folder')]], mode, value => {
      if (value === 'folder' && !path) void choose()
      else { store.change(['converter', 'destination'], value); draw() }
    }))
    if (mode === 'folder') box.append(h('span', {class: 'buttons'}, h('span', {class: 'mono path'}, path), button(s('choose'), () => void choose())))
  }
  draw()
  return box
}

export const enginePath = (value: string) => !value || /^[a-z]:[\\/](?:[^:*?"<>|]*[\\/])?ffmpeg\.exe$/i.test(value)

function engines(store: Store) {
  const box = h('div', {class: 'engines', role: 'table', 'aria-label': s('converter.engines')})
  const line = (...cells: (HTMLElement | string)[]) => h('div', {class: 'engine-row', role: 'row'}, ...cells.map(cell => h('span', {role: 'cell'}, cell)))
  const state = h('span', {})
  const drawState = () => {
    const {found, version, pending} = store.info.ffmpeg
    state.className = pending ? 'state muted' : found ? 'state success' : 'state warning'
    if (pending) { state.replaceChildren(s('engine.pending')); return }
    state.replaceChildren(icon(found ? 'ui.check' : 'ui.warning', 14), s(found ? 'engine.found' : 'engine.missing') + (found && version ? ' · ' + version : ''))
  }
  const path = () => textInput(s('converter.ffmpeg_path'), String(store.get('engines', 'ffmpeg') ?? ''), value => store.change(['engines', 'ffmpeg'], value),
    {mono: true, limit: 1024, live: false, placeholder: store.info.ffmpeg.path || s('converter.from_path'), valid: enginePath, message: s('error.engine_path')})
  let input = path()
  const tools = h('span', {class: 'engine-path'}, input, button(s('choose'), async () => {
    const reply = await store.command('openDataFolder', {target: 'chooseFfmpeg'})
    if (typeof reply.data !== 'string' || !reply.data) return
    store.change(['engines', 'ffmpeg'], reply.data)
    const next = path()
    input.replaceWith(next)
    input = next
  }), button(s('converter.find'), () => void store.findEngine(), {kind: 'ghost'}))
  box.append(h('div', {class: 'engine-row table-head', role: 'row'}, ...['engine', 'state', 'path'].map(name => h('span', {role: 'columnheader'}, s('column.' + name)))),
    line('Windows Imaging (WIC)', h('span', {class: 'state success'}, icon('ui.check', 14), s('converter.builtin')), h('span', {class: 'muted'}, '—')),
    line(s('converter.own'), h('span', {class: 'state success'}, icon('ui.check', 14), s('converter.own_state')), h('span', {class: 'muted'}, s('converter.own_about'))),
    ...store.info.packs.map(pack => line(pack.name, h('span', {class: `state ${pack.found ? 'success' : 'warning'}`}, icon(pack.found ? 'ui.check' : 'ui.warning', 14),
      s(pack.found ? 'converter.included' : 'engine.missing')), h('span', {class: 'muted'}, s('converter.pack.' + pack.id)))),
    line('FFmpeg', state, tools))
  drawState()
  store.onEngine = () => {
    drawState()
    input.querySelector('input')!.placeholder = store.info.ffmpeg.path || s('converter.from_path')
    drawFormats?.()
  }
  return box
}

let drawFormats: (() => void) | undefined
function formats(store: Store) {
  const box = h('div', {class: 'rows'})
  const line = (key: string, off: boolean) => h('div', {class: `format-line${off ? ' off' : ''}`}, h('span', {}, s(key)),
    h('span', {class: 'small'}, s(key + '.list') + (off ? ' · ' + s('converter.no_ffmpeg') : '')))
  drawFormats = () => box.replaceChildren(...['documents', 'tables', 'wic', 'archives', 'other'].map(key => line('converter.' + key, false)), line('converter.ffmpeg', !store.info.ffmpeg.found && !store.info.ffmpeg.pending))
  drawFormats()
  return box
}

export function converterPage(store: Store): Page {
  return {
    id: 'converter', title: s('page.converter'), description: s('page.converter.about'),
    groups: () => [
      {title: s('converter.result'), rows: [
        {label: s('converter.destination'), control: () => destination(store)},
        {label: s('converter.exists'), control: () => h('span', {class: 'mono muted'}, s('converter.exists.value'))},
        {label: s('converter.original'), icon: 'ui.info'},
        {label: s('converter.remember'), control: () => toggle(s('converter.remember'), store.get('converter', 'rememberFormat') !== false,
          value => store.change(['converter', 'rememberFormat'], value))}
      ]},
      {title: s('converter.engines'), words: 'FFmpeg WIC PDFium qpdf ImageMagick resvg 7-Zip', body: () => engines(store), after: () => h('p', {class: 'small muted foot-note'}, s('converter.no_download'))},
      {title: s('converter.formats'), words: ['documents', 'tables', 'wic', 'archives', 'other'].map(key => s(`converter.${key}.list`)).join(' ') + s('converter.ffmpeg.list'), body: () => formats(store)}
    ]
  }
}
