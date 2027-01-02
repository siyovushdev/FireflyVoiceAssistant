import test from 'node:test';
import assert from 'node:assert/strict';
import { createAiModels, providerGroups, providers } from '../.test-build/stores/aiModels.js';
import { setupAuth } from '../.test-build/api/setup.js';

const one = { id: 'a', provider: 'openai', model: 'example-model' };
const two = { id: 'b', provider: 'openrouter', model: 'org/second' };
const initial = { ok: true, enabled: true, version: 3, commands: 'local', setup: 'local',
    local_label: 'Local', profiles: [one, two] };

function fixture(t, respond) {
    const calls = [];
    const token = setupAuth.token;
    setupAuth.token = 'session-not-for-model-selection';
    t.after(() => { setupAuth.token = token; });
    t.mock.method(globalThis, 'fetch', async (path, opts) => {
        assert.equal(path, '/api/ai/models');
        assert.equal(opts.headers['X-Firefly-Admin'], '1');
        assert.equal(opts.credentials, 'same-origin');
        assert.equal(opts.redirect, 'error');
        const body = opts.body && JSON.parse(opts.body);
        assert.equal(opts.method, body ? 'POST' : 'GET');
        calls.push(body);
        const result = await respond(body);
        return new Response(JSON.stringify(result), { status: result.ok ? 200 : 409 });
    });
    return { calls, ui: createAiModels() };
}

test('the provider picker groups every supported ID once and distinguishes regional keys', () => {
    assert.deepEqual(Object.fromEntries(providerGroups.map(g => [g.label, g.ids])), {
        Международные: ['openai', 'openrouter', 'anthropic', 'gemini', 'xai', 'mistral', 'groq', 'together', 'cohere', 'cerebras', 'fireworks'],
        Китай: ['deepseek', 'qwen', 'qwen-cn', 'kimi', 'zai', 'minimax', 'siliconflow', 'mimo', 'tencent', 'doubao', 'baidu'],
        Россия: ['yandex', 'gigachat', 'cloudru', 'timeweb', 'polza'],
    });
    assert.equal(new Set(Object.values(providers).map(p => p.name)).size, 27);
    for (const provider of Object.values(providers)) assert.match(provider.example, /^\S{1,160}$/);
    assert.match(providers.qwen.name, /Сингапур/);
    assert.match(providers['qwen-cn'].name, /Пекин/);
    assert.match(providers.yandex.example, /^gpt:\/\/<каталог>\//);
    assert.match(providers.yandex.hint, /сервисного аккаунта/);
    assert.match(providers.gigachat.hint, /без префикса Basic.*Минцифры/);
});

test('each provider keeps its exact model ID and key only in the add request', async t => {
    const { ui, calls } = fixture(t, body => {
        if (!body) return { ...initial, profiles: [] };
        return { ...initial, version: body.version + 1, profiles: [
            { id: 'a', provider: body.provider, model: body.model, api_key: body.api_key },
        ] };
    });
    await ui.load();
    for (const [provider, info] of Object.entries(providers)) {
        const model = info.example.replace('<каталог>', 'folder-id');
        const key = 'test-key-for-' + provider;
        const version = ui.saved.value.version;
        assert.equal(await ui.add(provider, model, key), true);
        assert.deepEqual(calls.at(-1), { action: 'add', version, provider, model, api_key: key });
        assert.deepEqual(ui.saved.value.profiles, [{ id: 'a', provider, model }]);
        assert.equal(ui.cloud.value, false);
    }
});

test('gateway warnings follow the current choices and consent resets even within one gateway', async t => {
    const { ui } = fixture(t, () => ({ ...initial, profiles: [
        one, two, { id: 'c', provider: 'timeweb', model: 'openai/one' },
        { id: 'd', provider: 'polza', model: 'openai/two' }, { ...two, id: 'e', model: 'org/third' },
    ] }));
    await ui.load();
    ui.select('a', 'local');
    assert.deepEqual(ui.gateways.value, []);
    ui.select('b', 'b');
    ui.consent.value = true;
    ui.choice.setup = 'e';
    assert.equal(ui.consent.value, false);
    assert.deepEqual(ui.gateways.value, ['OpenRouter']);
    ui.select('c', 'd');
    assert.deepEqual(ui.gateways.value, ['Timeweb AI Gateway', 'Polza AI']);
    ui.select('local', 'local');
    assert.deepEqual(ui.gateways.value, []);
});

test('unrecognised providers are rejected when reading saved profiles', async t => {
    const { ui } = fixture(t, () => ({ ...initial, profiles: [{ ...one, provider: 'constructor' }] }));
    assert.equal(await ui.load(), false);
    assert.equal(ui.stale.value, true);
    assert.equal(ui.saved.value, undefined);
});

test('commands and setup are independent, with fresh consent on each cloud selection', async t => {
    let current = initial;
    const { ui, calls } = fixture(t, body => {
        if (body) current = { ...current, commands: body.commands, setup: body.setup, version: current.version + 1 };
        return current;
    });
    await ui.load();
    assert.deepEqual(calls, [undefined]);
    assert.equal(ui.dirty.value, false);
    await ui.save();
    ui.choice.setup = two.id;
    await ui.save();
    assert.equal(calls.length, 1);
    ui.consent.value = true;
    await ui.save();
    assert.deepEqual(calls.at(-1), { action: 'save', version: 3, commands: 'local', setup: 'b', ai_first: false, consent: true });
    assert.equal(ui.dirty.value, false);
    assert.equal(ui.consent.value, false);
    ui.choice.commands = one.id;
    ui.consent.value = true;
    ui.choice.setup = 'local';
    assert.equal(ui.consent.value, false);
    ui.consent.value = true;
    await ui.save();
    assert.deepEqual(calls.at(-1), { action: 'save', version: 4, commands: 'a', setup: 'local', ai_first: false, consent: true });
    ui.select('a', 'b');
    ui.consent.value = true;
    await ui.save();
    const reloaded = createAiModels();
    await reloaded.load();
    assert.deepEqual({ ...reloaded.choice }, { commands: 'a', setup: 'b', ai_first: false });
    reloaded.select('local', 'local');
    await reloaded.save();
    assert.deepEqual(calls.at(-1), { action: 'save', version: 6, commands: 'local', setup: 'local', ai_first: false, consent: false });
});

test('changing only command mode requires fresh cloud consent and survives a switch to local models', async t => {
    let current = { ...initial, commands: one.id, ai_first: false };
    const { ui, calls } = fixture(t, body => {
        if (body) current = { ...current, commands: body.commands, setup: body.setup,
            ai_first: body.ai_first, version: current.version + 1 };
        return current;
    });
    await ui.load();
    ui.consent.value = true;
    ui.choice.ai_first = true;
    assert.equal(ui.dirty.value, true);
    assert.equal(ui.consent.value, false);
    assert.equal(await ui.save(), false);
    assert.equal(calls.length, 1);
    ui.consent.value = true;
    assert.equal(await ui.save(), true);
    assert.deepEqual(calls.at(-1), { action: 'save', version: 3, commands: one.id, setup: 'local', ai_first: true, consent: true });
    const reloaded = createAiModels();
    await reloaded.load();
    assert.equal(reloaded.choice.ai_first, true);
    assert.equal(reloaded.dirty.value, false);
    reloaded.select('local', 'local');
    assert.equal(await reloaded.save(), true);
    assert.deepEqual(calls.at(-1), { action: 'save', version: 4, commands: 'local', setup: 'local', ai_first: true, consent: false });
    reloaded.choice.ai_first = false;
    assert.equal(await reloaded.save(), true);
    assert.equal(reloaded.saved.value.ai_first, false);
});

test('legacy settings use rules first and invalid or unconfirmed mode changes block further saves', async t => {
    let response = initial;
    const { ui } = fixture(t, () => response);
    assert.equal(await ui.load(), true);
    assert.equal(ui.choice.ai_first, false);
    ui.choice.ai_first = true;
    assert.equal(await ui.save(), false);
    assert.equal(ui.stale.value, true);
    assert.equal(ui.saved.value.ai_first, false);
    response = { ...initial, ai_first: 'false' };
    assert.equal(await ui.load(), false);
    assert.equal(ui.stale.value, true);
});

test('one guarded profile request at a time, no key in state, no implicit save or session token', async t => {
    const secret = 'fixture-key-only';
    const added = { provider: 'openai', model: 'new-model', id: 'c' };
    const { ui, calls } = fixture(t, body => {
        if (!body) return initial;
        if (body.action === 'remove') return { ...initial, version: 5, profiles: [one, added] };
        return { ...initial, version: 4, api_key: secret, profiles: [one, two, { ...added, api_key: secret }] };
    });
    await ui.load();
    ui.choice.setup = one.id;
    await Promise.all([ui.add('openai', 'new-model', secret), ui.add('openai', 'new-model', secret), ui.load()]);
    assert.deepEqual(calls, [undefined, { action: 'add', provider: 'openai', model: 'new-model', api_key: secret, version: 3 }]);
    assert.ok(!JSON.stringify(ui.saved.value).includes(secret));
    assert.equal(ui.choice.setup, 'a');
    assert.equal(ui.dirty.value, true);
    await ui.test(two.id);
    await ui.remove(two.id);
    assert.deepEqual(calls.slice(2), [{ action: 'test', id: 'b', version: 4 }, { action: 'remove', id: 'b', version: 4 }]);
});

test('conflicts and unknown outcomes block stale changes, and errors reveal no key', async t => {
    const { ui, calls } = fixture(t, body => {
        if (!body) return initial;
        if (body.action === 'save') throw Error('unknown outcome');
        return { ok: false, errors: [{ code: 'ai_models_conflict', path: '', message: 'do-not-echo-key' }] };
    });
    await ui.load();
    assert.equal(await ui.add('openai', 'new-model', 'do-not-echo-key'), false);
    assert.doesNotMatch(ui.error.value, /do-not-echo-key/);
    assert.equal(ui.stale.value, true);
    await ui.remove(one.id);
    assert.equal(calls.length, 2);
    await ui.load();
    ui.choice.setup = two.id;
    ui.consent.value = true;
    assert.equal(await ui.save(), false);
    assert.equal(ui.stale.value, true);
    assert.equal(ui.saved.value.setup, 'local');
    await ui.save();
    assert.equal(calls.length, 4);
});

test('disabled cloud and malformed replies do not enable changes', async t => {
    const { ui, calls } = fixture(t, () => calls.length === 1
        ? { ...initial, enabled: false, profiles: [] }
        : { ...initial, commands: 'missing' });
    await ui.load();
    await ui.add('openai', 'new-model', 'fixture-key');
    assert.equal(calls.length, 1);
    assert.equal(await ui.load(), false);
    assert.equal(ui.stale.value, true);
    assert.equal(ui.saved.value.commands, 'local');
});

test('local 9H commands keep their own label without overriding Setup or cloud mode', async t => {
    const { refreshLabels, modelLabels } = await import('../.test-build/stores/modelLabels.js');
    const { modelLabel } = await import('../.test-build/stores/aiModels.js');
    const light = '9H Light · RuBERT-tiny2';
    const disabled = 'Локальная настройка ИИ отключена';
    let current = { ...initial, local_commands_label: light, local_label: disabled };
    const { ui, calls } = fixture(t, body => {
        if (body) current = { ...current, commands: body.commands, version: current.version + 1 };
        return current;
    });
    assert.equal(await ui.load(), true);
    assert.equal(ui.lightCommands.value, true);
    assert.equal(modelLabel(ui.saved.value, 'commands'), light);
    assert.equal(modelLabel(ui.saved.value, 'setup'), disabled);
    await refreshLabels();
    assert.equal(modelLabels.value.commands, light);
    assert.equal(modelLabels.value.setup, disabled);
    assert.deepEqual(calls, [undefined, undefined]);
    ui.choice.commands = one.id;
    assert.equal(ui.lightCommands.value, false);
    ui.consent.value = true;
    assert.equal(await ui.save(), true);
    await refreshLabels();
    assert.equal(modelLabels.value.commands, 'OpenAI · example-model');
    assert.equal(modelLabel(ui.saved.value, 'commands', 'local'), light);
    ui.choice.commands = 'local';
    assert.equal(ui.lightCommands.value, true);
    current = initial;
    assert.equal(await ui.load(), true);
    assert.equal(ui.lightCommands.value, false);
    assert.equal(modelLabel(ui.saved.value, 'commands'), initial.local_label);
    current = { ...initial, local_commands_label: 42 };
    assert.equal(await ui.load(), false);
});
