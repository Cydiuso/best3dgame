import react from '@vitejs/plugin-react';
import { defineConfig } from 'vite';

// "npm run dev": interface with hot reload on port 8191, the API comes from the backend (node server.mjs, port 8190)
export default defineConfig({
    plugins: [react()],
    server: {
        port: 8191,
        strictPort: true,
        proxy: { '/api': 'http://127.0.0.1:8190' },
    },
    build: { outDir: 'dist', emptyOutDir: true },
});
