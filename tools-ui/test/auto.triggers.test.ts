import {beforeAll, describe, expect, it} from 'vitest'
import {selectLanguage} from '../../studio-ui/src/i18n'
import type {ActionInfo} from '../src/chain'
import {actionsFor, blank, eventText} from '../src/tools/auto.triggers'

const action = (id: string, accepts: string) => ({id, title: id, group: 'x', accepts, together: false, fileTypes: [], hint: '', params: []}) as ActionInfo

describe('events', () => {
  beforeAll(() => selectLanguage('en'))

  it('offers file actions only to events that give files', () => {
    const actions = [action('auto.notice', 'none'), action('file.convert', 'files')]
    expect(actionsFor({kind: 'folder'}, actions)).toHaveLength(2)
    expect(actionsFor({kind: 'time'}, actions)).toEqual(actions.slice(0, 1))
    expect(actionsFor({kind: 'device', device: {event: 'arrive', type: 'disk', label: ''}}, actions)).toHaveLength(2)
    expect(actionsFor({kind: 'device', device: {event: 'remove', type: 'disk', label: ''}}, actions)).toEqual(actions.slice(0, 1))
  })

  it('describes events in words', () => {
    const at = (days: number[]) => eventText({...blank(), kind: 'time', time: {at: '18:30', days}})
    expect(at([1, 2, 3, 4, 5, 6, 7])).toBe('Every day, 18:30')
    expect(at([5, 1, 2, 3, 4])).toBe('On weekdays, 18:30')
    expect(at([7, 6])).toBe('At weekends, 18:30')
    expect(at([3, 1])).toBe('Mon, Wed, 18:30')
    expect(eventText({...blank(), folder: {path: 'C:\\In', subfolders: false, types: []}})).toBe('New file in C:\\In')
    expect(eventText({...blank(), kind: 'device', device: {event: 'remove', type: 'disk', label: 'PHOTO'}})).toBe('Disk “PHOTO” is disconnected')
  })
})
