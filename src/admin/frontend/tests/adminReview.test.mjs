import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { changedDevices } from '../.test-build/adapters/deviceDisplay.js';
import { UNASSIGNED_ZONE } from '../.test-build/adapters/zoneFilter.js';

test('changes include removals and every consumer of changed shared endpoints', () => {
    const base = JSON.parse(readFileSync(new URL('../../../../tests/admin/v2/system.json', import.meta.url)));
    const [one, two, three] = base.devices;
    base.connections = [{ id: 'relay', http: { base_url: 'http://127.0.0.1' } }];
    base.bindings = [{ target_id: one.id, connection_id: 'relay' }];
    base.observations = [{ target_id: two.id, connection_id: 'relay' }];
    const next = structuredClone(base);
    next.connections[0].http.base_url = 'http://127.0.0.2';
    next.devices.splice(2, 1);
    next.devices.push({ ...three, id: 'new_device' });
    assert.deepEqual(changedDevices(base, next).map(d => [d.id, d.change]), [
        [one.id, 'changed'], [two.id, 'changed'], ['new_device', 'added'], [three.id, 'removed'],
    ]);
    assert.doesNotMatch(UNASSIGNED_ZONE, /^[a-z][a-z0-9_]{0,63}$/);
});

test('stars from two previously opened tabs persist independently, including old saved preferences', async () => {
    const storage = new Map([['firefly.favoriteDevices', '["undefined/lamp"]']]);
    const listeners = [];
    globalThis.localStorage = { getItem: key => storage.get(key) ?? null, setItem: (key, value) => storage.set(key, value) };
    globalThis.window = { addEventListener: (type, f) => { if (type === 'storage') listeners.push(f); } };
    try {
        const a = await import('../.test-build/stores/favorites.js?first');
        const b = await import('../.test-build/stores/favorites.js?second');
        assert.equal(a.isFavorite('lamp'), true);
        assert.equal(b.isFavorite('fan'), false);
        a.toggleFavorite('fan'); b.toggleFavorite('pump');
        for (const key of storage.keys()) for (const listener of listeners) listener({ key });
        assert.ok(b.isFavorite('fan') && a.isFavorite('pump'));
        b.toggleFavorite('lamp');
        const restored = await import('../.test-build/stores/favorites.js?reload');
        assert.ok(restored.isFavorite('fan') && restored.isFavorite('pump') && !restored.isFavorite('lamp'));
    } finally { delete globalThis.window; delete globalThis.localStorage; }
});
