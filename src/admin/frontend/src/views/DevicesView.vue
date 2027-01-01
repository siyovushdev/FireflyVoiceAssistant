<script setup lang="ts">
import { UNASSIGNED_ZONE } from '../adapters/zoneFilter.js';
import { computed } from 'vue';
import { useRoute, useRouter } from 'vue-router';
import { manual } from '../stores/manual.js';
import { system } from '../stores/system.js';
import { isFavorite } from '../stores/favorites.js';
import { confirmedPower } from '../adapters/commands.js';
import { changedDevices, telemetryIssue } from '../adapters/deviceDisplay.js';
import { zones as zonesFor } from '../adapters/catalog.js';
import DeviceCard from '../components/DeviceCard.vue';
import RoomFilter from '../components/RoomFilter.vue';
import UiIcon from '../components/UiIcon.vue';

const route = useRoute(), router = useRouter();
const { devices, configuration, zones, updatedAt } = system;
const statuses: Record<string, string> = { favorite: 'Избранное', on: 'Включено', offline: 'Нет свежих данных', changed: 'Изменения в плане' };
function filterParam(key: string) {
    return computed({
        get: () => typeof route.query[key] === 'string' ? route.query[key] : '',
        set: (value: string) => { void router.replace({ query: { ...route.query, [key]: value || undefined } }); },
    });
}
const search = filterParam('q'), selectedZone = filterParam('zone'), status = filterParam('state');
const filters = filterParam('filters');
const query = computed(() => search.value.trim().toLocaleLowerCase('ru'));
const filtered = computed(() => devices.value.filter(device => {
    if (selectedZone.value && device.locationId !== (selectedZone.value === UNASSIGNED_ZONE ? null : selectedZone.value)) return false;
    if (!(device.name + ' ' + device.location).toLocaleLowerCase('ru').includes(query.value)) return false;
    if (status.value === 'favorite') return isFavorite(device.id);
    if (status.value === 'on') return confirmedPower(device) === true;
    if (status.value === 'offline') return !!telemetryIssue(device);
    return status.value !== 'changed';
}));
const draft = computed(() => manual.dirty.value ? manual.candidate.value : null);
const draftZones = computed(() => draft.value ? zonesFor(draft.value) : []);
// A deletion belongs to the reviewed base, which may be newer than Runtime.
const base = computed(() => draft.value && manual.base.value?.configuration);
const baseZones = computed(() => base.value ? zonesFor(base.value) : []);
const choices = computed(() => {
    const byId = new Map(zones.value.map(zone => [zone.id, zone]));
    for (const zone of [...baseZones.value, ...draftZones.value]) {
        if (status.value === 'changed' || !byId.has(zone.id)) byId.set(zone.id, zone);
    }
    return [...byId.values()];
});
const changed = computed(() => {
    if (!draft.value || !base.value || status.value && status.value !== 'changed') return [];
    return changedDevices(base.value, draft.value).map(d => ({
        id: d.id, name: d.name, change: d.change, zone: d.room_id ?? UNASSIGNED_ZONE,
        location: d.room_id === null ? 'Без зоны' :
            (d.change === 'removed' ? baseZones.value : draftZones.value).find(z => z.id === d.room_id)?.path ?? 'Зона недоступна',
    })).filter(d => (!selectedZone.value || d.zone === selectedZone.value) &&
        (d.name + ' ' + d.location).toLocaleLowerCase('ru').includes(query.value));
});
const unassigned = computed(() => devices.value.some(d => d.locationId === null) ||
    draft.value?.devices.some(d => d.room_id === null) || base.value?.devices.some(d => d.room_id === null));
</script>
<template>
    <div class="catalog-head">
        <button class="btn primary" :disabled="manual.busy.value || !configuration"
            @click="manual.begin('device', '', undefined, selectedZone)"><UiIcon name="plus" />Создать устройство</button>
        <RouterLink class="link" to="/zones">Зоны</RouterLink>
        <RouterLink class="link" to="/states">Состояния</RouterLink>
    </div>
    <template v-if="configuration">
        <div class="catalog-search">
            <input v-model="search" type="search" aria-label="Поиск устройства" placeholder="Поиск по названию или зоне">
            <button type="button" class="link" :aria-expanded="!!filters" aria-controls="filters" @click="filters = filters ? '' : 'open'">
                <UiIcon name="settings" />Фильтры<span v-if="status" class="dot on"></span>
            </button>
        </div>
        <div v-show="filters" id="filters" class="filters panel">
            <label>Зона
                <select v-model="selectedZone">
                    <option value="">Все зоны</option>
                    <option :value="UNASSIGNED_ZONE">Без зоны</option>
                    <option v-for="zone in choices" :key="zone.id" :value="zone.id">{{ zone.path }}</option>
                </select>
            </label>
            <label>Показать
                <select v-model="status">
                    <option value="">Все устройства</option>
                    <option v-for="(label, value) in statuses" :key="value" :value="value">{{ label }}</option>
                </select>
            </label>
            <button class="link" @click="router.replace('/devices')">Сбросить фильтры</button>
        </div>
        <RoomFilter v-model="selectedZone" :zones="choices" :unassigned="unassigned" />
        <p v-if="status && !filters" class="filter-state">
            <span>{{ statuses[status] }}</span>
            <button type="button" class="link" @click="status = ''">Показать все</button>
        </p>
        <section v-if="changed.length" class="panel planned">
            <h2>Изменения в плане</h2>
            <div v-for="d in changed" :key="d.id" class="inline-actions">
                <div><strong>{{ d.name }}</strong><small>{{ d.location }} · {{ d.change === 'removed' ? 'Удаление' : d.change === 'added' ? 'Добавление' : 'Изменение' }}</small></div>
                <template v-if="d.change !== 'removed'">
                    <button :disabled="manual.busy.value" @click="manual.begin('device', d.id)">Редактировать</button>
                    <button :disabled="manual.busy.value" @click="manual.begin('connection', d.id)">Настроить подключение</button>
                </template>
            </div>
        </section>
        <h2 v-if="changed.length && filtered.length">Действующие устройства</h2>
        <div v-if="filtered.length" class="grid device-grid">
            <DeviceCard v-for="device in filtered" :key="device.id" :device="device" />
        </div>
        <div v-else-if="!changed.length" class="empty-panel">
            <h2>{{ !devices.length && !status ? 'Устройств пока нет' : 'Устройства не найдены' }}</h2>
            <p v-if="status === 'favorite'">Добавляйте устройства в избранное с помощью звезды в их карточке.</p>
            <button v-if="selectedZone || search || status" class="link" @click="router.replace('/devices')">Сбросить фильтры</button>
            <RouterLink v-else class="link" to="/setup">Добавить с ИИ <UiIcon name="right" /></RouterLink>
        </div>
    </template>
    <p v-else class="empty-panel" role="status">{{ updatedAt ? 'Не удалось получить устройства.' : 'Загружаем устройства…' }}</p>
</template>
<style scoped>
.catalog-head, .catalog-search, .filter-state { display: flex; align-items: center; flex-wrap: wrap; gap: 12px; margin-bottom: 14px; }
.catalog-head .primary { margin-right: auto; }
.catalog-search > input { flex: 1 1 180px; min-width: 0; border-radius: 12px; padding: 12px 14px; background: var(--white); color: var(--ink); margin: 0; }
.filters { display: flex; align-items: end; flex-wrap: wrap; gap: 12px; }
.filters label, .filters select { display: block; color: var(--ink); background: var(--white); font-size: 15px; }
.filters select { max-width: 100%; }
.planned .inline-actions { padding: 12px 0; border-top: 1px solid var(--line); margin-bottom: 0; }
.planned .inline-actions div { flex: 1 1 150px; min-width: 0; overflow-wrap: anywhere; }
.planned small { display: block; }
.planned h2 { margin-bottom: 12px; }
@media (max-width: 520px) {
    .catalog-head { gap: 10px; }
    .catalog-head .primary { padding-inline: 10px; font-size: 14px; gap: 5px; }
    .catalog-search > input { flex-basis: 110px; }
}
@media (max-width: 360px) {
    .catalog-head { gap: 8px; }
    .catalog-head .primary { padding-inline: 8px; }
    .catalog-head .primary svg { display: none; }
}
</style>
