<script setup lang="ts">
import { foreground } from '../stores/foreground.js';
import { computed, reactive, ref, watch } from 'vue';
import { manual } from '../stores/manual.js';
import { clone, consumers, projectConnectivity, newHttpConnection, defaultHttpMapping, connectionActionSummary, connectionObservationSummary, type Mutable } from '../adapters/editing.js';
import type { ConnectionDto, HttpDto } from '../types/wire.js';
import { adminRequest, issuesOf, type Issue } from '../api/admin.js';
import HttpMappingEditor from './HttpMappingEditor.vue';
import MqttWizard from './MqttWizard.vue';
import ModbusWizard from './ModbusWizard.vue';
import TaskErrors from './forms/TaskErrors.vue';
const emit = defineEmits<{ cancel: []; ready: [] }>();
const task = manual.task.value!;
const config = task.buffer;
const step = ref(1), targetId = ref(task.id.startsWith('@') ? '' : task.id);
const device = computed(() => config.devices.find(d => d.id === targetId.value));
const actions = computed(() => config.actions.filter(a => device.value?.action_ids.includes(a.id)));
const existing = task.id.startsWith('@') ? task.id.slice(1) : config.bindings.find(b => b.target_id === task.id)?.connection_id ?? config.observations?.find(o => o.target_id === task.id)?.connection_id ?? (config.bindings.some(b => b.target_id === task.id && b.http?.url) ? '__legacy__' : '');
const initialTransport = config.connections?.find(c => c.id === existing)?.type;
const transport = ref(initialTransport && ['mqtt', 'modbus_tcp', 'modbus_rtu'].includes(initialTransport) ? initialTransport : 'http');
const selected = ref(transport.value === 'http' ? existing : '');
const legacy = computed(() => selected.value === '__legacy__');
function fresh(): Mutable<ConnectionDto> { return newHttpConnection(config); }
const connection = ref<Mutable<ConnectionDto>>(clone(config.connections?.find(c =>
    c.id === selected.value && c.type === 'http') ?? fresh()));
const issues = ref<Issue[]>([]), probe = ref(''), probeSnapshot = ref(''), probing = ref(false);
const fingerprint = computed(() => JSON.stringify(connection.value));
const probeStale = computed(() => !!probe.value && probeSnapshot.value !== fingerprint.value);
function initialDraft(id: string) {
    const old = config.observations?.find(o => o.target_id === id && o.executor === 'http');
    return {
        mappings: config.bindings.filter(b => b.target_id === id && b.executor === 'http').map(clone),
        observing: !!old,
        replaceOtherObservation: false,
        observeConnectionId: old?.connection_id ?? '',
        observeHttp: clone<Mutable<HttpDto>>(old?.http ?? { ...defaultHttpMapping(), method: 'GET' }),
        fields: Object.entries(old?.fields ?? {}),
    };
}
// A shared HTTP connection can be edited for several devices in one pass.
// Keep incomplete fields local to the selected device until the final review.
const drafts = reactive(new Map<string, ReturnType<typeof initialDraft>>());
watch(targetId, id => {
    if (!drafts.has(id)) drafts.set(id, initialDraft(id));
    issues.value = [];
}, { immediate: true, flush: 'sync' });
const draft = computed(() => drafts.get(targetId.value)!);
const edited = computed(() => [...drafts].filter(([id, value]) =>
    id && JSON.stringify(value) !== JSON.stringify(initialDraft(id))));
const otherObservation = computed(() => config.observations?.find(o =>
    o.target_id === targetId.value && o.executor !== 'http'));
function setObserving(enabled: boolean) {
    draft.value.observing = enabled;
    if (enabled && !draft.value.observeConnectionId) draft.value.observeConnectionId = connection.value.id;
}
function toggle(actionId: string, enabled: boolean) {
    if (!enabled) { draft.value.mappings = draft.value.mappings.filter(b => b.action_id !== actionId); return; }
    if (config.bindings.some(b => b.target_id === targetId.value && b.action_id === actionId && b.executor !== 'http')) return;
    const assignment = actions.value.find(a => a.id === actionId)?.assignments?.find(a => a.field === 'power');
    const http = defaultHttpMapping(); if (legacy.value) { delete http.path; http.url = ''; } if (typeof assignment?.value === 'boolean') http.body = { on: assignment.value };
    draft.value.mappings.push({ target_id: targetId.value, action_id: actionId, ...(legacy.value ? {} : { connection_id: connection.value.id }), executor: 'http', http });
}
function selectConnection() { connection.value = clone(config.connections?.find(c =>
    c.id === selected.value && c.type === 'http') ?? fresh()); }
async function testConnection() {
    if (probing.value) return;
    probing.value = true; issues.value = [];
    const snapshot = fingerprint.value;
    const progress = foreground.begin('probe');
    try { await adminRequest('/api/connections/probe', { connection: JSON.parse(snapshot) }); probe.value = 'TCP-соединение установлено. HTTP-команды и чтение состояния не отправлялись.'; }
    catch (error) { issues.value = issuesOf(error); probe.value = 'Проверка неуспешна. Доступность HTTP API и состояние неизвестны.'; }
    finally { probeSnapshot.value = snapshot; probing.value = false; progress.finish(); }
}
function validateStep(): boolean {
    issues.value = [];
    if (step.value === 2 && !legacy.value && (!connection.value.name.trim() || !connection.value.http?.base_url)) issues.value.push({ code: 'required', path: !connection.value.name.trim() ? '/connection/name' : '/connection/http/base_url', message: 'Заполните название и endpoint подключения.' });
    if (step.value < 3) return !issues.value.length;
    for (const [id, value] of edited.value) {
        if (step.value === 3 && id !== targetId.value) continue;
        for (const mapping of value.mappings) {
            const http = mapping.http!;
            if (!http.path && !http.url) issues.value.push({ code: 'required', path: '', message: 'Для каждого подключаемого действия укажите путь.' });
            if (http.method === 'GET' && (Object.keys(http.body ?? {}).length || http.argument)) issues.value.push({ code: 'get_body', path: '', message: 'GET не может иметь тело или параметр. Удалите их явно перед выбором GET.' });
        }
        if (issues.value.length) {
            const errors = issues.value;
            targetId.value = id; step.value = 3; issues.value = errors;
            return false;
        }
        if (step.value === 3 || !value.observing) continue;
        if (!value.observeHttp.path || !value.fields.length || value.fields.some(([key, field]) => !key.trim() || !field)
            || new Set(value.fields.map(([key]) => key)).size !== value.fields.length) {
            targetId.value = id; step.value = 4;
            issues.value = [{ code: 'observe_fields', path: '', message: 'Укажите GET path и уникальные top-level поля ответа с существующими свойствами.' }];
            return false;
        }
        if (!value.replaceOtherObservation && config.observations?.some(o => o.target_id === id && o.executor !== 'http')) {
            targetId.value = id; step.value = 4;
            issues.value = [{ code: 'observe_conflict', path: '', message: 'Подтвердите замену прежнего чтения состояния на HTTP GET.' }];
            return false;
        }
    }
    return true;
}
function next() { if (validateStep()) step.value++; }
function project() {
    let next = projectConnectivity(config, legacy.value ? null : connection.value, '', []);
    for (const [id, value] of edited.value) {
        const old = config.observations?.find(o => o.target_id === id && o.executor === 'http');
        const observation = value.observing ? { ...(old ?? {}), target_id: id,
            connection_id: value.observeConnectionId, executor: 'http',
            http: value.observeHttp, fields: Object.fromEntries(value.fields) } : undefined;
        next = projectConnectivity(next, null, id, value.mappings, observation, 'http', value.observing && value.replaceOtherObservation);
    }
    return next;
}
const preview = computed(project);
const affected = computed(() => consumers(preview.value, connection.value.id));
const reviewedDevices = computed(() => config.devices.filter(d => d.id === targetId.value || edited.value.some(([id]) => id === d.id)));
function assemble() {
    if (!validateStep()) return false;
    Object.assign(config, preview.value);
    return true;
}
async function removeConnection() {
    if (!confirm('Удалить подключение? Если оно используется устройствами, backend отклонит удаление.')) return;
    config.connections = (config.connections ?? []).filter(c => c.id !== connection.value.id);
    if (await manual.stage()) await manual.prepare();
}
async function finish() { if (!assemble()) return; if (await manual.stage()) { emit('ready'); await manual.prepare(); }
    else {
        const path = manual.issues.value[0]?.path ?? '';
        if (path.startsWith('/connections')) { step.value = 2; manual.issues.value = manual.issues.value.map(e => ({ ...e, path: e.path.replace(/^\/connections\/\d+/, '/connection') })); }
        else if (path.startsWith('/bindings')) step.value = 3;
        else if (path.startsWith('/observations')) step.value = 4;
    } }
defineExpose({ step, finish });
</script>
<template><KeepAlive><MqttWizard v-if="transport === 'mqtt'" @cancel="emit('cancel')" @ready="emit('ready')" @back="transport = 'http'" /></KeepAlive><KeepAlive><ModbusWizard v-if="transport === 'modbus_tcp' || transport === 'modbus_rtu'" :key="transport" :transport="transport" @cancel="emit('cancel')" @ready="emit('ready')" @back="transport = 'http'" /></KeepAlive><div v-if="transport === 'http'" class="wizard" :aria-busy="probing || manual.busy.value"><p class="eyebrow">ШАГ {{ step }} ИЗ 5 · {{ device?.name ?? 'Общее подключение' }}</p><h3>{{ ['', 'Способ подключения', 'Endpoint', 'Действия устройства', 'Чтение состояния', 'Review подключения'][step] }}</h3>
    <div v-if="step === 1"><p>Выберите протокол подключения</p><div class="inline-actions"><button type="button" class="primary" @click="next">HTTP / REST →</button><button type="button" @click="transport = 'mqtt'">MQTT →</button><button type="button" @click="transport = 'modbus_tcp'">Modbus TCP →</button><button type="button" @click="transport = 'modbus_rtu'">Modbus RTU →</button><button v-for="name in ['TCP', 'UDP', 'Serial', 'CAN']" :key="name" type="button" disabled>{{ name }} · запланировано</button></div></div>
    <div v-if="step === 2"><label>Подключение<select v-model="selected" @change="selectConnection"><option value="">Новое HTTP-подключение</option><option v-if="existing === '__legacy__'" value="__legacy__">Сохранённые отдельные URL</option><option v-for="c in config.connections" :key="c.id" :value="c.id" :disabled="c.type !== 'http'">{{ c.name }}</option></select></label><p v-if="legacy" class="notice">Legacy URL остаются самостоятельными адресами. Новое Connection не создаётся; редактируйте контракты действий на следующем шаге.</p><template v-else><label>Название подключения *<input v-model="connection.name" required data-path="/connection/name"></label><label>Endpoint *<input v-model="connection.http!.base_url" required aria-label="Endpoint *" data-path="/connection/http/base_url"><small class="field-example">Примеры: http://192.168.68.120 — порт 80; http://192.168.68.120:8765 — другой порт. Укажите адрес и порт своего API.</small></label><small>Только http://numeric-IPv4[:port]. Без DNS, credentials и HTTPS.</small><details :open="manual.advanced.value"><summary>Дополнительно</summary><label>Timeout, мс<input v-model.number="connection.timeout_ms" type="number" min="50" max="10000" required data-path="/connection/timeout_ms"></label><label>Base path<input v-model="connection.http!.base_path"></label></details><button v-if="selected && !legacy" type="button" class="danger" @click="removeConnection">Удалить подключение</button><p>Устройства общего подключения: {{ affected.join(', ') || 'пока нет' }}</p><button type="button" :disabled="probing" @click="testConnection">Проверить доступность</button><p v-if="probe" class="notice" aria-live="polite">{{ probeStale ? 'Результат проверки устарел: endpoint или параметры изменены. ' : '' }}{{ probe }}</p></template></div>
    <div v-if="step === 3"><label v-if="!task.id || task.id.startsWith('@')">Устройство (необязательно)<select v-model="targetId"><option value="">Только общее подключение</option><option v-for="d in config.devices" :key="d.id" :value="d.id">{{ d.name }}</option></select></label><article v-for="action in actions" :key="targetId + ':' + action.id" class="form-section mapping-editor"><label class="check"><input type="checkbox" :checked="draft.mappings.some(b => b.action_id === action.id)"
        :disabled="config.bindings.some(b => b.target_id === targetId && b.action_id === action.id && b.executor !== 'http')"
        @change="toggle(action.id, ($event.target as HTMLInputElement).checked)">{{ action.name }}</label>
        <p v-if="config.bindings.some(b => b.target_id === targetId && b.action_id === action.id && b.executor !== 'http')"
          class="notice">Действие уже подключено по другому протоколу. Сначала явно удалите прежнюю привязку.</p><p v-if="!draft.mappings.some(b => b.action_id === action.id)" class="muted">Не подключать сейчас</p><template v-for="mapping in draft.mappings.filter(b => b.action_id === action.id)" :key="mapping.action_id"><div v-if="mapping.http?.url" class="notice"><p>Сохранённый legacy URL: {{ mapping.http.url }}. Он останется отдельным адресом.</p><button v-if="!legacy" type="button" @click="delete mapping.http!.url; mapping.http!.path = ''; mapping.connection_id = connection.id">Перевести на выбранное Connection и указать path</button></div><p v-if="mapping.connection_id && mapping.connection_id !== connection.id" class="notice">Действие сохраняет отдельное подключение: {{ config.connections?.find(c => c.id === mapping.connection_id)?.name }}. <button v-if="!legacy" type="button" @click="mapping.connection_id = connection.id">Использовать выбранное подключение для действия</button></p><HttpMappingEditor :http="mapping.http!" :action="action" /></template></article></div>
    <div v-if="step === 4"><label>Чтение состояния<select :value="draft.observing" @change="setObserving(($event.target as HTMLSelectElement).value === 'true')" :disabled="!targetId || legacy"><option :value="false">Не предоставляется</option><option :value="true">Есть независимый GET</option></select></label><template v-if="draft.observing"><p v-if="otherObservation" class="notice">
      Сейчас используется {{ otherObservation.executor?.toUpperCase() ?? 'Другой протокол' }} чтение состояния.
      <label class="check"><input v-model="draft.replaceOtherObservation" type="checkbox" />
        Заменить прежнее чтение на HTTP GET (явное подтверждение)</label></p>
      <p v-if="draft.observeConnectionId && draft.observeConnectionId !== connection.id" class="notice">Чтение сохраняет отдельное подключение: {{ config.connections?.find(c => c.id === draft.observeConnectionId)?.name }}. <button v-if="!legacy" type="button" @click="draft.observeConnectionId = connection.id">Использовать выбранное подключение для чтения</button></p><HttpMappingEditor :http="draft.observeHttp" observe /><div v-for="(pair, index) in draft.fields" :key="index" class="form-grid"><label>Top-level поле ответа *<input v-model="pair[0]" required><small class="field-example">Пример: on — укажите реальное поле ответа.</small></label><label>Свойство состояния<select v-model="pair[1]"><option value="">Выберите свойство</option><option v-for="property in device?.state" :key="property.id" :value="property.id">{{ property.name }} · {{ property.type }}</option></select></label><button type="button" @click="draft.fields.splice(index, 1)">Удалить поле Observe</button></div><button type="button" @click="draft.fields.push(['', device?.state?.[0]?.id ?? ''])">Добавить поле Observe</button><p>Тип значения GET должен точно совпадать со свойством. Nested JSONPath и преобразование строк/чисел не поддерживаются; проверка ответа выполняется backend при явном чтении.</p></template></div>
    <div v-if="step === 5" class="review-connection"><p><strong>{{ legacy ? 'Сохранённые отдельные URL' : connection.name }}</strong> · {{ connection.http?.base_url }}{{ connection.http?.base_path }}</p>
        <section v-for="target in reviewedDevices" :key="target.id" class="form-section">
            <h4>{{ target.name }}</h4>
            <p v-for="action in config.actions.filter(a => target.action_ids.includes(a.id))" :key="action.id">
                {{ action.name }} · {{ connectionActionSummary(preview, target.id, action.id) }}
            </p>
            <p>Чтение · {{ connectionObservationSummary(preview, target.id) }}</p>
        </section>
        <p>Будут использовать подключение: {{ affected.join(', ') || 'нет' }}</p><p>TCP: {{ probe && !probeStale ? probe : 'не проверен или результат устарел' }}</p><strong>Оборудование командами ещё не проверялось.</strong><p>Далее откроется общий final review всех изменений.</p></div>
    <div class="wizard-footer"><TaskErrors :issues="[...issues, ...manual.issues.value]" /><div class="inline-actions"><button type="button" @click="emit('cancel')">Отмена</button><button v-if="step > 1" type="button" @click="step--; issues = []">Назад</button><button v-if="step < 5 && step > 1" type="button" class="primary" @click="next">Далее</button><button v-if="step === 5" type="button" class="primary" :disabled="manual.busy.value" @click="finish">Сохранить и применить</button></div></div>
</div></template>
