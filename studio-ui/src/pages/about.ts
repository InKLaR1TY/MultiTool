import license from '../../../third_party/webview2/LICENSE.txt?raw'
import {button, iconButton} from '../controls'
import {h, icon} from '../dom'
import {s} from '../i18n'
import type {Page} from '../rows'
import type {Store} from '../store'
import {folder} from './general'

declare const __VERSION__: string
declare const __BUILT__: string
export const version = __VERSION__

function showLicense(title: string, text: string) {
  const dialog = h('dialog', {class: 'license', 'aria-label': title}, h('h2', {}, title), h('pre', {tabindex: 0}, text.trim()),
    h('div', {class: 'inset-foot'}, button(s('close'), () => dialog.close(), {kind: 'primary'})))
  dialog.addEventListener('close', () => dialog.remove())
  document.body.append(dialog)
  dialog.showModal()
}

function licenses(store: Store) {
  const line = (name: string, note: string, kind: string, open: () => void) => h('div', {class: 'license-row', role: 'row'},
    h('span', {role: 'cell'}, name, note && h('span', {class: 'small muted'}, note)), h('span', {role: 'cell'}, kind),
    h('span', {role: 'cell'}, iconButton('ui.external', s('about.license_of', {name}), open)))
  return h('div', {role: 'table', 'aria-label': s('about.licenses')},
    h('div', {class: 'license-row table-head', role: 'row'}, ...[s('column.component'), s('column.license'), ''].map(title => h('span', {role: 'columnheader'}, title))),
    line('Microsoft WebView2 SDK', '', 'BSD-3-Clause', () => showLicense('Microsoft WebView2 SDK', license)),
    line('FFmpeg', s(store.info.ffmpeg.found ? 'about.ffmpeg_found' : 'about.ffmpeg_absent'), 'LGPL 2.1 / GPL 2',
      () => void store.command('openDataFolder', {target: 'ffmpegLicense'})))
}

export function aboutPage(store: Store): Page {
  return {
    id: 'about', title: s('page.about'), description: s('page.about.about'),
    header: () => h('div', {class: 'about-head'}, icon('tray.actions', 32), h('div', {}, h('h1', {}, 'MultiTool'),
      h('div', {class: 'small muted'}, s('about.version', {version: __VERSION__, date: __BUILT__})))),
    groups: () => [
      {title: s('about.details'), rows: [
        {label: s('about.program'), detail: () => h('div', {class: 'mono path'}, store.info.programPath), control: folder(store, 'program')},
        {label: s('about.data'), detail: () => h('div', {class: 'mono path'}, store.info.dataPath), control: folder(store, 'data')},
        {label: s('about.diagnostics'), help: s('about.diagnostics.help'), control: () => {
          const done = h('span', {class: 'small success', role: 'status'})
          return h('span', {class: 'buttons'}, done, button(s('about.copy'), async () => {
            const reply = await store.command('openDataFolder', {target: 'diagnostics'})
            done.textContent = reply.ok ? s('copied') : ''
          }, {icon: 'ui.copy'}))
        }}
      ]},
      {title: s('about.licenses'), words: 'WebView2 FFmpeg BSD LGPL GPL', body: () => licenses(store)}
    ]
  }
}
