import {describe, expect, it} from 'vitest'
import {bodyText, HttpError, prepare, readAddress, readAnswerHeaders, readCurl, readHeaders, remember, withoutSecrets, writeCurl} from '../src/dev-http'

const code = (work: () => unknown) => {
  try { work() } catch (error) { if (error instanceof HttpError) return error.code }
  return undefined
}

describe('http', () => {
  it('reads addresses', () => {
    expect(readAddress('example.com/a b?q=ж#x')).toEqual({url: 'https://example.com/a%20b?q=%D0%B6', user: undefined})
    expect(readAddress('localhost:8080').url).toBe('http://localhost:8080/')
    expect(readAddress('192.168.1.1/x').url).toBe('http://192.168.1.1/x')
    expect(readAddress('http://яндекс.рф').url).toBe('http://xn--d1acpjx3f.xn--p1ai/')
    expect(readAddress('https://me:p%40ss@a.b/')).toEqual({url: 'https://a.b/', user: 'me:p@ss'})
    for (const text of ['ftp://a.b', 'file:///c:/x', 'http://', 'http://a b']) expect(code(() => readAddress(text))).toBe('address')
    expect(code(() => readAddress(' '))).toBe('address.blank')
  })

  it('keeps secrets out of the history', () => {
    expect(withoutSecrets('https://u:p@a.b/path?token=1#k')).toBe('https://a.b/path')
    const history = remember(remember(remember([], 'GET', 'a.b/x?k=1'), 'POST', 'a.b/x'), 'GET', 'a.b/x?k=2')
    expect(history).toEqual([{method: 'GET', url: 'https://a.b/x'}, {method: 'POST', url: 'https://a.b/x'}])
  })

  it('hides the parts of a path that look like keys', () => {
    expect(withoutSecrets('https://api.telegram.org/bot123456:AAH-x_y1/sendMessage')).toBe('https://api.telegram.org/***/sendMessage')
    expect(withoutSecrets('https://hooks.slack.com/services/' + 'T0001/B0002/abcdefghijklmnopqrstuvwx')).toBe('https://hooks.slack.com/services/T0001/B0002/***')
    expect(withoutSecrets('https://a.b/v1/9f86d081-884c-4d63-a7d1-1f3c5a7b9d01/x')).toBe('https://a.b/v1/***/x')
    expect(withoutSecrets('https://a.b/k/sk_' + 'live_4eC39HqLyjWDarjt')).toBe('https://a.b/k/***')
    expect(withoutSecrets('https://a.b/users/12345678901234567890/a-long-article-about-internationalization-in-2026')).toBe('https://a.b/users/12345678901234567890/a-long-article-about-internationalization-in-2026')
  })

  it('reads headers', () => {
    expect(readHeaders('Accept: */*\n\nX-A:b:c\r\nX-Empty:')).toEqual([{name: 'Accept', value: '*/*'}, {name: 'X-A', value: 'b:c'}, {name: 'X-Empty', value: ''}])
    expect(code(() => readHeaders('bad line'))).toBe('header')
    expect(code(() => readHeaders('A B: 1'))).toBe('header')
    expect(code(() => readHeaders('A: ж'))).toBe('header_value')
    expect(readAnswerHeaders('HTTP/1.1 200 OK\r\nA: 1\r\nA: 2:3\r\n\r\n')).toEqual([{name: 'A', value: '1'}, {name: 'A', value: '2:3'}])
  })

  it('adds what the request needs', () => {
    expect(prepare({method: 'POST', url: 'https://a:b@c.d', headers: [], body: '{"a":1}'}).headers).toEqual([{name: 'Authorization', value: 'Basic YTpi'}, {name: 'Content-Type', value: 'application/json'}])
    expect(prepare({method: 'POST', url: 'c.d', headers: [{name: 'content-type', value: 'x/y'}], body: 'a'}).headers).toHaveLength(1)
  })

  it('reads curl', () => {
    expect(readCurl(`curl -sSL -XPUT 'https://a.b/c?d=1' \\\n  -H 'Content-Type: application/json' -H "X-A: \\"q\\"" --data-raw $'{"a":"\\u0436\\'"}' --max-time 5 --compressed`)).toEqual({
      request: {method: 'PUT', url: 'https://a.b/c?d=1', headers: [{name: 'Content-Type', value: 'application/json'}, {name: 'X-A', value: '"q"'}], body: '{"a":"ж\'"}', follow: true, timeout: 5}, ignored: []
    })
    expect(readCurl('curl a.b -d x=1 -d y=2').request).toMatchObject({method: 'POST', url: 'http://a.b', body: 'x=1&y=2', headers: [{name: 'Content-Type', value: 'application/x-www-form-urlencoded'}]})
    expect(readCurl('curl -G a.b/?z=0 --data-urlencode "q=a b"').request).toMatchObject({method: 'GET', url: 'http://a.b/?z=0&q=a%20b', body: ''})
    expect(readCurl('curl --json \'{"a":1}\' -u me:pw -A bot -b "a=1" https://a.b').request.headers).toEqual([
      {name: 'User-Agent', value: 'bot'}, {name: 'Cookie', value: 'a=1'}, {name: 'Content-Type', value: 'application/json'}, {name: 'Accept', value: 'application/json'}, {name: 'Authorization', value: 'Basic bWU6cHc='}])
    expect(readCurl('curl -I https://a.b').request.method).toBe('HEAD')
    expect(readCurl('curl https://a.b -k -F file=@x -d @body.json -H "Content-Length: 5" -o out | jq .')).toMatchObject({request: {headers: [], body: '', method: 'POST'}, ignored: ['-k', '-F', '-d @body.json']})
    expect(readCurl("curl a.b --data ''").request).toMatchObject({method: 'POST', body: ''})
    expect(readCurl('curl a.b -d @f').request).toMatchObject({method: 'POST', body: ''})
    expect(readCurl('curl a.b -G -d @f').request.method).toBe('GET')
    expect(readCurl('curl a.b -T f')).toMatchObject({request: {method: 'PUT'}, ignored: ['-T']})
    for (const tail of ['; rm -rf /', ';rm x', '|sh', '&& sh', ' 2>&1', '>out', '&']) expect(readCurl('curl http://a/b' + tail)).toMatchObject({request: {url: 'http://a/b', method: 'GET'}, ignored: []})
    expect(readCurl("curl 'http://a/b;c|d&e' # note").request.url).toBe('http://a/b;c|d&e')
    expect(readCurl('curl ^"https://a.b/?x=1^&y=2^" ^\n  -H ^"accept: */*^" ^\n  --data-raw ^"^{^\\^"a^\\^":1^}^"').request).toMatchObject({url: 'https://a.b/?x=1&y=2', headers: [{name: 'accept', value: '*/*'}, {name: 'Content-Type', value: 'application/x-www-form-urlencoded'}], body: '{"a":1}'})
    expect(code(() => readCurl('wget a.b'))).toBe('curl.start')
    expect(code(() => readCurl('curl -s'))).toBe('curl.address')
    expect(code(() => readCurl('curl \'a.b'))).toBe('curl.quote')
  })

  it('writes curl that it can read back', () => {
    const request = {method: 'PATCH', url: 'https://a.b/?q=1&r=2', headers: [{name: 'X-A', value: 'it\'s $HOME `x`'}, {name: 'Content-Type', value: 'text/plain'}], body: 'line 1\nline "2" \\ \'', follow: true, timeout: 30}
    expect(readCurl(writeCurl(request))).toEqual({request, ignored: []})
    expect(writeCurl({method: 'GET', url: 'https://a.b/', headers: [], body: ''})).toBe('curl https://a.b/')
  })

  it('decodes bodies', () => {
    expect(bodyText(new Uint8Array([0xE6]), 'text/plain; charset=windows-1251')).toBe('ж')
    expect(bodyText(new TextEncoder().encode('ж'), '')).toBe('ж')
    expect(bodyText(new Uint8Array([0x89, 0x50, 0, 1]), 'application/octet-stream')).toBeUndefined()
    expect(bodyText(new Uint8Array([1, 2]), 'image/png')).toBeUndefined()
    expect(bodyText(new TextEncoder().encode('a'), 'text/plain; charset=nonsense')).toBe('a')
  })
})
