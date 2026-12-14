import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

export default defineConfig({
  plugins: [react()],
  base: './', // works from any folder on a static host
  build: {
    rolldownOptions: { input: { scorer: 'index.html', live: 'live.html' } },
  },
});
