import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

export default defineConfig({
  plugins: [react()],
  worker: {
    format: 'es',
  },
  build: {
    target: 'es2022',
    rollupOptions: {
      output: {
        manualChunks(id) {
          if (id.includes('@codemirror/') || id.includes('/codemirror/')) {
            return 'codemirror';
          }
          return undefined;
        },
      },
    },
  },
});
