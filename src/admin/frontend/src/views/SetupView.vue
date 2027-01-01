<script setup lang="ts">
import ForegroundStatus from '../components/ForegroundStatus.vue';
import { computed, watch, ref } from 'vue';
import { modelLabels } from '../stores/modelLabels.js';
import { useRoute } from 'vue-router';
import * as setup from '../stores/setup.js';
import { manual } from '../stores/manual.js';
import { missingFact, setupChanges } from '../adapters/setup.js';
import AdminVoice from '../components/AdminVoice.vue';
import TaskErrors from '../components/forms/TaskErrors.vue';
const route = useRoute();
const { session, owned, entering, transitioning, setupBusy, cancelBusy, setupNotice, setupIssues, composer, proposal, conversation, lane, zoneContext, deviceContext, facts, sharedChoice, selectedConsumers, proposalChanges, probeResult, canCancel, limits, promptSize, progressLabel, messagePending, cancelRequested, sendFailed } = setup;
const proposalPanel = ref<HTMLElement>();
const chat = ref<HTMLElement>();
const planning = computed(() => messagePending.value || session.value?.status === 'planning');
const lastMessage = computed(() => conversation.value.at(-1));
watch(lastMessage, () => {
    if (chat.value) chat.value.scrollTop = chat.value.scrollHeight;
}, { flush: 'post' });
watch(proposal, value => {
    // The global review button and the composer are above the proposal on phones.
    if (!value) { window.scrollTo({ top: 0 }); return; }
    if (!proposalPanel.value) return;
    const top = proposalPanel.value.getBoundingClientRect().top;
    if (top < 0 || top > window.innerHeight * 0.6) proposalPanel.value.scrollIntoView({ block: 'start' });
}, { flush: 'post' });
const config = computed(() => manual.draft.value);
const pending = computed(() => config.value && manual.base.value ? setupChanges(manual.base.value.configuration, config.value) : []);
watch(() => route.query, query => { if (typeof query.zone !== 'string' && typeof query.device !== 'string') return; setup.context(typeof query.zone === 'string' ? query.zone : '', typeof query.device === 'string' ? query.device : ''); }, { immediate: true });
const missing = computed(() => missingFact(facts.value));
const proposalTargets = computed(() => {
    const p = proposal.value; if (!p) return [];
    if (p.lane === 'connectivity') return [{ kind: 'connection' as const, id: deviceContext.value, name: 'Подключение' }];
    const entities = ([['rooms', 'zone'], ['devices', 'device']] as const).flatMap(([key, kind]) => p.after[key].filter(e => JSON.stringify(e) !== JSON.stringify(p.before[key].find(b => b.id === e.id))).map(e => ({ kind, id: e.id, name: e.name })));
    const connections = (p.after.connections ?? []).filter(c => JSON.stringify(c) !== JSON.stringify(p.before.connections?.find(old => old.id === c.id))).map(c => ({ kind: 'connection' as const, id: '@' + c.id, name: c.name }));
    const targets = new Set([...p.after.bindings.filter(b => !p.before.bindings.some(old => JSON.stringify(old) === JSON.stringify(b))).map(b => b.target_id), ...(p.after.observations ?? []).filter(o => !p.before.observations?.some(old => JSON.stringify(old) === JSON.stringify(o))).map(o => o.target_id)]);
    const mappings = [...targets].map(id => ({ kind: 'connection' as const, id, name: 'Подключение: ' + (p.after.devices.find(d => d.id === id)?.name ?? id) }));
    return [...entities, ...connections, ...mappings];
});
</script>
<template>
    <section class="setup-screen">
        <div class="setup-grid">
            <section class="panel composer">
                <h2>{{ owned ? 'Диалог с Аминой' : 'Что настроить?' }}</h2>
                <p v-if="modelLabels.setup" class="model" role="status">{{ modelLabels.setup }} · {{ modelLabels.localSetup ? 'На Firefly' : 'В облаке' }}</p>
                <p v-else-if="owned && !setupBusy" class="notice warning" role="alert">Модель не подтверждена. Обновите данные перед отправкой.</p>
                <p v-if="session?.active && !owned" class="notice warning">Настройка открыта в другой вкладке. Доступен только просмотр.</p>
                <p v-if="session?.status === 'entry_failed'" class="notice warning" role="alert">Не удалось подготовить модель ИИ. Проверьте состояние ассистента в разделе «Система».</p>
                <template v-if="owned || !session?.active">
                    <div v-if="owned" class="session-bar">
                        <span>Голосовые команды на паузе</span>
                        <button :disabled="!canCancel" @click="setup.cancelSetup()">Завершить без применения</button>
                    </div>
                    <ForegroundStatus v-if="transitioning && !setupBusy && !planning" :label="entering ? 'Подготавливаем модель ИИ… Уже можно писать.' : 'Подготавливаем план или восстанавливаем ассистента…'" />
                    <ol v-if="owned && conversation.length" ref="chat" class="conversation" aria-label="Последние сообщения" aria-live="polite">
                        <li v-for="(message, i) in conversation" :key="i" :class="{ mine: message.role === 'Вы' }">
                            <strong>{{ message.role === 'Вы' ? 'Вы' : 'Амина' }}</strong><p>{{ message.text }}</p>
                        </li>
                    </ol>
                    <div v-if="zoneContext || deviceContext || owned" class="context-chips">
                        <span v-if="zoneContext">Зона · {{ config?.rooms.find(z => z.id === zoneContext)?.name }} <button :disabled="!!proposal || transitioning || setupBusy" aria-label="Убрать зону из запроса" @click="zoneContext = ''">×</button></span>
                        <span v-if="deviceContext">Устройство · {{ config?.devices.find(d => d.id === deviceContext)?.name }} <button :disabled="!!proposal || transitioning || setupBusy" aria-label="Убрать устройство из запроса" @click="deviceContext = ''">×</button></span>
                    </div>
                    <form :aria-busy="setupBusy || planning" @submit.prevent="owned && setup.sendMessage()">
                        <label>Ваша просьба
                            <textarea v-model="composer" rows="5" :disabled="planning || setupBusy && owned || !!proposal" data-path="/text" aria-describedby="setup-prompt-size setup-prompt-help"
                                :placeholder="owned && lane === 'connectivity' ? 'Укажите известные адреса, команды и данные для проверки состояния.' : 'Например, добавь в кабинет лампу с включением и выключением.'" />
                        </label>
                        <div class="prompt-info">
                            <span id="setup-prompt-help">Не указывайте пароли и ключи.</span>
                            <span id="setup-prompt-size" :class="{ 'field-error': promptSize.exceeds }">
                                {{ promptSize.codepoints }} / {{ limits.message_codepoints }} символов
                                <template v-if="manual.advanced.value || promptSize.exceeds"> · {{ promptSize.bytes }} / {{ limits.message_bytes }} байт</template>
                                <template v-if="zoneContext || deviceContext"> с учётом контекста</template>
                            </span>
                        </div>
                        <p v-if="promptSize.exceeds" class="field-error" role="alert">Сократите текст или разделите его на несколько просьб.</p>
                        <template v-if="!owned">
                            <p class="notice warning"><strong>Голосовые команды встанут на паузу.</strong> После завершения настройки Амина снова будет готова.</p>
                            <div class="inline-actions">
                                <button type="button" class="primary" :disabled="setupBusy || cancelBusy" @click="setup.startSetup()">Начать настройку</button>
                                <button v-if="session?.configuration && session.status !== 'applied'" type="button" :disabled="setupBusy || cancelBusy" @click="setup.startSetup(true)">Восстановить серверный черновик</button>
                                <RouterLink to="/devices">Настроить вручную</RouterLink>
                            </div>
                            <p class="hint">Текст отправится только после нажатия «Отправить».</p>
                        </template>
                        <template v-else>
                            <fieldset :aria-busy="setupBusy || transitioning" :disabled="transitioning || setupBusy" class="setup-fields">
                                <AdminVoice v-if="!proposal" v-model="composer" @busy="manual.voiceBusy.value = $event" />
                                <div v-if="!proposal" class="inline-actions">
                                    <button type="submit" class="primary" :disabled="setupBusy || transitioning || messagePending || (lane === 'semantic' && !modelLabels.setup) || manual.voiceBusy.value || !!manual.task.value || !!session?.message_incomplete || promptSize.exceeds">{{ planning ? 'ИИ обрабатывает…' : setupBusy ? 'Отправляем…' : 'Отправить' }}</button>
                                    <button v-if="session?.message_incomplete" type="button" :disabled="setupBusy || manual.voiceBusy.value || !modelLabels.setup" @click="setup.sendMessage(true)">Повторить просьбу полностью</button>
                                    <button v-if="session?.message_incomplete" type="button" :disabled="setupBusy || transitioning || manual.voiceBusy.value" @click="setup.discardMessage()">Исправить запрос</button>
                                </div>
                                <div class="context-options">
                                    <label>Явный контекст зоны
                                        <select v-model="zoneContext" :disabled="!!proposal"><option value="">Контекст не выбран</option><option v-for="z in config?.rooms" :key="z.id" :value="z.id">{{ z.name }}</option></select>
                                    </label>
                                    <label>Способ настройки
                                        <select v-model="lane" :disabled="!!proposal || !!session?.message_incomplete">
                                            <option value="semantic">Описание своими словами</option>
                                            <option value="connectivity">Параметры HTTP</option>
                                        </select>
                                    </label>
                                </div>
                                <div v-if="lane === 'connectivity'" class="form-section">
                                    <h3>Подключение устройства</h3>
                                    <label>Устройство<select v-model="deviceContext" :disabled="!!proposal"><option value="">Выберите устройство</option><option v-for="d in config?.devices" :value="d.id" :key="d.id">{{ d.name }}</option></select></label>
                                    <dl class="facts">
                                        <dt>Адрес</dt><dd>{{ facts.endpoint || 'Не указан' }}</dd>
                                        <dt>Включение</dt><dd>{{ facts.on ? `${facts.on.method} ${facts.on.path} ${JSON.stringify(facts.on.body)}` : 'Не указано' }}</dd>
                                        <dt>Выключение</dt><dd>{{ facts.off ? `${facts.off.method} ${facts.off.path} ${JSON.stringify(facts.off.body)}` : 'Не указано' }}</dd>
                                        <dt>Чтение</dt><dd>{{ facts.noObserve ? 'Не предоставляется' : facts.observe ? `GET ${facts.observe}, поле ${facts.field || 'не указано'} → Питание` : 'Не указано' }}</dd>
                                    </dl>
                                    <p v-if="missing && lastMessage?.text !== missing.question">{{ missing.question }}</p>
                                    <label>Общее подключение: {{ selectedConsumers.join(', ') || 'ещё нет' }}
                                        <select v-model="sharedChoice" :disabled="!!proposal"><option value="">Выберите явно</option><option value="all">Изменить общее подключение для всех этих устройств</option><option value="separate">Создать отдельное подключение для выбранного устройства</option></select>
                                    </label>
                                </div>
                                <div v-if="deviceContext && !proposal" class="inline-actions">
                                    <button type="button" @click="manual.begin('device', deviceContext)">Изменить возможности вручную</button>
                                    <button type="button" :disabled="!!manual.task.value" @click="setup.manualConnectivity()">Настроить подключение вручную</button>
                                </div>
                            </fieldset>
                            <p v-if="planning" role="status" data-testid="setup-planning-progress">{{ cancelRequested ? 'Остановка запрошена. Ждём завершения текущего шага…' : progressLabel }}</p>
                        </template>
                    </form>
                </template>
                <p v-if="session?.language_warning" class="notice warning" role="alert">{{ session.language_warning }} Проверьте речевые формы через «Изменить».</p>
                <p v-if="setupNotice && (!session?.active || owned && lastMessage?.text !== setupNotice)" class="notice" :class="{ warning: sendFailed }" :role="sendFailed ? 'alert' : 'status'" data-testid="setup-send-feedback">{{ setupNotice }}</p>
                <TaskErrors :issues="setupIssues" />
                <button v-if="owned && session?.questions?.length && !session?.message_incomplete" :disabled="setupBusy" @click="setup.manualAfterQuestion()">Закрыть уточнение и продолжить вручную</button>
                <button v-if="setupIssues.length && owned" :disabled="setupBusy" @click="setup.restoreSession(true)">Перечитать черновик</button>
                <p v-if="setupIssues.length">Проверьте черновик или <RouterLink to="/devices">заполните вручную</RouterLink>.</p>
            </section>
            <div class="plan">
                <article v-if="proposal" ref="proposalPanel" class="proposal-card panel">
                    <p class="step">Шаг 1 из 3 · Предложение</p>
                    <h2>{{ !owned ? 'Черновик · только просмотр' : proposal.lane === 'connectivity' ? 'Подключение из явных фактов' : 'Предложение Амины' }}</h2>
                    <section v-for="(change, i) in proposalChanges" :key="i" class="review-change">
                        <h3>{{ change.title }}</h3>
                        <p>{{ change.afterText }}</p>
                        <p v-if="change.consumers.length">Все затронутые устройства: {{ change.consumers.join(', ') }}</p>
                    </section>
                    <p class="hint">Проверьте всё предложение. Оборудование командами ещё не проверялось.</p>
                    <details v-if="manual.advanced.value"><summary>Исходный JSON</summary><pre>{{ JSON.stringify(proposal.after, null, 2) }}</pre></details>
                    <fieldset v-if="owned" class="inline-actions" :disabled="setupBusy || transitioning || manual.busy.value">
                        <button class="primary" @click="setup.acceptProposal()">{{ proposal.lane === 'connectivity' ? 'Принять подключение в план' : 'Принять в план' }}</button>
                        <button @click="setup.rejectProposal()">Отклонить</button>
                        <button v-for="target in proposalTargets" :key="target.kind + target.id" @click="setup.editProposal(target.kind, target.id)">Изменить: {{ target.name }}</button>
                        <button v-if="proposal.lane === 'connectivity'" @click="setup.probeProposal()">Проверить доступность</button>
                    </fieldset>
                    <p v-if="probeResult" role="status">{{ probeResult }}</p>
                </article>
                <section v-if="!proposal && !pending.length" class="panel steps">
                    <h2>Как это работает</h2>
                    <div><h3>1. Предложение</h3><p>Опишите комнаты и устройства. Амина покажет, что она поняла.</p></div>
                    <div><h3>2. План</h3><p>Исправьте неточности и примите нужные изменения в план.</p></div>
                    <div><h3>3. Проверка</h3><p>Проверьте весь план и подтвердите применение. До этого настройки дома останутся прежними.</p></div>
                </section>
                <section v-if="pending.length" class="panel">
                    <p class="step">Шаг 2 из 3 · План</p>
                    <h2>Принятые изменения</h2>
                    <p class="hint">После внесения всех правок нажмите «Проверить изменения».</p>
                    <article v-for="(change, i) in pending" :key="i" class="review-change"><h3>{{ change.title }}</h3><p>{{ change.afterText }}</p></article>
                </section>
                <section v-if="owned && !proposal && !session?.message_incomplete && config?.devices.length" class="panel">
                    <h2>Подключение по HTTP</h2>
                    <div class="inline-actions">
                        <button v-for="device in config.devices" :key="device.id" :disabled="setupBusy || transitioning" @click="setup.connectDevice(device.id)">Точные HTTP-параметры: {{ device.name }}</button>
                    </div>
                </section>
            </div>
        </div>
    </section>
</template>
<style scoped>
.setup-grid { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 400px), 1fr)); gap: 18px; align-items: start; }
.setup-grid .panel { margin: 0; min-width: 0; overflow-wrap: anywhere; }
.setup-grid .plan { display: grid; min-width: 0; gap: 16px; }
.setup-grid h2 { margin-bottom: 12px; }
.setup-grid h3 { font-size: 16px; margin: 0 0 4px; }
.setup-grid p:last-child { margin-bottom: 0; }
.step, .hint, .model, .steps p, .review-change p, .prompt-info { color: var(--sub); }
.step { text-transform: uppercase; letter-spacing: 1px; font-size: 12px; font-weight: 700; margin-bottom: 5px; }
.hint, .model { font-size: 14px; }
.hint { margin: 14px 0; }
.model { margin: 0 0 16px; }
.setup-grid .steps div, .setup-grid .review-change { border-bottom: 1px solid var(--line); padding: 14px 0; }
.setup-grid .steps div:last-child { padding-bottom: 0; border: 0; }
.setup-grid .proposal-card { scroll-margin-top: 20px; }
.setup-grid fieldset { border: 0; min-width: 0; margin: 0; padding: 0; }
.setup-grid .inline-actions { gap: 9px; margin: 12px 0 0; }
.setup-grid label { margin: 0; }
.setup-grid textarea { min-height: 120px; resize: vertical; font-size: 16px; }
.setup-grid .prompt-info { display: flex; flex-wrap: wrap; justify-content: space-between; gap: 5px; font-size: 13px; margin: 6px 0 15px; }
.setup-grid .context-options { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 180px), 1fr)); gap: 12px; margin: 18px 0; }
.setup-grid .context-options label, .setup-grid select { min-width: 0; width: 100%; }
.setup-grid .context-chips { display: flex; flex-wrap: wrap; gap: 8px; }
.setup-grid .context-chips span { background: var(--mint); border-radius: 12px; margin-bottom: 12px; padding: 3px 4px 3px 10px; }
.setup-grid .context-chips button { padding: 0; width: 34px; min-height: 34px; }
.session-bar { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 8px; margin-bottom: 15px; color: var(--orange); font-size: 14px; }
.setup-grid .conversation { display: flex; flex-direction: column; list-style: none; max-height: 14rem; padding: 0; margin: 0 0 14px; gap: 8px; overflow-y: auto; }
.setup-grid .conversation li { max-width: 94%; padding: 11px 15px; background: var(--paper); border-radius: 16px 16px 16px 4px; align-self: flex-start; }
.setup-grid .conversation .mine { border-radius: 16px 16px 4px; align-self: flex-end; background: var(--mint); }
.setup-grid .conversation strong { color: var(--green); font-size: 13px; }
.setup-grid .conversation p { margin: 2px 0 0; white-space: pre-wrap; overflow-wrap: anywhere; }
@media (max-width: 600px) {
    .setup-grid { gap: 12px; }
    .setup-grid .conversation { max-height: 10rem; }
    .session-bar button { width: 100%; }
}
</style>
