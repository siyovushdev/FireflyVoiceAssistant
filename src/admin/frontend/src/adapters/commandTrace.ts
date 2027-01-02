import type { ConfigurationDto, WireObject } from '../types/wire.js';

function object(value: unknown): WireObject {
    return value && typeof value === 'object' && !Array.isArray(value) ? value as WireObject : {};
}
function text(value: unknown): string { return typeof value === 'string' ? value : ''; }
function modelName(llm: WireObject, route: unknown): string {
    if (route === 'cloud') return 'Облако';
    if (route === '9h_light' || llm.task === '9h_light' || llm.task === '9h_light_status') return '9H Light';
    if (route === 'rkllm') return 'Qwen';
    return llm.cloud === true ? 'Облако' : llm.cloud === false ? 'Qwen' : 'ИИ';
}

// Keep the voice dialogue (including questions and wake-only events) separate
// from the most recent parsed command, which can also come from the panel.
export function diagnosticRecords(status: unknown) {
    const { last_command, last_voice } = object(status);
    return { command: last_command, voice: last_voice ? { last_voice } : null };
}

export function isSimulation(value: unknown) { return object(value).source === 'playground'; }

export function commandSource(value: unknown) {
    switch (object(value).source) {
        case 'voice': return 'Голосовая команда';
        case 'admin-device': return 'Панель · управление устройством';
        case 'admin-production': return 'Проверка команд · реальное оборудование';
        case 'playground': return 'Симуляция · без управления оборудованием';
        case 'preview': return 'Разбор фразы · без исполнения';
        default: return '';
    }
}

export function commandTrace(value: unknown, configuration?: ConfigurationDto | null) {
    const record = object(value), voice = object(record.last_voice);
    if (voice.wake_only === true || voice.reply_kind === 'wake_only') return {
        input: text(voice.transcript), route: 'Обращение без команды',
        target: '', action: '', steps: [], reason: '', executed: false,
    };
    if (voice.reply_kind === 'question') {
        const llm = object(voice.llm);
        return {
            input: text(voice.transcript), route: llm.invoked === true
                ? `Вопрос о работе · ${modelName(llm, voice.route)} · определение темы` : 'Вопрос о работе · известные данные',
            target: '', action: '', steps: [], reason: text(voice.reply_text), executed: false,
        };
    }
    // A null command belongs to this voice event. last_command may be older.
    const command = object('command' in voice ? voice.command : record.last_command ?? value);
    const input = text(voice.transcript) || text(command.input);
    if (!input) return null;
    const llm = object(command.llm);
    const model = modelName(llm, command.route);
    const task = llm.task === 'power_plan' || command.language_route === 'LLM_POWER_PLAN' ? 'план действий'
        : llm.task === '9h_light_status' ? 'запрос состояния'
        : llm.task === 'power_intent' ? 'определение намерения' : 'разбор команды';
    const route = llm.invoked === true
        ? `${model} · ${task}`
        : command.route === 'deterministic' ? 'Правила · знакомая команда'
            : llm.invoked === false ? 'Отклонено до вызова ИИ' : 'Нет данных о вызове ИИ';
    const stages: Record<string, string> = { grounding: 'Не удалось однозначно выбрать устройство или действие',
        safety: 'Команда отклонена проверкой безопасности', domain: 'Действие выходит за разрешённые возможности',
        decoder: 'Ответ модели не прошёл проверку формата', model_unsupported: 'Модель не нашла однозначной команды',
        runtime: 'Ошибка обработки команды', executor: 'Ошибка отправки команды устройству',
        command_guard: 'Команда не прошла проверку перед исполнением' };
    const stage = text(command.rejection_stage);
    const names = (item: WireObject) => ({
        target: configuration?.devices.find(d => d.id === item.targetId)?.name || text(item.targetId),
        action: configuration?.actions.find(a => a.id === item.actionId)?.name || text(item.actionId),
    });
    const executions = Array.isArray(command.executions) ? command.executions.map(object) : [];
    const attempted = executions.length > 0 || !!command.execution || stage === 'executor';
    const steps = Array.isArray(command.actions) && command.actions.length > 1
        ? command.actions.map((item, index) => {
            const success = executions[index]?.success;
            const status = !attempted ? '' : success === true ? 'Принято исполнителем'
                : success === false ? 'Ошибка отправки' : 'Нет результата';
            return { ...names(object(item)), status };
        }) : [];
    return { input, route, ...names(object(command.result)), steps,
        reason: text(command.clarification) || stages[stage] || text(command.reason) || text(command.error),
        executed: steps.length > 0
            ? executions.length === steps.length && executions.every(e => e.success === true)
            : object(command.execution).success === true };
}
