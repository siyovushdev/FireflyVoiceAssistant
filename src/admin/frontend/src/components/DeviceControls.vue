<script setup lang="ts">
import { computed, ref } from 'vue';
import { manual } from '../stores/manual.js';
import { system } from '../stores/system.js';
import { commandIntent, disabledReason } from '../adapters/commands.js';
import { useDeviceCommand } from '../composables/useDeviceCommand.js';
import { initial } from '../adapters/editing.js';
import type { ActionDto, Scalar } from '../types/wire.js';
import ScalarInput from './forms/ScalarInput.vue';
import UiIcon from './UiIcon.vue';

const props = defineProps<{ id: string }>();
const { config, mode, busy, blocked, canCommand, error, message, details, send, poll } = useDeviceCommand(props.id);
const device = computed(() => config.value?.devices.find(d => d.id === props.id));
const argumentsByAction = ref<Record<string, Record<string, Scalar>>>({});
function args(action: ActionDto) {
    argumentsByAction.value[action.id] ??= Object.fromEntries(action.parameters.map(p => [p.id, initial(p)]));
    return argumentsByAction.value[action.id];
}
const offline = computed(() => system.devices.value.find(d => d.id === props.id)?.availability === 'offline');
const actions = computed(() => {
    const target = device.value, active = config.value;
    if (!active || !target) return [];
    return active.actions.filter(a => target.action_ids.includes(a.id)).map(action => ({
        action, reason: disabledReason(active, target, action),
        command: commandIntent(active, target, action, args(action)),
    }));
});
</script>
<template>
    <section class="panel operational" :aria-busy="busy">
        <h2>Действия</h2>
        <p v-if="manual.dirty.value || system.pending.value" class="notice">Управление использует действующую конфигурацию. План ещё не применён.</p>
        <p v-if="!actions.length" class="muted">{{ device ? 'Действия ещё не заданы.' : 'Устройство не активно.' }}</p>
        <p v-if="offline" class="notice warning">Нет свежей обратной связи. Управление временно недоступно.</p>
        <div class="actions">
            <article v-for="{ action, reason, command } in actions" :key="action.id" :class="{ wide: action.parameters.length || reason || !command }">
                <template v-if="reason"><strong>{{ action.name }}</strong><p class="muted">{{ reason }}</p></template>
                <template v-else>
                    <div v-if="action.parameters.length" class="form-grid">
                        <ScalarInput v-for="parameter in action.parameters" :key="parameter.id" :field="parameter" v-model="args(action)[parameter.id]" :label="parameter.name" />
                    </div>
                    <template v-if="command">
                        <button class="btn" type="button" :disabled="busy || !canCommand" @click="send(command)">{{ action.name }}</button>
                        <p v-if="manual.advanced.value" class="muted">«{{ command.text }}»</p>
                    </template>
                    <template v-else>
                        <strong>{{ action.name }}</strong>
                        <p>Нужна точная команда. <RouterLink to="/advanced/playground">Ввести вручную</RouterLink></p>
                    </template>
                </template>
            </article>
        </div>
        <button v-if="mode === 'manual'" class="link read" type="button" :disabled="blocked" @click="poll"><UiIcon name="refresh" />Прочитать состояние</button>
        <p v-if="mode === 'manual'" class="muted">Чтобы проверить результат команды, нажмите «Прочитать состояние».</p>
        <p v-else-if="mode === 'automatic'" class="muted">Обновляется автоматически по MQTT.</p>
        <p v-else-if="mode === 'disabled'" class="muted">Подключение для чтения отключено.</p>
        <p v-else-if="mode === 'none'" class="muted">Нет обратной связи. Само устройство не подтверждает результат.</p>
        <p v-if="error" class="notice warning" role="alert">{{ error }}</p>
        <p v-else-if="message" class="result" role="status">{{ message }}</p>
        <details v-if="manual.advanced.value && details"><summary>Ответ сервера</summary><pre>{{ JSON.stringify(details, null, 2) }}</pre></details>
    </section>
</template>
<style scoped>
.actions { display: flex; flex-wrap: wrap; gap: 12px; margin: 14px 0; }
.actions article { flex: 1 1 120px; min-width: 0; overflow-wrap: anywhere; }
.actions article.wide { flex-basis: 100%; }
.actions .btn { width: 100%; background: var(--mint); color: var(--green); }
.read { padding: 0; background: none; border: 0; }
.result { color: var(--green); margin-top: 12px; }
</style>
