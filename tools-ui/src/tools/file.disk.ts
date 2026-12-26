import strings from '../i18n/file.disk.json'
import {t} from '../../../studio-ui/src/i18n'
import {nameOf} from '../filenames'
import {details, fileCount, filePage, foot, progressText, state, type SkippedPlaces} from '../files'
import {button, dropZone, errorLine, h, icon, iconButton, number, progressLine, size, table, texts, type Tool} from '../kit'

const tr = texts(strings)
interface Row {id: number, path: string, directory: boolean, size: number, allocated: number, files: number, folders: number, cloud?: boolean}
interface View {id: number, path: string, trail: {id: number, name: string}[], size: number, allocated: number, files: number, folders: number,
  others: {count: number, size: number}, items: Row[], skipped?: SkippedPlaces, disk?: {total: number, free: number}}

const css = `
.disk-top { display: flex; align-items: center; gap: 4px; min-height: 32px; min-width: 0; }
.disk-trail { flex: 1; min-width: 0; display: flex; align-items: center; overflow-x: auto; scrollbar-width: none; }
.disk-trail .button { padding: 0 6px; }
.disk-trail .icon { color: var(--textMuted); }
.disk-share { display: flex; align-items: center; gap: 8px; }
.disk-bar { flex: 1; height: 8px; border-radius: 2px; background: var(--border); overflow: hidden; }
.disk-bar > span { display: block; height: 100%; background: var(--accentFill); }
.disk-share > .small { width: 44px; text-align: right; font-variant-numeric: tabular-nums; }
.disk-name { display: flex; align-items: center; gap: 8px; min-width: 0; }
.disk-name > span { min-width: 0; overflow: hidden; text-overflow: ellipsis; }
.disk-name .icon { color: var(--textMuted); }
.disk-drives { display: flex; flex-wrap: wrap; gap: 8px; }
.disk-drives:empty { display: none; }
`

const tool: Tool = {
  id: 'file.disk',
  mount(root, context) {
    let view: View | undefined, place = '', disk: View['disk'], order = 0
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const list = table<Row>({
      label: tr('list'), select: 'one', empty: tr('empty'),
      columns: [
        {id: 'name', title: t('files.name'), width: 'minmax(0, 3fr)', text: row => nameOf(row.path), cell: row => h('span', {class: 'disk-name'}, row.directory && icon('ui.folder'), h('span', {}, nameOf(row.path)), row.cloud && h('span', {class: 'small muted'}, tr('cloud')))},
        {id: 'share', title: tr('share'), width: 'minmax(80px, 2fr)', text: row => percent(row), compare: (a, b) => a.size - b.size, cell: row => {
          const bar = h('span', {})
          bar.style.width = share(row) * 100 + '%'
          return h('span', {class: 'disk-share'}, h('span', {class: 'disk-bar'}, bar), h('span', {class: 'small muted'}, percent(row)))
        }},
        {id: 'size', title: t('files.size'), width: '84px', align: 'right', text: row => size(row.size), compare: (a, b) => a.size - b.size},
        {id: 'allocated', title: tr('allocated'), width: '84px', align: 'right', text: row => size(row.allocated), compare: (a, b) => a.allocated - b.allocated},
        {id: 'files', title: tr('files'), width: '72px', align: 'right', text: row => row.directory ? number(row.files) : '', compare: (a, b) => a.files - b.files}
      ],
      onOpen: row => row.directory ? void open(row.id) : void context.showFile(row.path).catch(problem.show)
    })
    const share = (row: Row) => view?.size ? row.size / view.size : 0
    const percent = (row: Row) => {
      const value = share(row) * 100
      return (value > 0 && value < 0.1 ? '<' + number(0.1, 1) : number(value, 1)) + '%'
    }
    const trail = h('nav', {class: 'disk-trail', 'aria-label': tr('trail')})
    const draw = (next: View) => {
      view = next
      list.update(next.items)
      list.sort('size', true)
      list.choose(list.rows().slice(0, 1))
      trail.replaceChildren(...next.trail.flatMap((step, index) => [
        ...index ? [icon('ui.chevron_right', 14)] : [], button(step.name, () => void open(step.id), {kind: 'ghost', small: true, disabled: index === next.trail.length - 1})
      ]))
      trail.scrollLeft = trail.scrollWidth
      up.disabled = next.trail.length < 2
      status.textContent = [tr('total', {size: size(next.size), files: fileCount(next.files), folders: number(next.folders)}),
        next.others.count && tr('others', {n: fileCount(next.others.count), size: size(next.others.size)}), disk && tr('free', {free: size(disk.free), total: size(disk.total)})].filter(Boolean).join(' · ')
      visible()
    }
    const open = async (id: number) => {
      const mine = ++order
      problem.hide()
      try {
        const answer = await context.call<View>('open', {id})
        if (mine === order) draw(answer)
      } catch (error) {
        problem.show(error)
      }
    }
    const back = () => { if (view && view.trail.length > 1) void open(view.trail[view.trail.length - 2].id) }
    const scan = async (folder: string) => {
      ++order
      place = folder
      problem.hide()
      report.clear()
      view = undefined
      visible()
      try {
        const answer = await work.run(signal => context.call<View>('scan', {folder}, data => work.show(progressText(data)), signal))
        disk = answer.disk
        draw(answer)
        report.show(answer.skipped)
        list.element.focus()
      } catch (error) {
        problem.show(error)
        visible()
      }
    }
    const up = iconButton('ui.back', tr('up'), back)
    const drives = h('div', {class: 'disk-drives'})
    const zone = dropZone(context, {choose: {folder: true}, label: t('tools.drop.folder'), onFiles: files => void scan(files[0])})
    const again = button(tr('rescan'), () => void scan(place), {icon: 'ui.reset'})
    const other = button(t('files.add_folder'), () => void context.chooseFiles({folder: true}).then(files => { if (files.length) void scan(files[0]) }).catch(problem.show))
    const bar = h('div', {class: 'disk-top'}, up, trail)
    const bottom = foot(again, other, button(t('files.open_place'), () => {
      const row = list.selected()[0]
      if (row ?? view) void context.showFile((row ?? view!).path).catch(problem.show)
    }), status)
    const hint = h('p', {class: 'small muted'}, tr('hint'))
    const visible = () => {
      for (const part of [bar, list.element, bottom, hint]) part.hidden = !view
      for (const part of [zone, drives]) part.hidden = !!view || work.busy()
    }
    list.element.addEventListener('keydown', event => { if (event.key === 'Backspace') { event.preventDefault(); back() } })
    root.append(filePage(h('style', {}, css), drives, zone, bar, problem.element, work.element, list.element, report.element, bottom, hint))
    visible()
    void context.call<{items: {path: string, total: number, free: number}[]}>('places').then(answer =>
      drives.replaceChildren(...answer.items.map(item => button(tr('drive', {path: item.path, free: size(item.free), total: size(item.total)}), () => void scan(item.path))))).catch(() => {})
    if (context.files.length) void scan(context.files[0])
    return () => work.cancel()
  }
}

export default tool
