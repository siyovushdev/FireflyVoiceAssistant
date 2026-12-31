import { ref } from 'vue';
import { system } from './system.js';

const storageKey = 'firefly.favoriteDevices';
function load() {
    try {
        const ids: unknown = JSON.parse(localStorage.getItem(storageKey) ?? '[]');
        if (Array.isArray(ids)) return new Set(ids.filter(id => typeof id === 'string'));
    } catch { /* Storage can be disabled. Keep this tab usable. */ }
    return new Set<string>();
}
const favorites = ref(load());
const key = (id: string) => `${system.configuration.value?.system.id}/${id}`;
export function isFavorite(id: string) { return favorites.value.has(key(id)); }
export function toggleFavorite(id: string) {
    const item = key(id);
    if (!favorites.value.delete(item)) favorites.value.add(item);
    try { localStorage.setItem(storageKey, JSON.stringify([...favorites.value])); }
    catch { /* The preference remains in memory. */ }
}
