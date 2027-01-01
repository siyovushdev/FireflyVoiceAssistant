<script setup lang="ts">
import { computed } from 'vue';
import { commandSource, commandTrace, isSimulation } from '../adapters/commandTrace.js';
import type { ConfigurationDto } from '../types/wire.js';
const props = defineProps<{ record: unknown; configuration?: ConfigurationDto | null; simulated?: boolean }>();
const trace = computed(() => commandTrace(props.record, props.configuration));
</script>
<template><section v-if="trace" class="form-section" aria-label="Разбор команды">
  <h3>{{ commandSource(record) || 'Разбор команды' }}</h3>
  <p>Распознано: <strong>{{ trace.input }}</strong></p>
  <p>Обработка: <strong>{{ trace.route }}</strong></p>
  <ol v-if="trace.steps.length" aria-label="Выбранные действия">
    <li v-for="(step, index) in trace.steps" :key="index">
      {{ step.target }} → {{ step.action }}<span v-if="step.status"> · {{ step.status }}</span>
    </li>
  </ol>
  <p v-else-if="trace.target && trace.action">Выбрано: {{ trace.target }} → {{ trace.action }}</p>
  <p v-if="trace.reason" role="status">Причина: {{ trace.reason }}</p>
  <p v-if="trace.executed && (simulated || isSimulation(record))">Симуляция выполнена. Данные устройств не изменены.</p>
  <p v-else-if="trace.executed">Исполнитель принял команду. Подтверждённое состояние показано отдельно по сообщению устройства.</p>
</section></template>
