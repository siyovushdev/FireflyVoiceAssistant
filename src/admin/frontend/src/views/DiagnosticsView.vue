<script setup lang="ts">
import { computed, ref } from 'vue';
import { adminRequest } from '../api/admin.js';
import { system } from '../stores/system.js';
import { diagnosticRecords } from '../adapters/commandTrace.js';
import { telemetryIssue } from '../adapters/deviceDisplay.js';
import CommandTrace from '../components/CommandTrace.vue';
import RecentActions from '../components/RecentActions.vue';
import UiIcon from '../components/UiIcon.vue';

const { status, configuration, devices, errors } = system;
const speechMessage = ref('');
const records = computed(() => diagnosticRecords(status.value));
const warnings = computed(() => devices.value.filter(telemetryIssue));
const subsystems = computed(() => {
    const details = status.value?.health?.subsystems;
    const names = { wake: 'Пробуждение', stt: 'Распознавание речи', llm: 'Модель ИИ', hardware_execution: 'Управление устройствами' };
    return Object.entries(names).map(([id, name]) => {
        const value = details && typeof details === 'object' && id in details ? (details as Record<string, {status?:string}>)[id]?.status : undefined;
        return { name, ready: value === 'ready', label: !value ? 'Нет данных' : value === 'ready' ? 'Готово' : value === 'starting' ? 'Запуск' : 'Требует проверки' };
    });
});
async function stopSpeech() {
    try { await adminRequest('/api/voice/stop', {}); speechMessage.value = 'Запрошена остановка речи. Команды устройствам не отменяются и не повторяются.'; }
    catch { speechMessage.value = 'Не удалось запросить остановку речи.'; }
}
</script>
<template>
    <div class="split">
        <section class="card">
            <h2>Последняя команда</h2>
            <CommandTrace v-if="records.command" :record="records.command" :configuration="configuration" />
            <p v-else class="muted">Разбор появится после команды.</p>
            <RouterLink class="link" to="/advanced/playground">Проверить фразу <UiIcon name="right" /></RouterLink>
        </section>
        <section class="card">
            <h2>{{ system.health.value }}</h2>
            <template v-if="!errors['/api/status']">
                <div v-for="part in subsystems" :key="part.name" class="item between">
                    {{ part.name }}<span><i class="dot" :class="part.ready ? 'on' : 'issue'"></i> {{ part.label }}</span>
                </div>
            </template>
            <div v-if="warnings.length" class="notice warning">
                Нет свежих данных от
                <RouterLink v-for="d in warnings" :key="d.id" :to="'/devices/' + d.id"> {{ d.name }} · {{ d.location }} · {{ telemetryIssue(d) }} </RouterLink>
            </div>
            <RouterLink class="link" to="/states">Данные от устройств <UiIcon name="right" /></RouterLink>
        </section>
        <section class="card">
            <h2>Последнее голосовое обращение</h2>
            <CommandTrace v-if="records.voice" :record="records.voice" :configuration="configuration" />
            <p v-else class="muted">Голосовых обращений ещё нет.</p>
            <h3>Голосовые ответы</h3>
            <p>{{ status?.speech?.state === 'silent' ? 'Голосовой ответ не требуется' : status?.speech?.state ?? 'Нет данных' }}</p>
            <p v-if="status?.speech?.error" class="notice warning">{{ status.speech.error }}</p>
            <button type="button" class="below" @click="stopSpeech">Остановить речь</button>
            <p role="status">{{ speechMessage }}</p>
        </section>
        <section class="card">
            <h2>Технические данные</h2>
            <details><summary>Статус и сборка</summary><pre>{{ JSON.stringify(status, null, 2) }}</pre></details>
            <details><summary>Журнал в JSON</summary><pre>{{ JSON.stringify(system.executions.value, null, 2) }}</pre></details>
        </section>
    </div>
    <h2 class="section">Последние действия</h2>
    <RecentActions :limit="12" />
</template>
