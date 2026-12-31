import { defineConfig } from 'vite';
import vue from '@vitejs/plugin-vue';

export default defineConfig(({ mode }) => ({
    // Explicit opt-in to the real Admin API via the loopback SSH tunnel.
    server: mode === 'firefly' ? {
        host: '127.0.0.1', port: 5173, strictPort: true, cors: false,
        proxy: { '/api/': { target: 'http://127.0.0.1:18080', changeOrigin: false } },
    } : undefined,
    base: '/',
    plugins: [vue(), {
        name: 'firefly-explicit-assets',
        enforce: 'post',
        generateBundle: { order: 'post', async handler(_options, bundle) {
            const icon = Object.keys(bundle).find(name => /^assets\/mark-[\w-]+\.svg$/.test(name));
            const entry = bundle['index.html'];
            if (!icon || entry?.type !== 'asset' || typeof entry.source !== 'string') throw Error('Missing Firefly entry or icon');
            // Let the browser launch the same loopback UI in standalone mode.
            // No service worker or offline cache of commands, credentials or state.
            const manifest = JSON.stringify({
                name: 'Firefly · Амина', short_name: 'Firefly', lang: 'ru', display: 'standalone',
                start_url: '/', scope: '/', background_color: '#f5f6f2', theme_color: '#103c34',
                icons: [{ src: '/' + icon, sizes: 'any', type: 'image/svg+xml' }],
            });
            const webFile = 'assets/firefly.webmanifest';
            this.emitFile({ type: 'asset', fileName: webFile, source: manifest });
            entry.source = entry.source.replace('</head>', `    <link rel="manifest" href="/${webFile}">\n</head>`);
            const files = [];
            // emitFile() queues output, so the manifest isn't yet in this bundle snapshot.
            const sources = Object.entries(bundle).map(([file, output]) => ({
                file, source: output.type === 'chunk' ? output.code : output.source,
            }));
            sources.push({ file: webFile, source: manifest });
            for (const { file, source } of sources.sort((a, b) => a.file.localeCompare(b.file))) {
                const bytes = typeof source === 'string' ? new TextEncoder().encode(source) : new Uint8Array(source);
                const digest = await crypto.subtle.digest('SHA-256', bytes);
                files.push({ file, sha256: Array.from(new Uint8Array(digest), b => b.toString(16).padStart(2, '0')).join('') });
            }
            this.emitFile({ type: 'asset', fileName: 'firefly-assets.json', source: JSON.stringify({ version: 1, files }, null, 2) + '\n' });
        } }
    }],
    build: { target: 'es2022', sourcemap: false, assetsInlineLimit: 0 },
}));
