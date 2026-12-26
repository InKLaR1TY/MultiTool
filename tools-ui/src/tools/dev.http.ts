import {base64Bytes, hexText} from '../dev-encode'
import {bodyText, findHeader, headerText, HttpError, methods, prepare, readAnswerHeaders, readCurl, readHeaders, remember, writeCurl, type HttpRequest, type Visit} from '../dev-http'
import {readDocument, writeJson, writeLines} from '../dev-json'
import {fields, line, redraw} from '../dev-view'
import strings from '../i18n/dev.http.json'
import {button, CallError, confirmDialog, copyButton, errorLine, field, h, icon, number, page, progressLine, segmented, select, size, style, texts, toggle, type Data, type Tool} from '../kit'

const tr = texts(strings)
const shownLimit = 2 * 1024 * 1024
interface Hop extends Data {status: number, url: string, ms: number, cut: boolean}
interface Answer extends Data {status: number, reason: string, version: string, url: string, headers: string, body: string, size: number, truncated: boolean, waited: number, total: number, hops: Hop[], stopped: string}
type Tab = 'body' | 'headers' | 'hops'
const css = `
.http-address { flex: 1 1 280px; }
.http-address input { width: 100%; }
.http-timeout input { width: 84px; }
.http-side { min-width: 0; min-height: 0; display: flex; flex-direction: column; gap: 8px; }
.http-side textarea.small-area { flex: 0 1 96px; min-height: 60px; }
.http-status { font-size: var(--type-16); font-weight: 600; }
.http-status[data-kind="2"] { color: var(--success); }
.http-status[data-kind="4"], .http-status[data-kind="5"] { color: var(--danger); }
.dialog .field.area.curl-command { height: 180px; margin-top: 12px; }
.http-side .stack:empty, .http-warned:empty { display: none; }
.http-side .button[aria-pressed=true] { background: var(--surfaceSelected); border-color: var(--accentText); }
@media (max-width: 640px) { .tool-page > .http-areas { flex: none; grid-template-rows: 300px 380px; } }
`
const said = (error: unknown) => error instanceof HttpError ? new CallError('error.' + error.code, error.found) : error

const tool: Tool = {
  id: 'dev.http',
  mount(root, context) {
    style(css)
    const {saved} = context
    const options = {timeout: Number.isInteger(saved.timeout) ? Math.max(1, Math.min(600, Number(saved.timeout))) : 30, follow: saved.follow !== false, keep: saved.keep === true}
    let history: Visit[] = options.keep && Array.isArray(saved.history)
      ? (saved.history as unknown[]).filter((item): item is Visit => item instanceof Object && 'method' in item && 'url' in item && typeof item.method === 'string' && typeof item.url === 'string').slice(0, 30) : []
    let method = 'GET', answer: Answer | undefined, bytes = new Uint8Array(), text: string | undefined, tab: Tab = 'body', pretty = true, full = ''
    const problem = errorLine(tr), progress = progressLine()
    const address = h('input', {type: 'text', class: 'field mono', inputmode: 'url', 'aria-label': tr('address'), placeholder: tr('placeholder'), spellcheck: 'false', autocomplete: 'off'})
    const area = (label: string, placeholder = '') => h('textarea', {class: 'field area mono', 'aria-label': label, placeholder, spellcheck: 'false', autocomplete: 'off'})
    const headers = area(tr('headers'), tr('headers.placeholder')), body = area(tr('body')), output = area(tr('answer'))
    headers.classList.add('small-area')
    output.readOnly = true
    const top = fields(), extra = fields(), views = line(), notes = h('div', {class: 'stack'}), past = fields()
    const status = h('span', {class: 'http-status', role: 'status'}), summary = h('span', {class: 'small muted'}, tr('idle'))
    const timeout = h('input', {type: 'number', class: 'field', min: 1, max: 600, 'aria-label': tr('timeout'), value: String(options.timeout), onchange: () => {
      options.timeout = Math.max(1, Math.min(600, Math.round(timeout.valueAsNumber) || 30))
      timeout.value = String(options.timeout)
      keep()
    }})
    const keep = () => context.save({...options, ...options.keep && {history: history.map(({method, url}) => ({method, url}))}})
    const note = (kind: string, value: string) => h('div', {class: `notice ${kind}`}, icon(kind === 'warning' ? 'ui.warning' : 'ui.info', 14), h('span', {}, value))
    const collect = (): HttpRequest => ({method, url: address.value, headers: readHeaders(headers.value), body: body.value, follow: options.follow, timeout: options.timeout})

    const show = () => {
      notes.replaceChildren()
      if (!answer) { full = output.value = ''; return }
      const type = findHeader(readAnswerHeaders(answer.headers), 'content-type') ?? ''
      if (answer.stopped) notes.append(note('warning', tr(answer.stopped)))
      if (answer.truncated) notes.append(note('warning', tr('truncated')))
      if (tab === 'headers') full = answer.headers.trim()
      else if (tab === 'hops') full = [...answer.hops.map(hop => tr('hop', {status: hop.status, url: hop.url, ms: number(hop.ms)}) + (hop.cut ? `\n    ${tr('hop.cut')}` : '')), `${answer.status}  ${answer.url}`].join('\n')
      else if (text === undefined) full = `${tr('binary', {type: type || tr('binary.type')})}\n\n${(hexText(bytes.subarray(0, 4096), ' ').match(/.{1,48}/g) ?? []).join('\n')}`
      else {
        full = text
        if (!text) notes.append(note('muted', tr('empty')))
        if (pretty && json()) try {
          const {node, lines} = readDocument(text)
          full = lines ? writeLines(node) : writeJson(node, '  ')
        } catch {
          full = text
        }
      }
      output.value = full.slice(0, shownLimit)
      output.scrollTop = 0
      if (full.length > shownLimit) notes.append(note('muted', tr('cut', {size: size(shownLimit)})))
    }
    const json = () => !!text && !answer?.truncated && (/json/i.test(findHeader(readAnswerHeaders(answer!.headers), 'content-type') ?? '') || /^\s*[[{]/.test(text))
    const drawViews = () => {
      const tabs: [Tab, string][] = [['body', tr('show.body')], ['headers', tr('show.headers')]]
      if (answer?.hops.length) tabs.push(['hops', tr('show.hops', {n: answer.hops.length})])
      if (!tabs.some(([id]) => id === tab)) tab = 'body'
      redraw(views, segmented(tr('show'), tabs, tab, value => { tab = value; drawViews(); show() }),
        tab === 'body' && json() && button(tr('format'), () => { pretty = !pretty; drawViews(); show() }, {small: true}), copyButton(context, () => full, {small: true, secret: true}))
      views.querySelectorAll<HTMLElement>('.button.small').forEach(item => { if (item.textContent === tr('format')) item.setAttribute('aria-pressed', String(pretty)) })
    }
    const drawPast = () => redraw(past,
      field(tr('history.keep'), toggle(tr('history.keep'), options.keep, value => { options.keep = value; history = []; keep(); drawPast() })),
      history.length > 0 && field(tr('history'), select(tr('history'), [['', tr('history.pick')], ...history.map((visit, index): [string, string] => [String(index), `${visit.method} ${visit.url}`])], '', value => {
        const visit = history[Number(value)]
        if (!value || !visit) return
        method = visit.method
        address.value = visit.url
        drawTop()
        drawPast()
        address.focus()
      }, 260)),
      history.length > 0 && button(tr('history.clear'), () => { history = []; keep(); drawPast() }),
      h('span', {class: 'small muted'}, tr('history.note')))

    const send = async () => {
      if (progress.busy()) return
      problem.hide()
      let request: HttpRequest
      try {
        request = prepare(collect())
      } catch (error) {
        problem.show(said(error))
        if (error instanceof HttpError) (error.code.startsWith('address') ? address : headers).focus()
        return
      }
      answer = undefined
      text = undefined
      bytes = new Uint8Array()
      status.textContent = ''
      summary.textContent = ''
      drawViews()
      show()
      sender.disabled = true
      try {
        const input = {method: request.method, url: request.url, body: request.body, headers: request.headers.map(({name, value}) => ({name, value})), timeout: options.timeout, follow: options.follow}
        answer = await progress.run(signal => context.call<Answer>('send', input, data => progress.show(tr('received', {size: size(Number(data.received))})), signal))
        bytes = base64Bytes(answer.body)
        answer.body = ''
        text = bodyText(bytes, findHeader(readAnswerHeaders(answer.headers), 'content-type') ?? '')
        status.textContent = `${answer.status} ${answer.reason}`.trim()
        status.dataset.kind = String(answer.status)[0]
        summary.textContent = tr('summary', {version: answer.version, size: size(answer.size), waited: number(answer.waited), total: number(answer.total)})
        if (options.keep) { history = remember(history, request.method, request.url); keep(); drawPast() }
        drawViews()
        show()
      } catch (error) {
        summary.textContent = tr('idle')
        problem.show(said(error))
      } finally {
        sender.disabled = false
      }
    }
    const sender = button(tr('send'), () => void send(), {kind: 'primary'})

    const take = (command: string) => {
      problem.hide()
      try {
        const {request, ignored} = readCurl(command)
        method = request.method
        address.value = request.url
        headers.value = headerText(request.headers)
        body.value = request.body
        options.follow = !!request.follow
        if (request.timeout) { options.timeout = request.timeout; timeout.value = String(request.timeout) }
        drawTop()
        drawExtra()
        keep()
        warned.replaceChildren(...ignored.length ? [note('warning', tr('ignored', {list: ignored.join(', ')}))] : [])
      } catch (error) {
        problem.show(said(error))
      }
    }
    const warned = h('div', {class: 'stack http-warned'})
    const paste = async () => {
      const command = area(tr('import.command'))
      command.classList.add('curl-command')
      const answered = confirmDialog({title: tr('import.title'), text: tr('import.text'), details: command, confirm: tr('import.confirm')})
      command.focus()
      if (await answered) take(command.value)
    }
    const drawTop = () => {
      const place = field(tr('address'), address)
      place.classList.add('http-address')
      const list = methods.includes(method) ? methods : [...methods, method]
      redraw(top, field(tr('method'), select(tr('method'), list.map(id => [id, id]), method, value => { method = value }, 110)), place, sender)
    }
    const drawExtra = () => {
      const place = field(tr('timeout'), timeout)
      place.classList.add('http-timeout')
      redraw(extra, place, field(tr('follow'), toggle(tr('follow'), options.follow, value => { options.follow = value; keep() })), button(tr('import'), () => void paste()),
        copyCurl)
    }
    const copyCurl = copyButton(context, () => {
      problem.hide()
      try {
        return writeCurl(collect())
      } catch (error) {
        problem.show(said(error))
        throw said(error)
      }
    }, {label: tr('export'), secret: true})

    address.addEventListener('keydown', event => { if (event.key === 'Enter') void send() })
    address.addEventListener('paste', event => {
      const command = event.clipboardData?.getData('text/plain') ?? ''
      if (!/^\s*curl(\.exe)?\s/i.test(command)) return
      event.preventDefault()
      take(command)
    })
    const keys = (event: KeyboardEvent) => {
      if (event.key !== 'Enter' || !event.ctrlKey || document.querySelector('dialog[open]')) return
      event.preventDefault()
      void send()
    }
    document.addEventListener('keydown', keys)
    const side = (label: string, box: HTMLElement) => [h('div', {class: 'area-head'}, h('h2', {}, label)), box]
    const areas = h('div', {class: 'areas http-areas'},
      h('section', {class: 'http-side'}, ...side(tr('headers'), headers), ...side(tr('body'), body)),
      h('section', {class: 'http-side'}, h('div', {class: 'area-head'}, h('h2', {}, tr('answer')), status), summary, views, notes, output))
    drawTop()
    drawExtra()
    drawViews()
    drawPast()
    root.append(page(top, extra, problem.element, warned, progress.element, areas, past, h('div', {class: 'small muted'}, tr('note'))))
    const given = context.text.trim()
    if (/^curl(\.exe)?\s/i.test(given)) take(given)
    else address.value = given.slice(0, 8000).split(/\s/)[0]
    address.focus()
    return () => document.removeEventListener('keydown', keys)
  }
}

export default tool
