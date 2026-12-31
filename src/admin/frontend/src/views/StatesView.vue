<script setup lang="ts">
import { system } from '../stores/system.js';
import PropertyEvidence from '../components/PropertyEvidence.vue';
import DeviceAvailability from '../components/DeviceAvailability.vue';
import UiIcon from '../components/UiIcon.vue';

const { devices, configuration, updatedAt } = system;
</script>
<template>
    <p class="page-description">На открытой странице показания обновляются каждые 10 секунд. Просмотр не отправляет команд оборудованию.</p>
    <section v-for="device in devices" :key="device.id" class="panel state-row" :data-device-id="device.id">
        <div>
            <h2><RouterLink :to="'/devices/' + device.id">{{ device.name }} <UiIcon name="right" /></RouterLink></h2>
            <p class="location">{{ device.location }}</p>
            <DeviceAvailability :device="device" />
            <small>{{ device.reachability }}</small>
        </div>
        <div class="state-properties">
            <PropertyEvidence v-for="property in device.properties" :key="property.id" :property="property" />
            <p v-if="!device.properties.length" class="muted">Свойства состояния не заданы.</p>
        </div>
    </section>
    <p v-if="!devices.length" class="empty-panel" role="status">
        {{ configuration ? 'Добавьте устройства, чтобы видеть показания.' : updatedAt ? 'Данные недоступны.' : 'Загружаем показания…' }}
    </p>
</template>
<style scoped>
.page-description { margin: 14px 0 22px; }
.state-row > div { min-width: 0; overflow-wrap: anywhere; }
.state-row .location { font-size: 14px; color: var(--sub); }
.state-row a { color: var(--ink); }
.state-row a:hover { color: var(--green); }
</style>
