<script setup lang="ts">
import { computed } from 'vue';
import type { DeviceView } from '../adapters/catalog.js';
import { confirmedPower, powerSwitch, unknownPower } from '../adapters/commands.js';
import { deviceIcon, deviceStatus } from '../adapters/deviceDisplay.js';
import { useDeviceCommand } from '../composables/useDeviceCommand.js';
import { isFavorite } from '../stores/favorites.js';
import { manual } from '../stores/manual.js';
import { system } from '../stores/system.js';
import UiIcon from './UiIcon.vue';

const props = defineProps<{ device: DeviceView }>();
const { config, busy, blocked, error, send } = useDeviceCommand(props.device.id);
const on = computed(() => confirmedPower(props.device));
const command = computed(() => config.value && powerSwitch(config.value, props.device));
const issue = computed(() => !!error.value || props.device.availability === 'offline');
const path = computed(() => '/devices/' + props.device.id);
const canToggle = computed(() => !blocked.value && !system.pending.value && !manual.dirty.value &&
    system.status.value?.runtime_ready && !system.stateMismatch.value && !Object.keys(system.errors.value).length);
const directions = computed(() => canToggle.value && config.value && unknownPower(config.value, props.device));
</script>
<template>
    <article :id="'tile-' + device.id" class="tile card device-card" :class="{ active: on && !issue, issue }"
        :data-device-id="device.id" :data-availability="device.availability" :aria-busy="busy">
        <div class="open">
            <span class="symbol"><UiIcon :name="deviceIcon(device.name)" /></span>
            <div class="title-block">
                <h2><RouterLink :to="path">{{ device.name }}</RouterLink><UiIcon v-if="isFavorite(device.id)" name="starFill" /></h2>
                <small>{{ device.location }}</small>
            </div>
        </div>
        <button v-if="command && on !== null" class="switch" type="button" role="switch" :aria-checked="on"
            :aria-label="device.name + ', ' + device.location" :disabled="!canToggle"
            :title="canToggle ? (on ? 'Выключить' : 'Включить') : 'Быстрое управление недоступно'"
            @click="canToggle && send(command)"><span></span></button>
        <div v-else-if="directions" class="direct-power" role="group" :aria-label="device.name + ', ' + device.location">
            <button type="button" class="link" :aria-label="'Вкл · ' + device.name + ', ' + device.location"
                @click="directions && send(directions.on)">Вкл</button>
            <button type="button" class="link" :aria-label="'Выкл · ' + device.name + ', ' + device.location"
                @click="directions && send(directions.off)">Выкл</button>
        </div>
        <RouterLink v-else class="iconbtn" :to="path" :aria-label="'Подробнее об устройстве ' + device.name"><UiIcon name="right" /></RouterLink>
        <div class="foot" role="status">
            <i class="dot" :class="{ on, issue }"></i>
            {{ busy ? 'Обновляем состояние…' : error || deviceStatus(device) }}
        </div>
    </article>
</template>
<style scoped>
.device-card { position: relative; min-width: 0; overflow-wrap: anywhere; }
.device-card .open { display: flex; align-items: center; }
.title-block, .title-block h2 { min-width: 0; }
.device-card h2 { color: var(--ink); margin: 0; font-size: 17px; line-height: 1.3; letter-spacing: -.3px; }
.device-card h2 a { color: inherit; display: inline; }
.device-card h2 a::after { position: absolute; inset: 0; content: ''; border-radius: 20px; }
.device-card h2 a:focus-visible::after { outline: 3px solid var(--green); }
.device-card h2 svg { width: 15px; height: 15px; margin-left: 6px; color: var(--green); }
.device-card :is(.switch, .iconbtn, .direct-power) { position: relative; z-index: 1; }
.direct-power { display: flex; gap: 5px; }
.direct-power button { min-width: 44px; min-height: 44px; padding: 0 6px; border: 1px solid var(--line); font-size: 13px; font-weight: 600; color: var(--ink); }
.direct-power button:hover { color: var(--green); border-color: var(--green); background: var(--mint); }
.device-card .iconbtn { display: grid; place-items: center; min-height: 44px; }
.device-card .foot { min-width: 0; }
@media (max-width: 760px) { .device-card h2 { font-size: 16px; } }
</style>
