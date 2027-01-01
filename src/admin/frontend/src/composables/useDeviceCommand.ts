import { computed, ref, shallowRef } from 'vue';
import { AdminError, adminRequest, issuesOf, type AdminReply } from '../api/admin.js';
import { confirmedPower, type CommandIntent } from '../adapters/commands.js';
import { sameGeneration } from '../adapters/catalog.js';
import { foreground } from '../stores/foreground.js';
import { manual } from '../stores/manual.js';
import { refreshIntervalMs, system } from '../stores/system.js';

// Keep a pending command locked even if the user opens the same device from
// another view. Neither the command response nor this lock represents power.
const pending = ref(new Set<string>());
export function useDeviceCommand(id: string) {
    const config = computed(() => system.active.value?.configuration);
    const busy = computed(() => pending.value.has(id));
    const device = computed(() => system.devices.value.find(d => d.id === id));
    const mode = computed(() => device.value?.observationMode ?? 'none');
    const unavailable = computed(() => system.needsSnapshot.value || manual.busy.value || !!manual.setup.value?.active ||
        !system.active.value || !!system.errors.value['/api/config/active']);
    const blocked = computed(() => busy.value || unavailable.value);
    const canCommand = computed(() => !unavailable.value && !!device.value && device.value.availability !== 'offline' &&
        !system.errors.value['/api/devices/state'] && !system.stateMismatch.value);
    const canQuick = computed(() => canCommand.value && !system.pending.value && !manual.dirty.value &&
        system.status.value?.runtime_ready && !Object.keys(system.errors.value).length);
    const error = ref(''), message = ref('');
    const details = shallowRef<AdminReply | null>(null);

    // A boolean is the reading used to choose the opposite action, null
    // means an explicit quick action, undefined means the detailed controls.
    async function send(command: CommandIntent, expectedPower?: boolean | null) {
        const active = system.active.value;
        if (blocked.value || !active || command.expected_action.target_id !== id) return;
        const version = system.visibilityVersion.value;
        const requestedAt = performance.now();
        function checkIntent() {
            system.ageSnapshot();
            const current = device.value;
            // Do not defer a command beyond one regular refresh period.
            const valid = !document.hidden && version === system.visibilityVersion.value &&
                performance.now() - requestedAt < refreshIntervalMs && sameGeneration(active, system.active.value) && canCommand.value;
            const validQuick = expectedPower === undefined || (canQuick.value && current &&
                (expectedPower === null ? current.properties.some(p => p.id === 'power' && p.unobserved)
                    : confirmedPower(current) === expectedPower));
            if (!valid || !validQuick) throw new AdminError([{ code: 'stale_power', path: '', message: 'Состояние изменилось или устарело.' }]);
        }
        pending.value.add(id);
        error.value = ''; message.value = ''; details.value = null;
        const progress = foreground.begin('command');
        try {
            const reply = await adminRequest<AdminReply & { execution?: { success: boolean; error: string } }>(
                '/api/devices/command', { ...command, expected_hash: active.hash,
                    expected_power: typeof expectedPower === 'boolean' ? expectedPower : undefined }, 'POST', checkIntent);
            details.value = reply;
            if (reply.execution?.success) message.value = 'Команда принята.';
            else error.value = ['binding_missing', 'binding_ambiguous', 'connection_disabled', 'unsupported_executor'].includes(reply.execution?.error ?? '')
                ? 'Команда не отправлена. Проверьте подключение.'
                : 'Результат неизвестен. Проверьте состояние устройства.';
        } catch (e) {
            const issues = issuesOf(e);
            details.value = { ok: false, errors: issues };
            const rejected = ['command_rejected', 'expected_action_mismatch', 'deterministic_required', 'explicit_manual_intent_required'];
            error.value = issues.some(issue => issue.code === 'stale_power')
                ? 'Команда не отправлена. Проверьте текущее состояние.'
                : issues.some(issue => rejected.includes(issue.code))
                ? 'Команда отклонена. Проверьте фразы устройства.'
                : 'Нет подтверждения. Проверьте состояние перед повтором.';
        } finally {
            progress.stage('refresh');
            try { await system.refresh(true); }
            finally { pending.value.delete(id); progress.finish(); }
        }
        if (message.value && mode.value === 'automatic') {
            // A broker acknowledgment may precede the independent state
            // message. Re-read the snapshot once, never resend or poll MQTT.
            setTimeout(() => {
                if (!document.hidden && !manual.setup.value?.active && system.active.value?.generation_id === active.generation_id &&
                    system.devices.value.find(d => d.id === id)?.properties.some(p => p.tone === 'predicted'))
                    void system.refresh(false, false);
            }, 1000);
        }
    }

    async function poll() {
        const active = system.active.value;
        if (blocked.value || !active || mode.value !== 'manual') return;
        pending.value.add(id);
        error.value = ''; message.value = ''; details.value = null;
        const progress = foreground.begin('poll');
        try {
            details.value = await adminRequest('/api/devices/poll', { target_id: id, expected_hash: active.hash });
            message.value = 'Устройство ответило на запрос состояния.';
        } catch (e) {
            details.value = { ok: false, errors: issuesOf(e) };
            error.value = 'Чтение не подтвердило состояние. Последнее показание и его время сохранены.';
        } finally {
            progress.stage('refresh');
            try { await system.refresh(true, false); }
            finally { pending.value.delete(id); progress.finish(); }
        }
    }
    return { config, mode, busy, blocked, canCommand, canQuick, error, message, details, send, poll };
}
