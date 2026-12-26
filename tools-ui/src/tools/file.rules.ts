import strings from '../i18n/file.rules.json'
import {t} from '../../../studio-ui/src/i18n'
import {nameOf} from '../filenames'
import {checkbox, details, filePage, foot, fraction, options, progressText, state, tick, undoLine, type Listed, type SkippedPlaces} from '../files'
import {button, errorLine, field, h, icon, iconButton, number, progressLine, select, textInput, texts, type Tool} from '../kit'
import {moveList} from '../moves'
import type {FileItem} from '../rename'
import {matched, plainRule, readRules, ruleProblem, type Action, type Rule} from '../rules'

const tr = texts(strings)
const amount = (value: string) => /^\d{1,7}$/.test(value)

const tool: Tool = {
  id: 'file.rules',
  mount(root, context) {
    let rules = readRules(context.saved.rules), edited: {rule: Rule, index: number} | undefined
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const title = (rule: Rule, index: number) => rule.name.trim() || tr('unnamed', {n: number(index + 1)})
    const summary = () => { status.textContent = moves.summary(); main.disabled = !moves.count() || work.busy() }
    const moves = moveList(context, tr, {work, report, note: tr('rule'), changed: () => summary(), fail: problem.show})
    const clear = () => { moves.element.hidden = bottom.hidden = true; report.clear(); void moves.plan([]) }
    const keep = (next: Rule[]) => { rules = next; context.save({rules: rules.map(rule => ({...rule}))}); clear(); draw() }
    const check = async () => {
      problem.hide()
      report.clear()
      start.disabled = true
      const active = rules.filter(rule => rule.on && !ruleProblem(rule))
      const skipped: SkippedPlaces = {total: 0, items: []}
      try {
        const lists: FileItem[][] = []
        for (const rule of active) {
          const answer = await work.run(signal => context.call<Listed<FileItem>>('list', {paths: [rule.folder], contents: rule.nested ? 'all' : 'files'}, data => work.show(progressText(data), fraction(data)), signal))
          lists.push(answer.items)
          skipped.total += answer.skipped.total
          skipped.items.push(...answer.skipped.items)
        }
        await moves.plan(matched(active, lists, Date.now()).map(({rule, item}) => ({path: item.path, size: item.size, modified: item.modified, folder: active[rule].target, action: active[rule].action, note: title(active[rule], rules.indexOf(active[rule]))})))
        moves.element.hidden = bottom.hidden = false
        report.show(skipped)
      } catch (error) {
        problem.show(error)
      }
      start.disabled = !active.length
      summary()
    }
    const run = async () => {
      main.disabled = true
      problem.hide()
      try {
        const done = await moves.apply()
        if (done) {
          await check()
          done.report()
          status.textContent = done.text
        }
      } catch (error) {
        problem.show(error)
        summary()
      }
      await undo.refresh()
    }
    const undo = undoLine(context, task => work.run(task), async answer => {
      await check()
      report.show(undefined, answer.failed, tr)
      status.textContent = t('files.undo.done', {n: number(answer.done)})
    }, problem.show)
    const main = button(tr('run'), () => void run(), {kind: 'primary', disabled: true})
    const start = button(tr('check'), () => void check(), {kind: 'primary'})
    const bottom = foot(main, status)
    const place = h('div', {class: 'rules-place'})
    const row = (rule: Rule, index: number) => {
      const wrong = ruleProblem(rule), name = title(rule, index)
      const text = `${rule.folder} · ${rule.masks || '*'} · ${tr('action.' + rule.action)}${rule.action === 'recycle' ? '' : ': ' + rule.target}`
      return h('li', {class: 'rules-row'}, tick(tr('enabled', {name}), rule.on, on => keep(rules.map((item, at) => at === index ? {...item, on} : item))), h('span', {class: 'rules-text'}, h('span', {}, name), h('span', {class: `small ${wrong ? 'danger' : 'muted'}`, title: text}, wrong ? tr('problem.' + wrong) : text)),
        index > 0 && h('span', {class: 'rules-up'}, iconButton('ui.chevron_down', tr('up'), () => { const next = [...rules]; next.splice(index - 1, 0, ...next.splice(index, 1)); keep(next) })),
        iconButton('ui.edit', tr('edit'), () => { edited = {rule: {...rule}, index}; clear(); draw() }), iconButton('ui.trash', tr('remove'), () => keep(rules.filter((_, at) => at !== index))))
    }
    const form = ({rule, index}: {rule: Rule, index: number}) => {
      const wrong = h('span', {class: 'notice danger', role: 'alert', hidden: true})
      const folder = (key: 'folder' | 'target') => {
        const text = h('span', {class: 'file-place'}, rule[key] ? nameOf(rule[key]) : '')
        text.title = rule[key]
        return field(tr(key), h('span', {class: 'file-target'}, text, button(tr('choose'), () => void context.chooseFiles({folder: true}).then(list => {
          if (list.length) { rule[key] = list[0]; text.textContent = nameOf(list[0]); text.title = list[0] }
        }).catch(problem.show), {small: true})))
      }
      const to = folder('target')
      to.hidden = rule.action === 'recycle'
      const count = (key: 'older' | 'larger') => field(tr(key), textInput(tr(key), String(rule[key]), value => { rule[key] = Number(value) }, {width: 90, limit: 7, valid: amount, message: tr('number')}))
      return h('div', {class: 'rules-form'},
        options(field(tr('name'), textInput(tr('name'), rule.name, value => { rule.name = value }, {width: 220, limit: 80})), folder('folder'), checkbox(tr('nested'), rule.nested, value => { rule.nested = value })),
        options(field(`${tr('masks')}: ${tr('masks.help')}`, textInput(tr('masks'), rule.masks, value => { rule.masks = value }, {width: 220, limit: 300})), count('older'), count('larger')),
        options(field(tr('action'), select(tr('action'), (['move', 'copy', 'recycle'] as Action[]).map(id => [id, tr('action.' + id)]), rule.action, value => { rule.action = value as Action; to.hidden = value === 'recycle' }, 150)), to),
        foot(button(tr('save'), () => {
          const found = ruleProblem(rule)
          wrong.hidden = !found
          if (found) { wrong.replaceChildren(icon('ui.error', 14), tr('problem.' + found)); return }
          edited = undefined
          keep(index < rules.length ? rules.map((item, at) => at === index ? rule : item) : [...rules, rule])
        }, {kind: 'primary'}), button(tr('cancel'), () => { edited = undefined; draw() }), wrong))
    }
    const draw = () => {
      start.disabled = !rules.some(rule => rule.on && !ruleProblem(rule))
      place.replaceChildren(...(edited ? [form(edited)] : [rules.length ? h('ol', {class: 'rules-list', 'aria-label': tr('rules')}, ...rules.map(row)) : h('p', {class: 'muted rules-empty'}, tr('empty')),
        foot(...(rules.length ? [start] : []), button(tr('add'), () => { edited = {rule: {...plainRule(), folder: context.files[0] ?? ''}, index: rules.length}; clear(); draw() }, {icon: 'ui.plus', kind: rules.length ? undefined : 'primary'}),
          ...(rules.length > 1 ? [h('span', {class: 'small muted'}, tr('first'))] : []))]))
    }
    root.append(filePage(h('style', {}, `
      .rules-list { list-style: none; margin: 0 0 10px; padding: 0; max-height: 220px; overflow-y: auto; }
      .rules-row { display: flex; align-items: center; gap: 8px; min-height: 44px; border-bottom: 1px solid var(--border); }
      .rules-text { flex: 1; min-width: 0; display: flex; flex-direction: column; }
      .rules-text > span { overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
      .rules-up .icon { transform: rotate(180deg); }
      .rules-empty { margin: 0 0 12px; }
      .rules-form { display: flex; flex-direction: column; gap: 10px; }
    `), place, problem.element, work.element, moves.element, report.element, bottom, undo.element))
    clear()
    draw()
    return () => work.cancel()
  }
}

export default tool
