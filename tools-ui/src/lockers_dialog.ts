import {checkbox, fileCount} from './files'
import {confirmDialog, h, number} from './kit'
import {changeText, consentText, isConsole, names, planSummary, tr, windowsText, type Plan, type Program} from './lockers'

const lines = (list: string[], total = list.length, shown = 8) => h('ul', {class: 'locker-lines', tabindex: 0}, ...list.slice(0, shown).map(line => h('li', {}, line)),
  total > shown && h('li', {class: 'muted'}, tr('free.more', {n: number(total - shown)})))
const programLine = (item: Program) => [`${item.name} (${item.exe}, ${item.id})`, windowsText(item), isConsole(item) && tr('console')].filter(Boolean).join(' · ')
export const programLines = (list: Program[]) => lines(list.map(programLine), list.length, list.length)

export async function confirmPlan(plan: Plan, message = ''): Promise<{end: {id: number, started: string}[], many: boolean} | undefined> {
  const windowed = plan.programs.filter(item => item.closable), hidden = plan.programs.filter(item => !item.closable)
  const large = checkbox(tr('free.many', {files: fileCount(plan.files)}), false, () => {})
  const ticks = hidden.map(item => checkbox(consentText(item), false, () => {}))
  const input = (label: HTMLElement) => label.querySelector('input')!
  const yes = await confirmDialog({
    title: tr('free.ask'), text: message || undefined, danger: true, confirm: tr(plan.programs.length ? 'free.confirm' : 'free.confirm.plain'),
    gates: [...plan.many ? [input(large)] : [], ...ticks.map(input)],
    details: h('div', {class: 'locker-plan'},
      plan.changes.length > 0 && h('p', {}, tr('free.changes')), plan.changes.length > 0 && lines(plan.changes.map(changeText), plan.changes.length, 200),
      h('p', {}, planSummary(plan)), lines(plan.roots),
      !plan.programs.length && h('p', {}, tr('free.no_programs')),
      windowed.length > 0 && h('p', {}, tr('free.programs')), windowed.length > 0 && programLines(windowed), windowed.length > 0 && h('p', {class: 'small muted'}, tr('free.programs.stay')),
      hidden.length > 0 && h('p', {}, tr('free.windowless')), hidden.length > 0 && h('div', {class: 'locker-ticks'}, ...ticks),
      plan.watching.length > 0 && h('p', {class: 'small muted'}, tr('free.watching', {names: names(plan.watching.map(item => item.name))})),
      plan.partial && h('p', {class: 'small muted'}, tr('partial')),
      plan.many && large)
  })
  return yes ? {end: hidden.map(({id, started}) => ({id, started})), many: plan.many} : undefined
}
