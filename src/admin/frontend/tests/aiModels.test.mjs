import test from 'node:test';
import assert from 'node:assert/strict';
import { createAiModels } from '../.test-build/stores/aiModels.js';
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
    assert.deepEqual(calls.at(-1), { action: 'save', version: 3, commands: 'local', setup: 'b', consent: true });
    assert.equal(ui.dirty.value, false);
    assert.equal(ui.consent.value, false);
    ui.choice.commands = one.id;
    ui.consent.value = true;
    ui.choice.setup = 'local';
    assert.equal(ui.consent.value, false);
    ui.consent.value = true;
    await ui.save();
    assert.deepEqual(calls.at(-1), { action: 'save', version: 4, commands: 'a', setup: 'local', consent: true });
    ui.select('a', 'b');
    ui.consent.value = true;
    await ui.save();
    const reloaded = createAiModels();
    await reloaded.load();
    assert.deepEqual({ ...reloaded.choice }, { commands: 'a', setup: 'b' });
    reloaded.select('local', 'local');
    await reloaded.save();
    assert.deepEqual(calls.at(-1), { action: 'save', version: 6, commands: 'local', setup: 'local', consent: false });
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
