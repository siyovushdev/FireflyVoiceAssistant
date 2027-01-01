<script setup lang="ts">
import { formatAge, type DeviceView } from '../adapters/catalog.js';
import { telemetryIssue } from '../adapters/deviceDisplay.js';
import { computed } from 'vue';
const props = defineProps<{ device: DeviceView }>();
const issue = computed(() => telemetryIssue(props.device));
</script>
<template>
    <div class="device-availability" :data-availability="device.availability">
        <span class="evidence" :class="issue ? 'offline' : device.availability">
            <i class="dot" :class="{ on: !issue && device.availability === 'online', issue: !!issue }"></i>
            {{ issue || (device.availability === 'online' ? 'Онлайн' : 'Доступность неизвестна') }}
        </span>
        <small v-if="device.observationAge !== null">Данные получены {{ formatAge(device.observationAge) }}</small>
        <small v-if="issue && device.observationMode === 'manual'">Прочитайте состояние повторно.</small>
        <small v-else-if="device.availabilityReason === 'observation_disconnected'">Проверьте подключение устройства и связь с брокером MQTT.</small>
        <small v-else-if="device.availability === 'offline'">Питание может оставаться включённым.</small>
    </div>
</template>
<style scoped>
.device-availability { display: flex; align-items: baseline; flex-wrap: wrap; gap: 4px 12px; }
.device-availability .evidence { display: inline-flex; align-items: center; gap: 6px; font-size: 14px; color: var(--sub); }
.device-availability .online { color: var(--green); }
.device-availability .offline { color: var(--orange); }
</style>
