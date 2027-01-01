<script setup lang="ts">
import { formatAge, type DeviceView } from '../adapters/catalog.js';
defineProps<{ device: DeviceView }>();
</script>
<template>
    <div class="device-availability" :data-availability="device.availability">
        <span v-if="device.availabilityReason === 'transport_unreachable'" class="evidence offline">Нет связи. Прочитайте состояние повторно.</span>
        <span v-else class="evidence" :class="device.availability">
            <i class="dot" :class="{ on: device.availability === 'online', issue: device.availability === 'offline' }"></i>
            {{ device.availability === 'online' ? 'Онлайн' : device.availability === 'offline' ? (device.availabilityReason === 'observation_disconnected' ? 'Нет связи' : 'Нет свежих данных') : 'Доступность неизвестна' }}
        </span>
        <small v-if="device.observationAge !== null">Данные получены {{ formatAge(device.observationAge) }}</small>
        <small v-if="device.availability === 'offline'">
            {{ device.availabilityReason === 'observation_disconnected' ? 'Проверьте подключение устройства и связь с брокером MQTT.' : 'Показания устарели. Питание может оставаться включённым.' }}
        </small>
    </div>
</template>
<style scoped>
.device-availability { display: flex; align-items: baseline; flex-wrap: wrap; gap: 4px 12px; }
.device-availability .evidence { display: inline-flex; align-items: center; gap: 6px; font-size: 14px; color: var(--sub); }
.device-availability .online { color: var(--green); }
.device-availability .offline { color: var(--orange); }
</style>
