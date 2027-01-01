import { ref } from 'vue';
import { system } from './system.js';

const storageKey = 'firefly.favoriteDevices';
const prefix = storageKey + ':';
const key = (id: string) => prefix + system.configuration.value?.system.id + '/' + id;

// Keep existing stars from the old list. Store changes per device so even
// simultaneous writes from two tabs cannot overwrite one another's choices.
function initial() {
    try {
        const ids: unknown = JSON.parse(localStorage.getItem(storageKey) ?? '[]');
        if (Array.isArray(ids)) return new Set(ids.filter(id => typeof id === 'string'));
    } catch { /* Optional preference */ }
    return new Set<string>();
}
let original = initial();
const overrides = ref(new Map<string, boolean>());
if (typeof window !== 'undefined') window.addEventListener('storage', event => {
    if (!event.key || event.key === storageKey) {
        original = initial();
        overrides.value = new Map();
    } else if (event.key.startsWith(prefix)) overrides.value.delete(event.key);
});
export function isFavorite(id: string) {
    const item = key(id);
    if (!overrides.value.has(item)) {
        let value = original.has(item.slice(prefix.length));
        try {
            const stored = localStorage.getItem(item);
            if (stored !== null) value = stored === '1';
        } catch { /* This tab only */ }
        overrides.value.set(item, value);
    }
    return overrides.value.get(item)!;
}
export function toggleFavorite(id: string) {
    const item = key(id), value = !isFavorite(id);
    overrides.value.set(item, value);
    try { localStorage.setItem(item, value ? '1' : '0'); } catch { /* This tab only */ }
}
