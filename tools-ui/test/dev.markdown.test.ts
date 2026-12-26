import {describe, expect, it} from 'vitest'
import {counts, firstHeading, htmlPage, parseMarkdown, safeLink, toHtml} from '../src/dev-markdown'

const html = (text: string) => toHtml(parseMarkdown(text)).replace(/\n/g, '')

describe('markdown', () => {
  it.each([
    ['# One\n\nTwo\n===\n\n### Three ###', '<h1>One</h1><h1>Two</h1><h3>Three</h3>'],
    ['a\nb  \nc\\\nd', '<p>ab<br>c<br>d</p>'],
    ['*a* **b** ***c*** _d_ __e__ ~~f~~', '<p><em>a</em> <strong>b</strong> <em><strong>c</strong></em> <em>d</em> <strong>e</strong> <del>f</del></p>'],
    ['snake_case_name 2 * 3 * 4', '<p>snake_case_name 2 * 3 * 4</p>'],
    ['**bold *in* it** and *a **b***', '<p><strong>bold <em>in</em> it</strong> and <em>a <strong>b</strong></em></p>'],
    ['*нет **да*', '<p>*нет *<em>да</em></p>'],
    ['`a*b*` ``x`y`` `open', '<p><code>a*b*</code> <code>x`y</code> `open</p>'],
    ['\\*a\\* &copy; &amp; &lt;b&gt; &#1078;', '<p>*a* © &amp; &lt;b&gt; ж</p>'],
    ['---', '<hr>'],
    ['    code\n\n    more', '<pre><code>codemore</code></pre>'],
    ['```js\nlet a = 1 < 2\n```\nafter', '<pre><code class="language-js">let a = 1 &lt; 2</code></pre><p>after</p>'],
    ['~~~\n```\n~~~', '<pre><code>```</code></pre>'],
    ['> a\nb\n>\n> > c', '<blockquote><p>ab</p><blockquote><p>c</p></blockquote></blockquote>'],
    ['> # t\ntext', '<blockquote><h1>t</h1></blockquote><p>text</p>']
  ])('renders %j', (source, expected) => expect(html(source)).toBe(expected))

  it.each([
    ['- a\n- b\n  - c\n    1. d\n- e', '<ul><li>a</li><li>b<ul><li>c<ol><li>d</li></ol></li></ul></li><li>e</li></ul>'],
    ['3. a\n4. b', '<ol start="3"><li>a</li><li>b</li></ol>'],
    ['- a\n\n- b', '<ul><li><p>a</p></li><li><p>b</p></li></ul>'],
    ['- a\n\n  b\n- c', '<ul><li><p>a</p><p>b</p></li><li><p>c</p></li></ul>'],
    ['- [ ] a\n- [x] b\n- [y] c', '<ul><li class="task"><input type="checkbox" disabled> a</li><li class="task"><input type="checkbox" disabled checked> b</li><li>[y] c</li></ul>'],
    ['* a\n+ b', '<ul><li>a</li></ul><ul><li>b</li></ul>'],
    ['text\n- a', '<p>text</p><ul><li>a</li></ul>'],
    ['the year\n1986. a', '<p>the year1986. a</p>'],
    ['- a\n  ```\n  x\n\n  y\n  ```\n- b', '<ul><li>a<pre><code>xy</code></pre></li><li>b</li></ul>'],
    ['-\ta\n\n\tb', '<ul><li><p>a</p><p>b</p></li></ul>'],
    ['1. a\n\ntext', '<ol><li>a</li></ol><p>text</p>']
  ])('renders lists %j', (source, expected) => expect(html(source)).toBe(expected))

  it('renders tables', () => {
    expect(html('a | b\n:-- | --:\n1 | `x\\|y`\n2')).toBe('<table><thead><tr><th align="left">a</th><th align="right">b</th></tr></thead><tbody><tr><td align="left">1</td><td align="right"><code>x|y</code></td></tr><tr><td align="left">2</td><td align="right"></td></tr></tbody></table>')
    expect(html('| a | b |\n| - |')).toBe('<p>| a | b || - |</p>')
  })

  it.each([
    ['[a](http://b.c "t") [d](<x y>)', '<p><a href="http://b.c" title="t">a</a> <a href="xy">d</a></p>'],
    ['[a *b*][Ref] [ref][] [ref]\n\n[ref]: /url \'q\'', '<p><a href="/url" title="q">a <em>b</em></a> <a href="/url" title="q">ref</a> <a href="/url" title="q">ref</a></p>'],
    ['<https://a.b> <me@a.b> see https://a.b/c_(d). www.x.y,', '<p><a href="https://a.b">https://a.b</a> <a href="mailto:me@a.b">me@a.b</a> see <a href="https://a.b/c_(d)">https://a.b/c_(d)</a>. <a href="http://www.x.y">www.x.y</a>,</p>'],
    ['[a](b(c)d) [no] (x)', '<p><a href="b(c)d">a</a> [no] (x)</p>'],
    ['![alt *x*](http://a/b.png)', '<p><img src="http://a/b.png" alt="alt x"></p>'],
    ['[![i](a.png)](b)', '<p><a href="b"><img src="a.png" alt="i"></a></p>']
  ])('renders links %j', (source, expected) => expect(html(source)).toBe(expected))

  it('keeps dangerous text harmless', () => {
    expect(html('<script>alert(1)</script>')).toBe('<p>&lt;script&gt;alert(1)&lt;/script&gt;</p>')
    expect(html('[a](javascript:alert(1)) [b](JaVa&#115;cript:x) [c](data:text/html,x) <javascript:x>')).toBe('<p>a b c &lt;javascript:x&gt;</p>')
    expect(html('![x](javascript:1)')).toBe('<p><img src="" alt="x"></p>')
    expect(html('[a](x"onclick="b)')).toBe('<p><a href="x&quot;onclick=&quot;b">a</a></p>')
    expect(html('```a"b\n```')).toContain('language-a&quot;b')
    expect(safeLink(' java\nscript:x')).toBeUndefined()
    expect(safeLink('a/b:c')).toBe('a/b:c')
    expect(htmlPage('<t>', 'ru', [])).toContain('<title>&lt;t&gt;</title>')
  })

  it('stays fast on hostile input', () => {
    const start = Date.now()
    for (const text of ['*a '.repeat(20000), '[' .repeat(20000), '`a``b'.repeat(8000), '> '.repeat(5000) + 'a', '- '.repeat(3000) + 'a', '**a _b '.repeat(9000), '[a]('.repeat(9000), '![['.repeat(5000), '~~~\n>'.repeat(3000), '<a '.repeat(9000), 'a_'.repeat(20000), '*a_ '.repeat(9000)]) parseMarkdown(text)
    expect(Date.now() - start).toBeLessThan(15000)
  }, 30000)

  it('stays fast and whole on megabytes', () => {
    const size = 2_000_000, many = (part: string) => part.repeat(size / part.length)
    const start = Date.now()
    for (const text of ['# a' + many(' ') + 'b', '# ' + many('a #') + 'b', '```' + many(' ') + '`', many('text line of a log file\n'), many('*a* '), many('word `code` '), '` ' + many('x') + '`', many('(www./'), many('- a\n'), 'a' + many('~~~~'), many('a|b\n'), many('[a](b ('), many('a\n\n')])
      expect(toHtml(parseMarkdown(text)).length).toBeGreaterThan(size / 4)
    expect(counts(many('слово ')).words).toBe(333333)
    expect(Date.now() - start).toBeLessThan(45000)
  }, 90000)

  it('nests emphasis without running out of room', () => {
    expect(html('*a **b *c* d** e*')).toBe('<p><em>a <strong>b <em>c</em> d</strong> e</em></p>')
    const text = '*a '.repeat(50000) + 'b* '.repeat(50000), start = Date.now()
    expect(html(text).replace(/<[^>]+>/g, '').replace(/[* ]/g, '')).toBe('a'.repeat(50000) + 'b'.repeat(50000))
    expect(Date.now() - start).toBeLessThan(10000)
  }, 30000)

  it('counts words and finds the title', () => {
    expect(counts('Кое-что, one\ntwo')).toEqual({words: 3, letters: 15})
    expect(firstHeading(parseMarkdown('a\n\n## *Имя* `x`'))).toBe('Имя x')
  })
})
