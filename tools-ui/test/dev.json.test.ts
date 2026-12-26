import {describe, expect, it} from 'vitest'
import {jsonStats, place, PlaceError, readDocument, readJson, treeRows, writeJson, writeLines} from '../src/dev-json'

const failure = (text: string) => {
  try { readDocument(text) } catch (error) { if (error instanceof PlaceError) return [error.code, error.offset] }
  return undefined
}

describe('json', () => {
  it('keeps numbers, key order, repeated keys and escapes as they were written', () => {
    const text = '{"b":12345678901234567890123,"a":1.10,"b":1E400,"10":-0,"2":"\\u041f\\/"}'
    expect(writeJson(readJson(text), '')).toBe(text)
    expect(writeJson(readJson(text), '  ')).toBe('{\n  "b": 12345678901234567890123,\n  "a": 1.10,\n  "b": 1E400,\n  "10": -0,\n  "2": "\\u041f\\/"\n}')
    expect(jsonStats(readJson(text)).repeated).toEqual(['b'])
  })

  it('sorts keys by their meaning at every level and keeps arrays', () => {
    expect(writeJson(readJson('{"\\u0062":{"d":1,"c":2},"a":[{"z":1,"y":2},3]}'), '', true)).toBe('{"a":[{"y":2,"z":1},3],"\\u0062":{"c":2,"d":1}}')
  })

  it('writes empty containers in one line', () => {
    expect(writeJson(readJson(' { "a" : [ ] , "b" : { } } '), '\t')).toBe('{\n\t"a": [],\n\t"b": {}\n}')
  })

  it.each([
    ['{"a":1,}', 'trailing', 7], ['[1,,2]', 'comma_extra', 3], ['{a:1}', 'key', 1], ["{'a':1}", 'quote', 1], ['{"a" 1}', 'colon', 5], ['[1 2]', 'comma', 3],
    ['[1}', 'bracket', 2], ['[1,2', 'open', 0], ['"abc', 'string_end', 0], ['"a\nb"', 'string_line', 2], ['"a\tb"', 'control', 2], ['"\\x"', 'escape', 1],
    ['01', 'number', 0], ['[.5]', 'number', 1], ['[1.]', 'number', 1], ['[NaN]', 'word', 1], ['{"a":1} x', 'extra', 8], ['// a\n1', 'comment', 0], ['{"a":', 'end', 5], ['"\\u12G4"', 'escape', 1]
  ])('explains %s', (text, code, offset) => expect(failure(text)).toEqual([code, offset]))

  it('counts lines and columns', () => {
    expect(place('{\r\n "я😀" x', 9)).toEqual({line: 2, column: 6})
    expect(place('', 0)).toEqual({line: 1, column: 1})
  })

  it('reads JSON Lines and points at the broken line', () => {
    const {node, lines} = readDocument('{"a":1}\n\n{"a":2}\r\n')
    expect(lines).toBe(true)
    expect(writeLines(node)).toBe('{"a":1}\n{"a":2}')
    expect(failure('{"a":1}\n{"a":}')).toEqual(['value', 13])
  })

  it('refuses endless nesting without breaking', () => {
    expect(failure('['.repeat(100000))![0]).toBe('deep')
    expect(readJson('['.repeat(900) + ']'.repeat(900)).kind).toBe('array')
  })

  it('makes paths and hides closed branches', () => {
    const root = readJson('{"a b":[1,{"c":null}],"d":"x"}')
    expect(treeRows(root, new Set()).map(row => row.path)).toEqual(['$', '$["a b"]', '$["a b"][0]', '$["a b"][1]', '$["a b"][1].c', '$.d'])
    expect(treeRows(root, new Set([root.items![0]])).map(row => row.name)).toEqual(['$', 'a b', 'd'])
  })

  it('handles megabytes', () => {
    const text = JSON.stringify(Array.from({length: 60000}, (_, id) => ({id, name: 'строка ' + id, ok: true})))
    expect(writeJson(readJson(text), '')).toBe(text)
  })
})
