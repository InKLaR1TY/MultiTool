export interface View {first: number, last: number}

export function visibleRows(scroll: number, height: number, row: number, count: number, extra = 8): View {
  const first = Math.max(0, Math.min(count, Math.floor(scroll / row) - extra))
  return {first, last: Math.max(first, Math.min(count, Math.ceil((scroll + height) / row) + extra))}
}

export function range<R>(rows: R[], from: number, to: number): R[] {
  return rows.slice(Math.min(from, to), Math.max(from, to) + 1)
}
