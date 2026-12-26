import {readdirSync} from 'node:fs'
import {fileURLToPath} from 'node:url'

const here = path => fileURLToPath(new URL(path, import.meta.url))
const tools = readdirSync(here('src/tools')).filter(name => name.endsWith('.ts')).map(name => name.slice(0, -3))
const policy = "default-src 'none'; script-src https://multitool.local; style-src https://multitool.local 'unsafe-inline'; " +
  "img-src data: blob:; base-uri 'none'; form-action 'none'; object-src 'none'"

export default {
  base: './',
  cacheDir: here('../studio-ui/node_modules/.vite-tools'),
  resolve: {alias: [{find: /^vitest$/, replacement: here('../studio-ui/node_modules/vitest/dist/index.js')}]},
  server: {fs: {allow: ['..']}},
  build: {
    modulePreload: false, sourcemap: false, cssCodeSplit: false, assetsInlineLimit: 0,
    rolldownOptions: {
      input: Object.fromEntries([['index', here('index.html')], ...tools.map(id => ['tool/' + id, here(`src/tools/${id}.ts`)])]),
      preserveEntrySignatures: 'exports-only',
      output: {
        entryFileNames: chunk => chunk.name.startsWith('tool/') ? '[name].js' : 'assets/[name].js',
        chunkFileNames: 'assets/[name].js', assetFileNames: 'assets/[name][extname]'
      }
    }
  },
  worker: {format: 'es', rolldownOptions: {output: {entryFileNames: 'assets/[name].js', chunkFileNames: 'assets/[name].js'}}},
  plugins: [{
    name: 'tools-policy',
    apply: 'build',
    transformIndexHtml: html => html.replace('</title>', `</title><meta http-equiv="Content-Security-Policy" content="${policy}">`)
  }]
}
