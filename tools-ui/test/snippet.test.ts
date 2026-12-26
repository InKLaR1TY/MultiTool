import {describe, expect, it} from 'vitest'
import {expand, matches, needs, suggestedName} from '../src/snippet'

const now = new Date(2026, 11, 25, 9, 5)
const values = {now, language: 'ru'}

describe('snippets', () => {
  it('fills in what is known at the moment of use', () => {
    expect(expand('{date} {time}: {clipboard}', {...values, clipboard: 'x {date}'}).text).toBe('25.12.2026 09:05: x {date}')
    expect(expand('Привет, {field:Имя}! {field: Имя }', {...values, fields: {Имя: '$& {cursor}'}})).toEqual({text: 'Привет, $& {cursor}! $& {cursor}', left: 0})
    expect(needs('{field:А} {clipboard} {field:Б} {field:А}')).toEqual({fields: ['А', 'Б'], clipboard: true})
  })

  it('leaves other braces alone', () => {
    const code = 'if (a) { return {date: 1} } {} {unknown} {field:}'
    expect(expand(code, values).text).toBe(code)
    expect(expand('{{date}} {{field:X}}', values).text).toBe('{date} {field:X}')
    expect(needs('{{clipboard}} {{field:X}}')).toEqual({fields: [], clipboard: false})
    expect(expand('{field:constructor}', {...values, fields: {}}).text).toBe('')
  })

  it('counts the steps back to the cursor as the caret moves', () => {
    expect(expand('<b>{cursor}</b>', values)).toEqual({text: '<b></b>', left: 4})
    expect(expand('{cursor}a\r\nb', values).left).toBe(3)
    expect(expand('{cursor}👨‍👩‍👧é', values).left).toBe(2)
    expect(expand('{cursor}ab{cursor}c', values)).toEqual({text: 'abc', left: 3})
  })

  it('finds by name first', () => {
    const list = [['1', 'Счёт', 'Почта', 'адрес внутри'], ['2', 'Адрес', '', 'Москва'], ['3', 'Мой адрес', 'Почта', 'x']].map(([id, name, group, text]) => ({id, name, group, text}))
    expect(matches(list, 'адрес', undefined).map(item => item.id)).toEqual(['2', '3', '1'])
    expect(matches(list, 'почта адр', undefined).map(item => item.id)).toEqual(['3', '1'])
    expect(matches(list, '', 'Почта').map(item => item.id)).toEqual(['3', '1'])
    expect(matches(list, '', '').map(item => item.id)).toEqual(['2'])
    expect(suggestedName('\n  Первая строка \nвторая')).toBe('Первая строка')
  })
})
