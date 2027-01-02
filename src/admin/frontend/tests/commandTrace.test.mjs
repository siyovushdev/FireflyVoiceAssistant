import test from 'node:test';
import assert from 'node:assert/strict';
import { commandTrace } from '../.test-build/adapters/commandTrace.js';

const config = { devices: [{ id: 'light', name: 'Свет на кухне' }], actions: [{ id: 'off', name: 'Выключить' }] };
test('command diagnostics distinguish actual Qwen intent inference from fast path and pre-inference rejection', () => {
    const command = { input: 'вырубай свет на кухне', route: 'rkllm', llm: { invoked: true, task: 'power_intent' },
        result: { targetId: 'light', actionId: 'off' }, execution: { success: true } };
    const trace = commandTrace({ last_voice: { transcript: command.input, command } }, config);
    assert.match(trace.route, /Qwen.*намерения/);
    assert.equal(trace.target, 'Свет на кухне'); assert.equal(trace.action, 'Выключить'); assert.equal(trace.executed, true);
    assert.match(commandTrace({ ...command, route: 'deterministic', llm: { invoked: false } }).route, /Правила/);
    const rejected = commandTrace({ input: 'не выключай свет', route: 'grounding_rejected', llm: { invoked: false }, rejection_stage: 'grounding', result: { unsupported: true } });
    assert.match(rejected.route, /до вызова ИИ/); assert.ok(rejected.reason); assert.equal(rejected.executed, false);
});
test('old diagnostic responses never invent a Qwen invocation or physical confirmation', () => {
    const trace = commandTrace({ input: 'свет', route: 'rkllm', result: { unsupported: true } });
    assert.equal(trace.route, 'Нет данных о вызове ИИ'); assert.equal(trace.executed, false);
    assert.equal(commandTrace(null), null); assert.equal(commandTrace({}), null);
    const preview = commandTrace({ input: 'выключи свет', route: 'deterministic', llm: { invoked: false }, predicted_execution: { executed: false } });
    assert.equal(preview.executed, false);
});

test('playground and voice diagnostics identify the recorded command route', () => {
    const command = { input: 'Поставь свет на сорок процентов', route: 'cloud', llm: { invoked: true, task: 'arguments' } };
    assert.equal(commandTrace(command).route, 'Облако · разбор команды');
    assert.equal(commandTrace({ last_command: command }).route, 'Облако · разбор команды');
    const voice = { transcript: 'Врубай свет', command: { ...command, llm: { invoked: true, task: 'power_intent' } } };
    assert.equal(commandTrace({ last_voice: voice }).route, 'Облако · определение намерения');
    assert.equal(commandTrace({ ...command, route: 'rkllm' }).route, 'Qwen · разбор команды');
    assert.equal(commandTrace({ ...command, route: undefined }).route, 'ИИ · разбор команды');
    assert.equal(commandTrace({ ...command, llm: { invoked: false } }).route, 'Отклонено до вызова ИИ');
});

const groupConfig = { devices: [...config.devices, { id: 'fan', name: 'Вентилятор' }],
    actions: [...config.actions, { id: 'on', name: 'Включить' }] };
const plan = { input: 'Погаси на кухне и включи вентилятор', route: 'cloud', language_route: 'LLM_POWER_PLAN',
    llm: { invoked: true, task: 'power_plan' },
    actions: [{ targetId: 'light', actionId: 'off' }, { targetId: 'fan', actionId: 'on' }] };

test('group preview pairs each target with its own action without claiming dispatch', () => {
    const preview = commandTrace({ ...plan, execution: null, executions: [],
        predicted_execution: { success: true, executed: false } }, groupConfig);
    assert.equal(preview.route, 'Облако · план действий');
    assert.deepEqual(preview.steps, [
        { target: 'Свет на кухне', action: 'Выключить', status: '' },
        { target: 'Вентилятор', action: 'Включить', status: '' },
    ]);
    assert.equal(preview.executed, false);
    assert.equal(commandTrace({ ...plan, route: 'rkllm', llm: { invoked: true } }).route, 'Qwen · план действий');
    assert.equal(commandTrace({ ...plan, language_route: undefined }).route, 'Облако · план действий');
    assert.equal(commandTrace(plan).steps[1].target, 'fan');
    assert.equal(commandTrace(plan).steps[1].action, 'on');
});

test('group diagnostics require a successful execution for every action in order', () => {
    const [first, second] = plan.actions.map(action => ({ ...action, success: true }));
    const command = { ...plan, execution: first };
    const partial = commandTrace({ last_voice: { command: { ...command, executions: [first] } } }, groupConfig);
    assert.equal(partial.executed, false);
    assert.deepEqual(partial.steps.map(s => s.status), ['Принято исполнителем', 'Нет результата']);
    const failed = commandTrace({ last_command: { ...command, executions: [first, { ...second, success: false }],
        rejection_stage: 'executor' } }, groupConfig);
    assert.equal(failed.executed, false);
    assert.equal(failed.steps[1].status, 'Ошибка отправки');
    assert.match(failed.reason, /Ошибка отправки/);
    assert.equal(commandTrace(command).executed, false);
    const complete = commandTrace({ ...plan, executions: [first, second] }, groupConfig);
    assert.equal(complete.executed, true);
    assert.ok(complete.steps.every(s => s.status === 'Принято исполнителем'));
});

test('wake-only and empty voice events do not borrow the last successful command', () => {
    const last_command = { input: 'Выключи свет', result: { targetId: 'light', actionId: 'off' }, execution: { success: true } };
    for (const event of [{ wake_only: true }, { reply_kind: 'wake_only' }, { reply_kind: 'recognition_error' }]) {
        const trace = commandTrace({ last_voice: { transcript: 'Амина', command: null, ...event }, last_command }, config);
        assert.equal(trace.input, 'Амина');
        assert.equal(trace.executed, false);
        assert.equal(trace.action, '');
        assert.equal(trace.target, '');
        if (event.reply_kind !== 'recognition_error') assert.equal(trace.route, 'Обращение без команды');
    }
});

test('clarifications explain a refusal before the generic rejection stage', () => {
    const command = { input: 'Включи свет', rejection_stage: 'grounding', clarification: 'В какой комнате включить свет?' };
    assert.equal(commandTrace(command).reason, command.clarification);
    assert.match(commandTrace({ ...command, clarification: '' }).reason, /однозначно/);
});

test('operational question never displays the previous command as its execution', () => {
    const trace = commandTrace({ last_voice: { transcript: 'Что сейчас включено?', reply_kind: 'question', reply_text: 'Состояние неизвестно.', llm: { invoked: true }, command: null }, last_command: { input: 'Включи свет', result: { targetId: 'light', actionId: 'on' }, execution: { success: true } } });
    assert.equal(trace.executed, false); assert.equal(trace.action, ''); assert.equal(trace.target, '');
    assert.equal(trace.input, 'Что сейчас включено?'); assert.match(trace.route, /Вопрос о работе/);
    assert.equal(trace.reason, 'Состояние неизвестно.');
    assert.match(trace.route, /ИИ/);
    for (const [cloud, model] of [[true, 'Облако'], [false, 'Qwen']]) {
        const voice = { transcript: trace.input, reply_kind: 'question', llm: { invoked: true, cloud }, command: null };
        assert.ok(commandTrace({ last_voice: voice }).route.includes(model));
        assert.match(commandTrace({ last_voice: { ...voice, llm: { invoked: false, cloud } } }).route, /известные данные/);
    }
});

test('diagnostics keep newer panel commands, simulation and the previous voice dialogue apart', async () => {
    const { diagnosticRecords, commandSource } = await import('../.test-build/adapters/commandTrace.js');
    const status = {
        last_voice: { transcript: 'погаси свет', command: { input: 'погаси свет', execution: { success: true } } },
        last_command: { input: 'включи насос', source: 'admin-device', execution: { success: true } },
    };
    const { command, voice } = diagnosticRecords(status);
    assert.equal(commandTrace(command).input, 'включи насос');
    assert.match(commandSource(command), /Панель/);
    assert.equal(commandTrace(voice).input, 'погаси свет');
    assert.match(commandSource({ source: 'playground' }), /Симуляция/);
    assert.match(commandSource({ source: 'preview' }), /без исполнения/);
    assert.equal(diagnosticRecords({ last_voice: status.last_voice }).command, undefined);
});

test('9H Light traces distinguish command, status and declined requests without displaying Qwen', () => {
    const cmd = { input: 'Погаси свет', route: '9h_light', llm: { invoked: true, cloud: false } };
    assert.equal(commandTrace(cmd).route, '9H Light · разбор команды');
    const declined = { input: 'Как выйду, погаси свет', route: 'safety',
        rejection_stage: 'safety', llm: { ...cmd.llm, task: '9h_light' } };
    assert.equal(commandTrace(declined).route, '9H Light · разбор команды');
    assert.equal(commandTrace(declined).executed, false);
    const status = { ...cmd, input: 'Свет горит?', llm: { ...cmd.llm, task: '9h_light_status' } };
    assert.equal(commandTrace(status).route, '9H Light · запрос состояния');
    const voice = { transcript: status.input, reply_kind: 'question', llm: status.llm };
    assert.match(commandTrace({ last_voice: voice }).route, /9H Light/);
    assert.equal(commandTrace({ ...cmd, llm: { invoked: false } }).route, 'Отклонено до вызова ИИ');
});
