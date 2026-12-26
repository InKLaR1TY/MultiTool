import {currentLanguage} from '../../../studio-ui/src/i18n'
import strings from '../i18n/dev.password.json'
import {makePassword, makePhrase, passwordBits, phraseBits, setNames, strength, type SetName} from '../dev-password'
import {fields, line, redraw} from '../dev-view'
import {button, copyButton, field, h, number, page, segmented, select, slider, style, table, texts, toggle, type Tool} from '../kit'
import {englishWords, russianWords} from '../words'

const tr = texts(strings)
const separators = ['-', '_', '.', ' ']
const css = `
.password-sets { display: flex; flex-wrap: wrap; gap: 12px; height: var(--v-32); align-items: center; }
.password-sets label { display: inline-flex; align-items: center; gap: 6px; }
.password-sets .toggle { margin: 0; }
.password-value { font-size: var(--type-14); user-select: text; white-space: pre; }
`
const between = (value: unknown, low: number, high: number, usual: number) => typeof value === 'number' && value >= low && value <= high ? Math.round(value) : usual

const tool: Tool = {
  id: 'dev.password',
  mount(root, context) {
    style(css)
    const {saved} = context
    const chosen = Array.isArray(saved.chosen) ? setNames.filter(name => (saved.chosen as unknown[]).includes(name)) : [...setNames]
    const options = {
      mode: saved.mode === 'phrase' ? 'phrase' : 'password', length: between(saved.length, 4, 128, 20), chosen: chosen.length ? chosen : [...setNames], distinct: saved.distinct !== false,
      words: between(saved.words, 3, 12, 6), language: saved.language === 'ru' || saved.language === 'en' ? saved.language : currentLanguage(), separator: separators.includes(String(saved.separator)) ? String(saved.separator) : '-',
      capital: saved.capital === true, digit: saved.digit === true, count: between(saved.count, 1, 50, 5)
    }
    let items: {index: number, value: string}[] = []
    const list = table<{index: number, value: string}>({
      label: tr('list'), select: 'many', empty: tr('need'),
      columns: [
        {id: 'index', title: tr('number'), text: row => String(row.index), width: '48px', align: 'right', compare: (a, b) => a.index - b.index},
        {id: 'value', title: tr('value'), text: row => row.value, mono: true, cell: row => h('span', {class: 'mono password-value'}, row.value)}
      ],
      onOpen: row => void context.copy(row.value, true).catch(() => {})
    })
    const status = h('div', {class: 'small', role: 'status'}), source = h('div', {class: 'small muted'})
    const controls = fields()
    const copy = copyButton(context, () => (list.selected().length ? list.selected() : items).map(row => row.value).join('\r\n'), {label: tr('copy'), secret: true})
    const make = () => {
      const {mode, count, language} = options, words = language === 'ru' ? russianWords : englishWords
      const phrase = mode === 'phrase', ready = phrase || options.chosen.length > 0
      const one = () => phrase ? makePhrase(words, {...options, count: options.words}) : makePassword(options)
      items = ready ? Array.from({length: count}, (_, index) => ({index: index + 1, value: one()})) : []
      list.update(items)
      list.choose(items.slice(0, 1))
      copy.disabled = !ready
      const bits = !ready ? 0 : phrase ? phraseBits(words.length, {count: options.words, digit: options.digit}) : passwordBits(options)
      const level = strength(bits)
      status.textContent = ready ? tr('strength', {bits: number(Math.floor(bits)), name: tr('strength.' + level)}) : ''
      status.className = `small ${level === 'weak' ? 'danger' : level === 'fair' ? 'warning' : 'success'}`
      source.textContent = [phrase && tr('dictionary', {n: tr.plural('list', words.length)}), tr('never')].filter(Boolean).join(' ')
    }
    const change = () => { context.save({...options}); make() }
    const flag = (key: 'distinct' | 'capital' | 'digit') => field(tr(key), toggle(tr(key), options[key], value => { options[key] = value; change() }))
    const draw = () => {
      const phrase = options.mode === 'phrase'
      redraw(controls,
        field(tr('mode'), segmented(tr('mode'), [['password', tr('mode.password')], ['phrase', tr('mode.phrase')]], options.mode, value => { options.mode = value; draw(); change() })),
        phrase ? field(tr('words'), slider(tr('words'), options.words, 3, 12, '', value => { options.words = value; change() }))
          : field(tr('length'), slider(tr('length'), options.length, 4, 128, '', value => { options.length = value; change() })),
        !phrase && field(tr('sets'), h('div', {class: 'password-sets'}, ...setNames.map((name: SetName) => h('label', {}, toggle(tr(name), options.chosen.includes(name), value => {
          options.chosen = setNames.filter(item => item === name ? value : options.chosen.includes(item))
          change()
        }), h('span', {class: 'mono'}, tr(name)))))),
        !phrase && flag('distinct'),
        phrase && field(tr('language'), segmented(tr('language'), [['ru', tr('language.ru')], ['en', tr('language.en')]], options.language, value => { options.language = value; change() })),
        phrase && field(tr('separator'), select(tr('separator'), separators.map(id => [id, tr('separator.' + id)]), options.separator, value => { options.separator = value; change() }, 150)),
        phrase && flag('capital'), phrase && flag('digit'),
        field(tr('count'), slider(tr('count'), options.count, 1, 50, '', value => { options.count = value; change() }))
      )
    }
    draw()
    root.append(page(controls, list.element, h('div', {class: 'stack'}, status, source), line(button(tr('make'), make, {kind: 'primary'}), copy)))
    make()
    return () => { items = []; list.update([]) }
  }
}

export default tool
