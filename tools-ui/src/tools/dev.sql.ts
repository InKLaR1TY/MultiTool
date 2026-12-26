import strings from '../i18n/dev.sql.json'
import {arrangeSql, type Dialect, type LetterCase} from '../dev-sql'
import {formatter} from '../dev-view'
import {field, segmented, select, texts, toggle, type Tool} from '../kit'

const tr = texts(strings)
const indents: Record<string, string> = {2: '  ', 4: '    ', tab: '\t'}
const dialects: Dialect[] = ['standard', 'mysql', 'tsql']
const cases: LetterCase[] = ['upper', 'lower', 'keep']

const tool: Tool = {
  id: 'dev.sql',
  mount(root, context) {
    const saved = context.saved
    const options = {
      view: saved.view === 'minify' ? 'minify' : 'format', indent: String(saved.indent) in indents ? String(saved.indent) : '2', comments: saved.comments !== false,
      dialect: dialects.find(id => id === saved.dialect) ?? 'standard', letters: cases.find(id => id === saved.letters) ?? 'upper'
    }
    const arrange = () => {
      indent.hidden = options.view === 'minify'
      comments.hidden = options.view !== 'minify'
    }
    const change = () => { arrange(); context.save({...options}); update.now() }
    const indent = field(tr('indent'), select(tr('indent'), Object.keys(indents).map(id => [id, tr('indent.' + id)]), options.indent, value => { options.indent = value; change() }, 130))
    const comments = field(tr('comments'), toggle(tr('comments'), options.comments, value => { options.comments = value; change() }))
    arrange()
    const update = formatter(root, context, {
      tr, source: tr('source'), placeholder: tr('placeholder'),
      controls: [
        field(tr('view'), segmented(tr('view'), [['format', tr('view.format')], ['minify', tr('view.minify')]], options.view, value => { options.view = value; change() })),
        field(tr('letters'), select(tr('letters'), cases.map(id => [id, tr('letters.' + id)]), options.letters, value => { options.letters = value as LetterCase; change() }, 140)),
        field(tr('dialect'), select(tr('dialect'), dialects.map(id => [id, tr('dialect.' + id)]), options.dialect, value => { options.dialect = value as Dialect; change() }, 230)),
        indent, comments
      ],
      convert(text) {
        const {dialect, letters, comments} = options, minify = options.view === 'minify'
        const {output, tokens, kept} = arrangeSql(text, {dialect, letters, comments, minify, indent: indents[options.indent]})
        const ends = tokens.filter(token => token.kind === 'end').length, last = tokens.at(-1)
        return {
          output,
          status: [tr.plural('statements', ends + Number(!!last && last.kind !== 'end')), tr(kept ? 'note.kept' : minify && comments ? 'note.minify' : 'note')].join(' · ')
        }
      }
    })
    return update.stop
  }
}

export default tool
