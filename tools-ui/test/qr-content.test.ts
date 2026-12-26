import {describe, expect, it} from 'vitest'
import {contact, mail, readable, svg, wifi} from '../src/qr-content'

describe('qr contents', () => {
  it('writes a network', () => {
    expect(wifi({name: 'My;Net', password: 'a:b\\c"d,', security: 'WPA', hidden: true})).toBe('WIFI:T:WPA;S:My\\;Net;P:a\\:b\\\\c\\"d\\,;H:true;;')
    expect(wifi({name: 'Кафе', password: 'left over', security: 'nopass', hidden: false})).toBe('WIFI:T:nopass;S:Кафе;;')
  })

  it('writes a contact', () => {
    const empty = {first: '', last: '', company: '', position: '', phone: '', mail: '', site: '', address: ''}
    expect(contact({...empty, first: 'Анна', last: 'Ли', phone: '+7 900 000-00-00', address: 'Москва, Мира 1\nкв. 5'}).split('\r\n')).toEqual(
      ['BEGIN:VCARD', 'VERSION:3.0', 'N:Ли;Анна;;;', 'FN:Анна Ли', 'TEL:+7 900 000-00-00', 'ADR:;;Москва\\, Мира 1\\nкв. 5;;;;', 'END:VCARD'])
    expect(contact({...empty, company: 'A; B'})).toContain('FN:A\\; B')
  })

  it('writes a letter', () => {
    expect(mail({to: 'a@b.ru', subject: 'Счёт & акт', text: 'x\ny'})).toBe('mailto:a@b.ru?subject=%D0%A1%D1%87%D1%91%D1%82%20%26%20%D0%B0%D0%BA%D1%82&body=x%0D%0Ay')
    expect(mail({to: 'a@b.ru?bcc=x@y.z', subject: '', text: ''})).toBe('mailto:a@b.ru%3Fbcc%3Dx@y.z')
  })

  it('draws every dark module once', () => {
    const text = svg([[true, true, false], [false, true, false], [true, false, true]], {size: 300, margin: 1, dark: '#000000', light: '#ffffff'})
    expect(text).toContain('viewBox="0 0 5 5"')
    expect(text).toContain('d="M1 1h2v1H1zM2 2h1v1H2zM1 3h1v1H1zM3 3h1v1H3z"')
  })

  it('warns about colours a phone cannot tell apart', () => {
    expect(readable('#000000', '#ffffff')).toBe(true)
    expect(readable('#ffffff', '#000000')).toBe(false)
    expect(readable('#ffff00', '#ffffff')).toBe(false)
  })
})
