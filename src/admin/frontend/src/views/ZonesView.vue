<script setup lang="ts">
import { computed } from 'vue';
import { zones } from '../adapters/catalog.js';
import UiIcon from '../components/UiIcon.vue';
import { manual } from '../stores/manual.js';
import { system } from '../stores/system.js';

const { configuration, loading } = system;
const plan = computed(() => manual.dirty.value && manual.candidate.value ? manual.candidate.value : configuration.value);
const rows = computed(() => {
    const next = plan.value;
    if (!next) return [];
    const current = configuration.value?.rooms ?? [];
    const previous = new Map(current.map(zone => [zone.id, zone]));
    const edited = new Map(next.rooms.map(zone => [zone.id, zone]));
    return zones(next).map(zone => {
        const before = previous.get(zone.id);
        const changed = !before || JSON.stringify(before) !== JSON.stringify(edited.get(zone.id));
        return { ...zone, changed, added: !before };
    });
});
const deleted = computed(() => system.zones.value.filter(zone => !plan.value?.rooms.some(z => z.id === zone.id)));
const unassigned = computed(() => plan.value?.devices.filter(device => device.room_id === null).length ?? 0);
</script>
<template>
    <div class="inline-actions">
        <p class="muted">Объединяйте устройства по комнатам и другим зонам.</p>
        <button class="primary" :disabled="manual.busy.value" @click="manual.begin('zone')"><UiIcon name="plus" />Создать зону</button>
    </div>
    <p v-if="!plan" role="status">{{ loading ? 'Загружаем зоны…' : 'Зоны пока недоступны.' }}</p>
    <template v-else>
        <p v-if="!rows.length && !deleted.length" class="muted">Создайте комнату или другую зону, чтобы обращаться к устройствам по месту.</p>
        <div class="zone-grid">
            <article v-for="zone in rows" :key="zone.id" class="panel zone-card">
                <small v-if="zone.changed" class="planned">{{ zone.added ? 'Новая зона в плане' : 'Изменена в плане' }}</small>
                <small v-else>{{ zone.parentId ? 'Вложенная зона' : 'Зона' }}</small>
                <h2>{{ zone.name }}</h2>
                <p v-if="zone.parentId" class="muted">{{ zone.path }}</p>
                <p v-if="zone.description">{{ zone.description }}</p>
                <RouterLink :to="{ path: '/devices', query: { zone: zone.id } }">Устройств · {{ zone.deviceCount }} <UiIcon name="right" /></RouterLink>
                <div class="zone-actions">
                    <button :disabled="manual.busy.value" @click="manual.begin('zone', zone.id)">{{ zone.changed ? zone.name + ' · редактировать' : 'Редактировать зону' }}</button>
                    <RouterLink :to="{ path: '/setup', query: { zone: zone.id } }">Добавить с ИИ в эту зону</RouterLink>
                </div>
            </article>
            <article v-for="zone in deleted" :key="zone.id" class="panel zone-card">
                <small class="planned">Удаление в плане</small>
                <h2>{{ zone.name }}</h2>
                <p class="muted">Зона останется в системе до применения изменений.</p>
            </article>
            <article class="panel zone-card unassigned">
                <small>Отдельные устройства</small>
                <h2>Без зоны</h2>
                <RouterLink :to="{ path: '/devices', query: { zone: 'none' } }">Устройств · {{ unassigned }} <UiIcon name="right" /></RouterLink>
            </article>
        </div>
    </template>
</template>
<style scoped>
.inline-actions { justify-content: space-between; }
.zone-card { display: flex; flex-direction: column; align-items: flex-start; gap: 8px; overflow-wrap: anywhere; }
.zone-card h2, .zone-card p { margin: 0; }
.zone-card small { color: var(--sub); font-size: 13px; }
.zone-card .planned { color: var(--orange); background: var(--warm); padding: 3px 8px; border-radius: 8px; }
.zone-card a { color: var(--green); margin: 0; display: inline-flex; align-items: center; min-height: 44px; font-size: 15px; }
.zone-actions { padding-top: 12px; margin-top: auto; width: 100%; border-top: 1px solid var(--line); display: flex; align-items: flex-start; flex-direction: column; }
.unassigned { border-style: dashed; }
</style>
