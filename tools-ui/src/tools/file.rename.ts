import strings from '../i18n/file.rename.json'
import {t} from '../../../studio-ui/src/i18n'
import {nameOf} from '../filenames'
import {checkbox, details, filePage, foot, fraction, options as row, problemCell, progressText, source, state, top, undoLine, type Failure, type Listed} from '../files'
import {button, copyButton, errorLine, field, h, number, progressLine, select, table, textInput, texts, type Tool} from '../kit'
import {matcher, type Helper} from '../matcher'
import {ordered, pattern, plainOptions, renamed, type Renamed, type DateSource, type FileItem, type LetterCase, type Order, type RenameOptions} from '../rename'

const tr = texts(strings)
interface Row {index: number, path: string, before: string, after: string, problem: string}
const whole = (value: string) => /^-?\d{1,9}$/.test(value)
const natural = (value: string) => /^\d{1,3}$/.test(value)
const contents = ['no', 'files', 'all'] as const

const tool: Tool = {
  id: 'file.rename',
  mount(root, context) {
    const saved = context.saved
    let inside = contents.find(item => item === saved.contents) ?? 'files'
    let order = (['given', 'name', 'modified', 'created', 'taken', 'size'] as Order[]).find(item => item === saved.order) ?? 'name'
    let rules: RenameOptions = {...plainOptions(), date: (['modified', 'created', 'taken'] as DateSource[]).find(item => item === saved.date) ?? 'modified'}
    let items: FileItem[] = [], rows: Row[] = [], known = false, version = 0
    let timer: ReturnType<typeof setTimeout> | undefined
    const expressions = matcher(() => new Worker(new URL('../rename.worker.ts', import.meta.url), {type: 'module'}) as Helper)
    const remember = () => context.save({contents: inside, order, date: rules.date})
    const problem = errorLine(tr), work = progressLine(), report = details(), status = state()
    const list = table<Row>({
      label: tr('list'), empty: t('files.nothing'),
      columns: [
        {id: 'before', title: tr('before'), text: item => item.before},
        {id: 'after', title: tr('after'), text: item => item.problem ? `${item.after}\n${tr('problem.' + item.problem)}` : item.after,
          cell: item => item.problem ? problemCell(`${item.after} · ${tr('problem.' + item.problem)}`, tr('problem.' + item.problem)) : item.after === item.before ? h('span', {class: 'muted'}, item.after) : item.after,
          compare: (a, b) => a.after.localeCompare(b.after)}
      ],
      onOpen: item => void context.showFile(item.path).catch(problem.show)
    })
    const main = button(tr('run'), () => void apply(), {kind: 'primary', disabled: true})
    const changed = () => rows.filter(item => !item.problem && item.after !== item.before)
    const summary = () => {
      const count = changed().length, bad = rows.filter(item => item.problem).length
      status.textContent = !rows.length ? '' : [count ? tr.plural('will', count) : tr('none'), bad ? tr.plural('bad', bad) : ''].filter(Boolean).join(', ')
      main.disabled = !count || !known || work.busy()
    }
    const check = async (mine: number) => {
      try {
        const answer = await context.call<{problems: {index: number, problem: string}[]}>('check', {items: rows.map(item => ({path: item.path, name: item.after}))})
        if (mine !== version) return
        for (const found of answer.problems) if (!rows[found.index].problem) rows[found.index].problem = found.problem
        known = true
        list.update([...rows])
        summary()
      } catch (error) {
        if (mine === version) problem.show(error)
      }
    }
    const preview = () => {
      const mine = ++version
      known = false
      clearTimeout(timer)
      problem.hide()
      expressions.cancel()
      const refuse = (text: string) => {
        rows = []
        list.update(rows)
        problem.element.querySelector('span')!.textContent = text
        problem.element.hidden = false
        summary()
      }
      try {
        pattern(rules)
      } catch (error) {
        refuse(tr('bad_regex', {text: String((error as Error).message).replace(/^.*?:\s*/, '')}))
        return
      }
      const sorted = ordered(items, order)
      const draw = (names: Renamed[]) => {
        rows = names.map(({name, problem: found}, index) => ({index, path: sorted[index].path, before: nameOf(sorted[index].path), after: name, problem: found ?? ''}))
        list.update(rows)
        summary()
        if (rows.length) timer = setTimeout(() => void check(mine), 150)
      }
      if (!rules.regex || !rules.find || !sorted.length) {
        draw(renamed(sorted, rules))
        return
      }
      main.disabled = true
      void expressions.run(sorted, rules).then(result => {
        if (!result || mine !== version) return
        if ('names' in result) draw(result.names)
        else refuse(tr(result.error === 'slow' ? 'slow_regex' : 'failed_regex'))
      })
    }
    const read = async (paths: string[]) => {
      report.clear()
      if (!paths.length) { items = []; preview(); show(); return }
      show()
      try {
        const answer = await work.run(signal => context.call<Listed<FileItem>>('list', {paths, contents: inside, taken: true}, data => work.show(progressText(data), fraction(data)), signal))
        items = answer.items
        report.show(answer.skipped)
      } catch (error) {
        items = []
        problem.show(error)
      }
      preview()
    }
    const files = source(context, {both: true, change: paths => void read(paths)})
    const apply = async () => {
      const wanted = changed()
      main.disabled = true
      problem.hide()
      try {
        const answer = await work.run(signal => context.call<{done: number, failed: Failure[], cancelled: boolean, paths: string[]}>('apply',
          {items: wanted.map(item => ({path: item.path, name: item.after}))}, data => work.show(progressText(data), fraction(data)), signal))
        const moved = new Map(wanted.map((item, index) => [item.path.toUpperCase(), answer.paths[index]]))
        const paths = files.paths().map(path => moved.get(path.toUpperCase()) ?? path)
        files.replace(paths)
        reset()
        await read(paths)
        report.show(undefined, answer.failed, tr)
        status.textContent = [tr('done', {n: number(answer.done)}), answer.cancelled && t('files.stopped')].filter(Boolean).join('. ')
      } catch (error) {
        problem.show(error)
        summary()
      }
      await undo.refresh()
    }
    const undo = undoLine(context, task => work.run(task), async answer => {
      await read(files.paths())
      report.show(undefined, answer.failed, tr)
      status.textContent = t('files.undo.done', {n: number(answer.done)})
    }, problem.show)

    const form = h('div', {class: 'file-form'})
    let opened = false
    const update = (change: Partial<RenameOptions>) => { rules = {...rules, ...change}; preview() }
    const drawForm = () => {
      const template = textInput(tr('template'), rules.template, value => update({template: value}), {width: 240, limit: 300})
      const insert = (token: string) => {
        const from = template instanceof HTMLInputElement ? template : template.querySelector('input')!
        from.setRangeText(token, from.selectionStart ?? from.value.length, from.selectionEnd ?? from.value.length, 'end')
        from.focus()
        update({template: from.value})
      }
      const whole3 = (key: 'cutStart' | 'cutEnd', label: string) => field(tr(label), textInput(tr(label), String(rules[key]), value => update({[key]: Number(value)}), {width: 72, limit: 3, valid: natural}))
      const extension = textInput(tr('new_extension'), rules.newExtension, value => update({newExtension: value}), {width: 90, limit: 32})
      extension.hidden = rules.extension !== 'replace'
      const find = h('input', {type: 'text', class: 'field', value: rules.find, 'aria-label': tr('find'), spellcheck: 'false', oninput: () => update({find: find.value})})
      const replace = h('input', {type: 'text', class: 'field', value: rules.replace, 'aria-label': tr('replace'), spellcheck: 'false', oninput: () => update({replace: replace.value})})
      const more = h('details', {class: 'file-more', open: opened, ontoggle: () => { opened = more.open }}, h('summary', {class: 'small'}, tr('more')), row(
        field(tr('letters'), select(tr('letters'), (['keep', 'lower', 'upper', 'title', 'sentence'] as LetterCase[]).map(id => [id, tr('letters.' + id)]), rules.letters, value => update({letters: value as LetterCase}), 140)),
        field(tr('extension'), h('span', {class: 'buttons'}, select(tr('extension'), (['keep', 'lower', 'upper', 'replace', 'remove'] as const).map(id => [id, tr('extension.' + id)]), rules.extension,
          value => { extension.hidden = value !== 'replace'; update({extension: value as RenameOptions['extension']}) }, 140), extension)),
        whole3('cutStart', 'cut_start'), whole3('cutEnd', 'cut_end'),
        field(tr('date_source'), select(tr('date_source'), (['modified', 'created', 'taken'] as DateSource[]).map(id => [id, tr('date.' + id)]), rules.date, value => { update({date: value as DateSource}); remember() }, 130)),
        field(tr('order'), select(tr('order'), (['given', 'name', 'modified', 'created', 'taken', 'size'] as Order[]).map(id => [id, tr('order.' + id)]), order, value => { order = value as Order; remember(); preview() }, 150)),
        field(tr('start'), textInput(tr('start'), String(rules.start), value => update({start: Number(value)}), {width: 90, limit: 10, valid: whole})),
        field(tr('step'), textInput(tr('step'), String(rules.step), value => update({step: Number(value)}), {width: 60, limit: 10, valid: whole})),
        field(tr('digits'), textInput(tr('digits'), String(rules.digits), value => update({digits: Number(value)}), {width: 60, limit: 2, valid: value => /^\d{1,2}$/.test(value) && Number(value) >= 1 && Number(value) <= 20})),
        checkbox(tr('with_extension'), rules.withExtension, value => update({withExtension: value})),
        checkbox(tr('latin'), rules.latin, value => update({latin: value})), checkbox(tr('spaces'), rules.spaces, value => update({spaces: value})),
        checkbox(tr('per_folder'), rules.perFolder, value => update({perFolder: value}))
      ))
      form.replaceChildren(
        row(field(tr('find'), find), field(tr('replace'), replace), checkbox(tr('regex'), rules.regex, value => update({regex: value})),
          checkbox(tr('match_case'), rules.matchCase, value => update({matchCase: value}))),
        row(field(tr('template'), template), h('span', {class: 'buttons rename-tokens', role: 'group', 'aria-label': tr('template.help')},
          ...([['{name}', 'name'], ['{n}', 'n'], ['{date}', 'date'], ['{date:HH-mm-ss}', 'time'], ['{folder}', 'folder'], ['{ext}', 'ext']] as const).map(([token, id]) => button('+ ' + tr('token.' + id), () => insert(token), {small: true})))),
        more
      )
    }
    const reset = () => {
      rules = {...plainOptions(), date: rules.date}
      drawForm()
    }
    const inner = select(t('files.contents'), contents.map(id => [id, t('files.contents.' + id)]), inside, value => {
      inside = value as typeof inside
      remember()
      void read(files.paths())
    }, 210)
    const copy = copyButton(context, () => rows.map(item => `${item.before}\t${item.after}`).join('\r\n'))
    const bottom = foot(main, button(tr('reset'), () => { reset(); preview() }), copy, status)
    const show = () => { for (const part of [form, list.element, bottom, inner]) part.hidden = !files.paths().length }
    drawForm()
    root.append(filePage(h('style', {}, `
      .file-form { display: flex; flex-direction: column; gap: 10px; }
      .file-more > .file-options { margin-top: 8px; }
      .file-more summary { cursor: pointer; width: max-content; }
      .rename-tokens { flex-wrap: wrap; min-height: var(--v-32); }
    `), top(files.element, inner), form, problem.element, work.element, list.element, report.element, bottom, undo.element))
    void read(files.paths())
    return () => {
      expressions.stop()
      work.cancel()
    }
  }
}

export default tool
