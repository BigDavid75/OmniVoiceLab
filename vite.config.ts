import { defineConfig } from 'vite';
import react from '@vitejs/plugin-react';

// Relative base so the build works on GitHub Pages sub-paths and file hosting.
export default defineConfig({
  base: './',
  plugins: [react()],
});
