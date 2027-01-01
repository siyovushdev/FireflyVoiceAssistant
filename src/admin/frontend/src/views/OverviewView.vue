<script setup lang="ts">
import { UNASSIGNED_ZONE } from '../adapters/zoneFilter.js';
import { computed, ref, watch } from 'vue';
import { system } from '../stores/system.js';
import { session } from '../stores/setup.js';
import { modelLabels } from '../stores/modelLabels.js';
import { isFavorite } from '../stores/favorites.js';
import { formatAge } from '../adapters/catalog.js';
import { confirmedPower } from '../adapters/commands.js';
import UiIcon from '../components/UiIcon.vue';
import RoomFilter from '../components/RoomFilter.vue';
import DeviceCard from '../components/DeviceCard.vue';
import RecentActions from '../components/RecentActions.vue';

const { devices, zones, configuration, status, health, errors } = system;
const room = ref('');
watch(zones, () => {
    if (room.value === UNASSIGNED_ZONE ? !devices.value.some(d => d.locationId === null) : !zones.value.some(z => z.id === room.value)) room.value = '';
});
const filtered = computed(() => devices.value
    .filter(d => !room.value || d.locationId === (room.value === UNASSIGNED_ZONE ? null : room.value))
    .sort((a,b) => Number(isFavorite(b.id)) - Number(isFavorite(a.id))));
const count = computed(() => {
    const n = devices.value.length;
    const unit = n % 100 >= 11 && n % 100 <= 14 ? 'устройств' : n % 10 === 1 ? 'устройство' : [2,3,4].includes(n % 10) ? 'устройства' : 'устройств';
    const on = devices.value.filter(d => confirmedPower(d) === true).length;
    const unknown = devices.value.filter(d => confirmedPower(d) === null).length;
    return n + ' ' + unit + (unknown === n ? '' : ' · ' + on + ' включено') + (unknown ? ' · ' + unknown + ' без данных о питании' : '');
});
const offline = computed(() => devices.value.filter(d => d.enabled && d.availability === 'offline'));
const ready = computed(() => !errors.value['/api/status'] && status.value?.runtime_ready && status.value?.stt_ready &&
    status.value.health?.overall === 'ready' && !status.value.health.stopping && !session.value?.active);
const speech = computed(() => {
    if (session.value?.active) return 'Команды на паузе';
    if (ready.value) return status.value?.runtime_busy ? 'Амина занята' : 'Амина готова';
    if (status.value?.health?.overall === 'ready' && !errors.value['/api/status']) return 'Голос недоступен';
    return health.value;
});
</script>

<template>
    <div class="between title home-title" :class="{ long: (configuration?.system.name.length ?? 0) > 12 }">
        <div><h1>{{ configuration?.system.name || 'Мой дом' }}</h1><p v-if="configuration">{{ count }}</p></div>
        <RouterLink class="btn primary" to="/setup"><UiIcon name="plus" />Добавить</RouterLink>
    </div>
    <div class="dash">
        <RouterLink class="assistant" :to="session?.active ? '/setup' : '/system'">
            <div class="row">
                <div class="avatar glow"><UiIcon name="mic" /></div>
                <div><h3>{{ speech }}</h3>
                    <small v-if="session?.active">Вернуться к настройке</small>
                    <small v-else-if="!ready || !modelLabels.commands">Проверить голос и ИИ</small>
                    <small v-else>{{ modelLabels.localCommands ? 'Голос и ИИ работают локально' : 'Голос локально · ИИ в облаке' }}</small>
                </div>
            </div>
            <svg class="wave" viewBox="0 0 90 44" aria-hidden="true"><path v-for="(h,i) of [8,14,24,13,31,43,22,14,26,34,13,21,10,6]" :key="i" :d="'M'+(3+i*6)+' '+(22-h/2)+'v'+h" :opacity="1-Math.abs(6-i)*.08" /></svg>
            <UiIcon name="right" />
        </RouterLink>
        <RouterLink v-if="offline.length" class="card attention" :to="offline.length === 1 ? '/devices/' + offline[0].id : '/states'">
            <div class="row">
                <div class="avatar"><UiIcon name="off" /></div>
                <div><h3>{{ offline.length === 1 ? offline[0].name + (offline[0].availabilityReason === 'observation_disconnected' ? ' · Нет связи' : ' · Данные устарели') : 'Нет свежих данных · ' + offline.length }}</h3>
                    <small>{{ offline.length === 1 ? offline[0].location + ' · ' + formatAge(offline[0].observationAge) : offline.slice(0, 3).map(d => d.name).join(', ') }}</small>
                </div>
            </div><UiIcon name="right" />
        </RouterLink>
        <RouterLink v-else class="card attention normal" to="/advanced/playground">
            <div class="row"><div class="avatar"><UiIcon name="ai" /></div>
                <div><h3>Проверить команду</h3><small>Как Амина поймёт вашу фразу</small></div>
            </div><UiIcon name="right" />
        </RouterLink>
    </div>
    <div class="between"><h2>Устройства</h2><RouterLink class="link" to="/devices">Все устройства <UiIcon name="right" /></RouterLink></div>
    <template v-if="devices.length">
        <RoomFilter v-model="room" :zones="zones" :unassigned="devices.some(d => d.locationId === null)" />
        <div class="grid"><DeviceCard v-for="device in filtered" :key="device.id" :device="device" /></div>
        <p v-if="!filtered.length" class="empty-panel">В этой зоне нет устройств.</p>
    </template>
    <div v-else-if="configuration" class="empty-panel"><h3>В системе пока нет устройств</h3>
        <p>Опишите устройство Амине или добавьте его вручную.</p>
        <RouterLink class="link" to="/setup">Настроить с ИИ <UiIcon name="right" /></RouterLink>
    </div>
    <p v-else role="status" class="empty-panel">{{ system.updatedAt.value ? 'Устройства недоступны' : 'Загружаем устройства…' }}</p>
    <div class="between section"><h2>Последнее действие</h2><RouterLink class="link" to="/diagnostics">Подробнее <UiIcon name="right" /></RouterLink></div>
    <RecentActions :limit="1" />
</template>
