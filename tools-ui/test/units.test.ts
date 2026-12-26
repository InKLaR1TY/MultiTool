import {describe, expect, it} from 'vitest'
import {parseDecimal, toText} from '../src/rational'
import {convert, findUnits, mismatched, parsePhrase, readNumber, units} from '../src/units'

const answer = (text: string) => {
  const phrase = parsePhrase(text)
  if (!phrase?.to) return phrase ? `${toText(phrase.value)} ${phrase.from.id}` : undefined
  const value = convert(phrase.value, phrase.from, phrase.to)
  return value && `${toText(value, {significant: 8})} ${phrase.to.id}`
}

describe('units', () => {
  it.each([
    ['5 миль в км', '8.04672 km'], ['5 mi to km', '8.04672 km'], ['1 in in cm', '2.54 cm'], ['5 in to cm', '12.7 cm'], ['100 F в C', '37.777778 degc'], ['-40 °C to °F', '-40 degf'], ['0 K в градусы Цельсия', '-273.15 degc'], ['36,6 градусов в F', '97.88 degf'],
    ['100 км в час в м/с', '27.777778 ms'], ['100 км в час', '100 kmh'], ['сколько см в 5 футах 10 дюймах', '177.8 cm'], ['5\'10" в см', '177.8 cm'], ['1 час 30 минут в секундах', '5400 s'], ['1 ГБ в МиБ', '953.67431640625 mib'], ['100 Мбит в МБ', '12.5 mb'], ['100 Mb to MB', '12.5 mb'], ['1 кг в фунтах', '2.2046226 lb'],
    ['10 л/100 км в mpg', '23.521458 mpg'], ['30 mpg = л/100км', '7.8404861 lkm'], ['5 соток в кв. м', '500 m2'], ['1 кв метр в см2', '10000 cm2'], ['2 куб м в литры', '2000 l'], ['760 мм рт. ст. в кПа', '101.3250144354 kpa'], ['150 л.с. в кВт', '110.3248125 kw'], ['180 градусов в радианы', '3.1415927 rad'], ['1 000 000 байт в МБ', '1 mb'],
    ['1 квт*ч в МДж', '3.6 mj'], ['1.5e3 m to km', '1.5 km'], ['how many feet in 1 mile', '5280 ft'], ['3 чашки в мл', '709.7647095 ml'], ['2 морские мили в км', '3.704 km'], ['7 дней в часах', '168 h'], ['5 км', '5 km']
  ])('%s', (text, result) => expect(answer(text)).toBe(result))

  it.each([
    ['5 mW to W', '0.005 w'], ['5 MW to W', '5000000 w'], ['5 мВт в Вт', '0.005 w'], ['5 МВт в Вт', '5000000 w'], ['1 Mm to km', '1000 km'], ['1 mm to m', '0.001 m'], ['1 Мм в км', '1000 km'], ['1 мм в м', '0.001 m'], ['1 Mg to kg', '1000 kg'], ['1 mg to kg', '0.000001 kg'],
    ['1 mJ to J', '0.001 j'], ['1 MJ to J', '1000000 j'], ['1 mPa to Pa', '0.001 pa'], ['1 MPa to Pa', '1000000 pa'], ['5 KM to M', '5000 m'], ['5 МВТ в КВТ', '5000 kw'], ['10 MB to KB', '10000 kb'], ['3 GW to MW', '3000 mw']
  ])('minds the size of the prefix: %s', (text, result) => expect(answer(text)).toBe(result))
  it('does not take milli for mega', () => {
    for (const text of ['5 Мл', '5 ML', '5 ММ', '5 MM', '5 Мс', '5 Mbar', '5 Мм²']) expect(parsePhrase(text), text).toBeUndefined()
  })

  it('knows the forms of time units', () => {
    const forms: Record<string, string> = {
      week: 'неделя недели неделе неделю неделей недель неделям неделями неделях нед week weeks wk', day: 'день дня дню днём днем дне дни дней дням днями днях дн сутки суток сутках day days d',
      h: 'час часа часу часом часе часы часов часам часами часах ч hour hours hr hrs h', min: 'минута минуты минуте минуту минутой минут минутам минутами минутах мин minute minutes min mins', s: 'секунда секунды секунде секунду секунд секундах сек с second seconds sec s',
      msec: 'миллисекунда миллисекунды миллисекунд миллисекундах мс ms milliseconds', month: 'месяц месяца месяцу месяцем месяце месяцы месяцев месяцам месяцами месяцах мес month months mo', year: 'год года году годом годе годы годов лет годам годами годах year years yr yrs', century: 'век века веке веком веки веков веках century centuries'
    }
    for (const [id, words] of Object.entries(forms)) for (const word of words.split(' ')) expect(findUnits(word).map(item => item.id), word).toContain(id)
    expect(answer('1 год в дни')).toBe('365.2425 day')
    expect(answer('3 недели в днях')).toBe('21 day')
  })

  it('does not guess', () => {
    for (const text of ['', 'км', '5', '5 абв', 'привет 5 км', '5 constructor']) expect(parsePhrase(text)).toBeUndefined()
    expect(parsePhrase('5 км в кг')).toBeUndefined()
    expect(mismatched('5 км в кг')).toBe(true)
    expect(mismatched('5 абв в кг')).toBe(false)
    expect(readNumber('12x')).toBeUndefined()
    expect(readNumber('1.2.3')).toBeUndefined()
    expect(toText(readNumber('−1 234,5')!)).toBe('-1234.5')
  })

  it('has no result below absolute zero or without distance', () => {
    const find = (id: string) => units.find(item => item.id === id)!
    expect(convert(parseDecimal('-300'), find('degc'), find('k'))).toBeUndefined()
    expect(convert(parseDecimal('0'), find('lkm'), find('kml'))).toBeUndefined()
  })

  it('goes there and back exactly, and every unit is found by its own sign', () => {
    expect(new Set(units.map(item => item.id)).size).toBe(units.length)
    for (const from of units) {
      for (const to of units.filter(item => item.group === from.group)) {
        const there = convert(parseDecimal('12.5'), from, to)!
        expect(convert(there, to, from)).toEqual(parseDecimal('12.5'))
      }
    }
    const lost = units.flatMap(item => [...item.signs, ...item.titles.map(title => title.replace(/ \(.*/, ''))].filter(name => !findUnits(name).some(found => found.group === item.group)))
    expect(lost).toEqual([])
  })
})
