import {describe, expect, it} from 'vitest'
import {PlaceError} from '../src/dev-json'
import {arrangeSql, formatSql, minifySql, sqlTokens, type Dialect} from '../src/dev-sql'

const format = (text: string, dialect: Dialect = 'standard') => formatSql(sqlTokens(text, dialect), {dialect, letters: 'upper', indent: '  '})
const minify = (text: string, dialect: Dialect = 'standard', comments = true) => minifySql(sqlTokens(text, dialect), {dialect, letters: 'keep'}, comments)
const failure = (text: string, dialect: Dialect = 'standard') => {
  try { sqlTokens(text, dialect) } catch (error) { if (error instanceof PlaceError) return [error.code, error.offset] }
  return undefined
}
const missed = new Set<string>()
const essence = (text: string, dialect: Dialect) => sqlTokens(text, dialect).filter(token => token.kind !== 'line' && token.kind !== 'block').map(token => token.word || token.text)

describe('sql', () => {
  it('lays out a query', () => {
    expect(format("select a.id, count(*) as n from users a left join orders o on o.user_id=a.id and o.sum>-1 where a.name='from  x' and (a.age between 1 and 5 or a.city in (select id from cities)) group by a.id having count(*)>1 order by n desc limit 10"))
      .toBe(`SELECT
  a.id,
  count(*) AS n
FROM users a
LEFT JOIN orders o ON o.user_id = a.id
  AND o.sum > -1
WHERE
  a.name = 'from  x'
  AND (
    a.age BETWEEN 1 AND 5
    OR a.city IN (
      SELECT
        id
      FROM cities
    )
  )
GROUP BY
  a.id
HAVING
  count(*) > 1
ORDER BY
  n DESC
LIMIT 10`)
  })

  it('lays out CTE, INSERT, UPDATE, CASE and CREATE', () => {
    expect(format('with a as (select 1), b as (select 2) select * from a union all select * from b')).toBe(`WITH a AS (
  SELECT
    1
),
b AS (
  SELECT
    2
)
SELECT
  *
FROM a
UNION ALL
SELECT
  *
FROM b`)
    expect(format('insert into t (a,b) values (1,2),(3,4); update t set a=1,b=b+1 where id=3')).toBe(`INSERT INTO t (a, b)
VALUES
  (1, 2),
  (3, 4);

UPDATE t
SET
  a = 1,
  b = b+1
WHERE
  id = 3`)
    expect(format('create table t (id int primary key, sum decimal(10,2) default 0, u int references u(id) on delete set null)')).toBe(`CREATE TABLE t (
  id INT PRIMARY KEY,
  sum DECIMAL(10, 2) DEFAULT 0,
  u INT REFERENCES u(id) ON DELETE SET NULL
)`)
    expect(format("select case when a=1 then 'aaaaaaaaaaaaaaaaaaaaaaaa' when a=2 then 'bbbbbbbbbbbbbbbbbbbbbbbbbbbb' else 'c' end x, case a when 1 then 2 end from t")).toBe(`SELECT
  CASE
    WHEN a = 1 THEN 'aaaaaaaaaaaaaaaaaaaaaaaa'
    WHEN a = 2 THEN 'bbbbbbbbbbbbbbbbbbbbbbbbbbbb'
    ELSE 'c'
  END x,
  CASE a WHEN 1 THEN 2 END
FROM t`)
  })

  const samples: [string, Dialect][] = [
    ["select 'it''s -- no', \"Select\", $$ body; select $$, $fn$ a $$ b $fn$ from t -- tail 'x\nwhere x::text ~* 'a' and j->>'k' = :order", 'standard'],
    ["select e'a\\'b', q'[it's]', extract(year from d), a is distinct from b, arr[1] /* a /* b */ c */ from s.\"T\"", 'standard'],
    ["select `from`, 'it\\'s', \"a\\\"b\" # c\nfrom t where a=1 -- x\n and b=2--1", 'mysql'],
    ["select top 5 [group by], N'x', @from from #t with (nolock) where a=1\ngo\nselect 2\nGO\n", 'tsql'],
    ['insert into t select 1 on conflict (a) do update set b=1; begin; delete from t where a=?; commit;', 'standard'],
    ['select {{ from }}, ${where}, a - -1, a/ /* x */ b, 1.5e-3, .5, t.1a from t', 'standard']
  ]
  it.each(samples)('never changes the meaning of %s', (text, dialect) => {
    const pretty = format(text, dialect), short = minify(text, dialect), bare = minify(text, dialect, false)
    expect(essence(pretty, dialect)).toEqual(essence(text, dialect))
    expect(essence(short, dialect)).toEqual(essence(text, dialect))
    expect(essence(bare, dialect)).toEqual(essence(text, dialect))
    expect(format(pretty, dialect)).toBe(pretty)
    expect(pretty).not.toMatch(/[ \t]\n/)
    if (dialect !== 'tsql') expect(bare).not.toContain('\n')
  })

  it('leaves quoted text, comments and names alone', () => {
    const pretty = format(samples[0][0])
    for (const part of ["'it''s -- no'", '"Select"', '$$ body; select $$', '$fn$ a $$ b $fn$', "-- tail 'x", ':order']) expect(pretty).toContain(part)
    expect(format('select t.order, t.from as date from t')).toContain('t.order')
    expect(format("select 'a  \n b'")).toContain("'a  \n b'")
    expect(format('select x as value')).toContain('AS value')
  })

  it('turns line comments into block ones in one line', () => {
    expect(minify('select 1 -- one */ x\n, 2')).toBe('select 1 /* one * / x */, 2')
    expect(minify('select/*+ hint */ 1 /* x */ + 2', 'standard', false)).toBe('select /*+ hint */ 1 + 2')
  })

  const both = (text: string, dialect: Dialect, letters: 'upper' | 'keep' = 'upper') => [false, true].map(short => {
    const {output, kept} = arrangeSql(text, {dialect, letters, indent: '  ', minify: short, comments: true})
    expect(kept).toBe(false)
    return output
  })

  it('keeps operators whole', () => {
    const text = "SELECT a <+> b, a <~> b, a <-> b, a <#> b, a ~>=~ b, a ?| b, a @@ b, a <%> b, a <<-> b, a->-1, a @? b, a=-1, a<=-1, a*-1 FROM t"
    const operators = sqlTokens(text, 'standard').filter(token => token.kind === 'operator').map(token => token.text)
    expect(operators).toEqual(['<+>', '<~>', '<->', '<#>', '~>=~', '?|', '@@', '<%>', '<<->', '->', '-', '@?', '=', '-', '<=', '-', '*', '-'])
    for (const output of both(text, 'standard')) for (const sign of ['<+>', '<~>', '~>=~', '<%>', '<<->', '->-1', '@?', '= -1', '<= -1']) expect(output).toContain(sign)
    expect(format('select 1 where a=? and b=@x and c=#{y} and d=%s and e=:z')).toContain('a = ?\n  AND b = @x\n  AND c = #{y}\n  AND d = %s\n  AND e = :z')
  })

  it('reads TOP with anything around it', () => {
    for (const text of ['SELECT top', 'SELECT top FROM t', 'SELECT TOP -- c\n 10 a FROM t', 'SELECT TOP /* c */ 10 a FROM t', 'SELECT TOP (-- c\n 10) a FROM t', 'SELECT TOP (', 'SELECT TOP 5 PERCENT a FROM t'])
      for (const dialect of ['standard', 'tsql'] as const) if (!text.endsWith('(')) both(text, dialect)
    expect(format('select top (5) a from t', 'tsql')).toBe('SELECT TOP (5)\n  a\nFROM t')
  })

  it('keeps GO, DELIMITER and strings in parts on their lines', () => {
    const [pretty, short] = both('insert into t default values\nGO 5\nselect 2\nGO -- end\nselect 3', 'tsql')
    expect(pretty).toMatch(/\nGO 5\nSELECT/)
    expect(pretty).toMatch(/\nGO -- end\nSELECT/)
    expect(short).toBe('INSERT INTO t DEFAULT VALUES\nGO 5\nSELECT 2\nGO -- end\nSELECT 3')
    const body = 'DELIMITER $$\nCREATE PROCEDURE p()\nBEGIN\n SELECT 1;\nEND$$\nDELIMITER ;'
    for (const output of both(body + '\nselect 2;', 'mysql')) expect(output).toMatch(/END\$\$\nDELIMITER ;\nSELECT/)
    expect(both("SELECT 'foo'\n'bar'", 'standard')).toEqual(["SELECT\n  'foo'\n  'bar'", "SELECT 'foo'\n'bar'"])
    for (const output of both("SELECT 'foo' -- c\n'bar'", 'standard')) expect(output).toMatch(/'foo' -- c\n\s*'bar'/)
    expect(minify("SELECT 'foo' -- c\n'bar'", 'standard', false)).toBe("SELECT 'foo'\n'bar'")
    expect(both('SELECT --+ INDEX(t)\n a FROM t', 'standard')[1]).toContain('/*+ INDEX(t) */')
  })

  it('changes the letters of keywords only', () => {
    expect(both('select Offset, View, Key, Date from Transaction where Transaction.Id=1 limit 5 offset 2', 'mysql')[1]).toBe('SELECT Offset, View, KEY, Date FROM Transaction WHERE Transaction.Id = 1 LIMIT 5 OFFSET 2')
    expect(both('create or replace view View as select Value from Sequence', 'standard')[1]).toBe('CREATE OR REPLACE VIEW View AS SELECT Value FROM Sequence')
    expect(both('begin; update T set A=1; commit; create table Do (Id bigint primary key, Rename char(3))', 'standard')[1]).toBe('BEGIN; UPDATE T SET A = 1; COMMIT; CREATE TABLE Do (Id BIGINT PRIMARY KEY, Rename CHAR(3))')
  })

  it('never changes the parts of a random query', () => {
    let seed = 7
    const random = (limit: number) => {
      seed = seed + 0x6D2B79F5 | 0
      let mixed = Math.imul(seed ^ seed >>> 15, 1 | seed)
      mixed = mixed + Math.imul(mixed ^ mixed >>> 7, 61 | mixed) ^ mixed
      return ((mixed ^ mixed >>> 14) >>> 0) % limit
    }
    const parts = `SELECT|select|top|TOP|FROM|WHERE|AND|OR|CASE|WHEN|THEN|ELSE|END|GO|GO 5|DELIMITER $$|DELIMITER ;|BEGIN|BETWEEN|UNION ALL|VALUES|INSERT INTO|UPDATE|SET|ON|JOIN|LEFT JOIN|WITH|AS|CREATE TABLE|a|T.b|View|Offset|int|1|2.5|.5|1e5|'x'|'it''s'|N'y'|E'\\''|"N"|\`q\`|[z]|$$ a $$|:p|@v|?|%s|{{ x }}|(|)|(|)|,|,|;|.|+|-|-|*|/|=|<|>|<=|<>|!=|||?\\||<->|<+>|~>=~|->|->>|@>|::|:=|#|&&|!|~|^|%|-- note\n|-- a */ b\n|--+ hint\n|# c\n|/* c */|/*+ h */|/* a\n b */`.split('|')
    let compared = 0, refused = 0
    for (let round = 0; round < 40000; ++round) {
      let text = ''
      for (let count = 1 + random(14); count--;) text += parts[random(parts.length)] + ['', ' ', ' ', '\n', '\n\n  '][random(5)]
      for (const dialect of ['standard', 'mysql', 'tsql'] as const) {
        try { sqlTokens(text, dialect) } catch (error) { expect(error).toBeInstanceOf(PlaceError); ++refused; continue }
        for (const short of [false, true]) {
          const {output, kept} = arrangeSql(text, {dialect, letters: 'upper', indent: '  ', minify: short, comments: false})
          if (kept) { expect(output).toBe(text); missed.add(JSON.stringify([dialect, short, text])); continue }
          expect(essence(output, dialect)).toEqual(essence(text, dialect))
          ++compared
        }
      }
    }
    expect(compared).toBeGreaterThan(10000)
    expect(refused).toBeGreaterThan(10000)
    expect(missed.size / compared).toBeLessThan(0.005)
  }, 60000)

  it('stays fast on large input', () => {
    const start = Date.now()
    for (const [text, dialect] of [
      ['INSERT INTO t (a,b,c) VALUES ' + "(1,'abc',NULL),\n".repeat(80000) + "(1,'a',2);", 'mysql'], ['SELECT 1 /* c */;\n'.repeat(60000), 'standard'], ['SELECT 1 -- c\n;'.repeat(40000), 'tsql'], ['SELECT ' + '-- c\n'.repeat(160000) + '1', 'standard'],
      ['SELECT ' + '('.repeat(40000) + '1' + ')'.repeat(40000), 'standard'], ['SELECT ' + 'CASE WHEN a '.repeat(80000), 'standard'], ['SELECT ' + '{{ '.repeat(280000), 'standard'], ['SELECT ' + '\${ '.repeat(200000), 'standard'],
      ['/*'.repeat(200000) + '*/'.repeat(200000), 'standard'], ['SELECT * FROM t WHERE id IN (' + '1234567,'.repeat(120000) + '1)', 'standard'], ["'a'\n".repeat(200000), 'standard'], ['SELECT 1\nGO\n'.repeat(80000), 'tsql']
    ] as [string, Dialect][]) for (const short of [false, true]) arrangeSql(text, {dialect, letters: 'upper', indent: '  ', minify: short, comments: true})
    expect(Date.now() - start).toBeLessThan(40000)
  }, 90000)

  it.each([["select 'a", 'string', 7], ['select "a', 'name', 7], ['/* a', 'comment', 0], ['(a', 'open', 0], ['a)', 'close', 1], ['$a$ b $$', 'dollar', 0]])('explains %s', (text, code, offset) =>
    expect(failure(text)).toEqual([code, offset]))
})
