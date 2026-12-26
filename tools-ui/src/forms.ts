import {button, errorLine, h, t, uid, type Child, type Texts} from './kit'

export interface FormOptions {
  title: string
  body: Child[]
  confirm: string
  texts?: Texts
  focus?: HTMLElement
  submit(): boolean | Promise<boolean>
}

export function formDialog(options: FormOptions): Promise<boolean> {
  return new Promise(resolve => {
    const title = uid(), before = document.activeElement as HTMLElement | null
    const problem = errorLine(options.texts)
    const finish = (answer: boolean) => { dialog.close(); dialog.remove(); before?.focus(); resolve(answer) }
    const confirm = button(options.confirm, () => void send(), {kind: 'primary'})
    const send = async () => {
      if (confirm.disabled) return
      problem.hide()
      confirm.disabled = true
      try {
        if (await options.submit()) finish(true)
      } catch (error) {
        problem.show(error)
      } finally {
        confirm.disabled = false
      }
    }
    const body = h('div', {class: 'form-body'}, ...options.body)
    body.style.cssText = 'display: flex; flex-direction: column; gap: 12px; margin: 16px 0'
    const dialog = h('dialog', {class: 'dialog', 'aria-labelledby': title}, h('h2', {id: title}, options.title), body, problem.element,
      h('div', {class: 'dialog-buttons'}, confirm, button(t('tools.cancel'), () => finish(false))))
    dialog.addEventListener('cancel', event => { event.preventDefault(); finish(false) })
    dialog.addEventListener('keydown', event => {
      if (event.key !== 'Enter' || event.isComposing) return
      const target = event.target as Element
      if (target.matches('button, select') || target.matches('textarea') && !event.ctrlKey) return
      event.preventDefault()
      void send()
    })
    document.body.append(dialog)
    dialog.showModal()
    options.focus?.focus()
  })
}

export function areaInput(label: string, value: string, options: {rows?: number, placeholder?: string, mono?: boolean, limit?: number} = {}) {
  const input = h('textarea', {class: 'field area', 'aria-label': label, rows: options.rows ?? 4, placeholder: options.placeholder, maxlength: options.limit})
  input.style.flex = 'none'
  input.style.minHeight = '0'
  if (!options.mono) input.style.fontFamily = 'inherit'
  input.value = value
  return input
}
