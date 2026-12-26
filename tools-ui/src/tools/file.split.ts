import strings from '../i18n/file.split.json'
import {t} from '../../../studio-ui/src/i18n'
import {checkbox, details, filePage, foot, fraction, options, progressText, source, state, target, type Listed} from '../files'
import {button, errorLine, field, h, number, progressLine, select, size, textInput, texts, type Tool} from '../kit'
import type {FileItem} from '../rename'
import {partCount, partSize, presets, type Unit} from '../split'

const tr = texts(strings)

const tool: Tool = {
  id: 'file.split',
  mount(root, context) {
    const saved = context.saved
    let preset = String(saved.preset) in presets || saved.preset === 'custom' ? String(saved.preset) : 'hundred'
    let amount = typeof saved.amount === 'string' && partSize(saved.amount, 'MB') ? saved.amount : '50'
    let unit: Unit = saved.unit === 'KB' || saved.unit === 'GB' ? saved.unit : 'MB'
    let checksum = saved.checksum !== false, file: FileItem | undefined, made: string[] = []
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const part = () => presets[preset] ?? partSize(amount, unit)
    const plan = () => {
      custom.hidden = preset !== 'custom'
      const count = file ? partCount(file.size, part()) : 0
      status.textContent = !file || !count ? '' : `${size(file.size)}. ` + (count < 2 ? tr('plan.one') : count > 9999 ? tr('plan.many') : tr('plan', {n: number(count)}))
      main.disabled = work.busy() || count < 2 || count > 9999
    }
    const changed = () => { context.save({preset, amount, unit, checksum}); show.hidden = true; plan() }
    const read = async () => {
      file = undefined
      problem.hide()
      report.clear()
      show.hidden = true
      visible()
      if (files.paths().length) try {
        const answer = await context.call<Listed<FileItem>>('list', {paths: files.paths()})
        file = answer.items[0]
        report.show(answer.skipped)
        if (file?.directory) { file = undefined; status.textContent = t('files.error.not_file'); return }
      } catch (error) {
        problem.show(error)
      }
      plan()
    }
    const run = async () => {
      problem.hide()
      main.disabled = true
      let text = ''
      try {
        const answer = await work.run(signal => context.call<{parts: number, made: string[]}>('run', {path: file!.path, size: part(), folder: place.folder(), checksum},
          data => work.show(progressText(data, true), fraction(data)), signal))
        made = answer.made
        show.hidden = false
        text = tr('done', {n: number(answer.parts)})
      } catch (error) {
        problem.show(error)
      }
      plan()
      if (text) status.textContent = text
    }
    const custom = h('span', {class: 'file-options'},
      field(tr('amount'), textInput(tr('amount'), amount, value => { amount = value; changed() }, {width: 90, limit: 12, valid: value => partSize(value, 'KB') > 0, message: tr('amount.error')})),
      field(tr('unit'), select(tr('unit'), (['KB', 'MB', 'GB'] as Unit[]).map(id => [id, size(1024 ** ({KB: 1, MB: 2, GB: 3}[id])).replace(/^\S+\s/, '')]), unit, value => { unit = value as Unit; changed() }, 80)))
    const main = button(tr('run'), () => void run(), {kind: 'primary', disabled: true})
    const show = button(t('files.open_place'), () => void context.showFile(made[0]).catch(problem.show))
    show.hidden = true
    const files = source(context, {many: false, change: () => void read()})
    const place = target(context, problem.show)
    const line = options(field(tr('size'), select(tr('size'), [['small', size(presets.small)], ['mail', tr('mail', {size: size(presets.mail)})], ['hundred', size(presets.hundred)], ['cd', tr('cd')], ['fat', tr('fat')], ['dvd', tr('dvd')], ['custom', tr('custom')]],
      preset, value => { preset = value; changed() }, 180)), custom)
    const sum = h('div', {}, checkbox(tr('checksum'), checksum, value => { checksum = value; changed() }), h('p', {class: 'small muted'}, tr('checksum.help')))
    const bottom = foot(main, show, status)
    const visible = () => { for (const item of [line, sum, place.element, bottom]) item.hidden = !files.paths().length }
    root.append(filePage(files.element, line, place.element, sum, problem.element, work.element, report.element, bottom))
    void read()
    return () => work.cancel()
  }
}

export default tool
