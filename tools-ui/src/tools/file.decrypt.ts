import strings from '../i18n/file.decrypt.json'
import {cryptPage} from '../crypt'
import {texts, type Tool} from '../kit'

const tool: Tool = {id: 'file.decrypt', mount: (root, context) => cryptPage(root, context, texts(strings), false)}

export default tool
