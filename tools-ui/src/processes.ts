import {t} from '../../studio-ui/src/i18n'
import {confirmDialog, type ToolContext} from './kit'
import {lineList} from './system'
import {common} from './texts'
import {CallError} from './tool'

export interface Running {pid: number, started: string, name: string}
export interface Sample {time: number, cores: number, cpu: Map<string, number>}

export const processKey = ({pid, started}: {pid: number, started: string}) => `${pid}:${started}`

export function usage(before: Sample | undefined, after: Sample, key: string): number {
  const old = before?.cpu.get(key), now = after.cpu.get(key)
  const span = before ? (after.time - before.time) * after.cores : 0
  return old === undefined || now === undefined || span <= 0 ? 0 : Math.max(0, Math.min(100, (now - old) / span * 100))
}

export async function closeEach<T>(items: T[], close: (item: T) => Promise<boolean>) {
  const closed: T[] = [], open: T[] = [], failed: {item: T, error: unknown}[] = []
  for (const item of items) {
    try { (await close(item) ? closed : open).push(item) } catch (error) { failed.push({item, error}) }
  }
  return {closed, open, failed}
}

export async function closeProcesses(context: ToolContext, items: Running[], failed: (error: unknown) => void): Promise<string> {
  const names = (list: Running[]) => list.length === 1 ? list[0].name : `${list[0].name} +${list.length - 1}`
  const lines = (list: Running[]) => list.length > 1 ? lineList(list.map(item => `${item.name} (${item.pid})`)) : undefined
  const attempt = (list: Running[], force: boolean) => closeEach(list, async item => (await context.call<{closed: boolean}>('close', {pid: item.pid, started: item.started, force})).closed)
  if (!items.length || !await confirmDialog({title: t('tools.process.ask', {name: names(items)}), text: t('tools.process.ask_text'), details: lines(items), confirm: t('tools.process.close')})) return ''
  let {closed, open, failed: refused} = await attempt(items, false)
  if (open.length && await confirmDialog({title: t('tools.process.force_ask', {name: names(open)}), text: t('tools.process.force_text'), details: lines(open), confirm: t('tools.process.force'), danger: true})) {
    const second = await attempt(open, true)
    closed = [...closed, ...second.closed]
    open = second.open
    refused = [...refused, ...second.failed]
  }
  if (refused.length === 1) failed(refused[0].error)
  else if (refused.length) failed(new CallError('tools.process.partly', refused.map(({item, error}) => `${item.name}: ${common.error(error)}`).join('; ')))
  return [closed.length && t('tools.process.closed', {name: names(closed)}), open.length && t('tools.process.still', {name: names(open)})].filter(Boolean).join('. ')
}
