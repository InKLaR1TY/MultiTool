import strings from '../i18n/dev.xml.json'
import {formatter} from '../dev-view'
import {readXml, writeXml, xmlStats} from '../dev-xml'
import {field, segmented, select, texts, toggle, type Tool} from '../kit'

const tr = texts(strings)
const indents: Record<string, string> = {2: '  ', 4: '    ', tab: '\t'}

const tool: Tool = {
  id: 'dev.xml',
  mount(root, context) {
    const saved = context.saved
    const options = {view: saved.view === 'minify' ? 'minify' : 'format', indent: String(saved.indent) in indents ? String(saved.indent) : '2', comments: saved.comments !== false}
    const change = () => {
      indent.hidden = options.view === 'minify'
      context.save({...options})
      update.now()
    }
    const indent = field(tr('indent'), select(tr('indent'), Object.keys(indents).map(id => [id, tr('indent.' + id)]), options.indent, value => { options.indent = value; change() }, 130))
    indent.hidden = options.view === 'minify'
    const update = formatter(root, context, {
      tr, source: tr('source'), placeholder: tr('placeholder'),
      controls: [
        field(tr('view'), segmented(tr('view'), [['format', tr('view.format')], ['minify', tr('view.minify')]], options.view, value => { options.view = value; change() })),
        indent,
        field(tr('comments'), toggle(tr('comments'), options.comments, value => { options.comments = value; change() }))
      ],
      convert(text) {
        const parts = readXml(text), stats = xmlStats(parts)
        return {
          output: writeXml(parts, {indent: options.view === 'minify' ? '' : indents[options.indent], comments: options.comments}),
          status: [tr('valid'), tr.plural('elements', stats.elements), tr.plural('attributes', stats.attributes), tr.plural('depth', stats.depth)].join(' · ')
        }
      }
    })
    return update.stop
  }
}

export default tool
