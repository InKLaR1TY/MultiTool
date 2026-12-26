import {button, segmented, select, slider, toggle} from '../controls'
import {h} from '../dom'
import {s} from '../i18n'
import type {Page, Row} from '../rows'
import type {Store} from '../store'

function folderRow(store: Store, key: string, name: string): Row {
  const path = ['screen', name]
  const text = h('div', {class: 'mono path'})
  const box = h('span', {class: 'buttons'})
  const draw = () => {
    const value = String(store.get(...path) ?? '')
    text.textContent = value || s(`screen.${key}.default`)
    box.replaceChildren(...value ? [button(s('screen.standard'), () => { store.change(path, ''); draw() }, {kind: 'ghost'})] : [],
      button(s('choose'), async () => {
        const reply = await store.command('openDataFolder', {target: 'chooseFolder'})
        if (typeof reply.data === 'string' && reply.data) store.change(path, reply.data)
        draw()
      }))
  }
  draw()
  return {label: s('screen.' + key), detail: () => text, control: () => box}
}

export function screenPage(store: Store): Page {
  const switchRow = (key: string, name: string): Row => ({
    label: s('screen.' + key), control: () => toggle(s('screen.' + key), store.get('screen', name) === true, value => store.change(['screen', name], value))
  })
  return {
    id: 'screen', title: s('page.screen'), description: s('page.screen.about'),
    groups: () => [
      {title: s('screen.shots'), rows: [
        folderRow(store, 'folder', 'folder'),
        {label: s('screen.format'), words: 'PNG JPG', control: () => segmented(s('screen.format'), [['png', 'PNG'], ['jpg', 'JPG']],
          String(store.get('screen', 'format')), value => store.change(['screen', 'format'], value))},
        switchRow('cursor', 'cursor'),
        {label: s('screen.color'), words: 'HEX RGB HSL HSV CMYK', control: () => select(s('screen.color'), ['hex', 'rgb', 'hsl', 'hsv', 'cmyk'].map(id => [id, id.toUpperCase()]),
          String(store.get('screen', 'colorFormat')), value => store.change(['screen', 'colorFormat'], value), 120)}
      ]},
      {title: s('screen.recording'), rows: [
        folderRow(store, 'record_folder', 'recordFolder'),
        {label: s('screen.record_format'), words: 'MP4 GIF', control: () => segmented(s('screen.record_format'), [['mp4', 'MP4'], ['gif', 'GIF']],
          String(store.get('actionParams', 'screen.record', 'format') ?? 'mp4'), value => store.change(['actionParams', 'screen.record', 'format'], value))},
        {label: s('screen.fps'), control: () => slider(s('screen.fps'), Number(store.get('screen', 'fps')), 5, 60, '', value => store.change(['screen', 'fps'], value))},
        switchRow('record_cursor', 'recordCursor')
      ], after: () => h('p', {class: 'small muted foot-note'}, s('screen.sound'))}
    ]
  }
}
