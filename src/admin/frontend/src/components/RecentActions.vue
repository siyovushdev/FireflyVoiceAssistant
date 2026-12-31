<script setup lang="ts">
import { computed } from 'vue';
import { system } from '../stores/system.js';
import { confirmedPower } from '../adapters/commands.js';
import { formatTime, sameGeneration } from '../adapters/catalog.js';
import UiIcon from './UiIcon.vue';

const props = defineProps<{ limit: number }>();
const entries = computed(() => {
    const active = system.active.value;
    const current = sameGeneration(active, system.snapshot.value['/api/executions']?.active);
    return system.executions.value.slice(-props.limit).reverse().map(event => {
        const config = current && active && active.generation_id === event.generation_id ? active.configuration : null;
        const device = config && system.devices.value.find(d => d.id === event.execution.targetId);
        const name = device?.name ?? 'Устройство из прежней версии';
        const power = device && confirmedPower(device);
        const observed = device?.properties.find(p => p.id === 'power')?.timestamp;
        const reading = typeof power === 'boolean' && observed && observed >= event.timestamp_ms && event.source !== 'admin-test'
            ? 'Устройство сообщило в ' + formatTime(observed) + (power ? ' — включено' : ' — выключено') : '';
        const action = config?.actions.find(a => a.id === event.execution.actionId)?.name;
        const source = event.source === 'admin-test' ? 'Симуляция' : event.source === 'voice' ? 'Голос' : 'Панель';
        return { ...event, device, name, action, source, reading };
    });
});
</script>
<template>
    <p v-if="!entries.length" class="muted">{{ system.historyLoading.value ? 'Загружаем историю…' : 'История действий пуста или недоступна.' }}</p>
    <div v-for="e in entries" :key="e.sequence" class="card event">
        <div class="avatar" :class="e.execution.success ? 'soft' : 'warn'"><UiIcon :name="e.execution.success ? 'check' : 'warning'" /></div>
        <div><b><RouterLink v-if="e.device" :to="'/devices/' + e.device.id">{{ e.name }}</RouterLink><template v-else>{{ e.name }}</template> {{ e.action ? '· ' + e.action : '' }}</b>
            <small>{{ e.source }} · {{ e.execution.success ? 'Команда принята' : 'Ошибка выполнения' }}</small>
            <small v-if="e.source !== 'Симуляция'">{{ e.reading || 'Нет свежего подтверждения питания после команды' }}</small>
        </div>
        <time>{{ formatTime(e.timestamp_ms) }}</time>
    </div>
</template>
