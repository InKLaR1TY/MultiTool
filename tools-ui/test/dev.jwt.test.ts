import {beforeEach, describe, expect, it} from 'vitest'
import {createPublicKey, createSign, createHmac, generateKeyPairSync, constants} from 'node:crypto'
import {selectLanguage} from '../../studio-ui/src/i18n'
import {JwtError, moments, publicKeyBytes, readToken, verifyToken} from '../src/dev-jwt'
import {duration, relative} from '../src/time-words'

const url = (value: unknown) => Buffer.from(typeof value === 'string' ? value : JSON.stringify(value)).toString('base64url')
const hs = (algorithm: string, secret: string | Buffer, payload: unknown = {sub: '1'}) => {
  const body = `${url({alg: algorithm, typ: 'JWT'})}.${url(payload)}`
  return `${body}.${createHmac('sha' + algorithm.slice(2), secret).update(body).digest('base64url')}`
}
const code = async (work: () => unknown) => {
  try { await work() } catch (error) { if (error instanceof JwtError) return error.code }
  return undefined
}
beforeEach(() => selectLanguage('ru'))

describe('jwt', () => {
  it('reads a token without losing long numbers', () => {
    const token = readToken(`Authorization: Bearer ${url({alg: 'HS256'})}.${url('{"id":12345678901234567890,"имя":"Ёж"}')}.AA`)
    expect(token.payload).toBe('{\n  "id": 12345678901234567890,\n  "имя": "Ёж"\n}')
  })

  it.each(['HS256', 'HS384', 'HS512'])('checks %s', async algorithm => {
    expect(await verifyToken(readToken(hs(algorithm, 'секрет')), 'секрет')).toBe(true)
    expect(await verifyToken(readToken(hs(algorithm, 'секрет')), 'other')).toBe(false)
    expect(await verifyToken(readToken(hs(algorithm, Buffer.from('AAEC', 'base64'))), 'AAEC', 'base64')).toBe(true)
  })

  it('notices a changed payload', async () => {
    const parts = hs('HS256', 'k').split('.')
    expect(await verifyToken(readToken([parts[0], url({sub: '2'}), parts[2]].join('.')), 'k')).toBe(false)
  })

  it('checks RSA and EC signatures with PEM and JWK keys', async () => {
    const rsa = generateKeyPairSync('rsa', {modulusLength: 2048}), ec = generateKeyPairSync('ec', {namedCurve: 'P-256'})
    const sign = (algorithm: string, options: object) => {
      const body = `${url({alg: algorithm})}.${url({a: 1})}`
      return `${body}.${createSign('sha256').update(body).sign(options as never).toString('base64url')}`
    }
    const rs = readToken(sign('RS256', {key: rsa.privateKey})), es = readToken(sign('ES256', {key: ec.privateKey, dsaEncoding: 'ieee-p1363'}))
    const ps = readToken(sign('PS256', {key: rsa.privateKey, padding: constants.RSA_PKCS1_PSS_PADDING, saltLength: 32}))
    const spki = rsa.publicKey.export({type: 'spki', format: 'pem'}) as string, pkcs = rsa.publicKey.export({type: 'pkcs1', format: 'pem'}) as string
    const curve = ec.publicKey.export({type: 'spki', format: 'pem'}) as string
    expect(await verifyToken(rs, spki)).toBe(true)
    expect(await verifyToken(rs, pkcs)).toBe(true)
    expect(await verifyToken(ps, spki)).toBe(true)
    expect(await verifyToken(es, curve)).toBe(true)
    expect(await verifyToken(es, JSON.stringify(ec.publicKey.export({format: 'jwk'})))).toBe(true)
    expect(await verifyToken(rs, generateKeyPairSync('rsa', {modulusLength: 2048}).publicKey.export({type: 'spki', format: 'pem'}) as string)).toBe(false)
    expect(await code(() => verifyToken(rs, curve))).toBe('key_kind')
    expect(await code(() => verifyToken(rs, rsa.privateKey.export({type: 'pkcs8', format: 'pem'}) as string))).toBe('private')
    expect(await code(() => verifyToken(readToken(hs('HS256', spki)), spki))).toBe('mixed')
  })

  it('takes the key out of a certificate', () => {
    const pem = `-----BEGIN CERTIFICATE-----
MIIBtjCCAVugAwIBAgITBmyf1XSXNmY/Owua2eiedgPySjAKBggqhkjOPQQDAjA5
MQswCQYDVQQGEwJVUzEPMA0GA1UEChMGQW1hem9uMRkwFwYDVQQDExBBbWF6b24g
Um9vdCBDQSAzMB4XDTE1MDUyNjAwMDAwMFoXDTQwMDUyNjAwMDAwMFowOTELMAkG
A1UEBhMCVVMxDzANBgNVBAoTBkFtYXpvbjEZMBcGA1UEAxMQQW1hem9uIFJvb3Qg
Q0EgMzBZMBMGByqGSM49AgEGCCqGSM49AwEHA0IABCmXp8ZBf8ANm+gBG1bG8lKl
ui2yEujSLtf6ycXYqm0fc4E7O5hrOXwzpcVOho6AF2hiRVd9RFgdszflZwjrZt6j
QjBAMA8GA1UdEwEB/wQFMAMBAf8wDgYDVR0PAQH/BAQDAgGGMB0GA1UdDgQWBBSr
ttvXBp43rDCGB5Fwx5zEGbF4wDAKBggqhkjOPQQDAgNJADBGAiEA4IWSoxe3jfkr
BqWTrBqYaGFy+uGh0PsceGCmQ5nFuMQCIQCcAu/xlJyzlvnrxir4tiz+OpAUFteM
YyRIHN8wfdVoOw==
-----END CERTIFICATE-----`
    const expected = createPublicKey(pem).export({type: 'spki', format: 'der'})
    expect(Buffer.from(publicKeyBytes(pem)).equals(expected)).toBe(true)
  })

  it('explains what is wrong', async () => {
    expect(await code(() => readToken('abc'))).toBe('shape')
    expect(await code(() => readToken('a.b.c.d.e'))).toBe('encrypted')
    expect(await code(() => readToken(`${url('[1]')}.${url({})}.`))).toBe('json')
    expect(await code(() => readToken('a*.b.c'))).toBe('part')
    expect(await code(() => verifyToken(readToken(`${url({alg: 'none'})}.${url({})}.`), 'x'))).toBe('none')
    expect(await code(() => verifyToken(readToken(`${url({alg: 'EdDSA'})}.${url({})}.`), 'x'))).toBe('algorithm')
  })

  it('tells the times', () => {
    expect(moments({exp: 10, iat: 5, nbf: '7'}, 6000)).toEqual([{claim: 'iat', time: 5000, state: 'past'}, {claim: 'exp', time: 10000, state: 'future'}])
    expect(relative(0, 5 * 60000)).toBe('5 минут назад')
    expect(relative(86400000, 0)).toBe('завтра')
    expect(duration(90061000)).toBe('1 день 1 час 1 минута 1 секунда')
    expect(duration(0)).toBe('0 секунд')
  })
})
