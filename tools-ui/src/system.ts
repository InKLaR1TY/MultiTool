import {button, h, icon, uid, type Child} from './kit'

export function poll(work: () => Promise<unknown>, every: number) {
  let timer: ReturnType<typeof setTimeout> | undefined
  let stopped = false, running = false
  const run = async () => {
    clearTimeout(timer)
    if (stopped || running || document.hidden) return
    running = true
    try {
      await work()
    } finally {
      running = false
      if (!stopped) timer = setTimeout(() => void run(), every)
    }
  }
  const shown = () => void run()
  document.addEventListener('visibilitychange', shown)
  void run()
  return {
    now: run,
    stop: () => {
      stopped = true
      clearTimeout(timer)
      document.removeEventListener('visibilitychange', shown)
    }
  }
}

export function latest<T>(work: (value: T) => Promise<unknown>) {
  let next: {value: T} | undefined, running = false
  return async (value: T) => {
    next = {value}
    if (running) return
    running = true
    try {
      while (next) {
        const {value: current}: {value: T} = next
        next = undefined
        await work(current)
      }
    } finally {
      running = false
    }
  }
}

export function formDialog(options: {title: string, body: Child, confirm: string, cancel: string, check: () => string | undefined}): Promise<boolean> {
  return new Promise(resolve => {
    const title = uid(), before = document.activeElement as HTMLElement | null
    const problem = h('p', {class: 'notice danger', role: 'alert', hidden: true})
    const finish = (answer: boolean) => { dialog.close(); dialog.remove(); before?.focus(); resolve(answer) }
    const submit = () => {
      const message = options.check()
      if (!message) return finish(true)
      problem.replaceChildren(icon('ui.error', 14), message)
      problem.hidden = false
    }
    const dialog = h('dialog', {class: 'dialog', 'aria-labelledby': title}, h('h2', {id: title}, options.title), options.body, problem,
      h('div', {class: 'dialog-buttons'}, button(options.confirm, submit, {kind: 'primary'}), button(options.cancel, () => finish(false))))
    dialog.addEventListener('cancel', event => { event.preventDefault(); finish(false) })
    dialog.addEventListener('keydown', event => {
      if (event.key !== 'Enter' || (event.target as Element).tagName !== 'INPUT') return
      event.preventDefault()
      submit()
    })
    document.body.append(dialog)
    dialog.showModal()
    dialog.querySelector('input')?.focus()
  })
}

export const plainInput = (label: string, value: string, options: {mono?: boolean, disabled?: boolean, placeholder?: string} = {}) => {
  const input = h('input', {type: 'text', class: `field${options.mono ? ' mono' : ''}`, value, placeholder: options.placeholder, disabled: options.disabled, 'aria-label': label, spellcheck: 'false', autocomplete: 'off'})
  input.style.width = '100%'
  return input
}

export function searchInput(label: string, change: (value: string) => void) {
  const input = h('input', {type: 'text', class: 'bare', 'aria-label': label, placeholder: label, spellcheck: 'false', autocomplete: 'off'})
  input.addEventListener('input', () => change(input.value.trim()))
  input.addEventListener('keydown', event => { if (event.key === 'Escape' && input.value) { event.stopPropagation(); input.value = ''; change('') } })
  return h('label', {class: 'field search'}, icon('ui.search', 14), input)
}

export const matches = (search: string, ...texts: string[]) => {
  const words = search.toLowerCase().split(/\s+/).filter(Boolean)
  const all = texts.join('\n').toLowerCase()
  return words.every(word => all.includes(word))
}

export function lineList(lines: string[], limit = 200) {
  const list = h('div', {class: 'field area mono'}, ...lines.slice(0, limit).map(line => h('div', {}, line)), lines.length > limit && h('div', {}, `… +${lines.length - limit}`))
  Object.assign(list.style, {maxHeight: '240px', minHeight: '0', overflowY: 'auto', marginTop: '12px', userSelect: 'text'})
  return list
}

export function kept<T extends object>(known: Map<string, T>, items: T[], key: (item: T) => string): T[] {
  const fresh = new Map<string, T>()
  for (const item of items) {
    const id = key(item), old = known.get(id)
    fresh.set(id, old ? Object.assign(old, item) : item)
  }
  known.clear()
  for (const [id, item] of fresh) known.set(id, item)
  return [...fresh.values()]
}
