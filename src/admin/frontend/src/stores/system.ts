import { computed, readonly, shallowRef } from 'vue';
import { readApi } from '../api/client.js';
import { devices, sameGeneration, zones } from '../adapters/catalog.js';
import type { ApiResponses, ReadEndpoint } from '../types/wire.js';

export const refreshIntervalMs = 10_000;
type Snapshot = { readonly [P in ReadEndpoint]?: ApiResponses[P] };
export function createSystemStore(reader: typeof readApi = readApi, now = () => performance.now()) {
    const snapshot = shallowRef<Snapshot>({});
    const errors = shallowRef<Readonly<Record<string, string>>>({});
    const loading = shallowRef(false);
    const updatedAt = shallowRef<number | null>(null);
    const status = computed(() => snapshot.value['/api/status'] ?? null);
    const stored = computed(() => snapshot.value['/api/config'] ?? null);
    const active = computed(() => snapshot.value['/api/config/active']?.active ?? null);
    const states = computed(() => snapshot.value['/api/devices/state'] ?? null);
    const configuration = computed(() => active.value?.configuration ?? stored.value?.configuration ?? null);
    // A reply from a request started before the tab was hidden cannot
    // authorize a switch after resume, even if it completes later.
    const visibilityVersion = shallowRef(0);
    const sampledVersion = shallowRef(-1);
    const needsSnapshot = computed(() => sampledVersion.value !== visibilityVersion.value);
    const elapsed = shallowRef(0);
    let sampledAt = 0;
    function ageSnapshot() { elapsed.value = Math.max(0, now() - sampledAt); }
    function invalidateSnapshot() { visibilityVersion.value++; }
    const deviceViews = computed(() => {
        if (!configuration.value) return [];
        const unavailable = needsSnapshot.value || errors.value['/api/devices/state'] || errors.value['/api/config/active'];
        return devices(configuration.value, active.value, unavailable ? null : states.value, elapsed.value);
    });
    const zoneViews = computed(() => configuration.value ? zones(configuration.value) : []);
    const stateMismatch = computed(() => !!states.value && !sameGeneration(active.value, states.value.active));
    const pending = computed(() => !!stored.value && stored.value.hash !== active.value?.hash);
    const executions = computed(() => snapshot.value['/api/executions']?.executions ?? []);
    const health = computed(() => {
        if (errors.value['/api/status'] || !status.value) return 'Статус недоступен';
        if (status.value.health?.stopping) return 'Остановка';
        if (status.value.runtime_busy) return 'Обрабатывает запрос';
        switch (status.value.health?.overall) {
            case 'ready': return 'Система готова';
            case 'starting': return 'Запуск системы';
            case 'failed': return 'Сбой запуска';
            case 'degraded': return 'Ограниченный режим';
            default: return status.value.runtime_ready ? 'Система готова' : 'Ограниченный режим';
        }
    });
    const historyLoading = shallowRef(false);
    let pendingRefresh: Promise<void> | null = null;
    let historyRequested = false;
    async function refresh(afterMutation = false, withHistory = true) {
        historyRequested ||= withHistory;
        while (pendingRefresh) {
            await pendingRefresh;
            if (!afterMutation && !historyRequested && !needsSnapshot.value) return;
        }
        const request = loadSnapshot(afterMutation);
        pendingRefresh = request;
        try { await request; } finally { if (pendingRefresh === request) pendingRefresh = null; }
    }
    async function loadSnapshot(force: boolean) {
        const version = visibilityVersion.value;
        loading.value = true;
        const next: Record<string, unknown> = { ...snapshot.value };
        const failures: Record<string, string> = {};
        async function read(path: ReadEndpoint) {
            try { next[path] = await reader(path); }
            catch (error) { failures[path] = error instanceof Error ? error.message : 'Нет связи с Firefly'; }
        }
        // Keep reads serialized for legacy IPC. Reuse only independently verified identities.
        await read('/api/status');
        const live = force || failures['/api/status'] ? null : next['/api/status'] as ApiResponses['/api/status'];
        if (!live?.stored || stored.value?.hash !== live.stored.hash || stored.value.revision !== live.stored.revision)
            await read('/api/config');
        if (live?.active?.generation_id === undefined || !sameGeneration(active.value, live.active))
            await read('/api/config/active');
        const stateStarted = now();
        await read('/api/devices/state');
        const current = (next['/api/devices/state'] as ApiResponses['/api/devices/state'] | undefined)?.active;
        if (live && !failures['/api/devices/state'] && current && !sameGeneration(current, (next['/api/config/active'] as ApiResponses['/api/config/active'] | undefined)?.active))
            await read('/api/config/active');
        snapshot.value = { ...next } as Snapshot;
        errors.value = { ...failures };
        sampledAt = stateStarted;
        sampledVersion.value = version;
        ageSnapshot();
        updatedAt.value = Date.now();
        loading.value = false;

        // A slow journal must never block the first usable screen.
        if (historyRequested) {
            historyRequested = false;
            historyLoading.value = true;
            await read('/api/executions');
            ageSnapshot(); // History completion must not renew old readings.
            snapshot.value = { ...next } as Snapshot;
            errors.value = { ...failures };
            historyLoading.value = false;
        }
    }
    return { ageSnapshot, invalidateSnapshot, needsSnapshot, visibilityVersion: readonly(visibilityVersion),
        historyLoading: readonly(historyLoading), snapshot: readonly(snapshot), errors: readonly(errors), loading: readonly(loading), updatedAt: readonly(updatedAt),
        status, stored, active, states, configuration, devices: deviceViews, zones: zoneViews, stateMismatch, pending, executions, health, refresh };
}
export const system = createSystemStore();
