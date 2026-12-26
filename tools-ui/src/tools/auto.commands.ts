import {acceptsField, itemPage, nameField, plain, shared, type EditorHost, type Item} from '../automation'
import {isScript, linesOf, placeholders, shownCommand, throughShell, typesOf} from '../commandline'
import {areaInput} from '../forms'
import strings from '../i18n/auto.commands.json'
import {button, copyButton, field, h, progressLine, select, style, texts, textInput, toggle, type Tool, type ToolContext} from '../kit'

const tr = texts(strings)
interface Command extends Item {accepts: string, fileTypes: string[], program: string, arguments: string[], folder: string, window: boolean, together: boolean, result: string, seconds: number}
const css = `
.command-path { display: flex; gap: 8px; max-width: 640px; }
.command-path .field { flex: 1; min-width: 0; }
.command-args { max-width: 640px; }
.command-places { display: flex; flex-wrap: wrap; gap: 6px; }
.command-places .button { font-family: "Cascadia Mono", Consolas, monospace; }
.command-line { max-width: 640px; padding: 8px 10px; user-select: text; overflow-wrap: anywhere; font: var(--type-12)/1.5 "Cascadia Mono", Consolas, monospace; background: var(--background); border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.command-switch { display: flex; align-items: center; gap: 10px; }
`

const tool: Tool = {
  id: 'auto.commands',
  mount(root, context) {
    style(css)
    return itemPage<Command>(root, context, {
      tr, blank: () => ({title: '', accepts: 'files', fileTypes: [], program: '', arguments: ['{file}'], folder: '', window: true, together: false, result: 'none', seconds: 60}),
      columns: [{id: 'program', title: tr('program'), width: 'minmax(0, 2fr)', text: command => [command.program, ...command.arguments ?? []].join(' '), mono: true}],
      editor: (command, host) => editor(context, command, host)
    })
  }
}

function editor(context: ToolContext, source: Command, host: EditorHost) {
  const command: Command = {...source, fileTypes: source.fileTypes ?? [], arguments: source.arguments ?? [], folder: source.folder ?? '', window: source.window ?? true, together: source.together ?? false, result: source.result ?? 'none', seconds: source.seconds ?? 60}
  const set = <K extends keyof Command>(key: K, value: Command[K]) => {
    command[key] = value
    host.changed()
    draw()
  }
  const name = nameField(command.title, value => { command.title = value; host.changed() })
  const path = textInput(tr('program'), command.program, value => set('program', value), {mono: true, limit: 1000, placeholder: 'C:\\Tools\\tool.exe'}) as HTMLInputElement
  const choose = button(tr('choose'), async () => {
    try {
      const [file] = await context.chooseFiles({types: [{title: tr('program.type'), patterns: ['*.exe', '*.com', '*.bat', '*.cmd', '*.ps1', '*.py', '*.js', '*.mjs', '*.jar', '*.sh', '*.vbs']}, {title: tr('all'), patterns: ['*.*']}]})
      if (!file) return
      const found = await context.call<{program: string, arguments: string[], title: string}>('suggest', {path: file})
      command.program = path.value = found.program
      if (isScript(file)) {
        command.arguments = [...found.arguments, ...command.accepts === 'files' ? ['{file}'] : []]
        args.value = command.arguments.join('\n')
      }
      if (!command.title) command.title = name.value = found.title
      host.changed()
      draw()
    } catch (error) {
      host.fail(error)
    }
  }, {icon: 'ui.folder'})
  const args = areaInput(tr('arguments'), command.arguments.join('\n'), {rows: 4, mono: true, limit: 60000})
  args.spellcheck = false
  args.addEventListener('input', () => set('arguments', linesOf(args.value)))
  const places = h('div', {class: 'command-places'})
  const types = textInput(tr('types'), command.fileTypes.join(', '), value => set('fileTypes', typesOf(value)), {width: 360, placeholder: tr('types.hint'), limit: 1000}) as HTMLInputElement
  const folder = textInput(tr('folder'), command.folder, value => set('folder', value), {mono: true, limit: 1000, placeholder: tr('folder.hint')}) as HTMLInputElement
  const pickFolder = button(tr('choose'), () => {
    context.chooseFiles({folder: true}).then(([chosen]) => { if (chosen) { folder.value = chosen; set('folder', chosen) } }, host.fail)
  }, {icon: 'ui.folder'})
  const seconds = h('input', {type: 'text', inputmode: 'numeric', class: 'field', value: command.seconds, 'aria-label': tr('seconds'), maxlength: 5})
  seconds.style.width = '96px'
  seconds.addEventListener('input', () => {
    const value = Number(seconds.value), good = Number.isInteger(value) && value >= 1 && value <= 86400
    seconds.setAttribute('aria-invalid', String(!good))
    set('seconds', good ? value : 0)
  })
  const line = h('div', {class: 'command-line', role: 'note'}), note = h('p', {class: 'small muted'})
  const windowed = toggle(tr('window'), command.window, value => {
    if (value) command.result = 'none'
    set('window', value)
  })
  const together = toggle(tr('together'), command.together, value => set('together', value))
  const accepts = acceptsField(['files', 'text', 'none'], command.accepts, value => {
    if (value === command.accepts) return
    if (command.result === 'replace') command.result = 'none'
    const allowed = placeholders[value]
    command.arguments = command.arguments.filter(argument => (argument.match(/\{\w+\}/g) ?? []).every(place => allowed.includes(place) || !Object.values(placeholders).flat().includes(place)))
    args.value = command.arguments.join('\n')
    set('accepts', value)
  })
  const result = h('div', {}), typesField = field(tr('types'), types), secondsField = field(tr('seconds'), seconds), resultField = field(tr('result'), result)
  const togetherField = h('div', {class: 'command-switch'}, together, tr('together'))

  const progress = progressLine(), sample = areaInput(tr('try.text'), '', {rows: 3, limit: 100000, placeholder: tr('try.hint')})
  const output = h('textarea', {class: 'field area', readonly: true, 'aria-label': tr('try.result'), rows: 4, hidden: true}), outcome = h('span', {class: 'small muted', role: 'status'})
  const copy = copyButton(context, () => output.value, {small: true})
  copy.hidden = true
  const go = button(tr('try'), async () => {
    outcome.textContent = ''
    try {
      const files = command.accepts === 'files' ? await context.chooseFiles({many: command.together}) : []
      if (command.accepts === 'files' && !files.length) return
      const done = await progress.run(signal => context.call<{text: string, window: boolean}>('try', {item: plain({...value(), title: command.title || '-'}), files, text: sample.value}, undefined, signal))
      output.value = done.text
      output.hidden = copy.hidden = !done.text
      outcome.textContent = tr(done.window ? 'try.window' : done.text ? 'try.done' : 'try.silent')
    } catch (error) {
      host.fail(error)
    }
  })
  const value = (): Command => structuredClone(command)
  const draw = () => {
    const text = command.accepts === 'text', files = command.accepts === 'files'
    const allowed = placeholders[command.accepts].filter(place => place !== '{text}' || !throughShell(command.program))
    places.replaceChildren(...allowed.map(place => {
      const insert = button(place, () => {
        const own = place === '{files}'
        const {selectionStart: from, selectionEnd: to} = args
        const before = args.value.slice(0, from), after = args.value.slice(to)
        const put = own ? `${before && !before.endsWith('\n') ? '\n' : ''}${place}${after && !after.startsWith('\n') ? '\n' : ''}` : place
        args.setRangeText(put, from, to, 'end')
        args.focus()
        set('arguments', linesOf(args.value))
      }, {small: true})
      insert.title = tr('place.' + place.slice(1, -1))
      return insert
    }))
    typesField.hidden = togetherField.hidden = !files
    windowed.setAttribute('aria-checked', String(command.window))
    secondsField.hidden = resultField.hidden = command.window
    const results = ['none', 'copy', 'notice', ...text ? ['replace'] : []]
    result.replaceChildren(select(tr('result'), results.map(id => [id, tr('result.' + id)]), command.result, next => set('result', next), 260))
    const now = new Date(), two = (part: number) => String(part).padStart(2, '0')
    const file = 'C:\\Files\\photo.png'
    line.textContent = command.program ? shownCommand(command.program, command.arguments, {
      file, files: file, folder: 'C:\\Files', name: 'photo.png', stem: 'photo', ext: 'png', text: tr('sample'), date: `${now.getFullYear()}-${two(now.getMonth() + 1)}-${two(now.getDate())}`, time: [now.getHours(), now.getMinutes(), now.getSeconds()].map(two).join('-')
    }) : tr('line.empty')
    note.textContent = tr(text ? throughShell(command.program) ? 'note.shell' : 'note.text' : 'note.run')
    sample.hidden = !text
    go.disabled = !command.program
  }
  draw()
  return {
    element: h('div', {class: 'auto-form'}, field(shared('title'), name), field(shared('accepts'), accepts), typesField,
      field(tr('program'), h('div', {class: 'command-path'}, path, choose)), h('div', {class: 'tool-field command-args'}, h('span', {class: 'small muted'}, tr('arguments')), args, places),
      h('div', {class: 'tool-field'}, h('span', {class: 'small muted'}, tr('line')), line, note),
      field(tr('folder'), h('div', {class: 'command-path'}, folder, pickFolder)), togetherField, h('div', {class: 'command-switch'}, windowed, tr('window')), resultField, secondsField,
      h('section', {class: 'auto-try'}, h('h3', {}, tr('try.title')), sample, h('div', {class: 'tool-line'}, go, copy, outcome), output, progress.element)),
    value, focus: () => name.focus(), stop: () => progress.cancel()
  }
}

export default tool
