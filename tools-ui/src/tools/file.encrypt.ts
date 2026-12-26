import strings from '../i18n/file.encrypt.json'
import {cryptPage} from '../crypt'
import {texts, type Tool} from '../kit'

const tool: Tool = {id: 'file.encrypt', mount: (root, context) => cryptPage(root, context, texts(strings), true)}

export default tool
