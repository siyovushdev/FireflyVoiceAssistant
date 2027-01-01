<script setup lang="ts">
import { computed, onMounted, ref, nextTick } from 'vue';
import { useRouter } from 'vue-router';
import { manual } from '../stores/manual.js';
import ForegroundStatus from './ForegroundStatus.vue';
import EntityEditor from './EntityEditor.vue';
import ConnectionWizard from './ConnectionWizard.vue';
import TaskErrors from './forms/TaskErrors.vue';

const dialog = ref<HTMLDialogElement>();
const router = useRouter();
const { task, busy, review, issues, outcome, advanced, changes, activeChanges, canConfirm } = manual;
const title = computed(() => task.value
    ? ({ system: 'Система и голос', zone: 'Зона', device: 'Устройство', connection: 'Подключение' })[task.value.kind]
    : 'Проверка всех изменений');
// Connection wizards keep their own editable fields until the final projection.
const wizardEdited = ref(false);
onMounted(() => dialog.value?.showModal());
function close() {
    if (busy.value) return;
    if (task.value && (manual.taskChanged.value || wizardEdited.value)
        && !confirm('Отбросить правки в этой форме? Принятый ранее план сохранится.')) return;
    manual.cancel();
}
function targetFor(path: string) {
    const parts = path.split('/'); const index = Number(parts[2]);
    const config = manual.draft.value;
    if (!config) return null;
    if (parts[1] === 'rooms' && config.rooms[index]) return { kind: 'zone' as const, id: config.rooms[index].id };
    if (parts[1] === 'devices' && config.devices[index]) return { kind: 'device' as const, id: config.devices[index].id };
    if (parts[1] === 'connections' && config.connections?.[index]) return { kind: 'connection' as const, id: '@' + config.connections[index].id };
    if (parts[1] === 'actions' && config.actions[index]) {
        const device = config.devices.find(d => d.action_ids.includes(config.actions[index].id));
        if (device) return { kind: 'device' as const, id: device.id };
    }
    return null;
}
function canLocate(path: string) { return !task.value && (path === '/import' || !!targetFor(path)); }
function reveal(control: EventTarget | null) {
    if (!(control instanceof HTMLElement)) return;
    for (let parent = control.parentElement; parent; parent = parent.parentElement)
        if (parent instanceof HTMLDetailsElement) parent.open = true;
}
// The browser scrolls the focused control into the dialog's viewport, which
// also contains the sticky actions. Account for their actual wrapped height.
function revealFocus(event: FocusEvent) {
    const control = event.target;
    if (!(control instanceof HTMLElement) || control.closest('.task-header, .wizard-footer')) return;
    requestAnimationFrame(() => {
        const panel = dialog.value;
        if (!panel || document.activeElement !== control || !control.matches(':focus-visible')) return;
        const top = panel.querySelector('.task-header')!.getBoundingClientRect().bottom + 6;
        const bottom = (panel.querySelector('.wizard-footer')?.getBoundingClientRect().top ?? panel.getBoundingClientRect().bottom) - 6;
        const field = control.getBoundingClientRect();
        if (field.top < top || field.bottom > bottom)
            panel.scrollTop += field.top - top - Math.max(0, (bottom - top - field.height) / 2);
    });
}
async function locate(path: string) {
    if (!canLocate(path)) return;
    if (path === '/import') { manual.showReview.value = false; await router.push('/advanced'); return; }
    const target = targetFor(path);
    if (!target) return;
    await manual.begin(target.kind, target.id);
    await nextTick();
    const controls = [...(dialog.value?.querySelectorAll<HTMLElement>('[data-path]') ?? [])];
    const control = controls.find(node => node.dataset.path === path) ?? controls.find(node => node.dataset.path?.startsWith(path + '/'));
    if (control) {
        reveal(control);
        control.focus();
        control.scrollIntoView({ block: 'center' });
    }
}
</script>

<template>
    <dialog ref="dialog" class="task-dialog" aria-labelledby="task-heading" @cancel.prevent="close" @focusin="revealFocus">
        <header class="task-header">
            <div>
                <p class="eyebrow">{{ task?.proposal ? 'ПРЕДЛОЖЕНИЕ ИИ' : 'ПЛАН ИЗМЕНЕНИЙ' }}</p>
                <h2 id="task-heading">{{ title }}</h2>
            </div>
            <button type="button" :disabled="busy" @click="close">Закрыть</button>
        </header>
        <ForegroundStatus />
        <form v-if="task" :aria-busy="busy" @submit.prevent="task.kind !== 'connection' && manual.stage()"
            @input.capture="task.kind === 'connection' && (wizardEdited = true)" @invalid.capture="reveal($event.target)">
            <fieldset :disabled="busy">
                <p v-if="task.proposal" class="notice proposal-note">
                    В план войдёт всё предложение с вашими правками. При отмене вы вернётесь к предложению ИИ.
                </p>
                <ConnectionWizard v-if="task.kind === 'connection'" :key="task.id" @cancel="close" />
                <template v-else>
                    <div class="task-content" :aria-busy="busy"><EntityEditor /></div>
                    <footer class="wizard-footer">
                        <TaskErrors :issues="issues" :can-locate="canLocate" @locate="locate" />
                        <div class="inline-actions">
                            <button type="button" @click="close">Отмена</button>
                            <button type="submit" class="primary">{{ busy ? 'Проверка…' : 'Добавить в план' }}</button>
                        </div>
                    </footer>
                </template>
            </fieldset>
        </form>
        <template v-else>
            <div class="task-content" :aria-busy="busy">
                <template v-if="review">
                    <p v-if="review.mode === 'unchanged'" class="notice">Изменений нет. Действующая версия совпадает с планом.</p>
                    <p v-else-if="review.mode === 'activate'" class="notice">
                        Эти изменения уже сохранены. После подтверждения начнёт действовать сохранённая версия.
                    </p>
                    <template v-else>
                        <p>Проверьте все изменения, включая добавленные ранее. Они вступят в силу после подтверждения.</p>
                        <h3>Изменения относительно сохранённой конфигурации</h3>
                        <article v-for="(change, i) in changes" :key="i" class="form-section review-change">
                            <h4>{{ change.title }}</h4>
                            <p><strong>Было</strong> · {{ change.beforeText }}</p>
                            <p><strong>Будет</strong> · {{ change.afterText }}</p>
                            <p v-if="change.consumers.length" class="notice">Затронуты устройства общего объекта · {{ change.consumers.join(', ') }}</p>
                            <details v-if="advanced"><summary>Точные данные</summary><pre>{{ JSON.stringify(change, null, 2) }}</pre></details>
                        </article>
                    </template>
                    <template v-if="review.active && review.active.hash !== review.stored.hash">
                        <h3>Изменения относительно активной конфигурации</h3>
                        <article v-for="(change, i) in activeChanges" :key="i" class="form-section review-change">
                            <h4>{{ change.title }}</h4>
                            <p><strong>Было</strong> · {{ change.beforeText }}</p>
                            <p><strong>Будет</strong> · {{ change.afterText }}</p>
                            <p v-if="change.consumers.length">Затронуты устройства · {{ change.consumers.join(', ') }}</p>
                        </article>
                        <p v-if="!activeChanges.length">Состав устройств и настройки совпадают. Изменится версия конфигурации.</p>
                    </template>
                    <p v-else-if="!review.active" class="notice">Рабочая конфигурация ещё не запущена.</p>
                    <p v-if="review.mode !== 'unchanged' && review.activeDiff.state_reconciliation" class="muted">
                        При изменении подключения дождитесь новых данных от устройства.
                    </p>
                    <details v-if="advanced"><summary>Данные проверки</summary><pre>{{ JSON.stringify(review, null, 2) }}</pre></details>
                </template>
                <p v-if="outcome" class="notice" role="status">{{ outcome }}</p>
            </div>
            <footer class="wizard-footer">
                <TaskErrors :issues="issues" :can-locate="canLocate" @locate="locate" />
                <div class="inline-actions">
                    <button type="button" :disabled="busy" @click="manual.showReview.value = false">Назад к плану</button>
                    <button v-if="review || issues.length" type="button" :disabled="busy" @click="manual.prepare()">Проверить заново</button>
                    <button v-if="review && review.mode !== 'unchanged'" type="button" class="primary" :disabled="!canConfirm" @click="manual.confirm()">
                        Подтвердить применение
                    </button>
                </div>
            </footer>
        </template>
    </dialog>
</template>

<style scoped>
.task-dialog { color: var(--ink); background: var(--paper); }
.task-header, .wizard-footer { background: var(--white); align-items: center; border-color: var(--line); }
.task-header .eyebrow { margin: 0 0 3px; color: var(--sub); }
.task-content h3 { margin-top: 20px; font-size: 17px; }
.review-change h4 { margin: 0 0 8px; }
.review-change p { color: var(--sub); margin: 5px 0; }
.review-change strong { color: var(--ink); }
.wizard-footer .inline-actions { justify-content: flex-end; }
.proposal-note { margin: 14px 20px 0; }
@media (max-width: 700px) {
    .task-header { padding-block: 12px; }
    .task-header h2 { font-size: 19px; }
    .task-content { padding-block: 12px; }
    .wizard-footer { padding-block: 8px max(8px, env(safe-area-inset-bottom)); }
    .wizard-footer .inline-actions { gap: 6px; }
    .wizard-footer button { flex: 1 1 auto; padding: 8px 10px; font-size: 14px; }
}
</style>
