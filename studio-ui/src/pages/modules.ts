import {button} from '../controls'
import {h, icon} from '../dom'
import type {ModuleList, ModuleSize, ModuleStep} from '../host'
import {decimal, known, s, t} from '../i18n'
import type {Page} from '../rows'
import type {Store} from '../store'

type Group = ModuleList['groups'][number]

let list: ModuleList | undefined
let chosen = new Set<string>()
let step: ModuleStep | undefined
let result: ModuleStep['report']
const opened = new Set<string>()

export const moduleTitle = (id: string) => t(known('module.' + id) ? 'module.' + id : 'action.' + id)
export const sizeText = (bytes: number) => bytes >= 1 << 20 ? t('setup.size.mb').replace('{}', decimal(bytes / (1 << 20), bytes < 10 << 20 ? 1 : 0))
  : t('setup.size.kb').replace('{}', String(Math.max(1, Math.round(bytes / 1024))))
export const difference = (before: Iterable<string>, after: Iterable<string>) => {
  const old = new Set(before), next = new Set(after)
  return {added: [...next].filter(id => !old.has(id)), removed: [...old].filter(id => !next.has(id))}
}

function tick(label: string, checked: boolean, partial: boolean, disabled: boolean, change: (value: boolean) => void) {
  const input = h('input', {type: 'checkbox', class: 'tick', 'aria-label': label, checked, disabled, onchange: () => change(input.checked)})
  input.indeterminate = partial
  return input
}

export function modulesPage(store: Store): Page {
  const body = () => {
    const box = h('div', {class: 'modules'})
    const foot = h('div', {class: 'modules-foot', role: 'status'})
    let measured = 0
    let changingEngine = false

    const fresh = async () => {
      const reply = await store.command('getModules')
      if (!reply.ok) return
      list = reply.data as ModuleList
      if (!changingEngine) chosen = new Set(list.selected)
      changingEngine = false
      draw()
    }
    const pick = (ids: string[], on: boolean) => {
      for (const id of ids) on ? chosen.add(id) : chosen.delete(id)
      result = undefined
      draw()
    }
    const apply = async (download: boolean) => {
      result = undefined
      step = {stage: 'check', percent: 0}
      draw()
      if (!await store.flush() || !(await store.command('applyModules', {selected: [...chosen], download})).ok) {
        step = undefined
        draw()
      }
    }
    const changeEngine = async (id: string, remove: boolean) => {
      changingEngine = true
      result = undefined
      step = {stage: remove ? 'replace' : 'download', percent: 0}
      draw()
      if (!(await store.command('changeEngine', {id, remove})).ok) {
        changingEngine = false
        step = undefined
        draw()
      }
    }
    store.onModules = data => {
      if (data.report) {
        step = undefined
        result = data.report
        if (result.ok && changingEngine) void fresh()
        else if (result.ok) void store.flush().then(() => store.load()).then(fresh)
        else { changingEngine = false; draw() }
      } else {
        step = data
        if (box.isConnected) drawFoot()
      }
    }

    const group = ({id, items}: Group) => {
      const title = t('module.group.' + id)
      const count = items.filter(item => chosen.has(item.id)).length
      const shown = opened.has(id)
      const size = items.reduce((sum, item) => Math.max(sum, item.size), 0)
      const expand = h('button', {type: 'button', class: 'module-title', 'aria-expanded': String(shown), 'aria-label': s('modules.show', {name: title}), onclick: () => {
        shown ? opened.delete(id) : opened.add(id)
        draw()
      }}, h('span', {}, title), h('span', {class: 'small muted'}, s('modules.count', {n: count, all: items.length})),
      size >= 1 << 20 && h('span', {class: 'small muted module-size'}, sizeText(size)), icon(shown ? 'ui.chevron_down' : 'ui.chevron_right', 14))
      return h('div', {class: 'module-group'},
        h('div', {class: 'module-row'}, tick(title, count === items.length, count > 0 && count < items.length, !!step, on => pick(items.map(item => item.id), on)), expand),
        shown && h('div', {class: 'module-items'}, ...items.map(item => h('label', {class: 'module-item'},
          tick(moduleTitle(item.id), chosen.has(item.id), false, !!step, on => pick([item.id], on)), h('span', {}, moduleTitle(item.id)),
          item.size >= 100 << 10 && h('span', {class: 'small muted module-size'}, sizeText(item.size))))))
    }

    const drawFoot = () => {
      if (!list) return
      if (step) {
        const percent = step.percent ?? 0
        foot.replaceChildren(h('div', {class: 'modules-text'}, h('span', {}, t('setup.stage.' + step.stage)), h('span', {class: 'small muted'}, percent + '%'),
          h('progress', {max: 100, value: percent, 'aria-label': t('setup.stage.' + step.stage)})))
        return
      }
      const {added, removed} = difference(list.selected, chosen)
      const lines = h('div', {class: 'modules-text'})
      if (result && !result.ok) lines.append(h('span', {class: 'notice danger'}, icon('ui.error', 14), t(result.error) + (result.detail ? ` (${result.detail})` : '')))
      if (result?.ok) lines.append(h('span', {class: 'notice success'}, icon('ui.check', 14), s('modules.done')))
      if (result?.missingEngines?.length) lines.append(h('span', {class: 'notice warning'}, icon('ui.warning', 14), s('modules.missing', {names: result.missingEngines.join(', ')})))
      const changed = added.length + removed.length > 0
      const parts = [added.length && s('modules.add', {n: added.length}), removed.length && s('modules.remove', {n: removed.length})].filter(Boolean)
      if (changed || !result) lines.append(h('span', {}, changed ? parts.join(' · ') : s('modules.same')))
      const about = h('span', {class: 'small muted'})
      lines.append(about)
      const go = button(s('modules.apply'), () => void apply(false), {kind: 'primary', disabled: !changed || !chosen.size})
      foot.replaceChildren(lines, button(s('modules.undo'), () => { chosen = new Set(list!.selected); draw() }, {kind: 'ghost', disabled: !changed}), go)
      if (!chosen.size) {
        about.textContent = t('setup.error.empty')
        return
      }
      const turn = ++measured
      void store.command('measureModules', {selected: [...chosen]}).then(reply => {
        if (turn !== measured || !reply.ok) return
        const {disk, download, engines} = reply.data as ModuleSize
        about.replaceChildren(s('modules.disk', {size: sizeText(disk)}))
        if (!download || !changed) return
        lines.append(h('span', {class: 'small muted'}, s('modules.download', {size: sizeText(download), names: engines.join(', ')})))
        go.replaceWith(button(s('modules.apply_download'), () => void apply(true), {kind: 'primary', disabled: !changed}))
      })
    }

    const draw = () => {
      if (!list) return void box.replaceChildren(h('p', {class: 'small muted'}, s('modules.loading')))

      const active = document.activeElement
      const focused = active && box.contains(active) ? [...box.querySelectorAll('button, input')].indexOf(active) : -1
      const modules = list.available ? list.groups.map(group) :
        [h('p', {class: 'statement'}, s(list.groups.length ? 'modules.no_files' : 'modules.absent'))]
      const optional = list.optional ?? []
      box.replaceChildren(...modules)
      if (optional.length) box.append(h('section', {class: 'module-group'}, h('h3', {}, s('modules.optional')),
        ...optional.map(engine => h('div', {class: 'module-row'},
          h('span', {}, engine.name), h('span', {class: 'small muted module-size'}, sizeText(engine.size)), h('span', {class: 'small muted'}, engine.host),
          engine.installed && !engine.managed ? h('span', {class: 'small muted'}, s('modules.engine_external')) :
            button(s(engine.managed ? 'modules.engine_remove' : 'modules.engine_fetch'),
              () => void changeEngine(engine.id, engine.managed), {small: true, disabled: !!step})))))
      if (list.available || step || result) { box.append(foot); drawFoot() }
      if (focused >= 0) (box.querySelectorAll('button, input')[focused] as HTMLElement | undefined)?.focus({preventScroll: true})
    }
    draw()
    if (!step) void fresh()
    return box
  }
  const words = () => Object.keys(list ? Object.fromEntries(list.groups.flatMap(group => [[t('module.group.' + group.id), 1], ...group.items.map(item => [moduleTitle(item.id), 1])])) : {}).join(' ')
  return {id: 'modules', title: s('page.modules'), description: s('page.modules.about'), body, groups: () => [{words: `${s('page.modules')} ${words()}`, body: () => h('p', {class: 'small muted'}, s('page.modules.about'))}]}
}
