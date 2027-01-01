<script setup lang="ts">
import { UNASSIGNED_ZONE } from '../adapters/zoneFilter.js';
import type { ZoneView } from '../adapters/catalog.js';
import { onMounted, ref, watch } from 'vue';
defineProps<{ zones: readonly ZoneView[]; unassigned?: boolean }>();
const selected = defineModel<string>({ required: true });
const rooms = ref<HTMLElement>();
function reveal(button: Element | null | undefined) {
    const row = rooms.value;
    if (!row || !button) return;
    const bounds = row.getBoundingClientRect(), item = button.getBoundingClientRect();
    if (item.left < bounds.left || item.right > bounds.right)
        row.scrollLeft += item.left - bounds.left - (bounds.width - item.width) / 2;
}
function revealSelection() { reveal(rooms.value?.querySelector('button[aria-pressed=true]')); }
function revealFocus(event: FocusEvent) {
    const button = event.target;
    if (button instanceof HTMLButtonElement && button.matches(':focus-visible')) reveal(button);
}
onMounted(revealSelection);
watch(selected, revealSelection, { flush: 'post' });
</script>
<template>
    <div v-if="zones.length" ref="rooms" class="rooms" role="group" aria-label="Зоны" @focusin="revealFocus">
        <button class="room" :aria-pressed="!selected" @click="selected = ''">Все</button>
        <button v-for="zone in zones" :key="zone.id" class="room" :aria-pressed="selected === zone.id"
            @click="selected = zone.id">{{ zone.path }}</button>
        <button v-if="unassigned" class="room" :aria-pressed="selected === UNASSIGNED_ZONE" @click="selected = UNASSIGNED_ZONE">Без зоны</button>
    </div>
</template>
<style scoped>
.room { max-width: 100%; overflow-wrap: anywhere; }
</style>
