<script setup lang="ts">
import { manual } from '../stores/manual.js';
import { system } from '../stores/system.js';
import { modelLabels } from '../stores/modelLabels.js';
import { session } from '../stores/setup.js';
import UiIcon from '../components/UiIcon.vue';

const { configuration, status, health } = system;
</script>
<template>
    <div class="split">
        <section class="card">
            <h2>Амина</h2>
            <div class="item"><b>Голосовые команды</b>
                <p v-if="session?.active">На паузе во время настройки</p>
                <p v-else-if="!status?.voice_input">{{ health }}</p>
                <p v-else>{{ status.voice_input.inline_commands ? 'Имя и команда одной фразой' : 'После имени дождитесь сигнала' }}</p>
            </div>
            <div class="item"><b>Голосовые ответы</b>
                <p>{{ configuration?.system.voice_dialogue?.responses === 'brief' ? 'Краткие' : configuration?.system.voice_dialogue?.responses === 'detailed' ? 'Подробные' : 'Выключены' }}</p>
            </div>
            <button data-testid="voice-settings" :disabled="manual.busy.value" @click="manual.begin('system')"><UiIcon name="mic" />Голос и название системы</button>
        </section>
        <section class="card">
            <h2>Модели ИИ</h2>
            <div class="item"><b>Команды</b><p>{{ modelLabels.commands || 'Нет данных' }}</p></div>
            <div class="item"><b>Настройка с ИИ</b><p>{{ modelLabels.setup || 'Нет данных' }}</p></div>
            <RouterLink class="btn" to="/settings/ai"><UiIcon name="ai" />Выбрать модели</RouterLink>
        </section>
        <section class="card">
            <h2>Подключения</h2>
            <div class="item"><b>{{ configuration?.system.name }}</b><p>HTTP, MQTT, Modbus TCP и RTU</p></div>
            <RouterLink class="link" to="/connections">Подключения и брокер <UiIcon name="right" /></RouterLink>
        </section>
        <section class="card">
            <h2>Диагностика</h2>
            <div class="item"><b>{{ health }}</b><p>Голос, связь и история действий</p></div>
            <div class="inline-actions">
                <RouterLink class="link" to="/diagnostics">Почему Амина так ответила? <UiIcon name="right" /></RouterLink>
                <RouterLink class="link" to="/advanced/playground">Проверить команду <UiIcon name="right" /></RouterLink>
            </div>
        </section>
        <section class="card">
            <h2>Обслуживание</h2>
            <label class="check"><input type="checkbox" v-model="manual.advanced.value">Расширенный режим</label>
            <p class="muted">Показывать технические параметры и исходные данные в формах.</p>
            <RouterLink class="link" to="/advanced">Версии, импорт и восстановление <UiIcon name="right" /></RouterLink>
        </section>
    </div>
</template>
