<script setup lang="ts">
import { computed, onBeforeUnmount, onMounted, ref, watch } from 'vue';
import { onBeforeRouteLeave } from 'vue-router';
import { createAiModels, modelLabel, providerGroups, providers, type Profile, type Provider } from '../stores/aiModels.js';
import { session, setupBusy } from '../stores/setup.js';

const roles = [
    { id: 'commands', title: 'Команды', description: 'Разбор разговорных фраз для управления домом.' },
    { id: 'setup', title: 'Настройка с ИИ', description: 'Подготовка черновика и подсказки для настройки дома.' },
] as const;
const models = createAiModels();
const { saved, choice, consent, dirty, cloud, lightCommands, gateways, pending, stale, success, error } = models;
const feedback = ref<HTMLElement>();
watch([error, success], () => feedback.value?.scrollIntoView({ block: 'nearest' }), { flush: 'post' });
const recipients = computed(() => roles.filter(role => choice[role.id] !== 'local'));
const setupActive = computed(() => session.value?.active || setupBusy.value);
const locked = computed(() => !!pending.value || stale.value || setupActive.value || !saved.value?.enabled);
const provider = ref<Provider>('openai');
const providerInfo = computed(() => providers[provider.value]);
const model = ref('');
const filter = ref('');
const groups = computed(() => providerGroups.map(group => ({
    ...group, ids: group.ids.filter(id => id === provider.value ||
        (providers[id].name + ' ' + id + ' ' + group.label).toLowerCase().includes(filter.value.trim().toLowerCase())),
})).filter(group => group.ids.length));
const duplicate = computed(() => saved.value?.profiles.some(p =>
    p.provider === provider.value && p.model === model.value.trim()));
const keyInput = ref<HTMLInputElement>();
const label = (profile: Profile) => providers[profile.provider].name + ' · ' + profile.model;
function clearKey() {
    if (keyInput.value) keyInput.value.value = '';
}
function switchProvider() {
    clearKey();
    model.value = '';
}
async function addProfile() {
    if (locked.value || duplicate.value || !keyInput.value) return;
    const key = keyInput.value.value.trim();
    clearKey();
    if (await models.add(provider.value, model.value.trim(), key)) model.value = '';
}
function removeProfile(profile: Profile) {
    if (!locked.value && window.confirm('Удалить ' + label(profile) + ' и её ключ с Firefly?')) {
        void models.remove(profile.id);
    }
}
function reload() {
    if (dirty.value && !window.confirm('Сбросить несохранённые изменения и обновить настройки?')) return;
    clearKey();
    void models.load();
}
onMounted(() => {
    window.addEventListener('pagehide', clearKey);
    void models.load();
});
onBeforeRouteLeave(() => {
    if (pending.value && pending.value !== 'load') return window.confirm('Запрос уже отправлен. Уйти, не дожидаясь результата?');
    return !dirty.value || window.confirm('Уйти без сохранения настроек ИИ?');
});
onBeforeUnmount(() => {
    window.removeEventListener('pagehide', clearKey);
    clearKey();
});
</script>

<template>
    <div class="ai-settings" :aria-busy="!!pending">
        <p v-if="pending === 'load'" role="status">Загружаем настройки ИИ…</p>
        <p v-if="error" ref="feedback" class="notice warning" role="alert">
            {{ error }}
            <button v-if="stale" type="button" class="text-button" :disabled="!!pending" @click="reload">Обновить настройки</button>
        </p>
        <p v-else-if="success" ref="feedback" class="notice" role="status">{{ success }}</p>
        <template v-if="saved">
            <p v-if="!saved.enabled" class="notice">Облачные модели не подключены. Доступна только локальная обработка на Firefly.</p>
            <p v-else-if="setupActive" class="notice">Чтобы изменить настройки ИИ, завершите настройку с ИИ.</p>
            <section class="panel" aria-labelledby="ai-roles-heading">
                <header class="row">
                    <h2 id="ai-roles-heading">Модели для задач</h2>
                    <button class="text-button" :disabled="!!pending" @click="reload">Обновить список</button>
                </header>
                <fieldset :disabled="locked">
                    <div class="roles">
                        <div v-for="role in roles" :key="role.id" class="role">
                            <div class="row">
                                <label :for="'ai-' + role.id">{{ role.title }}</label>
                                <span class="place" :class="{ remote: choice[role.id] !== 'local' }">
                                    {{ choice[role.id] === 'local' ? 'На Firefly' : 'В облаке' }}
                                </span>
                            </div>
                            <p class="muted">{{ role.description }}</p>
                            <select :id="'ai-' + role.id" v-model="choice[role.id]" :title="modelLabel(saved, role.id, choice[role.id])">
                                <option value="local">{{ modelLabel(saved, role.id, 'local') }}</option>
                                <option v-for="profile in saved.profiles" :key="profile.id" :value="profile.id">{{ label(profile) }}</option>
                            </select>
                            <small v-if="choice[role.id] !== saved[role.id]">Сохранено · {{ modelLabel(saved, role.id) }}</small>
                            <small v-if="role.id === 'commands' && lightCommands" class="muted">
                                9H Light разбирает каждую команду на Firefly. Укажите одно устройство.
                                Если команда не распознана, Firefly не передаст её другой модели.
                            </small>
                            <template v-else-if="role.id === 'commands' && saved.enabled">
                                <label class="check">
                                    <input v-model="choice.ai_first" type="checkbox" aria-describedby="ai-command-mode">
                                    Поручать ИИ разбор каждой команды
                                </label>
                                <small id="ai-command-mode" class="muted">
                                    <template v-if="choice.ai_first">Firefly проверит ответ модели перед выполнением команды.</template>
                                    <template v-else>Знакомые команды Firefly выполняет по правилам. Для остальных обращается к ИИ.</template>
                                </small>
                            </template>
                        </div>
                    </div>
                    <div v-if="cloud" class="notice">
                        <p v-for="role in recipients" :key="role.id"><strong>{{ role.title }}</strong> → {{ modelLabel(saved, role.id, choice[role.id]) }}</p>
                        <p v-if="choice.ai_first && choice.commands !== 'local'" role="status">
                            <strong>Даже для простых команд Firefly отправит в облако текст запроса и названия устройств и комнат из каталога. Для этого нужен интернет.</strong>
                        </p>
                        <p>Firefly передаст в облако текст запросов и сведения о доме, включая названия, идентификаторы и параметры действий. Аудио останется на Firefly.</p>
                        <p v-for="gateway in gateways" :key="gateway">{{ gateway }} может передать запрос поставщику модели.</p>
                        <p>Для облака нужен интернет. Запросы могут быть платными. Не вводите в них пароли и ключи.</p>
                        <label v-if="dirty" class="check">
                            <input v-model="consent" type="checkbox">
                            Разрешаю передавать эти данные выбранным провайдерам.
                        </label>
                    </div>
                    <div v-if="saved.enabled" class="row actions">
                        <button class="primary" :disabled="!dirty || (cloud && !consent)" @click="models.save">
                            {{ pending === 'save' ? 'Сохраняем…' : 'Сохранить выбор' }}
                        </button>
                        <button v-if="cloud" @click="models.select('local', 'local')">{{ saved.local_commands_label ? 'Отключить облако' : 'Обе задачи на Firefly' }}</button>
                        <small v-if="dirty" role="status">Выбор ещё не сохранён</small>
                    </div>
                </fieldset>
            </section>

            <section v-if="saved.enabled" class="panel" aria-labelledby="ai-cloud-heading">
                <h2 id="ai-cloud-heading">Облачные модели</h2>
                <p v-if="!saved.profiles.length" class="muted">Добавьте модель, чтобы она появилась в обоих списках. После этого выберите, для каких задач её использовать.</p>
                <p>Для проверки Firefly отправит провайдеру тестовый запрос без данных дома. Запрос может быть платным.</p>
                <fieldset :disabled="locked">
                    <div v-for="profile in saved.profiles" :key="profile.id" class="row profile">
                        <div class="profile-name">
                            <strong>{{ label(profile) }}</strong>
                            <small v-for="role in roles.filter(r => saved?.[r.id] === profile.id)" :key="role.id">{{ role.title }}</small>
                        </div>
                        <button type="button" :aria-label="'Проверить ' + label(profile)" @click="models.test(profile.id)">Проверить</button>
                        <button type="button" class="danger" :aria-label="'Удалить ' + label(profile)"
                            :disabled="[saved.commands, saved.setup, choice.commands, choice.setup].includes(profile.id)"
                            @click="removeProfile(profile)">Удалить</button>
                    </div>
                    <p v-if="saved.profiles.length" class="muted">Чтобы удалить используемую модель, сначала выберите другую и сохраните выбор.</p>
                    <form v-if="saved.profiles.length < 16" autocomplete="off" @submit.prevent="addProfile">
                        <h3>Добавить модель</h3>
                        <label>Найти провайдера<input v-model="filter" type="search" placeholder="Название или регион"></label>
                        <small v-if="filter">Текущий провайдер остаётся в списке. Выберите нужный вариант ниже.</small>
                        <div class="profile-fields">
                            <label>Провайдер ({{ Object.keys(providers).length }})
                                <select v-model="provider" :title="providerInfo.name" @change="switchProvider">
                                    <optgroup v-for="group in groups" :key="group.label" :label="group.label">
                                        <option v-for="id in group.ids" :key="id" :value="id">{{ providers[id].name }}</option>
                                    </optgroup>
                                </select>
                            </label>
                            <label>ID модели
                                <input v-model="model" required maxlength="160" autocomplete="off" spellcheck="false"
                                    :placeholder="providerInfo.example" :title="providerInfo.example"
                                    :list="provider === 'yandex' ? undefined : 'ai-example'">
                                <datalist id="ai-example"><option :value="providerInfo.example" /></datalist>
                            </label>
                            <label>{{ providerInfo.keyLabel ?? 'API-ключ' }} {{ providerInfo.name }}
                                <input ref="keyInput" type="password" required minlength="8" maxlength="512"
                                    autocomplete="new-password" spellcheck="false" placeholder="Вставьте ключ">
                            </label>
                        </div>
                        <p v-if="providerInfo.hint || providerInfo.gateway" class="notice" role="status">
                            {{ providerInfo.hint }}
                            <template v-if="providerInfo.gateway">{{ providerInfo.name }} может передать запрос поставщику модели.</template>
                        </p>
                        <p class="muted">Ключ хранится на Firefly в файле с ограниченным доступом, без шифрования. После отправки поле очищается.</p>
                        <p v-if="duplicate" class="notice" role="status">Эта модель уже есть в списке. Чтобы заменить ключ, сначала удалите её.</p>
                        <button type="submit" :disabled="duplicate">{{ pending === 'add' ? 'Проверяем…' : 'Проверить и добавить' }}</button>
                    </form>
                    <p v-else class="notice">Можно сохранить до 16 облачных моделей. Удалите ненужную, чтобы добавить другую.</p>
                </fieldset>
                <p v-if="pending === 'test' || pending === 'remove'" role="status">
                    {{ pending === 'test' ? 'Проверяем подключение…' : 'Удаляем модель…' }}
                </p>
            </section>
        </template>
    </div>
</template>

<style scoped>
.ai-settings { max-width: 1060px; }
.row { display: flex; flex-wrap: wrap; align-items: center; gap: 10px; }
header, .role .row { justify-content: space-between; }
header h2, h3 { font-size: 17px; margin: 0; }
.roles, .profile-fields { display: grid; grid-template-columns: repeat(auto-fit, minmax(min(100%, 295px), 1fr)); gap: 16px; }
.roles { margin: 18px 0; }
.role { border-radius: 9px; padding: 18px; border: 1px solid var(--line); background: var(--paper); }
.role label { font-weight: 600; margin: 0; }
.role .check { margin-top: 16px; }
.role p { margin: 6px 0 16px; }
.role small { display: block; margin-top: 6px; }
@media (min-width: 701px) and (max-width: 1200px) { .role p { min-height: 3em; } }
.place { font-size: 12px; color: var(--green); background: var(--mint); padding: 3px 10px; border-radius: 16px; }
.remote { color: var(--orange); background: var(--warm); }
.ai-settings .check { font-size: 14px; align-items: baseline; margin-bottom: 0; }
.ai-settings .check input { flex-shrink: 0; }
.profile { padding: 14px 0; border-top: 1px solid var(--line); }
.profile-name { flex: 1 1 232px; min-width: 0; }
.profile-name small { display: block; }
form { border-top: 1px solid var(--line); padding-top: 18px; }
.profile-fields { grid-template-columns: 1.15fr 1.35fr 1fr; align-items: end; }
@media (max-width: 1270px) {
    .profile-fields { grid-template-columns: 1fr 1fr; row-gap: 0; }
    .profile-fields label:first-child { grid-column: 1 / -1; }
}
@media (max-width: 930px) {
    .profile-fields { grid-template-columns: minmax(0, 1fr); gap: 0; }
    .profile-fields label { margin-bottom: 4px; }
    form p { margin-top: 12px; }
}
@media (max-width: 520px) {
    .panel, .role { padding: 14px; }
    .actions button { width: 100%; }
}
</style>
