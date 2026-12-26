import {add, divide, multiply, parseDecimal, rational, subtract, type Rational} from './rational'

export interface Unit {id: string, group: string, titles: [string, string], signs: [string, string], factor: Rational, offset?: Rational, inverse?: boolean, names: string[]}
export interface Phrase {value: Rational, from: Unit, to?: Unit}

const table: Record<string, string[]> = {
  length: [
    'megam|1e6|Мегаметр|Megametre|Мм|Mm|мегаметр* megamet*',
    'km|1000|Километр|Kilometre|км|km|километр* kilomet* kms', 'm|1|Метр|Metre|м|m|метр* meter meters metre metres', 'dm|0.1|Дециметр|Decimetre|дм|dm|дециметр* decimet*',
    'cm|0.01|Сантиметр|Centimetre|см|cm|сантиметр* centimet*', 'mm|0.001|Миллиметр|Millimetre|мм|mm|миллиметр* millimet*', 'um|1e-6|Микрометр|Micrometre|мкм|µm|микрометр* микрон* микрометр* micromet* micron* um μm', 'nm|1e-9|Нанометр|Nanometre|нм|nm|нанометр* nanomet*',
    'mi|1609.344|Миля|Mile|миля|mi|мил* mile miles', 'nmi|1852|Морская миля|Nautical mile|мор. миля|nmi|морск*_мил* мор._мил* nautical_mile*', 'yd|0.9144|Ярд|Yard|ярд|yd|ярд* yard* yds', 'ft|0.3048|Фут|Foot|фут|ft|фут* foot feet \'', 'in|0.0254|Дюйм|Inch|дюйм|in|дюйм* inch inches "',
    'ly|9460730472580800|Световой год|Light-year|св. год|ly|светов* свет*_год* св.год* light-year* light_year*', 'au|149597870700|Астрономическая единица|Astronomical unit|а. е.|au|а.е. ае астроном*_един* astronomical_unit*'],
  mass: [
    't|1000|Тонна|Tonne|т|t|тонн* tonne* metric_ton* Мг Mg мегаграмм* megagram*', 'c|100|Центнер|Quintal|ц|q|центнер* quintal*', 'kg|1|Килограмм|Kilogram|кг|kg|килограмм* кило kilogram* kilo kilos kgs', 'g|0.001|Грамм|Gram|г|g|грамм* гр gram*',
    'mg|1e-6|Миллиграмм|Milligram|мг|mg|миллиграмм* milligram*', 'ug|1e-9|Микрограмм|Microgram|мкг|µg|микрограмм* microgram* ug mcg', 'lb|0.45359237|Фунт|Pound|фунт|lb|фунт* pound* lbs', 'oz|0.028349523125|Унция|Ounce|унция|oz|унци* ounce*',
    'ozt|0.0311034768|Тройская унция|Troy ounce|тр. унция|oz t|тройск*_унц* troy_ounce* ozt', 'ct|0.0002|Карат|Carat|кар|ct|карат* carat*', 'st|6.35029318|Стоун|Stone|стоун|st|стоун* stone*', 'pood|16.3804964|Пуд|Pood|пуд|pood|пуд* poods', 'ston|907.18474|Короткая тонна (США)|Short ton (US)|кор. т|ton|коротк*_тонн* short_ton* tons'],
  temperature: [
    'degc|1|Градус Цельсия|Degree Celsius|°C|°C|C С градус*_цельси* цельси* градус* celsius centigrade degree*_celsius градус*_c градус*_с °С ℃ °', 'degf|5/9|Градус Фаренгейта|Degree Fahrenheit|°F|°F|F Ф градус*_фаренгейт* фаренгейт* fahrenheit degree*_fahrenheit градус*_f ℉|45967/180', 'k|1|Кельвин|Kelvin|K|K|К кельвин* kelvin*|0', 'degr|5/9|Градус Ранкина|Degree Rankine|°R|°R|ранкин* rankine градус*_ранкин* degree*_rankine|0'],
  area: [
    'km2|1000000|Квадратный километр|Square kilometre|км²|km²|', 'ha|10000|Гектар|Hectare|га|ha|гектар* hectare*', 'are|100|Сотка (ар)|Are|сотка|a|сотк* соток ар ары аров are ares', 'm2|1|Квадратный метр|Square metre|м²|m²|квадрат* кв.м sqm', 'dm2|0.01|Квадратный дециметр|Square decimetre|дм²|dm²|',
    'cm2|0.0001|Квадратный сантиметр|Square centimetre|см²|cm²|', 'mm2|1e-6|Квадратный миллиметр|Square millimetre|мм²|mm²|', 'mi2|2589988.110336|Квадратная миля|Square mile|кв. миля|mi²|sqmi', 'ac|4046.8564224|Акр|Acre|акр|ac|акр* acre*', 'yd2|0.83612736|Квадратный ярд|Square yard|кв. ярд|yd²|', 'ft2|0.09290304|Квадратный фут|Square foot|кв. фут|ft²|sqft', 'in2|0.00064516|Квадратный дюйм|Square inch|кв. дюйм|in²|'],
  volume: [
    'm3|1000|Кубический метр|Cubic metre|м³|m³|куб* кубометр* куб.м', 'l|1|Литр|Litre|л|L|литр* l liter* litre* ltr', 'dl|0.1|Децилитр|Decilitre|дл|dL|децилитр* dl decilit*', 'cl|0.01|Сантилитр|Centilitre|сл|cL|сантилитр* cl centilit*', 'ml|0.001|Миллилитр|Millilitre|мл|mL|миллилитр* ml millilit*',
    'cm3|0.001|Кубический сантиметр|Cubic centimetre|см³|cm³|cc', 'mm3|1e-6|Кубический миллиметр|Cubic millimetre|мм³|mm³|', 'gal|3.785411784|Галлон (США)|Gallon (US)|галлон США|gal (US)|галлон* gal gallon* us_gal*', 'galuk|4.54609|Галлон (Великобритания)|Gallon (UK)|англ. галлон|gal (UK)|английск*_галлон* uk_gal* imperial_gal*',
    'qt|0.946352946|Кварта (США)|Quart (US)|кварта|qt|кварт* quart*', 'pt|0.473176473|Пинта (США)|Pint (US)|пинта|pt|пинт* pint*', 'ptuk|0.56826125|Пинта (Великобритания)|Pint (UK)|англ. пинта|pt (UK)|английск*_пинт* uk_pint* imperial_pint*', 'cup|0.2365882365|Чашка (США)|Cup (US)|чашка|cup|чаш* cup cups', 'floz|0.0295735295625|Жидкая унция (США)|Fluid ounce (US)|ж. унция|fl oz|жидк*_унц* fluid_ounce* floz fl.oz',
    'tbsp|0.01478676478125|Столовая ложка (США)|Tablespoon (US)|ст. л.|tbsp|столов*_лож* ст.л ст.л. tablespoon*', 'tsp|0.00492892159375|Чайная ложка (США)|Teaspoon (US)|ч. л.|tsp|чайн*_лож* ч.л ч.л. teaspoon*', 'bbl|158.987294928|Нефтяной баррель|Oil barrel|баррель|bbl|баррел* barrel* нефт*_баррел* oil_barrel*', 'ft3|28.316846592|Кубический фут|Cubic foot|куб. фут|ft³|', 'in3|0.016387064|Кубический дюйм|Cubic inch|куб. дюйм|in³|'],
  speed: [
    'kmh|1/3.6|Километр в час|Kilometre per hour|км/ч|km/h|км_в_час км/час километр*_в_час kmh kph kilomet*_per_hour', 'ms|1|Метр в секунду|Metre per second|м/с|m/s|м/сек м_в_секунду метр*_в_секунду mps met*_per_second', 'kms|1000|Километр в секунду|Kilometre per second|км/с|km/s|км/сек км_в_секунду километр*_в_секунду', 'mph|0.44704|Миля в час|Mile per hour|миль/ч|mph|мил*_в_час миль/час mi/h mile*_per_hour', 'kn|1852/3600|Узел|Knot|уз|kn|узл* узел knot* kt kts', 'fps|0.3048|Фут в секунду|Foot per second|фут/с|ft/s|фут*_в_секунду fps feet_per_second', 'mach|340.294|Мах (у земли)|Mach (sea level)|М|Ma|мах* mach', 'light|299792458|Скорость света|Speed of light|c|c|скорост*_света speed*_of_light'],
  time: [
    'week|604800|Неделя|Week|нед.|wk|недел* нед week*', 'day|86400|День|Day|дн.|d|день дня дней дни дню дне днем днём днях дням днями дн сут сутк* суток day days', 'h|3600|Час|Hour|ч|h|час* hour* hr hrs', 'min|60|Минута|Minute|мин|min|минут* minute* mins', 's|1|Секунда|Second|с|s|сек секунд* second* sec secs', 'msec|0.001|Миллисекунда|Millisecond|мс|ms|миллисекунд* millisecond* msec', 'usec|1e-6|Микросекунда|Microsecond|мкс|µs|микросекунд* microsecond* us', 'nsec|1e-9|Наносекунда|Nanosecond|нс|ns|наносекунд* nanosecond*',
    'month|2629746|Месяц (средний)|Month (average)|мес.|mo|месяц* мес month* mos', 'year|31556952|Год (средний)|Year (average)|г.|yr|год* лет year* yrs', 'century|3155695200|Век|Century|век|c.|век* столети* centur*'],
  data: [
    'bit|1/8|Бит|Bit|бит|bit|бит* bits', 'b|1|Байт|Byte|Б|B|байт* byte* б', 'kb|1e3|Килобайт|Kilobyte|КБ|kB|кб килобайт* kilobyte* KB', 'mb|1e6|Мегабайт|Megabyte|МБ|MB|мб мегабайт* megabyte*', 'gb|1e9|Гигабайт|Gigabyte|ГБ|GB|гб гигабайт* гиг* gigabyte* gig gigs', 'tb|1e12|Терабайт|Terabyte|ТБ|TB|тб терабайт* terabyte*', 'pb|1e15|Петабайт|Petabyte|ПБ|PB|пб петабайт* petabyte*',
    'kib|1024|Кибибайт|Kibibyte|КиБ|KiB|киб кибибайт* kibibyte*', 'mib|1048576|Мебибайт|Mebibyte|МиБ|MiB|миб мебибайт* mebibyte*', 'gib|1073741824|Гибибайт|Gibibyte|ГиБ|GiB|гиб гибибайт* gibibyte*', 'tib|1099511627776|Тебибайт|Tebibyte|ТиБ|TiB|тиб тебибайт* tebibyte*',
    'kbit|125|Килобит|Kilobit|кбит|kbit|килобит* kilobit* Kb kb', 'mbit|125000|Мегабит|Megabit|Мбит|Mbit|мбит мегабит* megabit* Mb', 'gbit|125000000|Гигабит|Gigabit|Гбит|Gbit|гбит гигабит* gigabit* Gb'],
  pressure: [
    'mlpa|0.001|Миллипаскаль|Millipascal|мПа|mPa|миллипаскал* millipascal*', 'pa|1|Паскаль|Pascal|Па|Pa|паскал* pascal*', 'hpa|100|Гектопаскаль|Hectopascal|гПа|hPa|гектопаскал* hectopascal*', 'kpa|1000|Килопаскаль|Kilopascal|кПа|kPa|килопаскал* kilopascal*', 'mpa|1e6|Мегапаскаль|Megapascal|МПа|MPa|мегапаскал* megapascal*', 'bar|100000|Бар|Bar|бар|bar|бар* bars', 'mbar|100|Миллибар|Millibar|мбар|mbar|миллибар* millibar*',
    'atm|101325|Атмосфера|Atmosphere|атм|atm|атмосфер* atmosphere*', 'at|98066.5|Техническая атмосфера|Technical atmosphere|кгс/см²|kgf/cm²|кгс/см2 kgf/cm2 техническ*_атмосфер*', 'mmhg|133.322387415|Миллиметр ртутного столба|Millimetre of mercury|мм рт. ст.|mmHg|мм_рт._ст мм_рт_ст мм_рт.ст. мм_ртутного_столба миллиметр*_ртутного_столба', 'torr|101325/760|Торр|Torr|торр|Torr|торр*', 'psi|6894.757293168|Фунт на кв. дюйм|Pound per square inch|psi|psi|фунт*_на_кв*_дюйм*'],
  energy: [
    'mlj|0.001|Миллиджоуль|Millijoule|мДж|mJ|миллиджоул* millijoule*', 'j|1|Джоуль|Joule|Дж|J|джоул* joule*', 'kj|1000|Килоджоуль|Kilojoule|кДж|kJ|килоджоул* kilojoule*', 'mj|1e6|Мегаджоуль|Megajoule|МДж|MJ|мегаджоул* megajoule*', 'cal|4.184|Калория|Calorie|кал|cal|калори* calorie*', 'kcal|4184|Килокалория|Kilocalorie|ккал|kcal|килокалори* kilocalorie*', 'wh|3600|Ватт-час|Watt-hour|Вт·ч|Wh|втч вт*ч ватт-час* watt-hour*', 'kwh|3600000|Киловатт-час|Kilowatt-hour|кВт·ч|kWh|квтч квт*ч киловатт-час* kilowatt-hour*',
    'btu|1055.05585262|Британская тепловая единица|British thermal unit|БТЕ|BTU|', 'ev|1.602176634e-19|Электронвольт|Electronvolt|эВ|eV|электронвольт* electronvolt*', 'ftlb|1.3558179483314004|Фут-фунт|Foot-pound|фут·фунт|ft·lb|фут-фунт* foot-pound* ft-lb'],
  power: [
    'mlw|0.001|Милливатт|Milliwatt|мВт|mW|милливатт* milliwatt*', 'w|1|Ватт|Watt|Вт|W|ватт* watt*', 'kw|1000|Киловатт|Kilowatt|кВт|kW|киловатт* kilowatt*', 'mw|1e6|Мегаватт|Megawatt|МВт|MW|мегаватт* megawatt*', 'gw|1e9|Гигаватт|Gigawatt|ГВт|GW|гигаватт* gigawatt*', 'hp|735.49875|Лошадиная сила (метрическая)|Horsepower (metric)|л. с.|PS|лс л.с. л.с лошадин*_сил* metric_horsepower', 'hpuk|745.69987158227022|Лошадиная сила (механическая)|Horsepower (mechanical)|hp|hp|horsepower', 'btuh|1055.05585262/3600|БТЕ в час|BTU per hour|БТЕ/ч|BTU/h|btuh', 'kcalh|4184/3600|Килокалория в час|Kilocalorie per hour|ккал/ч|kcal/h|ккал/час'],
  angle: [
    'deg|1|Градус|Degree|°|°|градус* deg degree*', 'rad|57.29577951308232087679815481410517|Радиан|Radian|рад|rad|радиан* radian*', 'grad|0.9|Град|Gradian|град|gon|gradian*', 'arcmin|1/60|Угловая минута|Arcminute|′|′|углов*_минут* arcminute* arcmin минут*', 'arcsec|1/3600|Угловая секунда|Arcsecond|″|″|углов*_секунд* arcsecond* arcsec секунд*', 'turn|360|Оборот|Turn|об.|turn|оборот* turns'],
  fuel: [
    'lkm|100|Литр на 100 км|Litre per 100 km|л/100 км|L/100 km|л/100км л_на_100_км литр*_на_100* литр*_на_сотню l/100km l_per_100_km lit*_per_100*', 'kml|1|Километр на литр|Kilometre per litre|км/л|km/L|километр*_на_литр* kmpl', 'mpg|1.609344/3.785411784|Миля на галлон (США)|Mile per gallon (US)|миль/галлон|mpg (US)|mpg мил*_на_галлон* mile*_per_gallon*', 'mpguk|1.609344/4.54609|Миля на галлон (Великобритания)|Mile per gallon (UK)|миль/англ. галлон|mpg (UK)|uk_mpg']
}

const factor = (text: string) => { const [top, bottom = '1'] = text.split('/'); return divide(parseDecimal(top), parseDecimal(bottom)) }
const offsets: Record<string, string> = {degc: '273.15', degf: '45967/180', k: '0', degr: '0'}

export const groups = Object.keys(table)
export const units: Unit[] = groups.flatMap(group => table[group].map(row => {
  const [id, size, ru, en, signRu, signEn, names] = row.split('|')
  return {id, group, titles: [ru, en], signs: [signRu, signEn], factor: factor(size), offset: offsets[id] ? factor(offsets[id]) : undefined, inverse: id === 'lkm', names: names.split(' ').filter(Boolean).map(name => name.replaceAll('_', ' '))} as Unit
}))
export const unit = (id: string) => units.find(item => item.id === id)

export function convert(value: Rational, from: Unit, to: Unit): Rational | undefined {
  if (from.group !== to.group || (from.inverse || to.inverse) && from !== to && value.n <= 0n) return undefined
  const base = from.inverse ? divide(from.factor, value.n ? value : rational(1n)) : add(multiply(value, from.factor), from.offset ?? rational(0n))
  if (from === to) return value
  if (from.group === 'temperature' && base.n < 0n) return undefined
  return to.inverse ? divide(to.factor, base) : divide(subtract(base, to.offset ?? rational(0n)), to.factor)
}

const plain = (text: string) => text.trim().replace(/\s+/g, ' ').replace(/·/g, '*').replace(/ ?\/ ?/g, '/').replace(/\.$/, '')
const powers = (text: string) => text
  .replace(/^(?:квадратн\S*|square|кв\.?|sq\.?) ?(.+)$/i, '$1²').replace(/^(?:кубическ\S*|cubic|куб\.?|cu\.?) (.+)$/i, '$1³').replace(/\^?([23])$/, power => power.endsWith('2') ? '²' : '³')

interface Form {unit: Unit, exact?: string, start?: RegExp}
const forms: Form[] = units.flatMap(item => [...item.signs, ...item.titles.map(title => title.replace(/ \(.*/, '')), ...item.names].map((name, index) => {
  const text = plain(name)
  if (index < 4 || !/[\p{L}.]\*/u.test(text) || /^(вт|квт)\*ч$/i.test(text)) return {unit: item, exact: text}
  return {unit: item, start: new RegExp('^' + text.replace(/[.\\/()+?^$]/g, '\\$&').replaceAll('*', '\\p{L}*') + '$', 'iu')}
}))

const prefixed = /^[mм](?:w|вт|m|м|g|г|pa|па|j|дж|l|л|s|с|bar|бар|cal|кал)[²³]?$/i
const sameSize = (known: string, wanted: string) => !prefixed.test(known) || known[0] === wanted[0] && (known === wanted || !/^\p{Lu}\p{Ll}/u.test(known))

export function findUnits(text: string): Unit[] {
  const name = plain(text)
  if (!name || name.length > 60) return []
  const search = (wanted: string) => {
    const same = forms.filter(form => form.exact === wanted).map(form => form.unit)
    const lower = wanted.toLowerCase()
    return [...same, ...forms.filter(form => form.exact?.toLowerCase() === lower && sameSize(form.exact, wanted) || form.start?.test(wanted)).map(form => form.unit)]
  }
  const found = search(name)
  const powered = powers(name)
  if (powered !== name) {
    found.push(...search(powered))
    const base = search(powered.slice(0, -1)).filter(item => item.group === 'length')
    for (const item of base) found.push(...units.filter(other => other.id === item.id + (powered.endsWith('²') ? '2' : '3')))
  }
  return [...new Set(found)]
}

const amount = /^([+\-−–]?\s*(?:\d{1,3}(?:[ \u00a0]\d{3})+(?!\d)|\d+)?(?:[.,]\d+)?(?:e[+-]?\d{1,3})?)(.*)$/iu
const readAmount = (text: string): {value: Rational, rest: string} | undefined => {
  const found = amount.exec(text.trim())
  const digits = found?.[1].replace(/[\s\u00a0]/g, '').replace(/[−–]/, '-').replace(',', '.') ?? ''
  if (!found || !/\d/.test(digits) || /^\s*[\d.,]/.test(found[2])) return undefined
  return {value: parseDecimal(digits), rest: found[2].trim()}
}

export function readNumber(text: string): Rational | undefined {
  const found = readAmount(text)
  return found && !found.rest ? found.value : undefined
}

function quantity(text: string): {value: Rational, unit: Unit}[] {
  const first = readAmount(text)
  if (!first || !first.rest) return []
  const whole = findUnits(first.rest).map(item => ({value: first.value, unit: item}))
  if (whole.length) return whole
  const parts = [...first.rest.matchAll(/[\s\p{L}'"](?=\d)/gu)]
  for (const part of parts) {
    const at = part.index + 1
    const left = findUnits(first.rest.slice(0, at)), right = quantity(first.rest.slice(at))
    for (const item of left) for (const other of right) {
      if (item.group !== other.unit.group || item.inverse || other.unit.inverse || item.offset || other.value.n < 0n) continue
      const more = convert(other.value, other.unit, item)
      if (more) return [{value: first.value.n < 0n ? subtract(first.value, more) : add(first.value, more), unit: item}]
    }
  }
  return []
}

export function parsePhrase(source: string): Phrase | undefined {
  const text = source.trim().replace(/\?$/, '').replace(/\s+/g, ' ').slice(0, 200)
  const turned = /^(?:сколько|how many) (.+?) (?:в|in|are in|is) (.+)$/i.exec(text)
  if (turned) {
    const other = parsePhrase(`${turned[2]} → ${turned[1]}`)
    if (other?.to) return other
  }
  const splits = [...text.matchAll(/ (?:в|во|to|in|into|as)(?= )|\s*(?:=|->|→|⇒)\s*/giu)].reverse()
  for (const split of splits) {
    const left = quantity(text.slice(0, split.index)), right = findUnits(text.slice(split.index + split[0].length))
    for (const from of left) {
      const to = right.find(item => item.group === from.unit.group)
      if (to) return {value: from.value, from: from.unit, to}
    }
  }
  const [only] = quantity(text)
  return only && {value: only.value, from: only.unit}
}

export function mismatched(text: string): boolean {
  const found = /^(.+?)(?: (?:в|во|to|in|into|as) |\s*(?:=|->|→|⇒)\s*)(.+)$/iu.exec(text.trim())
  return !!found && quantity(found[1]).length > 0 && findUnits(found[2]).length > 0
}
