import './style.css'
import {groupInstalled} from './catalog'
import {button, iconButton} from './controls'
import {h, icon} from './dom'
import {host, mocked} from './host'
import {interfaceLanguage, s, selectLanguage, t} from './i18n'
import {aboutPage, version} from './pages/about'
import {actionsPage} from './pages/actions'
import {appearancePage} from './pages/appearance'
import {clipboardPage} from './pages/clipboard'
import {converterPage} from './pages/converter'
import {generalPage} from './pages/general'
import {menuPage, openMenu} from './pages/menu'
import {modulesPage} from './pages/modules'
import {privacyPage} from './pages/privacy'
import {screenPage} from './pages/screen'
import {triggersPage} from './pages/triggers'
import {closePopover} from './popover'
import {matches, renderGroup, renderRow, type Group, type Page} from './rows'
import {Store} from './store'
import {applyTheme} from './theme'

const store = new Store(host)
const navigation = document.querySelector<HTMLElement>('#navigation')!
const content = document.querySelector<HTMLElement>('#content')!
const alert = document.querySelector<HTMLElement>('#alert')!
const systemTheme = matchMedia('(prefers-color-scheme: light)')
const status = h('div', {class: 'save-state', role: 'status'})
let current = 'general'
let query = ''
let fade: ReturnType<typeof setTimeout> | undefined

const allPages = (): Page[] => [generalPage(store), appearancePage(store), menuPage(store), triggersPage(store), actionsPage(store), converterPage(store),
  screenPage(store), clipboardPage(store), modulesPage(store), privacyPage(store, open), aboutPage(store)]

const needs: Record<string, string[]> = {converter: ['file.convert'], screen: ['screen.'], clipboard: ['clip.']}
const pages = () => allPages().filter(({id}) => !needs[id] || groupInstalled(store.info.absent, ...needs[id]))

function drawStatus() {
  const state = store.status
  clearTimeout(fade)
  status.className = 'save-state ' + state.kind
  alert.hidden = state.kind !== 'error'
  if (state.kind === 'idle' || state.kind === 'error') status.replaceChildren()
  if (state.kind === 'saving') status.replaceChildren(s('saving'))
  if (state.kind === 'saved') {
    status.replaceChildren(icon('ui.check', 14), s('saved'))
    fade = setTimeout(() => status.classList.add('faded'), 2000)
  }
  if (state.kind === 'error') {
    alert.replaceChildren(icon('ui.error'), h('span', {}, t(state.key) + (state.detail ? ` (${state.detail})` : '')))
    if (state.retry) alert.append(button(s('retry'), () => void store.flush(), {small: true}))
    alert.append(iconButton('ui.close', s('close'), () => store.dismiss()))
  }
}

const found = (group: Group) => group.rows?.filter(row => matches(row, query)) ?? []
const titled = (group: Group) => !!group.title?.toLocaleLowerCase().includes(query)
const blockFound = (group: Group) => titled(group) || !!group.words?.toLocaleLowerCase().includes(query)
const pageFound = (page: Page) => page.groups().some(group => found(group).length > 0 || blockFound(group))

function drawNavigation(list: Page[]) {
  const search = navigation.querySelector<HTMLInputElement>('input')
  const items = h('div', {class: 'nav-items'}, ...list.map(page => h('button', {
    type: 'button', class: `nav-item${query && !pageFound(page) ? ' missing' : ''}`, 'aria-current': page.id === current && !query ? 'page' : undefined,
    onclick: () => open(page.id)
  }, icon('settings.' + page.id), h('span', {}, page.title))))
  if (search) {
    search.placeholder = s('search')
    search.setAttribute('aria-label', s('search'))
    navigation.querySelector('.nav-items')!.replaceWith(items)
    navigation.querySelector('.nav-version')!.textContent = s('version', {version})
    return
  }
  const input = h('input', {type: 'text', class: 'bare', placeholder: s('search'), 'aria-label': s('search'), spellcheck: 'false', autocomplete: 'off'})
  input.addEventListener('input', () => {
    query = input.value.trim().toLocaleLowerCase()
    draw()
  })
  input.addEventListener('keydown', event => {
    if (event.key !== 'Escape' || !query) return
    input.value = query = ''
    draw()
  })
  navigation.replaceChildren(h('label', {class: 'field search'}, icon('ui.search'), input), items, h('div', {class: 'nav-version'}, s('version', {version})))
}

function header(page: Page) {
  return h('header', {class: 'page-head'}, page.header?.() ?? h('div', {}, h('h1', {}, page.title), h('p', {class: 'small muted'}, page.description)), status)
}

function results(list: Page[]): HTMLElement[] {
  const blocks = list.filter(pageFound).map(page => h('section', {class: 'group result'},
    h('div', {class: 'result-head'}, h('h2', {}, page.title), button(s('open_section'), () => open(page.id), {kind: 'ghost', small: true, icon: 'ui.chevron_right'})),
    ...page.groups().flatMap(group => titled(group) || blockFound(group) && !found(group).length
      ? [renderGroup(group, query)] : found(group).map(row => renderRow(row, query)))))
  return [h('header', {class: 'page-head'}, h('div', {}, h('h1', {}, s('results'))), status),
    ...blocks.length ? blocks : [h('div', {class: 'empty'}, s('nothing'))]]
}

function draw() {
  closePopover()
  store.unwatch()
  store.onEngine = () => {}
  store.watch(path => { if (path[0] === 'theme') applyTheme(store.settings, store.info.systemLight) })
  const language = interfaceLanguage(store.get('language'), store.info.systemLanguage)
  selectLanguage(language)
  document.documentElement.lang = language
  document.title = s('window')
  applyTheme(store.settings, store.info.systemLight)
  const list = pages()
  const page = list.find(({id}) => id === current) ?? list[0]
  current = page.id
  drawNavigation(list)
  const column = h('div', {class: 'column'})
  if (query) column.append(...results(list))
  else {
    column.append(header(page))
    column.append(...store.info.warnings.map(key => h('p', {class: 'notice warning'}, icon('ui.warning', 14), t(key))))
    if (page.body) column.append(page.body())
    else column.append(...page.groups().map(group => renderGroup(group)))
  }
  const top = content.scrollTop
  content.replaceChildren(column)
  content.scrollTop = top
  drawStatus()
}

const reachable = () => [...document.querySelectorAll<HTMLElement>('#navigation :is(button, input), #content :is(button, input, select, [tabindex])')]

function redraw() {
  const active = document.activeElement as HTMLElement
  const position = reachable().indexOf(active)
  const caret = active instanceof HTMLInputElement && active.type === 'text' ? active.selectionStart : null
  draw()
  if (position < 0 || active.isConnected) return
  const next = reachable()[position]
  next?.focus({preventScroll: true})
  if (caret !== null && next instanceof HTMLInputElement) next.setSelectionRange(caret, caret)
}

function open(id: string, label = '') {
  current = id
  query = ''
  const search = navigation.querySelector<HTMLInputElement>('input')
  if (search) search.value = ''
  content.scrollTop = 0
  draw()
  if (label) {
    const row = [...content.querySelectorAll('.row-block')].find(item => item.querySelector('.row-label')?.textContent === label)
    row?.scrollIntoView({block: 'center'})
    row?.querySelector<HTMLElement>('button, input, select')?.focus()
  } else navigation.querySelector<HTMLElement>('[aria-current]')?.focus()
}

systemTheme.addEventListener('change', () => {
  store.info.systemLight = systemTheme.matches
  applyTheme(store.settings, store.info.systemLight)
})
addEventListener('resize', () => applyTheme(store.settings, store.info.systemLight))
store.onStatus = drawStatus
store.onReload = redraw
host.onClosing(async () => {
  if (document.activeElement instanceof HTMLElement) document.activeElement.blur()
  await store.flush()
})

async function start() {
  if (mocked) {
    const options = new URLSearchParams(location.search)
    current = pages().some(page => page.id === options.get('page')) ? options.get('page')! : current
    query = options.get('search')?.toLocaleLowerCase() ?? ''
    if (options.has('node')) openMenu((options.get('context') ?? 'text') as 'text', options.get('node')!)
  }
  if (await store.load()) draw()
  else {
    selectLanguage(navigator.language.startsWith('ru') ? 'ru' : 'en')
    applyTheme(store.settings, systemTheme.matches)
    content.replaceChildren(h('div', {class: 'column'}, status, button(s('retry'), () => void start())))
    drawStatus()
  }
}
void start()
