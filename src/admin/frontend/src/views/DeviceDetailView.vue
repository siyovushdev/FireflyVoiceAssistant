<script setup lang="ts">
import { computed } from 'vue';
import { useRoute, useRouter } from 'vue-router';
import DeviceControls from '../components/DeviceControls.vue';
import { manual } from '../stores/manual.js';
import { system } from '../stores/system.js';
import { formatTime } from '../adapters/catalog.js';
import { deviceIcon } from '../adapters/deviceDisplay.js';
import { isFavorite, toggleFavorite } from '../stores/favorites.js';
import PropertyEvidence from '../components/PropertyEvidence.vue';
import DeviceAvailability from '../components/DeviceAvailability.vue';
import UiIcon from '../components/UiIcon.vue';

const route = useRoute(), router = useRouter();
const device = computed(() => system.devices.value.find(item => item.id === route.params.id));
function returnToList(event: MouseEvent) {
    // When the entry is a deep link there may be no catalog in this tab.
    if (!event.metaKey && !event.ctrlKey && !event.shiftKey && !event.altKey && event.button === 0 &&
        /^\/devices(?:\?|$)/.test(window.history.state?.back ?? '')) {
        event.preventDefault();
        router.back();
    }
}
</script>
<template>
    <div class="between detail-tools">
        <a class="back-link link" href="#/devices" @click="returnToList"><UiIcon name="back" />Все устройства</a>
        <button v-if="device" class="iconbtn" :aria-pressed="isFavorite(device.id)" aria-label="Избранное"
            :title="isFavorite(device.id) ? 'Убрать из избранного' : 'Добавить в избранное'" @click="toggleFavorite(device.id)">
            <UiIcon :name="isFavorite(device.id) ? 'starFill' : 'star'" />
        </button>
    </div>
    <template v-if="device">
        <div class="detail-heading">
            <div class="avatar soft"><UiIcon :name="deviceIcon(device.name)" /></div>
            <div><h2>{{ device.name }}</h2><p>{{ device.location }}<span v-if="!device.enabled"> · Отключено в настройках</span></p></div>
        </div>
        <div class="two-columns quick">
            <section class="panel">
                <h2>Состояние</h2>
                <PropertyEvidence v-for="property in device.properties" :key="property.id" :property="property" />
                <p v-if="!device.properties.length" class="muted">Свойства состояния не заданы.</p>
                <DeviceAvailability :device="device" />
            </section>
            <DeviceControls :key="device.id + '-' + system.active.value?.generation_id" :id="device.id" />
        </div>
        <div class="inline-actions">
            <button :disabled="manual.busy.value" @click="manual.begin('device', device.id)">Редактировать устройство</button>
            <button :disabled="manual.busy.value" @click="manual.begin('connection', device.id)">Настроить подключение</button>
            <RouterLink class="link" :to="{ path: '/setup', query: { device: device.id } }"><UiIcon name="ai" />Настроить с ИИ</RouterLink>
        </div>
        <details class="panel">
            <summary>Подключение</summary>
            <p class="connection-summary">{{ device.connection }}</p>
            <p v-for="name in device.connectionNames" :key="name">{{ name }}</p>
            <p v-for="endpoint in device.endpoints" :key="endpoint">{{ endpoint }}</p>
            <dl class="facts">
                <dt>Связь</dt><dd>{{ device.reachability }}</dd>
                <dt>Последний успешный обмен</dt><dd>{{ formatTime(device.lastSuccess) }}</dd>
                <dt>Чтение состояния</dt><dd>{{ device.observation ? 'Настроено' : 'Не настроено' }}</dd>
            </dl>
            <p class="muted">Успешная отправка команды ещё не подтверждает состояние устройства.</p>
        </details>
        <details class="panel">
            <summary>Возможности устройства</summary>
            <p v-if="device.description" class="muted">{{ device.description }}</p>
            <div class="capability-list">
                <article v-for="action in device.actions" :key="action.id">
                    <strong>{{ action.name }}</strong><span v-if="!action.enabled" class="caption">Отключено</span>
                    <p>{{ action.description }}</p>
                    <p v-for="parameter in action.parameters" :key="parameter.id" class="muted">
                        {{ parameter.name }}{{ parameter.unit ? ' · ' + (parameter.unit === 'percent' ? '%' : parameter.unit) : '' }}
                    </p>
                </article>
            </div>
            <p v-if="!device.actions.length" class="muted">Действия ещё не заданы.</p>
        </details>
    </template>
    <p v-else-if="!system.updatedAt.value" class="empty-panel" role="status">Загружаем устройство…</p>
    <div v-else class="empty-panel"><h2>Устройство недоступно</h2><p>Проверьте, есть ли оно в текущей конфигурации.</p></div>
</template>
<style scoped>
.detail-tools { margin-bottom: 12px; }
.detail-tools .iconbtn[aria-pressed=true] { color: var(--green); background: var(--mint); }
.detail-heading { display: flex; align-items: center; gap: 12px; margin: 0 0 16px; }
.detail-heading h2 { margin: 0; font-size: 24px; }
.detail-heading p { color: var(--sub); margin: 0; }
.detail-heading > div, .quick > *, details.panel { min-width: 0; overflow-wrap: anywhere; }
.quick { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 340px), 1fr)); gap: 16px; margin-bottom: 16px; }
.quick .panel { margin-bottom: 0; }
details.panel { margin-top: 16px; }
details[open] summary { margin-bottom: 14px; }
</style>
