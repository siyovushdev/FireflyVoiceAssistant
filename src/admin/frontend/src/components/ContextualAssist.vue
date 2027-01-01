<script setup lang="ts">
import { shallowRef } from 'vue';
import { adminRequest } from '../api/admin.js';
import { applyLanguage, discardLanguage } from '../adapters/setup.js';
import { clone } from '../adapters/editing.js';
import { modelLabels } from '../stores/modelLabels.js';
import { manual } from '../stores/manual.js';
import { setupBusy, cancelBusy, owned, transitioning, startSetup } from '../stores/setup.js';
import type { WireObject } from '../types/wire.js';
const props = defineProps<{ entity: WireObject; kind: 'location' | 'device' | 'action' }>();
const checkpoint = shallowRef<{ before: WireObject; suggested: WireObject } | null>(null);
async function suggest(schema = false) {
    if (!owned.value || transitioning.value || !modelLabels.value.setup) return;
    await manual.run(async () => {
        const task = manual.task.value;
        if (!task || !String(props.entity.name ?? '').trim()) throw Error('Сначала укажите название.');
        const fingerprint = JSON.stringify(task.buffer), original = clone(props.entity);
        let suggestion: WireObject;
        if (schema && props.kind === 'action') {
            const configuration = clone(task.buffer);
            if (!manual.draft.value?.actions.some(a => a.id === props.entity.id)) {
                configuration.actions = configuration.actions.filter(a => a.id !== props.entity.id);
                for (const device of configuration.devices) device.action_ids = device.action_ids.filter(id => id !== props.entity.id);
            }
            const result = await adminRequest<{ suggestion: WireObject }>('/api/admin/action-draft', { configuration, target: task.id, name: props.entity.name });
            suggestion = result.suggestion;
        } else if (props.kind === 'action' || props.kind === 'device') {
            const result = await adminRequest<{ suggestion: WireObject }>('/api/admin/language-profile', { configuration: task.buffer, entity: props.kind, id: props.entity.id });
            suggestion = result.suggestion;
        } else {
            const result = await adminRequest<{ suggestion: WireObject }>('/api/admin/draft', { entity: props.kind, name: props.entity.name });
            suggestion = result.suggestion;
        }
        if (manual.task.value !== task || fingerprint !== JSON.stringify(task.buffer)) throw Error('Форма изменилась. AI-предложение устарело и не вставлено.');
        const suggested = schema ? { ...original, description: suggestion.description, parameters: suggestion.parameters, assignments: suggestion.assignments, speech_aliases: suggestion.speech_aliases } : applyLanguage(original, suggestion, props.kind);
        checkpoint.value = { before: original, suggested: clone(suggested) };
        Object.assign(props.entity, suggested);
    }, 'ai');
}
function discard() {
    if (!checkpoint.value) return;
    const { before, suggested } = checkpoint.value;
    const restored = discardLanguage(props.entity, before, suggested);
    for (const key of Object.keys(suggested)) if (!Object.hasOwn(restored, key)) Reflect.deleteProperty(props.entity, key);
    Object.assign(props.entity, restored);
    checkpoint.value = null;
}
</script>
<template>
    <section class="form-section ai-assist">
        <template v-if="!owned">
            <p>Для подсказок ИИ начните настройку. На это время голосовые команды встанут на паузу.</p>
            <button type="button" :disabled="setupBusy || cancelBusy" @click="startSetup()">Начать настройку</button>
        </template>
        <p v-else-if="!modelLabels.setup" class="muted">Ожидаем подтверждения модели ИИ.</p>
        <div v-else class="inline-actions">
            <p v-if="!modelLabels.localSetup" class="notice warning">Подсказки в облаке · {{ modelLabels.setup }}</p>
            <button type="button" :disabled="transitioning || manual.busy.value || !!checkpoint" @click="suggest()">✨ Заполнить с AI</button>
            <button v-if="kind === 'action'" type="button" :disabled="transitioning || manual.busy.value || !!checkpoint" @click="suggest(true)">Предложить схему действия с AI</button>
        </div>
        <template v-if="checkpoint">
            <p class="notice">✨ Предложено AI. Проверьте поля и при необходимости поправьте их. При отказе ваши правки сохранятся.</p>
            <div class="inline-actions">
                <button type="button" @click="checkpoint = null">Принять AI-поля</button>
                <button type="button" @click="discard">Отказаться от AI-полей</button>
            </div>
        </template>
    </section>
</template>
