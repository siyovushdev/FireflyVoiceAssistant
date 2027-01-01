import { foreground, type OperationKind, type Stage } from './foreground.js';
import { computed, ref, shallowRef, toRaw, watch } from 'vue';
import { adminRequest, AdminError, identity, issuesOf, type AdminReply, type CatalogReply, type Issue, type SetupStatus } from '../api/admin.js';
import { readApi, freezeDeep } from '../api/client.js';
import { allocate, clone, powerOnly, readableDiff, type Draft } from '../adapters/editing.js';
import type { CatalogDto, ConfigurationDto, Identity } from '../types/wire.js';
import { system } from './system.js';
import { zoneSpeechIssues } from '../adapters/manualValidation.js';

export type TaskKind = 'system' | 'zone' | 'device' | 'connection';
export interface TaskBuffer { kind: TaskKind; id: string; buffer: Draft; isNew: boolean; version: number; proposal?: ConfigurationDto }
interface SaveDiff extends AdminReply {
    readonly projected?: Identity & { readonly retired_ids: readonly string[] };
}
interface Review { mode: 'save' | 'activate' | 'unchanged'; inSetup: boolean; candidate: ConfigurationDto; stored: CatalogDto; active: CatalogDto | null; version: number; storedDiff: SaveDiff; activeDiff: AdminReply; validation: AdminReply }
export interface SetupBridge {
    owns(): boolean;
    ready(proposal?: ConfigurationDto): boolean;
    sync(configuration: ConfigurationDto): Promise<ConfigurationDto>;
    apply(): Promise<CatalogDto>;
}
export function createManualStore(api = adminRequest, read = readApi, refresh = () => system.refresh(true)) {
    let bridge: SetupBridge | undefined;
    const connectSetup = (value: SetupBridge) => { bridge = value; };
    const base = shallowRef<CatalogDto | null>(null);
    const candidate = shallowRef<ConfigurationDto | null>(null);
    const task = ref<TaskBuffer | null>(null);
    let initialBuffer = '';
    const taskChanged = computed(() => !!task.value && JSON.stringify(task.value.buffer) !== initialBuffer);
    const review = shallowRef<Review | null>(null);
    const voiceBusy = ref(false), importBuffer = ref('');
    const version = ref(0), busy = ref(false), advanced = ref(false), showReview = ref(false);
    const issues = ref<Issue[]>([]), outcome = ref('');
    const setup = shallowRef<SetupStatus | null>(null);
    const draft = computed(() => candidate.value ?? base.value?.configuration ?? system.stored.value?.configuration ?? system.configuration.value);
    const dirty = computed(() => !!importBuffer.value.trim() || !!task.value || !!candidate.value && JSON.stringify(candidate.value) !== JSON.stringify(base.value?.configuration));
    const canConfirm = computed(() => {
        const plan = review.value;
        if (!plan || plan.mode === 'unchanged' || plan.version !== version.value || task.value || busy.value || voiceBusy.value) return false;
        if (plan.inSetup !== !!setup.value?.active) return false;
        return plan.inSetup ? plan.mode === 'save' && !!bridge?.owns() && bridge.ready() && plan.validation.valid === true
            : plan.validation.apply_ready === true;
    });
    // Any local edit invalidates review, even if the user later restores a value.
    watch(task, () => { version.value++; review.value = null; }, { deep: true, flush: 'sync' });
    watch(importBuffer, () => { version.value++; review.value = null; }, { flush: 'sync' });
    async function refreshSetupStatus() { setup.value = await api<SetupStatus>('/api/setup/status'); }
    async function checkSetup(proposal?: ConfigurationDto) {
        await refreshSetupStatus();
        if (proposal && !setup.value?.active) throw Error('Сеанс настройки завершён. Откройте новое предложение ИИ.');
        if (setup.value?.active && (!bridge?.owns() || !bridge.ready(proposal)))
            throw new AdminError([{ code: 'setup_in_progress', path: '', message: 'Завершите проверку предложения ИИ или вернитесь к своей настройке. Чужая сессия доступна только для просмотра.' }]);
    }
    async function ensure(proposal?: ConfigurationDto) {
        await checkSetup(proposal);
        if (!base.value || !dirty.value && !setup.value?.active) {
            base.value = await read('/api/config');
            candidate.value = base.value.configuration;
        }
    }
    async function run(operation: (stage: Stage) => Promise<void>, kind: OperationKind = 'validate') {
        if (busy.value) return;
        busy.value = true; issues.value = [];
        try { await foreground.run(kind, operation); }
        catch (error) { issues.value = issuesOf(error); }
        finally { busy.value = false; }
    }
    async function begin(kind: TaskKind, id = '', initial?: ConfigurationDto, zoneId = '') {
        await run(async () => {
            if (task.value) throw Error('Завершите или отмените текущую задачу.');
            await ensure(initial); outcome.value = ''; showReview.value = false;
            const buffer = clone(initial ?? candidate.value!); let isNew = !id;
            if (kind === 'system') { id = buffer.system.id; isNew = false; }
            if (kind === 'zone' && !id) {
                id = allocate(buffer, 'zone'); buffer.rooms.push({ id, name: '', speech: { mentions: [], locations: [] }, metadata: { type: 'location', parent_id: null, container: false, description: '' } });
            }
            if (kind === 'device' && !id) {
                id = allocate(buffer, 'device');
                const room = buffer.rooms.find(zone => zone.id === zoneId);
                const device = { id, name: '', kind: 'generic', room_id: room?.id ?? null, enabled: true, action_ids: [] as string[], spoken_aliases: [] as string[], state: [] };
                buffer.devices.push(device); powerOnly(buffer, device);
            }
            if (kind === 'zone') {
                const zone = buffer.rooms.find(z => z.id === id);
                if (zone) { zone.metadata ??= {}; zone.speech ??= { mentions: [], locations: [] }; }
            }
            if (kind === 'device') { const device = buffer.devices.find(d => d.id === id); if (device) device.metadata ??= {}; }
            initialBuffer = JSON.stringify(buffer);
            task.value = { kind, id, buffer, isNew, version: version.value, proposal: initial };
        }, 'edit');
    }
    function cancel() { if (busy.value) return; task.value = null; issues.value = []; showReview.value = false; }
    async function stage() {
        let success = false;
        await run(async () => {
            if (!task.value) return;
            if (!task.value.isNew && !task.value.proposal && !taskChanged.value && task.value.kind !== 'connection') {
                task.value = null;
                outcome.value = 'Изменений нет.';
                success = true;
                return;
            }
            let next = clone(task.value.buffer);
            if (task.value.kind === 'zone') {
                const incomplete = zoneSpeechIssues(next, task.value.id);
                if (incomplete.length) throw new AdminError(incomplete);
            }
            await checkSetup(toRaw(task.value.proposal));
            await api('/api/config/validate', { configuration: next });
            if (setup.value?.active) next = clone(await bridge!.sync(next));
            candidate.value = freezeDeep(next); version.value++; task.value = null; review.value = null;
            outcome.value = 'Изменения добавлены в план. Система ещё не изменена.'; success = true;
        });
        return success;
    }
    async function replaceCandidate(configuration: ConfigurationDto) {
        await run(async () => {
            if (task.value) throw Error('Сначала завершите текущую задачу.');
            await ensure(); await api('/api/config/validate', { configuration });
            if (setup.value?.active) configuration = await bridge!.sync(configuration);
            candidate.value = freezeDeep(clone(configuration)); importBuffer.value = ''; version.value++; review.value = null;
            outcome.value = 'Кандидат принят в план. Проверьте изменения перед применением.';
        });
    }
    async function prepare() {
        showReview.value = true; outcome.value = '';
        await run(async () => {
            if (task.value) throw Error('Завершите редактирование перед проверкой.');
            if (voiceBusy.value) throw Error('Завершите запись и распознавание перед проверкой.');
            if (importBuffer.value.trim()) throw new AdminError([{ code: 'import_pending', path: '/import', message: 'Непроверенный импорт блокирует общее применение. Исправьте документ или явно отбросьте импорт в разделе «Дополнительно».' }]);
            await ensure(); review.value = null;
            const stored = await read('/api/config');
            if (stored.hash !== base.value!.hash) throw Error('Сохранённая конфигурация изменилась в другой вкладке. План сохранён локально; экспортируйте его и перечитайте основу в разделе «Дополнительно».');
            const active = (await read('/api/config/active')).active;
            const input = freezeDeep(clone(candidate.value!)), reviewedVersion = version.value;
            const validation = await api('/api/config/validate', { configuration: input });
            const storedDiff = await api<SaveDiff>('/api/config/diff', { configuration: input, base: 'stored' });
            // The archive is cumulative. Show the exact IDs the store will keep,
            // including IDs of entities removed by this plan.
            const next = storedDiff.projected ? freezeDeep({ ...input, retired_ids: storedDiff.projected.retired_ids }) : input;
            const activeDiff = await api('/api/config/diff', { configuration: next, base: 'active' });
            if (version.value !== reviewedVersion || task.value) throw Error('План изменился. Повторите проверку.');
            if (!Array.isArray(storedDiff.changes)) throw Error('Сервер не подтвердил список изменений. Повторите проверку.');
            const inSetup = !!setup.value?.active;
            // A canonical server diff ignores editor-only defaults and object key ordering.
            const mode = storedDiff.changes.length ? 'save' : equalIdentity(stored, active) ? 'unchanged' : 'activate';
            review.value = { mode, inSetup, candidate: next, stored, active, version: reviewedVersion, storedDiff, activeDiff, validation };
            if (mode === 'unchanged') {
                if (!inSetup) candidate.value = stored.configuration;
                return;
            }
            if (mode === 'activate' && inSetup) {
                issues.value = [{ code: 'pending_activation', path: '', message: 'Завершите настройку без изменений, чтобы применить ранее сохранённую версию.' }];
                return;
            }
            if (!validation.apply_ready && !setup.value?.active) issues.value = [{ code: 'not_apply_ready', path: '', message: 'Конфигурация корректна. Дождитесь готовности ассистента и повторите проверку.' }];
        });
    }
    const equalIdentity = (a: Identity | null, b: Identity | null) => a?.hash === b?.hash && a?.revision === b?.revision;
    async function confirm() {
        if (busy.value) return;
        if (!canConfirm.value) { issues.value = [{ code: 'review_required', path: '', message: 'Перед применением повторите проверку.' }]; return; }
        const reviewed = review.value!;
        await run(async stage => {
            let saved: CatalogDto | null = null;
            let submitted = false;
            try {
                await checkSetup();
                const stored = await read('/api/config'), active = (await read('/api/config/active')).active;
                if (reviewed.inSetup !== !!setup.value?.active || !equalIdentity(stored, reviewed.stored) || !equalIdentity(active, reviewed.active) || active?.generation_id !== reviewed.active?.generation_id || version.value !== reviewed.version || task.value) throw Error('В ходе проверки изменилась конфигурация. Требуется новая проверка.');
                if (setup.value?.active) {
                    stage('setupApply');
                    submitted = true;
                    saved = await bridge!.apply();
                } else {
                    if (reviewed.mode === 'activate') saved = stored;
                    else {
                        stage('save');
                        submitted = true;
                        saved = await api<CatalogReply>('/api/config', { configuration: reviewed.candidate, expected: identity(reviewed.stored) }, 'PUT');
                    }
                    base.value = saved; candidate.value = saved.configuration;
                    stage('apply');
                    await api('/api/config/apply', { expected: identity(saved) });
                }
                stage('verify');
                const activated = (await read('/api/config/active')).active;
                if (reviewed.inSetup) {
                    const current = await read('/api/config');
                    if (!equalIdentity(current, saved) || !equalIdentity(activated, saved)) {
                        outcome.value = 'После применения конфигурация изменилась. План остался в этой вкладке.';
                        issues.value = [{ code: 'apply_conflict', path: '', message: 'Сохранённая или активная версия уже отличается от результата применения. Проверьте изменения перед повторным применением.' }];
                        return;
                    }
                    base.value = saved; candidate.value = saved.configuration;
                } else if (!equalIdentity(activated, saved)) throw Error('Активная версия не совпала с сохранённой.');
                outcome.value = 'Изменения применены. Активная версия проверена.';
            } catch (error) {
                stage('verify');
                const conflict = !saved && issuesOf(error).some(issue => issue.code === 'revision_conflict');
                if ((!submitted && !saved) || conflict) {
                    outcome.value = 'Изменения не сохранены. План остался в этой вкладке.';
                    throw error;
                }
                outcome.value = saved ? 'Сохранение подтверждено. Статус применения неизвестен.' : 'Сохранение и применение не подтверждены.';
                // Lost PUT: compare the exact revision and hash projected before
                // saving. Recomputing a diff against a new base could hide another
                // client's edits to the cumulative archive.
                try {
                    const stored = await read('/api/config');
                    if (!saved && error instanceof AdminError && error.uncertain &&
                        stored.revision === reviewed.stored.revision + 1 && equalIdentity(stored, reviewed.storedDiff.projected ?? null)) {
                        saved = stored;
                        base.value = saved; candidate.value = saved.configuration;
                    }
                    const active = (await read('/api/config/active')).active;
                    const verified = saved && equalIdentity(stored, saved);
                    if (verified && equalIdentity(active, saved)) outcome.value = 'Активная версия подтверждена после повторного чтения.';
                    else if (verified) outcome.value = 'Версия сохранена, но не активирована.';
                    if (!equalIdentity(active, stored)) outcome.value += ' Сохранённая и активная версии различаются.';
                    // A readback can settle a missing response. Explicit failures
                    // (including rejected Apply) still belong in the issue list.
                    if (verified && error instanceof AdminError && error.uncertain) return;
                } catch { outcome.value += ' Проверить состояние не удалось. Повторите только чтение статуса.'; }
                throw error;
            } finally { review.value = null; version.value++; stage('refresh'); await refresh(); }
        });
    }
    async function reset() {
        await run(async () => {
            await refreshSetupStatus();
            if (setup.value?.active) throw Error('Чтобы отбросить локальный план, сначала завершите настройку с ИИ.');
            base.value = await read('/api/config');
            candidate.value = base.value.configuration;
            task.value = null; review.value = null; version.value++; importBuffer.value = ''; outcome.value = '';
        }, 'refresh');
    }
    const changes = computed(() => review.value?.mode === 'save' ? readableDiff(review.value.stored.configuration, review.value.candidate) : []);
    const activeChanges = computed(() => review.value?.active ? readableDiff(review.value.active.configuration, review.value.candidate) : []);
    return { base, candidate, task, taskChanged, review, version, busy, voiceBusy, importBuffer, advanced, showReview, issues, outcome, setup, draft, dirty, canConfirm, changes, activeChanges,
        connectSetup, begin, cancel, stage, prepare, confirm, replaceCandidate, reset, run, checkSetup, refreshSetupStatus };
}
export const manual = createManualStore();
