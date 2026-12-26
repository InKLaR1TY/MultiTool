import {nameOf} from '../filenames'
import {details, fileCount, filePage, foot, fraction, progressText, source, state, time, type SkippedPlaces} from '../files'
import {button, confirmDialog, errorLine, h, progressLine, size, table, type Data, type Tool} from '../kit'
import {blockerText, contentKey, describeProgram, keyOf, mostPrograms, names, outcomeText, protectionText, stateOf, tr, type Blocker, type Finished, type Freed, type Plan, type Program, type Reason} from '../lockers'
import {confirmPlan, programLines} from '../lockers_dialog'

interface Found {items: Program[], reasons: Reason[], places: number, cut: boolean, partial: boolean, skipped: SkippedPlaces}
const quickPlaces = 20
const tones = {closable: 'success', forced: 'warning', protected: 'muted'}
const css = `
.locker-box:empty, .locker-info:empty { display: none; }
.locker-info { min-height: 0; overflow-wrap: anywhere; user-select: text; }
.locker-info p, .locker-plan p, .locker-box p { margin: 0 0 4px; }
.locker-lines { margin: 0 0 10px; padding: 0; list-style: none; max-height: 132px; overflow-y: auto; }
.locker-lines li { overflow-wrap: anywhere; padding: 2px 0; }
.locker-ticks { max-height: 160px; overflow-y: auto; margin: 0 0 10px; }
.locker-plan .file-check { align-items: flex-start; padding: 4px 0; }
.locker-plan .file-tick { margin-top: 2px; }
.locker-box .locker-lines { margin: 0; font-size: var(--type-12); user-select: text; }
.locker-name small { color: var(--textMuted); }
.dialog .button.danger-fill:disabled { color: var(--textMuted); background: var(--surfaceHover); }
@media (max-width: 640px) {
  .tool-page.files > .grid { --columns: minmax(0, 3fr) 104px minmax(0, 2fr) !important; }
  .tool-page.files > .grid :is(.grid-cell, .grid-title):nth-child(n + 4) { display: none; }
}
`

const tool: Tool = {
  id: 'file.lockers',
  mount(root, context) {
    let chosen: Program[] = [], rows: Program[] = [], known = '', told = '', version = 0, light = false, acting = false, looking = false
    const memoryOf = (item: Program) => h('span', {'data-memory': keyOf(item)}, size(item.memory))
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const info = h('div', {class: 'locker-info small'}), box = h('div', {class: 'locker-box', role: 'status'}), note = h('p', {class: 'small muted', hidden: true})
    const list = table<Program>({
      label: tr('list'), select: 'many', empty: tr('none'),
      columns: [
        {id: 'program', title: tr('program'), width: 'minmax(0, 3fr)', text: item => [item.name, item.window, item.program].filter(Boolean).join('\n'),
          cell: item => h('span', {class: 'locker-name'}, item.name, item.window && h('small', {}, ` · ${item.window}`))},
        {id: 'status', title: tr('status'), width: '104px', text: item => protectionText(item) || tr('status.' + stateOf(item)), cell: item => h('span', {class: tones[stateOf(item)]}, tr('status.' + stateOf(item)))},
        {id: 'files', title: tr('held'), width: 'minmax(0, 2fr)', text: item => item.files.join('\n'), cell: item => item.held === 1 ? nameOf(item.files[0]) : item.held ? fileCount(item.held) : ''},
        {id: 'memory', title: tr('memory'), width: '70px', align: 'right', text: item => size(item.memory), cell: memoryOf, compare: (a, b) => a.memory - b.memory},
        {id: 'id', title: tr('id'), width: '54px', align: 'right', text: item => String(item.id), compare: (a, b) => a.id - b.id}],
      onSelect: next => { chosen = next; choose() }
    })
    const choose = () => {
      const free = chosen.filter(item => !item.protection), idle = !acting
      close.disabled = !idle || !free.some(item => item.closable)
      end.disabled = !idle || !free.length
      show.disabled = !(chosen.length === 1 && chosen[0].program)
      again.disabled = release.disabled = explorer.disabled = !idle
      explorer.hidden = !rows.some(item => item.protection === 'explorer')
      manager.hidden = !rows.some(item => item.protection === 'elevated')
      if (chosen.length !== 1) { info.replaceChildren(...chosen.length ? [h('p', {class: 'muted'}, tr.plural('detail.selected', chosen.length))] : []); return }
      const {facts, notes} = describeProgram(chosen[0], time)
      info.replaceChildren(h('p', {class: 'muted'}, `${facts} · `, memoryOf(chosen[0])), ...notes.map(line => h('p', {}, line)))
    }
    const lines = (title: string, items: string[], tone = '') => h('div', {class: tone}, h('p', {}, title), h('ul', {class: 'locker-lines', tabindex: 0}, ...items.map(line => h('li', {}, line))))
    const showBlockers = (blockers: Blocker[], closed: string[]) => box.replaceChildren(lines(closed.length ? tr('free.blocked.closed', {names: names(closed)}) : tr('free.blocked'), blockers.map(blockerText), 'danger'))
    const draw = (answer: Found, first: boolean) => {
      const next = contentKey(answer.items), news = JSON.stringify([answer.reasons, answer.skipped, answer.cut, answer.partial, answer.items.length > 0])
      light = answer.places <= quickPlaces
      if (first || news !== told) tell(answer)
      told = news
      if (next === known && !first) {
        rows.forEach((row, index) => { row.memory = answer.items[index].memory })
        const amounts = new Map(rows.map(row => [keyOf(row), size(row.memory)]))
        for (const cell of root.querySelectorAll<HTMLElement>('[data-memory]')) {
          const amount = amounts.get(cell.dataset.memory!)
          if (amount === undefined || cell.textContent === amount) continue
          cell.textContent = amount
          if (cell.parentElement?.title) cell.parentElement.title = amount
        }
        return
      }
      known = next
      const before = new Set(chosen.map(keyOf))
      rows = answer.items
      list.update(rows)
      list.choose(first && rows.length === 1 ? rows : rows.filter(item => before.has(keyOf(item))))
      const count = rows.length ? tr.plural('found', rows.length) : tr('none')
      if (status.textContent !== count) status.textContent = count
    }
    const tell = (answer: Found) => {
      note.textContent = [!answer.items.length && tr('none.note'), answer.cut && tr('cut'), answer.partial && tr('partial')].filter(Boolean).join(' ')
      note.hidden = !note.textContent
      const reasons = answer.reasons.map(item => `${nameOf(item.path) || item.path}: ${item.keys.map(key => tr('reason.' + key)).join('; ')}`)
      const open = !!report.element.querySelector('details')?.open
      report.show(answer.skipped)
      const skipped = report.element.querySelector('details')
      if (skipped) skipped.open = open
      if (reasons.length) report.element.prepend(lines(tr('reasons'), reasons, 'small'))
    }
    const hasFiles = () => {
      const any = files.paths().length > 0
      for (const part of [list.element, bottom]) part.hidden = !any
      return any
    }
    const find = async (keep = false) => {
      const mine = ++version
      if (!keep) box.replaceChildren()
      problem.hide()
      if (!hasFiles()) {
        work.cancel()
        report.clear()
        chosen = []
        rows = []
        list.update(rows)
        choose()
        note.hidden = true
        return
      }
      try {
        const answer = await work.run(signal => context.call<Found>('find', {paths: files.paths()}, data => work.show(progressText(data), fraction(data)), signal))
        if (mine === version) draw(answer, true)
      } catch (error) {
        if (mine === version) problem.show(error)
      }
    }
    const refresh = async () => {
      if (looking || !light || acting || work.busy() || document.hidden || !files.paths().length || document.querySelector('dialog')) return
      const mine = version, started = performance.now()
      looking = true
      try {
        const answer = await context.call<Found>('find', {paths: files.paths()})
        if (mine !== version || acting || work.busy() || document.querySelector('dialog')) return
        draw(answer, false)
        if (performance.now() - started > 1000) light = false
      } catch {
        light = false
      } finally {
        looking = false
      }
    }
    const act = async (job: () => Promise<void>) => {
      if (acting) return
      acting = true
      ++version
      work.cancel()
      problem.hide()
      box.replaceChildren()
      choose()
      try {
        await job()
      } catch (error) {
        problem.show(error)
      }
      acting = false
      choose()
    }
    const finish = (kind: 'close' | 'end') => act(async () => {
      const wanted = chosen.filter(item => !item.protection && (kind === 'end' || item.closable)).slice(0, mostPrograms)
      if (!await confirmDialog({title: wanted.length === 1 ? tr(kind + '.one', {name: wanted[0].name}) : tr(kind + '.many', {n: wanted.length}), text: tr(kind + '.text'), details: h('div', {class: 'locker-plan'}, programLines(wanted)), confirm: tr(kind), danger: kind === 'end'})) return
      const answer = await work.run(signal => context.call<Finished>(kind, {items: wanted.map(({id, started}) => ({id, started}))}, undefined, signal))
      const nameById = new Map(wanted.map(item => [item.id, item.name]))
      const of = (items: Finished['items']) => names(items.map(item => nameById.get(item.id)!))
      const closed = answer.items.filter(item => item.closed), failed = answer.items.filter(item => item.key), still = answer.items.filter(item => !item.closed && !item.key)
      await find()
      box.replaceChildren(...[answer.cancelled && h('p', {}, tr('stopped')), closed.length > 0 && h('p', {}, tr('closed', {names: of(closed)})), still.length > 0 && h('p', {class: 'danger'}, tr('still', {names: of(still)})),
        ...failed.map(item => h('p', {class: 'danger'}, `${nameById.get(item.id)}: ${tr(item.key)}`))].filter((item): item is HTMLParagraphElement => !!item))
    })
    const showStage = (data: Data) => data.stage === 'closing' ? work.show(tr('free.closing', {n: Number(data.left), names: names(data.names as string[])})) : data.stage === 'recycling' && work.show(tr('free.recycling'))
    const free = () => act(async () => {
      let plan: Plan | undefined = await work.run(signal => context.call<Plan>('plan', {paths: files.paths()}, data => work.show(progressText(data), fraction(data)), signal), tr('free.planning'))
      let message = '', closed: string[] = []
      while (plan) {
        if (plan.blockers.length) { if (closed.length) await find(); showBlockers(plan.blockers, closed); return }
        const answer = await confirmPlan(plan, message)
        if (!answer) {
          if (closed.length) {
            await find()
            box.replaceChildren(h('p', {}, `${tr('free.cancelled')} ${tr('free.closed', {names: names(closed)})}`))
          }
          return
        }
        const id = plan.id
        const result: Freed = await work.run(signal => context.call<Freed>('free', {plan: id, ...answer}, showStage, signal), tr('free.planning'))
        const {text, bad} = outcomeText(result)
        plan = result.plan
        closed = [...closed, ...result.closed]
        if (plan) { message = text; continue }
        const gone = new Set(result.removed)
        files.replace(files.paths().filter(path => !gone.has(path)))
        await find()
        const waiting = new Set(result.waiting.map(keyOf))
        if (waiting.size) list.choose(rows.filter(item => waiting.has(keyOf(item))))
        box.replaceChildren(h('p', {class: bad ? 'danger' : 'success'}, text))
        if (result.failed.length) box.append(lines('', result.failed.map(blockerText), 'danger'))
      }
    })
    const restart = () => act(async () => {
      if (!await confirmDialog({title: tr('explorer.ask'), text: tr('explorer.text'), confirm: tr('explorer'), danger: true})) return
      const {restarted} = await work.run(() => context.call<{restarted: boolean}>('explorer'), tr('explorer.work'))
      await find()
      box.replaceChildren(h('p', {class: restarted ? 'success' : 'danger'}, tr(restarted ? 'explorer.done' : 'explorer.same')))
    })
    const files = source(context, {both: true, change: () => void find()})
    const close = button(tr('close'), () => void finish('close'), {disabled: true}), end = button(tr('end'), () => void finish('end'), {disabled: true, kind: 'danger'})
    const show = button(tr('show'), () => void context.showFile(chosen[0].program).catch(problem.show), {disabled: true}), again = button(tr('again'), () => void find(), {icon: 'ui.reset'})
    const explorer = button(tr('explorer'), () => void restart()), manager = button(tr('task_manager'), () => void context.call('task_manager').catch(problem.show), {icon: 'ui.external'})
    const release = button(tr('free'), () => void free(), {kind: 'danger', icon: 'ui.trash'})
    const bottom = foot(close, end, release, again, show, explorer, manager, status)
    choose()
    root.append(filePage(h('style', {}, css), files.element, problem.element, work.element, list.element, info, note, box, report.element, bottom))
    void find()
    const timer = setInterval(() => void refresh(), 3000)
    return () => {
      clearInterval(timer)
      work.cancel()
    }
  }
}

export default tool
