import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// One code base, three ways to build it:
//   npm run build         both pages in dist/        (one site, as before)
//   npm run build:live    viewer only in dist-live/   (its own site)
//   npm run build:editor  scorer only in dist-editor/ (its own site)
// The two sites share nothing but Firebase and the HiveMQ broker, so the
// editor's score still reaches the viewer site.
const SITES = {
  live: { outDir: 'dist-live', input: { live: 'index.html', oldLive: 'live.html' } },
  editor: { outDir: 'dist-editor', input: { editor: 'editor.html' } },
  both: { outDir: 'dist', input: { live: 'index.html', oldLive: 'live.html', editor: 'editor.html' } },
};

// The scorer site opens its page at the bare address, so no one has to type
// /editor.html.
const editorHome = {
  name: 'editor-home',
  generateBundle() {
    this.emitFile({ type: 'asset', fileName: '_redirects', source: '/  /editor.html  200\n' });
  },
};

export default defineConfig(({ mode }) => {
  const site = SITES[mode] || SITES.both;
  return {
    plugins: [react(), ...(mode === 'editor' ? [editorHome] : [])],
    base: './', // works from any folder on a static host
    build: { outDir: site.outDir, rolldownOptions: { input: site.input } },
  };
});
