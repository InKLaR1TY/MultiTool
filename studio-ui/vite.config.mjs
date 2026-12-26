import {createHash} from 'node:crypto'
import {readFileSync} from 'node:fs'
import {defineConfig} from 'vite'

const {version} = JSON.parse(readFileSync(new URL('package.json', import.meta.url), 'utf8'))

export default defineConfig({
  define: {__VERSION__: JSON.stringify(version), __BUILT__: JSON.stringify(new Date().toISOString().slice(0, 10))},
  base: './',
  server: {fs: {allow: ['..']}},
  build: {modulePreload: false, cssCodeSplit: false, sourcemap: false},
  plugins: [{
    name: 'studio-standalone',
    apply: 'build',
    generateBundle: {
      order: 'post',
      handler(_, bundle) {
        const html = bundle['index.html']
        const script = Object.values(bundle).find(file => file.type === 'chunk' && file.isEntry)
        const css = Object.values(bundle).find(file => file.type === 'asset' && file.fileName.endsWith('.css'))
        if (!html || typeof html.source !== 'string' || !script || !css) throw new Error('Missing studio bundle')
        const code = script.code.replace(/<\/script/gi, '<\\/script')
        const hash = createHash('sha256').update(code).digest('base64')
        const policy = `default-src 'none'; script-src 'sha256-${hash}'; style-src 'unsafe-inline'; img-src data:; base-uri 'none'; form-action 'none'; object-src 'none'`
        html.source = html.source.replace(/<script\b[^>]*src=[^>]*><\/script>/, () => `<script type="module">${code}</script>`)
          .replace(/<link\b[^>]*rel="stylesheet"[^>]*>/, () => `<style>${css.source}</style>`)
          .replace('</title>', `</title><meta http-equiv="Content-Security-Policy" content="${policy}">`)
        delete bundle[script.fileName]
        delete bundle[css.fileName]
      }
    }
  }]
})
