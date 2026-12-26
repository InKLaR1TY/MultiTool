import strings from '../i18n/dev.encode.json'
import {base64, charsets, decode, decodeBytes, detectKind, encode, hexText, kinds, knownFile, type Charset, type EncodingKind} from '../dev-encode'
import {place, PlaceError} from '../dev-json'
import {fields, fileSource, lazy, line, redraw} from '../dev-view'
import {button, errorLine, field, h, number, page, segmented, select, size, texts, textPair, toggle, type Tool} from '../kit'

const tr = texts(strings)
const fileLimit = 10 * 1024 * 1024

function browserEntity(name: string) {
  const area = document.createElement('textarea')
  area.innerHTML = `&${name.replace(/[^a-z0-9]/gi, '')};`
  return area.value.startsWith('&' + name) ? undefined : area.value
}

const tool: Tool = {
  id: 'dev.encode',
  mount(root, context) {
    const saved = context.saved
    const options = {
      direction: saved.direction === 'decode' ? 'decode' : 'encode', to: kinds.find(kind => kind === saved.to) ?? 'base64', from: (kinds.find(kind => kind === saved.from) ?? 'auto') as EncodingKind | 'auto',
      charset: charsets.find(charset => charset === saved.charset) ?? 'utf-8', all: saved.all === true, plus: saved.plus === true, upper: saved.upper === true, data: saved.data === true
    }
    if (context.text && detectKind(context.text)) options.direction = 'decode', options.from = 'auto'
    let file: {name: string, type: string, bytes: Uint8Array} | undefined
    const problem = errorLine(tr)
    const pair = textPair(context, {value: context.text, placeholder: tr('placeholder'), onInput: () => { file = undefined; update() }})
    const status = h('div', {class: 'small muted', role: 'status'})
    const controls = fields()
    const open = fileSource(pair.element, async source => {
      file = {name: source.name, type: source.type || 'application/octet-stream', bytes: new Uint8Array(await source.arrayBuffer())}
      problem.hide()
      options.direction = 'encode'
      if (options.to !== 'base64url' && options.to !== 'hex') options.to = 'base64'
      pair.input.value = ''
      draw()
      update.now()
    }, problem.show, fileLimit)
    const flag = (key: 'all' | 'plus' | 'upper' | 'data', title = tr(key)) => field(title, toggle(title, options[key], value => { options[key] = value; change() }))
    const draw = () => {
      const encoding = options.direction === 'encode', kind = encoding ? options.to : options.from
      const list: [string, string][] = kinds.map(id => [id, tr('kind.' + id)])
      redraw(controls,
        field(tr('direction'), segmented(tr('direction'), [['encode', tr('encode')], ['decode', tr('decode')]], options.direction, value => { options.direction = value; if (value === 'decode') file = undefined; draw(); change() })),
        field(tr('kind'), select(tr('kind'), encoding ? list : [['auto', tr('kind.auto')], ...list], kind, value => {
          if (encoding) options.to = value as EncodingKind
          else options.from = value as EncodingKind | 'auto'
          draw()
          change()
        }, 150)),
        !file && kind !== 'html' && kind !== 'unicode' && field(tr('charset'), select(tr('charset'), charsets.map(id => [id, tr('charset.' + id)]), options.charset, value => { options.charset = value as Charset; change() }, 140)),
        encoding && kind === 'html' && flag('all', tr('all.html')), encoding && kind === 'unicode' && flag('all'), kind === 'url' && flag('plus'), encoding && kind === 'hex' && flag('upper'),
        !!file && kind === 'base64' && flag('data'), open, button(tr('swap'), swap)
      )
    }
    const swap = () => {
      const kind = options.direction === 'encode' ? options.to : options.from === 'auto' ? detectKind(pair.input.value) ?? 'base64' : options.from
      const text = pair.output.value
      options.to = options.from = kind
      options.direction = options.direction === 'encode' ? 'decode' : 'encode'
      file = undefined
      pair.input.value = text
      draw()
      change()
    }
    const convert = () => {
      const text = pair.input.value
      pair.show('')
      status.textContent = ''
      try {
        if (file) {
          const {bytes, name, type} = file
          const body = options.to === 'hex' ? hexText(bytes, ' ') : base64(bytes)
          pair.show(options.to === 'hex' ? options.upper ? body.toUpperCase() : body : options.to === 'base64url' ? body.replaceAll('+', '-').replaceAll('/', '_').replace(/=+$/, '')
            : options.data ? `data:${type};base64,${body}` : body)
          status.textContent = tr('file', {name, size: size(bytes.length)})
          return
        }
        if (!text) return
        if (options.direction === 'encode') {
          pair.show(encode(text, options.to, options))
          status.textContent = tr('characters', {from: number(text.length), to: number(pair.output.value.length)})
          return
        }
        const kind = options.from === 'auto' ? detectKind(text) : options.from
        if (!kind) return pair.fail(tr('unknown'))
        if (options.from === 'auto') status.textContent = tr('detected', {kind: tr('kind.' + kind)})
        if (kind === 'html' || kind === 'unicode') return pair.show(decode(text, kind, options, browserEntity))
        const bytes = decodeBytes(text, kind, options)
        const known = knownFile(bytes)
        try {
          if (known) throw new PlaceError('charset', 0)
          pair.show(decode(text, kind, options))
        } catch {
          pair.show(hexText(bytes.subarray(0, 65536), ' ') + (bytes.length > 65536 ? ' …' : ''))
          status.textContent = tr('binary', {size: size(bytes.length), type: known ? ', ' + known : ''})
        }
      } catch (error) {
        if (!(error instanceof PlaceError)) return pair.fail(tr.error(error))
        const {line: row, column} = place(text, error.offset)
        pair.fail(`${tr('error.' + error.code, {found: error.found})} (${row}:${column})`)
      }
    }
    const update = lazy(convert, () => pair.input.value.length)
    const change = () => { context.save({...options}); update.now() }
    draw()
    root.append(page(controls, problem.element, pair.element, line(status)))
    update.now()
    pair.input.focus()
    return update.stop
  }
}

export default tool
