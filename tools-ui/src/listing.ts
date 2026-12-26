import {dateParts, nameOf} from './filenames'

export interface Line {name: string, level: number, directory: boolean, size: number, files: number, modified: number, created: number}
export const columns = ['size', 'modified', 'created', 'files'] as const
export type ListColumn = typeof columns[number]
export interface ListOptions {columns: ListColumn[], titles: Record<ListColumn | 'name' | 'type' | 'folder' | 'file', string>, size(value: number): string, comma: boolean, heading: string}

const time = (value: number) => dateParts(new Date(value), 'YYYY-MM-DD HH:mm:ss')
const shown = (line: Line, column: ListColumn, size: (value: number) => string) => column === 'size' ? size(line.size) : column === 'files' ? line.directory ? String(line.files) : '' : time(line[column])
const escaped = (text: string) => text.replace(/[&<>"]/g, mark => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;'})[mark]!)

export function asText(lines: Line[], options: ListOptions) {
  return [options.heading, ...lines.map(line => {
    const more = options.columns.map(column => shown(line, column, options.size)).filter(Boolean).join(', ')
    return '  '.repeat(line.level + 1) + nameOf(line.name) + (line.directory ? '\\' : '') + (more && `  (${more})`)
  })].join('\r\n') + '\r\n'
}

export function asCsv(lines: Line[], options: ListOptions) {
  const mark = options.comma ? ',' : ';'
  const cell = (text: string) => {
    const safe = /^[=+\-@\t\r]/.test(text) ? "'" + text : text
    return /[",;\r\n\t]/.test(safe) ? `"${safe.replace(/"/g, '""')}"` : safe
  }
  const rows = lines.map(line => [line.name, options.titles[line.directory ? 'folder' : 'file'], ...options.columns.map(column => shown(line, column, String))])
  return [[options.titles.name, options.titles.type, ...options.columns.map(column => options.titles[column])], ...rows].map(row => row.map(cell).join(mark)).join('\r\n') + '\r\n'
}

export function asJson(lines: Line[], options: ListOptions) {
  return JSON.stringify({folder: options.heading, items: lines.map(line => ({
    path: line.name, directory: line.directory,
    ...Object.fromEntries(options.columns.filter(column => column !== 'files' || line.directory).map(column => [column, column === 'size' || column === 'files' ? line[column] : new Date(line[column]).toISOString()]))
  }))}, undefined, 2) + '\n'
}

export function asHtml(lines: Line[], options: ListOptions) {
  const right = (column: ListColumn) => column === 'size' || column === 'files' ? ' class="right"' : ''
  return `<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>${escaped(options.heading)}</title>
<style>
body { font: 14px "Segoe UI", sans-serif; margin: 24px; }
h1 { font-size: 18px; }
table { border-collapse: collapse; }
th, td { text-align: left; padding: 3px 12px 3px 0; border-bottom: 1px solid #ddd; white-space: nowrap; }
.right { text-align: right; }
.folder { font-weight: 600; }
</style>
</head>
<body>
<h1>${escaped(options.heading)}</h1>
<table>
<tr><th>${escaped(options.titles.name)}</th>${options.columns.map(column => `<th${right(column)}>${escaped(options.titles[column])}</th>`).join('')}</tr>
${lines.map(line => `<tr><td style="padding-left: ${line.level * 20}px"${line.directory ? ' class="folder"' : ''}>${escaped(nameOf(line.name))}</td>${options.columns.map(column => `<td${right(column)}>${escaped(shown(line, column, options.size))}</td>`).join('')}</tr>`).join('\n')}
</table>
</body>
</html>
`
}
