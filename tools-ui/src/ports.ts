import {matches} from './system'

export interface Port {protocol: string, local: string, port: number, remote: string, remote_port: number, state: string, pid: number, name: string, path: string, started: string}

export const endpoint = (address: string, port: number) => address ? `${address.includes(':') ? `[${address}]` : address}:${port}` : ''
export const portKey = (item: Port) => [item.protocol, item.local, item.port, item.remote, item.remote_port, item.pid].join('|')

export function findPorts(items: Port[], search: string, listening: boolean): Port[] {
  const port = /^:?(\d{1,5})$/.exec(search)?.[1]
  return items.filter(item => (!listening || item.state === 'listen') &&
    (port ? item.port === Number(port) || item.remote_port === Number(port) : matches(search, item.name, item.protocol, String(item.pid), endpoint(item.local, item.port), endpoint(item.remote, item.remote_port))))
}
