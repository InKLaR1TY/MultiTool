import {copy, defaultMenus, defaultSettings, diff, get, merge, set, type Data, type Menus, type Value} from './model'
import {useOwnActions} from './catalog'
import type {Host, HostEvent, HostState, ModernStep, ModuleStep, Reply} from './host'

export type SaveState = {kind: 'idle' | 'saving' | 'saved'} | {kind: 'error', key: string, detail: string, retry: boolean}
export interface ImportPreview {id: number, file: string, settings: Data, menus: Menus, dropped: string[]}
const immediate = ['autostart', 'shellMenu', 'shellMenuModern']
const saveDelay = 300

export class Store {
  settings: Data = copy(defaultSettings)
  menus: Menus = copy(defaultMenus)
  info: Omit<HostState, 'settings' | 'menus' | 'menusRevision' | 'failedHotkeys'> = {
    processes: [], portable: false, dataPath: '', homePath: '', programPath: '', logsPath: '', systemLight: false, systemLanguage: 'en',
    ffmpeg: {found: false, version: '', path: '', pending: true}, packs: [], shellState: 'none', warnings: [], absent: [], own: []
  }
  status: SaveState = {kind: 'idle'}
  failedHotkeys: string[] = []
  generation = 0
  onStatus = () => {}
  onReload = () => {}
  onEngine = () => {}
  modernPending = false
  private onModern?: (step: ModernStep) => void
  onModules = (_: ModuleStep) => {}
  private storedSettings: Data = copy(defaultSettings)
  private storedMenus = ''
  private menusRevision = ''
  private listeners = new Set<(path: string[]) => void>()
  private timer: ReturnType<typeof setTimeout> | undefined
  private queue: Promise<unknown> = Promise.resolve()

  constructor(readonly host: Host) {
    host.onEvent?.(event => this.receive(event))
  }

  get = (...path: string[]) => get(this.settings, path)

  watch(callback: (path: string[]) => void) {
    this.listeners.add(callback)
  }

  unwatch() {
    this.listeners.clear()
  }

  private emit(path: string[]) {
    for (const listener of [...this.listeners]) listener(path)
  }

  private report(status: SaveState) {
    this.status = status
    this.onStatus()
  }

  dismiss() {
    this.report({kind: 'idle'})
  }

  private fail(reply: Reply, retry: boolean) {
    this.report({kind: 'error', key: reply.error ?? 'studio.error.io', detail: reply.detail ?? '', retry})
  }

  private accept(state: HostState) {
    const {settings, menus, menusRevision, failedHotkeys, ...info} = state
    this.settings = merge(defaultSettings, settings)
    this.storedSettings = copy(this.settings)
    this.menus = menus
    this.storedMenus = JSON.stringify(menus)
    this.menusRevision = menusRevision
    this.info = {...info, absent: info.absent ?? [], own: info.own ?? []}
    useOwnActions(this.info.own)
    this.generation++
    this.noteHotkeys({failedHotkeys})
  }

  private noteHotkeys(data: unknown) {
    const failed = (data as Partial<HostState> | undefined)?.failedHotkeys
    if (!Array.isArray(failed)) return
    this.failedHotkeys = failed
    this.emit(['failedHotkeys'])
  }

  private receive(event: HostEvent) {
    if (event.event === 'engine') {
      this.info.ffmpeg = event.data
      this.onEngine()
    }
    if (event.event === 'modules' && event.data.modern) this.onModern?.(event.data.modern)
    else if (event.event === 'modules') this.onModules(event.data)
    if (event.event === 'changed') this.queue = this.queue.then(() => this.refresh(event.data))
  }

  private refresh(state: HostState) {
    const shown = () => JSON.stringify([this.settings, this.menus, this.info.warnings, this.info.shellState, this.info.absent, this.info.own])
    const before = shown()
    const pending = diff(this.storedSettings, this.settings)
    const mine = JSON.stringify(this.menus) === this.storedMenus ? undefined
      : {menus: this.menus, storedMenus: this.storedMenus, menusRevision: this.menusRevision}
    this.accept(state)
    this.settings = merge(this.settings, pending)
    Object.assign(this, mine)
    if (shown() !== before) this.onReload()
  }

  async load(): Promise<boolean> {
    const reply = await this.host.call('getState')
    if (reply.ok) this.accept(reply.data as HostState)
    else this.fail(reply, false)
    return reply.ok
  }

  change(path: string[], value: Value) {
    set(this.settings, path, value)
    this.emit(path)
    this.schedule()
  }

  changeMenus() {
    this.emit(['menus'])
    this.schedule()
  }

  private schedule() {
    clearTimeout(this.timer)
    this.timer = setTimeout(() => void this.flush(), saveDelay)
    this.report({kind: 'saving'})
  }

  flush(): Promise<boolean> {
    clearTimeout(this.timer)
    this.timer = undefined
    const result = this.queue.then(() => this.save())
    this.queue = result
    return result
  }

  private async save(): Promise<boolean> {
    const patch = diff(this.storedSettings, this.settings)
    for (const key of immediate) delete patch[key]
    const sent = copy(this.settings)
    const menus = JSON.stringify(this.menus)
    const settingsChanged = Object.keys(patch).length > 0
    const menusChanged = menus !== this.storedMenus
    if (settingsChanged) {
      const reply = await this.host.call('saveSettings', {patch})
      if (reply.error === 'studio.error.engine_path') return this.refuseEngine(reply)
      if (!reply.ok) { this.fail(reply, true); return false }
      for (const key of immediate) sent[key] = this.storedSettings[key]
      this.storedSettings = sent
      this.noteHotkeys(reply.data)
    }
    if (menusChanged) {
      const reply = await this.host.call('saveMenus', {menus: JSON.parse(menus), revision: this.menusRevision})
      if (reply.error === 'studio.error.menu_conflict' && reply.data) {
        const state = reply.data as HostState
        if (JSON.stringify(state.menus) === this.storedMenus) {
          this.menusRevision = state.menusRevision
          return this.save()
        }
        this.menus = JSON.parse(this.storedMenus)
        this.refresh(state)
        this.fail(reply, false)
        return false
      }
      if (!reply.ok) { this.fail(reply, true); return false }
      this.storedMenus = menus
      this.menusRevision = (reply.data as HostState).menusRevision
      this.noteHotkeys(reply.data)
    }
    if (this.timer === undefined && (settingsChanged || menusChanged || this.status.kind === 'saving')) this.report({kind: 'saved'})
    return true
  }

  private async refuseEngine(reply: Reply): Promise<boolean> {
    set(this.settings, ['engines', 'ffmpeg'], get(this.storedSettings, ['engines', 'ffmpeg']) ?? '')
    this.onReload()
    if (await this.save()) this.fail(reply, false)
    return false
  }

  async findEngine() {
    if (!await this.flush()) return
    this.info.ffmpeg = {...this.info.ffmpeg, pending: true}
    this.onEngine()
    const reply = await this.host.call('getState')
    if (!reply.ok) this.fail(reply, false)
  }

  async integrate(key: 'autostart' | 'shellMenu', enabled: boolean): Promise<boolean> {
    this.report({kind: 'saving'})
    const reply = await this.host.call(key === 'autostart' ? 'setAutostart' : 'setShellMenu', {enabled})
    if (!reply.ok) {
      this.fail(reply, false)
      return false
    }
    this.settings[key] = this.storedSettings[key] = enabled
    this.info.shellState = (reply.data as Partial<HostState>)?.shellState ?? this.info.shellState
    this.noteHotkeys(reply.data)
    this.report({kind: 'saved'})
    return true
  }

  async setModern(enabled: boolean): Promise<boolean> {
    if (this.onModern) return false
    this.report({kind: 'saving'})
    this.modernPending = true
    const step = await new Promise<ModernStep>(resolve => {
      this.onModern = resolve
      void this.host.call('setModernMenu', {enabled}).then(reply => {
        if (!reply.ok) resolve({enabled: !enabled, error: reply.error ?? 'studio.error.io', detail: reply.detail ?? ''})
      })
    })
    this.onModern = undefined
    this.modernPending = false
    this.settings.shellMenuModern = this.storedSettings.shellMenuModern = step.enabled
    if (step.error) this.fail({ok: false, error: step.error, detail: step.detail}, false)
    else this.report({kind: 'saved'})
    this.onReload()
    return step.enabled === enabled
  }

  async chooseImport(): Promise<ImportPreview | undefined> {
    if (!await this.flush()) return
    const reply = await this.host.call('importAll')
    if (!reply.ok) this.fail(reply, false)
    return (reply.data as {import?: ImportPreview} | undefined)?.import
  }

  async replace(method: 'resetSection' | 'importAll', payload: Data = {}): Promise<boolean> {
    if (payload.section !== 'all' && !await this.flush()) return false
    clearTimeout(this.timer)
    this.timer = undefined
    await this.queue
    const reply = await this.host.call(method, payload)
    if (!reply.ok) {
      this.fail(reply, false)
      return false
    }
    this.accept(reply.data as HostState)
    this.report({kind: 'saved'})
    this.onReload()
    return true
  }

  async command(method: 'exportAll' | 'openDataFolder' | 'getModules' | 'measureModules' | 'applyModules' | 'changeEngine' | 'chooseHome' | 'moveHome', payload: Data = {}): Promise<Reply> {
    if (method === 'exportAll' && !await this.flush()) return {ok: false}
    const reply = await this.host.call(method, payload)
    if (!reply.ok) this.fail(reply, false)
    return reply
  }
}
