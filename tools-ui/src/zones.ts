export interface Cells {columns: number, rows: number, column: number, row: number, column_span: number, row_span: number}
export interface Layout {id: string, zones: Cells[]}

const cell = (columns: number, rows: number, column: number, row: number, column_span = 1, row_span = 1): Cells => ({columns, rows, column, row, column_span, row_span})
const even = (columns: number, rows: number) => Array.from({length: columns * rows}, (_, index) => cell(columns, rows, index % columns, Math.floor(index / columns)))

export const layouts: Layout[] = [
  {id: 'halves', zones: even(2, 1)},
  {id: 'rows', zones: even(1, 2)},
  {id: 'thirds', zones: even(3, 1)},
  {id: 'quarters', zones: even(2, 2)},
  {id: 'wide_left', zones: [cell(3, 1, 0, 0, 2), cell(3, 1, 2, 0)]},
  {id: 'wide_right', zones: [cell(3, 1, 0, 0), cell(3, 1, 1, 0, 2)]},
  {id: 'centre', zones: [cell(10, 10, 2, 1, 6, 8)]},
  {id: 'full', zones: [cell(1, 1, 0, 0)]}
]

export function between(columns: number, rows: number, from: number, to: number): Cells {
  const [left, right] = [from % columns, to % columns].sort((a, b) => a - b)
  const [top, bottom] = [Math.floor(from / columns), Math.floor(to / columns)].sort((a, b) => a - b)
  return cell(columns, rows, left, top, right - left + 1, bottom - top + 1)
}

export const covers = (zone: Cells, index: number) => {
  const column = index % zone.columns, row = Math.floor(index / zone.columns)
  return column >= zone.column && column < zone.column + zone.column_span && row >= zone.row && row < zone.row + zone.row_span
}

export function step(columns: number, rows: number, index: number, key: string): number {
  const column = index % columns, row = Math.floor(index / columns)
  const moves: Record<string, [number, number]> = {ArrowLeft: [-1, 0], ArrowRight: [1, 0], ArrowUp: [0, -1], ArrowDown: [0, 1]}
  const [x, y] = moves[key] ?? [0, 0]
  return Math.max(0, Math.min(rows - 1, row + y)) * columns + Math.max(0, Math.min(columns - 1, column + x))
}
