import { computed, onMounted, onUnmounted, watch } from 'vue';
import { useRoute } from 'vue-router';
import { messagePending, refreshSession, restoreSession, setupBusy, session, transitioning } from '../stores/setup.js';
import { system } from '../stores/system.js';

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
    const visibleRefresh = () => { refreshData(); refreshSetup(); };
    let timer: ReturnType<typeof setInterval> | undefined;
    onMounted(() => {
        // During model entry the runtime rejects state reads. Resolve ownership first.
        void restoreSession().then(refreshData);
        timer = setInterval(visibleRefresh, 10000);
        document.addEventListener('visibilitychange', visibleRefresh);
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
        document.removeEventListener('visibilitychange', visibleRefresh);
    });
}
