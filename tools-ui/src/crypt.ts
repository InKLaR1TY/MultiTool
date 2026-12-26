import {t} from '../../studio-ui/src/i18n'
import {checkbox, details, filePage, foot, fraction, options, passwordInput, progressText, source, state, target, type Failure} from './files'
import {button, errorLine, field, h, icon, number, progressLine, type Texts, type ToolContext} from './kit'

export function cryptPage(root: HTMLElement, context: ToolContext, tr: Texts, encrypt: boolean) {
  let recycle = false, made: string[] = []
  const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
  const password = passwordInput(tr('password'), () => ready(), encrypt), again = passwordInput(tr('again'), () => ready(), encrypt)
  const mismatch = h('span', {class: 'notice danger', role: 'alert', hidden: true}, icon('ui.error', 14), encrypt && tr('mismatch'))
  const forget = () => { password.value = again.value = ''; ready() }
  const ready = () => {
    const same = !encrypt || password.value === again.value
    mismatch.hidden = same || !again.value
    main.disabled = work.busy() || !files.paths().length || !password.value || !same
  }
  const run = async () => {
    problem.hide()
    report.clear()
    status.textContent = ''
    show.hidden = true
    const secret = password.value
    try {
      const task = work.run(signal => {
        main.disabled = true
        return context.call<{made: string[], failed: Failure[], recycled: number, cancelled: boolean}>('run', {paths: files.paths(), password: secret, folder: place.folder(), recycle: encrypt && recycle},
          data => work.show(progressText(data, true), fraction(data)), signal)
      })
      const answer = await task
      made = answer.made
      report.show(undefined, answer.failed, tr)
      status.textContent = [answer.cancelled ? t('tools.error.cancelled') : '', tr('done', {n: number(made.length)}), encrypt && answer.recycled ? tr('recycled', {n: number(answer.recycled)}) : ''].filter(Boolean).join(' ')
      show.hidden = !made.length
      if (made.length && !answer.failed.length) forget()
    } catch (error) {
      problem.show(error)
    }
    ready()
  }
  const main = button(tr('run'), () => void run(), {kind: 'primary', icon: undefined, disabled: true})
  const show = button(t('files.open_place'), () => void context.showFile(made[0]).catch(problem.show))
  show.hidden = true
  const files = source(context, {types: encrypt ? undefined : [{title: tr('type'), patterns: ['*.mtenc']}], change: () => { visible(); ready() }})
  const place = target(context, problem.show)
  const form = h('div', {class: 'tool-page files crypt-form'},
    options(field(tr('password'), password), encrypt && field(tr('again'), again), checkbox(tr('reveal'), false, value => { password.type = again.type = value ? 'text' : 'password' }), mismatch),
    place.element, encrypt && checkbox(tr('recycle'), recycle, value => { recycle = value }), h('p', {class: 'small muted crypt-note'}, tr('note')))
  for (const input of [password, again]) input.addEventListener('keydown', event => { if (event.key === 'Enter' && !main.disabled) void run() })
  const bottom = foot(main, show, status)
  const visible = () => { for (const part of [form, bottom]) part.hidden = !files.paths().length }
  root.append(filePage(h('style', {}, '.crypt-form.tool-page { height: auto; } .crypt-note { max-width: 640px; }'), files.element, form, problem.element, work.element, report.element, bottom))
  visible()
  if (files.paths().length) password.focus()
  return () => { password.value = again.value = ''; work.cancel() }
}
