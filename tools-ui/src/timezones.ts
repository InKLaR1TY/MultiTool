const places = `Europe/Kaliningrad|Калининград|Kaliningrad
Europe/Moscow|Москва|Moscow
Europe/Samara|Самара|Samara
Asia/Yekaterinburg|Екатеринбург|Yekaterinburg
Asia/Omsk|Омск|Omsk
Asia/Novosibirsk|Новосибирск|Novosibirsk
Asia/Krasnoyarsk|Красноярск|Krasnoyarsk
Asia/Irkutsk|Иркутск|Irkutsk
Asia/Yakutsk|Якутск|Yakutsk
Asia/Vladivostok|Владивосток|Vladivostok
Asia/Magadan|Магадан|Magadan
Asia/Kamchatka|Петропавловск-Камчатский|Petropavlovsk-Kamchatsky
UTC|UTC|UTC
Europe/London|Лондон|London
Europe/Lisbon|Лиссабон|Lisbon
Europe/Paris|Париж|Paris
Europe/Berlin|Берлин|Berlin
Europe/Madrid|Мадрид|Madrid
Europe/Rome|Рим|Rome
Europe/Warsaw|Варшава|Warsaw
Europe/Helsinki|Хельсинки|Helsinki
Europe/Minsk|Минск|Minsk
Europe/Kiev|Киев|Kyiv
Europe/Belgrade|Белград|Belgrade
Europe/Athens|Афины|Athens
Europe/Istanbul|Стамбул|Istanbul
Asia/Tbilisi|Тбилиси|Tbilisi
Asia/Yerevan|Ереван|Yerevan
Asia/Baku|Баку|Baku
Asia/Jerusalem|Иерусалим|Jerusalem
Africa/Cairo|Каир|Cairo
Africa/Johannesburg|Йоханнесбург|Johannesburg
Asia/Dubai|Дубай|Dubai
Asia/Tashkent|Ташкент|Tashkent
Asia/Almaty|Алматы|Almaty
Asia/Bishkek|Бишкек|Bishkek
Asia/Kolkata|Дели|Delhi
Asia/Bangkok|Бангкок|Bangkok
Asia/Jakarta|Джакарта|Jakarta
Asia/Singapore|Сингапур|Singapore
Asia/Hong_Kong|Гонконг|Hong Kong
Asia/Shanghai|Пекин|Beijing
Asia/Seoul|Сеул|Seoul
Asia/Tokyo|Токио|Tokyo
Australia/Sydney|Сидней|Sydney
Pacific/Auckland|Окленд|Auckland
America/Sao_Paulo|Сан-Паулу|São Paulo
America/Argentina/Buenos_Aires|Буэнос-Айрес|Buenos Aires
America/New_York|Нью-Йорк|New York
America/Toronto|Торонто|Toronto
America/Chicago|Чикаго|Chicago
America/Mexico_City|Мехико|Mexico City
America/Denver|Денвер|Denver
America/Los_Angeles|Лос-Анджелес|Los Angeles
America/Anchorage|Анкоридж|Anchorage
Pacific/Honolulu|Гонолулу|Honolulu`.split('\n').map(line => line.split('|'))

export function validZone(zone: unknown): zone is string {
  try { return typeof zone === 'string' && !!zone && !!new Intl.DateTimeFormat('en', {timeZone: zone}) } catch { return false }
}

export function zoneName(zone: string, language: 'ru' | 'en'): string {
  const known = places.find(([id]) => id === zone)
  const plain = /^Etc\/GMT([+-])(\d+)$/.exec(zone)
  if (plain) return `UTC${plain[1] === '-' ? '+' : '−'}${plain[2]}`
  return known ? known[language === 'ru' ? 1 : 2] : zone.split('/').slice(1).reverse().join(', ').replaceAll('_', ' ') || zone
}

export function zoneChoices(language: 'ru' | 'en'): [string, string][] {
  const known = places.map(([id]) => [id, zoneName(id, language)] as [string, string]).sort((a, b) => a[1].localeCompare(b[1], language))
  const others = Intl.supportedValuesOf('timeZone').filter(id => !id.startsWith('Etc/') && !places.some(place => place[0] === id)).map(id => [id, id.replaceAll('_', ' ')] as [string, string])
  return [...known, ...others]
}
