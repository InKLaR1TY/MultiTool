import strings from '../i18n/dev.jwt.json'
import {JwtError, keyKind, moments, readToken, verifyToken, type KeyForm, type Token} from '../dev-jwt'
import {fields, line} from '../dev-view'
import {button, copyButton, field, h, icon, page, segmented, style, texts, type Tool} from '../kit'
import {moment, relative} from '../time-words'

const tr = texts(strings)
const css = `
.jwt { overflow-y: auto; }
.jwt section { flex: none; display: flex; flex-direction: column; gap: 6px; }
.jwt .field.area { flex: none; height: 92px; min-height: 60px; resize: vertical; }
.jwt pre { margin: 0; padding: 8px 10px; max-height: 320px; overflow: auto; user-select: text; white-space: pre-wrap; overflow-wrap: anywhere; font: var(--type-13)/1.5 "Cascadia Mono", Consolas, monospace; background: var(--field); border: var(--line) solid var(--border); border-radius: var(--control-radius); }
.jwt .jwt-parts { display: grid; grid-template-columns: minmax(0, 1fr) minmax(0, 2fr); gap: 16px; }
.jwt-times { display: grid; grid-template-columns: max-content 1fr; gap: 4px 16px; }
.jwt-result { min-height: 32px; display: flex; align-items: center; }
@media (max-width: 640px) { .jwt .jwt-parts { grid-template-columns: minmax(0, 1fr); } }
`

const tool: Tool = {
  id: 'dev.jwt',
  mount(root, context) {
    style(css)
    let token: Token | undefined, form: KeyForm = 'text', order = 0
    const area = (label: string, placeholder: string, input: () => void) => h('textarea', {class: 'field area', 'aria-label': label, placeholder, spellcheck: 'false', autocomplete: 'off', oninput: input})
    const source = area(tr('token'), tr('placeholder'), () => read())
    const key = area(tr('secret'), '', () => { ++order; result.replaceChildren() })
    const problem = h('div', {class: 'notice danger', role: 'alert', hidden: true})
    const header = h('pre', {tabindex: 0, 'aria-label': tr('header')}), payload = h('pre', {tabindex: 0, 'aria-label': tr('payload')})
    const times = h('div', {class: 'jwt-times small'})
    const result = h('div', {class: 'jwt-result', role: 'status'})
    const notice = (kind: string, id: string, text: string) => h('div', {class: `notice ${kind}`}, icon(id, 14), text)
    const explain = (error: unknown) => error instanceof JwtError ? tr('error.' + error.code, {found: error.found}) : tr.error(error)
    const verify = async () => {
      if (!token) return
      const mine = ++order
      try {
        const good = await verifyToken(token, key.value, form)
        if (mine !== order) return
        const list = moments(token.claims, Date.now())
        const late = list.some(item => item.claim === 'exp' && item.state === 'past'), early = list.some(item => item.claim === 'nbf' && item.state === 'future')
        result.replaceChildren(!good ? notice('danger', 'ui.error', tr('bad')) : late || early ? notice('warning', 'ui.warning', tr(late ? 'good.expired' : 'good.early')) : notice('success', 'ui.check', tr('good', {name: token.algorithm})))
      } catch (error) {
        if (mine === order) result.replaceChildren(notice('danger', 'ui.error', explain(error)))
      }
    }
    const formField = field(tr('form'), segmented<KeyForm>(tr('form'), [['text', tr('form.text')], ['base64', tr('form.base64')]], form, value => { form = value; ++order; result.replaceChildren() }))
    const keyTitle = h('h2'), algorithm = h('span', {class: 'small muted'})
    const check = h('section', {}, line(keyTitle, algorithm), key, fields(formField, button(tr('verify'), () => void verify(), {kind: 'primary'}), result))
    const unsigned = h('div', {class: 'notice danger', hidden: true}, icon('ui.warning', 14), tr('unsigned'))
    const parts = h('div', {class: 'jwt-parts'},
      h('section', {}, h('div', {class: 'area-head'}, h('h2', {}, tr('header')), copyButton(context, () => token?.header ?? '', {small: true, secret: true})), header),
      h('section', {}, h('div', {class: 'area-head'}, h('h2', {}, tr('payload')), copyButton(context, () => token?.payload ?? '', {small: true, secret: true})), payload))
    const body = h('section', {}, h('div', {class: 'notice warning'}, icon('ui.warning', 14), tr('note')), parts, times)
    const read = () => {
      token = undefined
      ++order
      result.replaceChildren()
      problem.hidden = true
      if (source.value.trim()) {
        try {
          token = readToken(source.value)
        } catch (error) {
          problem.replaceChildren(icon('ui.error', 14), explain(error))
          problem.hidden = false
        }
      }
      body.hidden = check.hidden = !token
      unsigned.hidden = true
      if (!token) return
      header.textContent = token.header
      payload.textContent = token.payload
      const kind = keyKind(token.algorithm), now = Date.now(), list = moments(token.claims, now)
      check.hidden = !kind
      if (!kind) {
        unsigned.hidden = false
        unsigned.lastChild!.textContent = !token.algorithm || token.algorithm.toLowerCase() === 'none' ? tr('unsigned') : tr('error.algorithm', {found: token.algorithm})
      }
      formField.hidden = kind !== 'secret'
      keyTitle.textContent = tr('check')
      algorithm.textContent = tr('algorithm', {name: token.algorithm})
      key.placeholder = tr(kind === 'secret' ? 'secret.hint' : 'public.hint')
      key.setAttribute('aria-label', tr(kind === 'secret' ? 'secret' : 'public'))
      times.replaceChildren(...list.flatMap(item => [h('span', {class: item.claim === 'exp' && item.state === 'past' || item.claim !== 'exp' && item.state === 'future' ? 'danger' : 'muted'}, tr(`claim.${item.claim}.${item.state}`)),
        h('span', {}, `${moment(item.time)}, ${relative(item.time, now)}`)]), ...list.some(item => item.claim === 'exp') ? [] : [h('span', {class: 'muted'}, tr('no_end'))])
    }
    const view = page(h('section', {}, h('div', {class: 'area-head'}, h('h2', {}, tr('token')), h('span', {class: 'small muted'}, tr('private'))), source, problem), unsigned, body, check)
    view.classList.add('jwt')
    source.value = context.text
    root.append(view)
    read()
    source.focus()
    return () => { source.value = key.value = '' }
  }
}

export default tool
