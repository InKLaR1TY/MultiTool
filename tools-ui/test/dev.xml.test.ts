import {describe, expect, it} from 'vitest'
import {PlaceError} from '../src/dev-json'
import {readXml, writeXml, xmlStats} from '../src/dev-xml'

const failure = (text: string) => {
  try { readXml(text) } catch (error) { if (error instanceof PlaceError) return [error.code, error.offset] }
  return undefined
}
const format = (text: string) => writeXml(readXml(text), {indent: '  '})
const minify = (text: string, comments = true) => writeXml(readXml(text), {indent: '', comments})

describe('xml', () => {
  const text = `<?xml version="1.0" encoding="UTF-8"?><!DOCTYPE a [<!ENTITY x "1>2"> <!-- ] > --> ]><!-- top --><a z='1 "' b="2&#xA;"><b/><c>  spaced  </c><d><![CDATA[<raw> & ]]></d><!-- in --><e></e><f>text <i>mixed</i> tail</f>&x;</a>`

  it('keeps declaration, doctype, comments, CDATA, attributes and quotes', () => {
    expect(minify(text)).toBe(text)
    const simple = text.replace('&x;', '')
    expect(format(simple)).toBe(`<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE a [<!ENTITY x "1>2"> <!-- ] > --> ]>
<!-- top -->
<a z='1 "' b="2&#xA;">
  <b/>
  <c>  spaced  </c>
  <d><![CDATA[<raw> & ]]></d>
  <!-- in -->
  <e></e>
  <f>text <i>mixed</i> tail</f>
</a>`)
    expect(minify(format(simple))).toBe(simple)
  })

  it('does not touch the text inside mixed and preserved elements', () => {
    expect(format('<a><p>one <b>two</b> <i>three</i></p></a>')).toBe('<a>\n  <p>one <b>two</b> <i>three</i></p>\n</a>')
    expect(minify('<a xml:space="preserve"> <b> </b> </a>')).toBe('<a xml:space="preserve"> <b> </b> </a>')
    expect(minify('<a>\n <b> </b>\n</a>')).toBe('<a><b> </b></a>')
  })

  it('can drop comments', () => expect(minify('<!-- a --><a><!-- b --><b/></a>', false)).toBe('<a><b/></a>'))

  it.each([
    ['<a><b></a>', 'close_other', 6], ['<a>', 'not_closed', 0], ['<a/><b/>', 'second_root', 4], ['</a>', 'close_extra', 0], ['<a b=1/>', 'attribute_quote', 3],
    ['<a b="1" b="2"/>', 'attribute_twice', 9], ['<a b="1"c="2"/>', 'attribute_gap', 8], ['<a b="<"/>', 'attribute_less', 6], ['<a>x & y</a>', 'ampersand', 5],
    ['<a>&nbsp;</a>', 'entity', 3], ['<a>&#0;</a>', 'character', 3], ['<a><!-- a -- b --></a>', 'comment_dashes', 10], ['x<a/>', 'outside', 0], ['<a/> x', 'outside_after', 5],
    [' <?xml version="1.0"?><a/>', 'declaration', 1], ['<a>]]></a>', 'cdata_end', 3], ['<1/>', 'tag_name', 0], ['<a', 'tag_end', 0], ['', 'no_root', 0], ['<a checked/>', 'attribute_value', 3], ['<a>\u0001</a>', 'character', 3]
  ])('explains %s', (source, code, offset) => expect(failure(source)).toEqual([code, offset]))

  it('counts and survives deep nesting', () => {
    expect(xmlStats(readXml('<a x="1"><b y="1" z="2"/></a>'))).toEqual({elements: 2, attributes: 3, depth: 2})
    expect(failure('<a>'.repeat(50000))![0]).toBe('deep')
  })
})
