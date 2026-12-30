import { computed, reactive, ref, shallowRef, watch } from 'vue';
import { AdminError, adminRequest } from '../api/admin.js';

export const providers = { openai: 'OpenAI', openrouter: 'OpenRouter' } as const;
export type Provider = keyof typeof providers;
export interface Profile { id: string; provider: Provider; model: string }
interface Settings {
    version: number;
    enabled: boolean;
    commands: string;
    setup: string;
    local_label: string;
    profiles: Profile[];
}
type Change =
    | { action: 'save'; commands: string; setup: string; consent: boolean }
    | { action: 'add'; provider: Provider; model: string; api_key: string }
    | { action: 'remove' | 'test'; id: string };

const messages: Record<string, string> = {
    ai_models_invalid: 'Проверьте модель, ключ и выбранного провайдера.',
    ai_models_conflict: 'Настройки изменились в другом окне. Обновите список и повторите выбор.',
    ai_models_busy: 'Ассистент занят. Дождитесь окончания обработки.',
    ai_models_unavailable: 'Выбор облачных моделей недоступен в этой сборке.',
    ai_models_provider: 'Модель не прошла проверку. Проверьте сеть, ID модели, ключ, баланс и поддержку Chat Completions.',
    ai_models_storage: 'Не удалось прочитать или сохранить настройки ИИ на Firefly.',
    setup_in_progress: 'Завершите AI Настройку, прежде чем менять модели.',
};

// Keep just the public fields. Never render an echoed request or a provider error.
function readSettings(data: Settings): Settings {
    if (!Number.isSafeInteger(data.version) || data.version < 0 || typeof data.enabled !== 'boolean'
        || typeof data.local_label !== 'string' || !data.local_label || !Array.isArray(data.profiles)) throw Error();
    const ids = new Set(['local']);
    const profiles = data.profiles.map(({ id, provider, model }) => {
        if (typeof id !== 'string' || !id || ids.has(id) || typeof provider !== 'string' || !Object.hasOwn(providers, provider)
            || typeof model !== 'string' || !model) throw Error();
        ids.add(id);
        return { id, provider, model };
    });
    if (!ids.has(data.commands) || !ids.has(data.setup)) throw Error();
    return { enabled: data.enabled, local_label: data.local_label, version: data.version,
        commands: data.commands, setup: data.setup, profiles };
}

export function createAiModels() {
    const saved = shallowRef<Settings>();
    const choice = reactive({ commands: 'local', setup: 'local' });
    const consent = ref(false);
    const dirty = computed(() => !!saved.value &&
        (choice.commands !== saved.value.commands || choice.setup !== saved.value.setup));
    const cloud = computed(() => choice.commands !== 'local' || choice.setup !== 'local');
    const pending = ref<Change['action'] | 'load'>();
    const error = ref(''), success = ref('');
    const stale = ref(false);
    watch(choice, () => { consent.value = false; success.value = ''; }, { flush: 'sync' });

    function select(commands: string, setup: string) {
        choice.commands = commands;
        choice.setup = setup;
    }
    async function request(change?: Change) {
        const previous = saved.value;
        if (pending.value || (change && (!previous?.enabled || stale.value))) return false;
        error.value = success.value = '';
        pending.value = change?.action ?? 'load';
        try {
            const settings = readSettings(await adminRequest<Settings>('/api/ai/models',
                change ? { ...change, version: previous!.version } : undefined));
            if (change?.action === 'save' &&
                (settings.commands !== change.commands || settings.setup !== change.setup)) throw Error();
            saved.value = settings;
            stale.value = false;
            if (!change || change.action === 'save' || !dirty.value) select(settings.commands, settings.setup);
            consent.value = false;
            if (change) success.value = {
                save: 'Выбор моделей сохранён.',
                add: 'Модель проверена и добавлена. Выберите её для нужной задачи.',
                test: 'Модель ответила на проверочный запрос.',
                remove: 'Модель и её ключ удалены с Firefly.',
            }[change.action];
            return true;
        } catch (e) {
            const code = e instanceof AdminError ? e.issues[0]?.code : undefined;
            stale.value = !change || !(e instanceof AdminError) || e.uncertain || code === 'ai_models_conflict' || code === 'ai_models_storage';
            error.value = (code && Object.hasOwn(messages, code) && messages[code])
                || (stale.value ? 'Нет подтверждения от Firefly. Обновите настройки перед продолжением.'
                    : 'Не удалось выполнить операцию. Проверьте настройки ИИ.');
            return false;
        } finally { pending.value = undefined; }
    }
    const save = () => dirty.value && (!cloud.value || consent.value)
        ? request({ action: 'save', ...choice, consent: cloud.value }) : false;
    return { saved, choice, consent, dirty, cloud, pending, stale, success, error,
        load: () => request(), save, select,
        add: (provider: Provider, model: string, key: string) => request({ action: 'add', provider, model, api_key: key }),
        test: (id: string) => request({ action: 'test', id }),
        remove: (id: string) => request({ action: 'remove', id }),
    };
}
