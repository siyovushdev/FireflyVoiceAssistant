import { computed, onMounted, onUnmounted, watch } from 'vue';
import { useRoute } from 'vue-router';
import { messagePending, refreshSession, restoreSession, setupBusy, session, transitioning } from '../stores/setup.js';
import { refreshIntervalMs, system } from '../stores/system.js';
import { stateTtlMs } from '../adapters/catalog.js';
import { refreshLabels } from '../stores/modelLabels.js';

export function useRefresh() {
    const route = useRoute();
    const showHistory = computed(() => route.path === '/overview' || route.path === '/diagnostics');
    const refreshData = () => {
        if (document.hidden || setupBusy.value || transitioning.value) return;
        void system.refresh(false, showHistory.value);
    };
    const refreshSetup = () => {
        if (!document.hidden) void refreshSession().catch(() => undefined);
    };
    const visibleRefresh = (resumed = false) => {
        if (document.hidden) return;
        refreshData();
        refreshSetup();
        if (['/overview', '/setup', '/system'].includes(route.path)) void refreshLabels(resumed);
    };
    const visibilityChanged = () => {
        system.invalidateSnapshot();
        visibleRefresh(true);
    };
    // Expire the next confirmed reading even if the network is slow or
    // blocked. This timer only updates local evidence and sends no requests.
    watch(system.devices, (devices, _, onCleanup) => {
        if (document.hidden) return;
        let age = -1;
        for (const device of devices) {
            if (device.availability === 'online') age = Math.max(age, device.observationAge ?? 0);
            for (const property of device.properties) {
                if (property.tone === 'confirmed') age = Math.max(age, property.observationAge ?? 0);
            }
        }
        if (age < 0) return;
        const expiry = setTimeout(system.ageSnapshot, stateTtlMs - age + 1);
        onCleanup(() => clearTimeout(expiry));
    });
    let timer: ReturnType<typeof setInterval> | undefined;
    onMounted(() => {
        // During model entry the runtime rejects state reads. Resolve ownership first.
        void restoreSession().then(refreshData);
        timer = setInterval(() => visibleRefresh(), refreshIntervalMs);
        document.addEventListener('visibilitychange', visibilityChanged);
    });
    watch(transitioning, (busy, wasBusy) => {
        if (wasBusy && !busy) refreshData();
    });
    watch(showHistory, visible => { if (visible) refreshData(); });
    // Stay responsive during short transitions, including entry from a manual editor.
    // Only the Setup status is needed. No extra reads of devices or command history.
    watch(() => {
        if (messagePending.value || session.value?.status === 'planning') return 2000;
        return transitioning.value ? 300 : 0;
    }, (interval, _, onCleanup) => {
        if (!interval) return;
        let running = false;
        const fast = setInterval(() => {
            if (document.hidden || running) return;
            running = true;
            void refreshSession(true).catch(() => undefined).finally(() => { running = false; });
        }, interval);
        onCleanup(() => clearInterval(fast));
    }, { immediate: true });
    onUnmounted(() => {
        clearInterval(timer);
        document.removeEventListener('visibilitychange', visibilityChanged);
    });
}
