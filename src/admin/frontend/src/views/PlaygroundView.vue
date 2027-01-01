<script setup lang="ts">
import { foreground } from '../stores/foreground.js';
import { manual } from '../stores/manual.js';
import { ref } from 'vue';
import { adminRequest, issuesOf, type AdminReply, type Issue } from '../api/admin.js';
import { system } from '../stores/system.js';
import TaskErrors from '../components/forms/TaskErrors.vue';
import AdminVoice from '../components/AdminVoice.vue';
import CommandTrace from '../components/CommandTrace.vue';
const simulated = ref(false);
const text = ref(''), busy = ref(false), voiceBusy = ref(false), issues = ref<Issue[]>([]), result = ref<AdminReply | null>(null), mode = ref('');
async function run(execute: boolean, production: boolean) {
    if (busy.value || voiceBusy.value || manual.setup.value?.active || !text.value.trim()) return;
    if (production && !confirm(`Отправить настоящую команду устройствам?\n\n«${text.value}»`)) return;
    busy.value = true; issues.value = []; result.value = null;
    simulated.value = execute && !production;
    mode.value = !execute ? 'Понять фразу · без исполнения' : production ? 'Выполнить дома · реальное оборудование' : 'Симуляция · виртуальное состояние';
    const progress = foreground.begin(execute ? 'command' : 'preview');
    try { result.value = await adminRequest('/api/test-command', { text: text.value, execute, production }); }
    catch (error) { issues.value = issuesOf(error); }
    finally { progress.stage('refresh'); try { await system.refresh(); } finally { busy.value = false; progress.finish(); } }
}
</script>
<template>
    <div class="playground">
        <section class="panel" :aria-busy="busy">
            <h2>Как Амина поймёт фразу</h2>
            <p class="muted">Проверка использует текущие настройки дома. Изменения в плане пока не действуют.</p>
            <label>Команда<textarea v-model="text" rows="3" placeholder="Например, включи свет на кухне" :disabled="busy"></textarea></label>
            <fieldset :disabled="busy"><AdminVoice v-model="text" @busy="voiceBusy = $event; manual.voiceBusy.value = $event" /></fieldset>
            <p v-if="manual.setup.value?.active" class="notice warning">Завершите настройку с ИИ перед проверкой.</p>
            <fieldset :disabled="busy || voiceBusy || manual.setup.value?.active || !text.trim()">
                <div class="inline-actions">
                    <button class="primary" @click="run(false, false)">Понять фразу</button>
                    <button @click="run(true, false)">Симуляция</button>
                </div>
                <p class="muted">Оба режима безопасны. Симуляция меняет только виртуальное состояние.</p>
                <div class="real-action">
                    <strong>Реальные устройства</strong>
                    <button class="danger" @click="run(true, true)">Выполнить дома</button>
                </div>
            </fieldset>
        </section>
        <section class="panel" aria-live="polite">
            <h2>{{ result ? mode : 'Результат' }}</h2>
            <TaskErrors :issues="issues" />
            <template v-if="result">
                <CommandTrace :record="result" :simulated="simulated" :configuration="system.configuration.value" />
                <p v-if="!simulated">Фактическое состояние смотрите в <RouterLink to="/devices">карточке устройства</RouterLink> после получения ответа от него.</p>
                <details><summary>Технические сведения</summary><pre>{{ JSON.stringify(result, null, 2) }}</pre></details>
            </template>
            <p v-else-if="!issues.length" class="muted">{{ busy ? 'Ждём ответ…' : 'Здесь появятся выбранные устройства и действия или причина отказа.' }}</p>
        </section>
    </div>
</template>
<style scoped>
.playground { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 400px), 1fr)); gap: 18px; align-items: start; }
.playground > section, fieldset { min-width: 0; }
.playground > section { margin: 0; }
fieldset { margin: 0; padding: 0; border: 0; }
.real-action { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 10px; padding-top: 16px; border-top: 1px solid var(--line); }
</style>
