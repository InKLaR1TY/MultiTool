import {describe, expect, it} from 'vitest'
import {readSums, verdict} from '../src/dev-hash'

const md5 = '900150983cd24fb0d6963f7d28e17f72', sha = 'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'

describe('hash', () => {
  it('reads sums in the usual forms', () => {
    expect(readSums(` ${sha.toUpperCase()} `)).toEqual([{algorithm: 'sha256', value: sha, name: ''}])
    expect(readSums(`${sha} *file one.zip\r\n${md5}  b.zip`).map(item => [item.algorithm, item.name])).toEqual([['sha256', 'file one.zip'], ['md5', 'b.zip']])
    expect(readSums(`SHA256 (a b.iso) = ${sha}`)).toEqual([{algorithm: 'sha256', value: sha, name: 'a b.iso'}])
    expect(readSums(`SHA256 (backup-20240115.zip) = ${sha}`)).toEqual([{algorithm: 'sha256', value: sha, name: 'backup-20240115.zip'}])
    expect(readSums(`SHA2-256(a (1)-deadbeef.iso)= ${sha}`)).toEqual([{algorithm: 'sha256', value: sha, name: 'a (1)-deadbeef.iso'}])
    expect(readSums(`SHA3-256 (a.iso) = ${sha}\nMD5 (b) = ${sha}`)).toEqual([])
    expect(readSums(`backup-20240115.zip: ${sha}`)[0]).toMatchObject({algorithm: 'sha256', value: sha})
    expect(readSums('sha256-ungWv48Bz+pBQUDeXa4iI7ADYaOWF3qctBD/YfIAFa0=')).toEqual([{algorithm: 'sha256', value: sha, name: ''}])
    expect(readSums('35:24:41:C2')[0]).toMatchObject({algorithm: 'crc32', value: '352441c2'})
    expect(readSums('0x352441C2')[0]).toMatchObject({value: '352441c2'})
    expect(readSums('hello\n123')).toEqual([])
  })

  it('compares by file name when there is one', () => {
    const list = readSums(`${md5}  a.zip\n${md5.replace('9', '8')}  b.zip`)
    expect(verdict(list, {md5}, 'a.zip')).toBe('match')
    expect(verdict(list, {md5}, 'B.ZIP')).toBe('mismatch')
    expect(verdict(list, {md5}, 'c.zip')).toBe('match')
    expect(verdict(list, {sha1: 'x'}, 'a.zip')).toBe('absent')
    expect(verdict([], {md5})).toBe('unknown')
  })
})
