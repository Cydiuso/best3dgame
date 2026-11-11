import react from '@vitejs/plugin-react';
import { defineConfig } from 'vite';

// "npm run dev": Oberfläche mit Hot Reload auf Port 8191, die API kommt vom Backend (node server.mjs, Port 8190)
export default defineConfig({
    plugins: [react()],
    server: {
        port: 8191,
        strictPort: true,
        proxy: { '/api': 'http://127.0.0.1:8190' },
    },
    build: { outDir: 'dist', emptyOutDir: true },
});
