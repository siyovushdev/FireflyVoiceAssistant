<script setup lang="ts">
import { computed, onMounted, onUnmounted, ref, watch } from 'vue';
import { useRoute } from 'vue-router';
import ForegroundStatus from './components/ForegroundStatus.vue';
import UiIcon from './components/UiIcon.vue';
import TaskPanel from './components/TaskPanel.vue';
import { foreground } from './stores/foreground.js';
import * as setup from './stores/setup.js';
import { manual } from './stores/manual.js';
import { system } from './stores/system.js';
import { refreshLabels } from './stores/modelLabels.js';
import { navigation, section } from './router/index.js';
import { useRefresh } from './composables/useRefresh.js';
import { issueMessage } from './adapters/manualValidation.js';
import { formatTime } from './adapters/catalog.js';

const route = useRoute();
const { stored, active, errors, loading, updatedAt, pending, stateMismatch, health } = system;
const current = computed(() => section(route.path));
const canReview = computed(() => (manual.dirty.value || pending.value) && !setup.proposal.value);
const statusTone = computed(() => {
    if (errors.value['/api/status'] || !system.status.value || system.status.value.health?.stopping) return 'issue';
    return system.status.value.health?.overall === 'ready' && !setup.session.value?.active ? 'on' : 'issue';
});
const dark = ref(false);
try { dark.value = localStorage.getItem('firefly-theme') === 'dark'; } catch { /* Optional preference */ }
watch(dark, value => {
    document.documentElement.classList.toggle('dark', value);
    try { localStorage.setItem('firefly-theme', value ? 'dark' : 'light'); } catch { /* Session only */ }
}, { immediate: true });
watch(() => route.path, path => {
    if (['/overview', '/setup', '/system'].includes(path)) void refreshLabels();
}, { immediate: true });
const refreshNow = () => foreground.run('refresh', async () => {
    await system.refresh(true, ['/overview', '/diagnostics'].includes(route.path));
    if (['/overview', '/setup', '/system'].includes(route.path)) await refreshLabels();
});
useRefresh();
const leave = (event: BeforeUnloadEvent) => {
    if (!setup.saveInputForReload() || manual.dirty.value) { event.preventDefault(); event.returnValue = ''; }
};
onMounted(() => window.addEventListener('beforeunload', leave));
onUnmounted(() => window.removeEventListener('beforeunload', leave));
const focusMain = () => document.getElementById('main-content')?.focus();
</script>

<template>
    <a class="skip-link" href="#main-content" @click.prevent="focusMain">К содержимому</a>
    <header class="app-header">
        <div class="shell between">
            <RouterLink class="brand" to="/overview"><img src="./styles/mark.svg" alt="" width="36" height="36">firefly</RouterLink>
            <nav aria-label="Основные разделы">
                <RouterLink v-for="item in navigation" :key="item.path" v-slot="{ href, navigate }" :to="item.path" custom>
                    <a :href="href" :aria-current="current === item.path ? 'page' : undefined" @click="navigate">
                        <UiIcon :name="item.icon" />{{ item.title }}
                    </a>
                </RouterLink>
            </nav>
            <div class="row tools">
                <button class="iconbtn refresh" aria-label="Обновить данные" title="Обновить данные" :disabled="loading" @click="refreshNow"><UiIcon name="refresh" /></button>
                <button class="iconbtn" aria-label="Тёмная тема" :aria-pressed="dark" title="Переключить тему" @click="dark = !dark"><UiIcon :name="dark ? 'sun' : 'moon'" /></button>
            </div>
        </div>
    </header>
    <main id="main-content" class="shell" tabindex="-1">
        <div v-if="route.path !== '/overview'" class="title">
            <RouterLink v-if="current !== route.path && current === '/system'" to="/system" class="link"><UiIcon name="back" /> Система</RouterLink>
            <RouterLink v-if="['/zones', '/states'].includes(route.path)" to="/devices" class="link"><UiIcon name="back" /> Устройства</RouterLink>
            <h1>{{ route.meta.title }}</h1>
        </div>
        <div v-if="Object.keys(errors).length" class="notice warning" role="alert">
            <strong>Не все данные удалось обновить</strong>
            <p>Последние доступные сведения могут быть устаревшими.</p>
            <details><summary>Подробности</summary><ul><li v-for="(message, endpoint) in errors" :key="endpoint">{{ message }} <small>{{ endpoint }}</small></li></ul></details>
        </div>
        <div v-if="pending" class="notice warning" data-testid="pending">
            <strong>Есть сохранённые, но не применённые изменения</strong>
            <p>Дом работает по прежним настройкам. <template v-if="manual.advanced.value">Сохранённая версия {{ stored?.revision }}, активная {{ active?.revision ?? 'отсутствует' }}.</template></p>
        </div>
        <div v-if="stateMismatch" class="notice warning">Получены данные от другой версии. Состояния скрыты до следующего обновления.</div>
        <div v-if="setup.session.value?.active && route.path !== '/setup'" class="notice warning" role="status">
            {{ setup.entering.value ? 'Подготавливаем модель ИИ… Это может занять некоторое время.' : 'Идёт настройка. Рабочие голосовые команды приостановлены.' }}
            <RouterLink v-if="route.path !== '/setup'" to="/setup">Вернуться к настройке</RouterLink>
        </div>
        <div v-if="!route.meta.modelSettings" v-show="canReview" class="manual-toolbar between">
            <span>{{ manual.dirty.value ? 'Изменения в плане ещё не применены' : 'Сохранённая версия ждёт применения' }}</span>
            <button type="button" class="primary" :disabled="!canReview || manual.busy.value || manual.voiceBusy.value || !!manual.task.value || !!(manual.setup.value?.active && !setup.ready.value)" @click="manual.prepare()">Проверить изменения</button>
        </div>
        <p v-if="manual.outcome.value" class="notice" role="status">{{ manual.outcome.value }}</p>
        <p v-if="manual.issues.value.length && !manual.task.value && !manual.showReview.value" class="notice warning">{{ manual.issues.value.map(issueMessage).join(' ') }}</p>
        <div v-if="!updatedAt && current === '/devices'" class="empty-panel" role="status">Загружаем устройства…</div>
        <RouterView v-else />
        <footer class="page-footer">
            <span><i class="dot" :class="statusTone"></i> {{ health }} · <span data-testid="catalog-scope">{{ active ? (errors['/api/config/active'] ? 'Последняя известная активная конфигурация' : 'Активная конфигурация') : stored ? 'Сохранённая конфигурация · не активна' : 'Загрузка конфигурации' }}</span></span>
            <span>{{ updatedAt ? 'Последняя попытка обновления · ' + formatTime(updatedAt) : 'Ожидание данных' }}</span>
        </footer>
    </main>
    <ForegroundStatus v-if="!manual.task.value && !manual.showReview.value" class="foreground-floating" />
    <TaskPanel v-if="manual.task.value || manual.showReview.value" />
</template>
