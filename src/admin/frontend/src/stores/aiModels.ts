import { computed, reactive, ref, shallowRef, watch } from 'vue';
import { AdminError, adminRequest } from '../api/admin.js';

const regions = ['Международные', 'Китай', 'Россия'] as const;
interface ProviderInfo {
    group: typeof regions[number];
    name: string;
    example: string;
    hint?: string;
    keyLabel?: string;
    gateway?: boolean;
}
const catalog = {
    openai: { group: 'Международные', name: 'OpenAI', example: 'gpt-4.1-mini' },
    openrouter: { group: 'Международные', name: 'OpenRouter', example: 'openai/gpt-5.4', gateway: true,
        hint: 'Укажите конкретную модель в формате «автор/модель».' },
    anthropic: { group: 'Международные', name: 'Anthropic Claude', example: 'claude-sonnet-4-6',
        hint: 'Используйте API-ключ рабочего пространства Anthropic.' },
    gemini: { group: 'Международные', name: 'Google Gemini', example: 'gemini-3.1-flash-lite',
        hint: 'Используйте API-ключ из Google AI Studio.' },
    xai: { group: 'Международные', name: 'xAI Grok', example: 'grok-4.7' },
    mistral: { group: 'Международные', name: 'Mistral AI', example: 'mistral-small-latest' },
    groq: { group: 'Международные', name: 'Groq', example: 'llama-3.3-70b-versatile' },
    together: { group: 'Международные', name: 'Together AI', example: 'MiniMaxAI/MiniMax-M3.1-Flash' },
    cohere: { group: 'Международные', name: 'Cohere', example: 'command-a-plus-05-2026' },
    cerebras: { group: 'Международные', name: 'Cerebras', example: 'qwen-3.8-27b' },
    fireworks: { group: 'Международные', name: 'Fireworks AI', example: 'accounts/fireworks/models/glm-5p3-flash' },

    deepseek: { group: 'Китай', name: 'DeepSeek', example: 'deepseek-flash' },
    qwen: { group: 'Китай', name: 'Qwen · Alibaba Cloud (Сингапур)', example: 'qwen3.5-flash',
        hint: 'Нужен ключ Alibaba Cloud для региона Сингапур.' },
    'qwen-cn': { group: 'Китай', name: 'Qwen · Alibaba Cloud (Пекин)', example: 'qwen3.5-flash',
        hint: 'Нужен ключ Alibaba Cloud для региона Пекин.' },
    kimi: { group: 'Китай', name: 'Moonshot Kimi', example: 'kimi-k3.2-flash' },
    zai: { group: 'Китай', name: 'Z.ai GLM', example: 'glm-4.5-flash' },
    minimax: { group: 'Китай', name: 'MiniMax', example: 'MiniMax-M3' },
    siliconflow: { group: 'Китай', name: 'SiliconFlow', example: 'Qwen/Qwen3-8B' },
    mimo: { group: 'Китай', name: 'Xiaomi MiMo', example: 'mimo-v2.6-flash' },
    tencent: { group: 'Китай', name: 'Tencent Hunyuan / TokenHub', example: 'hy4-flash' },
    doubao: { group: 'Китай', name: 'ByteDance Doubao / Volcengine', example: 'doubao-seed-2-2-turbo-261215' },
    baidu: { group: 'Китай', name: 'Baidu Qianfan', example: 'ernie-4.5-turbo-128k' },

    yandex: { group: 'Россия', name: 'Yandex AI Studio (YandexGPT)', example: 'gpt://<каталог>/yandexgpt-5.1',
        hint: 'Замените <каталог> на ID каталога. Нужен API-ключ сервисного аккаунта с доступом к этому каталогу.' },
    gigachat: { group: 'Россия', name: 'Сбер GigaChat', example: 'GigaChat', keyLabel: 'Ключ авторизации',
        hint: 'Вставьте ключ авторизации для физических лиц без префикса Basic. На Firefly нужен корневой сертификат Минцифры.' },
    cloudru: { group: 'Россия', name: 'Cloud.ru', example: 'ai-sage/GigaChat3.5-432B-A28B' },
    timeweb: { group: 'Россия', name: 'Timeweb AI Gateway', example: 'openai/gpt-5.4', gateway: true },
    polza: { group: 'Россия', name: 'Polza AI', example: 'openai/gpt-5.4', gateway: true },
} as const;
export type Provider = keyof typeof catalog;
export const providers: Record<Provider, ProviderInfo> = catalog;
export const providerGroups = regions.map(label => ({
    label, ids: (Object.keys(providers) as Provider[]).filter(id => providers[id].group === label),
}));
export interface Profile { id: string; provider: Provider; model: string }
interface Settings {
    version: number;
    enabled: boolean;
    commands: string;
    setup: string;
    ai_first: boolean;
    local_label: string;
    local_commands_label?: string;
    profiles: Profile[];
}
type Change =
    | { action: 'save'; commands: string; setup: string; ai_first: boolean; consent: boolean }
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
        || (data.ai_first !== undefined && typeof data.ai_first !== 'boolean')
        || (data.local_commands_label !== undefined
            && (typeof data.local_commands_label !== 'string' || !data.local_commands_label.trim()))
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
        local_commands_label: data.local_commands_label,
        commands: data.commands, setup: data.setup, ai_first: data.ai_first ?? false, profiles };
}

export function modelLabel(settings: Settings, role: 'commands' | 'setup', id = settings[role]) {
    const profile = settings.profiles.find(p => p.id === id);
    if (profile) return providers[profile.provider].name + ' · ' + profile.model;
    return role === 'commands' && settings.local_commands_label ? settings.local_commands_label : settings.local_label;
}

export async function fetchSettings() {
    return readSettings(await adminRequest<Settings>('/api/ai/models'));
}

export function createAiModels() {
    const saved = shallowRef<Settings>();
    const choice = reactive({ commands: 'local', setup: 'local', ai_first: false });
    const consent = ref(false);
    const sameChoice = (a: typeof choice, b: typeof choice) =>
        a.commands === b.commands && a.setup === b.setup && a.ai_first === b.ai_first;
    const dirty = computed(() => !!saved.value && !sameChoice(choice, saved.value));
    const cloud = computed(() => choice.commands !== 'local' || choice.setup !== 'local');
    const lightCommands = computed(() => choice.commands === 'local' && !!saved.value?.local_commands_label);
    const gateways = computed(() => [...new Set((saved.value?.profiles ?? [])
        .filter(p => (p.id === choice.commands || p.id === choice.setup) && providers[p.provider].gateway)
        .map(p => providers[p.provider].name))]);
    const pending = ref<Change['action'] | 'load'>();
    const error = ref(''), success = ref('');
    const stale = ref(false);
    watch(choice, () => { consent.value = false; success.value = ''; }, { flush: 'sync' });

    function select(commands: string, setup: string, aiFirst = choice.ai_first) {
        choice.commands = commands;
        choice.setup = setup;
        choice.ai_first = aiFirst;
    }
    async function request(change?: Change) {
        const previous = saved.value;
        if (pending.value || (change && (!previous?.enabled || stale.value))) return false;
        error.value = success.value = '';
        pending.value = change?.action ?? 'load';
        try {
            const settings = change ? readSettings(await adminRequest<Settings>('/api/ai/models',
                { ...change, version: previous!.version })) : await fetchSettings();
            if (change?.action === 'save' && !sameChoice(settings, change)) throw Error();
            saved.value = settings;
            stale.value = false;
            if (!change || change.action === 'save' || !dirty.value) select(settings.commands, settings.setup, settings.ai_first);
            consent.value = false;
            if (change) success.value = {
                save: 'Настройки ИИ сохранены.',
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
    return { saved, choice, consent, dirty, cloud, lightCommands, gateways, pending, stale, success, error,
        load: () => request(), save, select,
        add: (provider: Provider, model: string, key: string) => request({ action: 'add', provider, model, api_key: key }),
        test: (id: string) => request({ action: 'test', id }),
        remove: (id: string) => request({ action: 'remove', id }),
    };
}
