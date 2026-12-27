import { defineConfig, type DefaultTheme } from 'vitepress'
import { parts } from './chapters.mts'

const repo = 'https://github.com/FrancescoLFM/butos'
const blob = `${repo}/blob/dev/`

type Lang = 'en' | 'it'

function sidebar(lang: Lang): DefaultTheme.SidebarItem[] {
  return parts.map((p) => ({
    text: p[lang],
    collapsed: false,
    items: p.chapters.map((c) => ({ text: c[lang], link: `/${p.dir}/${c.file}` })),
  }))
}

function theme(lang: Lang): DefaultTheme.Config {
  const it = lang === 'it'
  const base = it ? '/it' : ''
  return {
    nav: [
      { text: it ? 'Leggi il libro' : 'Read the book', link: `${base}/prologue/what-is-butos`, activeMatch: '/(prologue|power-on|memory|processes|files|devices|network|programs|desktop)/' },
      { text: it ? 'Appendici' : 'Appendices', link: `${base}/appendix/syscalls`, activeMatch: '/appendix/' },
    ],
    sidebar: { [`${base}/`]: { base, items: sidebar(lang) } },
    editLink: {
      pattern: `${repo}/edit/dev/book/:path`,
      text: it ? 'Modifica questa pagina su GitHub' : 'Edit this page on GitHub',
    },
    ...(it && {
      outline: { label: 'In questa pagina' },
      docFooter: { prev: 'Capitolo precedente', next: 'Capitolo successivo' },
      darkModeSwitchLabel: 'Aspetto',
      lightModeSwitchTitle: 'Passa al tema chiaro',
      darkModeSwitchTitle: 'Passa al tema scuro',
      sidebarMenuLabel: 'Indice',
      returnToTopLabel: 'Torna su',
      langMenuLabel: 'Cambia lingua',
    }),
    ...(!it && { outline: { label: 'On this page' }, docFooter: { prev: 'Previous chapter', next: 'Next chapter' } }),
  }
}

// A path of the repository between backquotes, or in the info of a block of code
const isPath = /^(?:src|include|userland|scripts|ports|tests|rootfs|init|doc)\/[\w.+\/-]+$|^(?:makefile|layout\.mk|toolchain\.mk)$/

export default defineConfig({
  title: 'butos',
  base: '/butos/',
  cleanUrls: true,
  lastUpdated: false,
  srcExclude: ['node_modules/**'],
  head: [['link', { rel: 'icon', type: 'image/svg+xml', href: '/butos/icon.svg' }]],
  locales: {
    root: { label: 'English', lang: 'en', description: 'How a small Unix-like operating system works, from power on to the desktop', themeConfig: theme('en') },
    it: { label: 'Italiano', lang: 'it', description: 'Come funziona un piccolo sistema operativo Unix, dall\'accensione al desktop', themeConfig: theme('it') },
  },
  themeConfig: {
    logo: '/icon.svg',
    socialLinks: [{ icon: 'github', link: repo }],
    search: {
      provider: 'local',
      options: {
        locales: {
          it: {
            translations: {
              button: { buttonText: 'Cerca', buttonAriaLabel: 'Cerca' },
              modal: {
                displayDetails: 'Mostra i dettagli',
                resetButtonTitle: 'Cancella la ricerca',
                backButtonTitle: 'Chiudi la ricerca',
                noResultsText: 'Nessun risultato per',
                footer: { selectText: 'apri', navigateText: 'scegli', closeText: 'chiudi' },
              },
            },
          },
        },
      },
    },
  },
  markdown: {
    config(md) {
      const link = (path: string) =>
        `<a href="${blob}${path}" target="_blank" rel="noreferrer">${md.utils.escapeHtml(path)}</a>`

      const code = md.renderer.rules.code_inline!
      md.renderer.rules.code_inline = (tokens, i, options, env, self) => {
        const inLink = tokens.slice(0, i).filter((t) => t.type === 'link_open').length
          > tokens.slice(0, i).filter((t) => t.type === 'link_close').length
        return !inLink && isPath.test(tokens[i].content)
          ? `<code class="source">${link(tokens[i].content)}</code>`
          : code(tokens, i, options, env, self)
      }

      // ```c [src/mm/vmm.c]: an excerpt of that file
      const fence = md.renderer.rules.fence!
      md.renderer.rules.fence = (tokens, i, options, env, self) => {
        const from = tokens[i].info.match(/\[([^\]]+)\]/)?.[1]
        const html = fence(tokens, i, options, env, self)
        return from && isPath.test(from) ? `<div class="excerpt"><p>${link(from)}</p>${html}</div>` : html
      }
    },
  },
})
