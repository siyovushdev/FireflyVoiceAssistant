import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { createManualStore } from '../.test-build/stores/manual.js';
import { AdminError } from '../.test-build/api/admin.js';
import { clone, readableDiff, powerOnly } from '../.test-build/adapters/editing.js';
import { commandIntent } from '../.test-build/adapters/commands.js';
const fixture = JSON.parse(readFileSync(new URL('../../../../tests/admin/v2/system.json', import.meta.url)));
function harness() {
    const state = { stored: { ok: true, configuration: clone(fixture), revision: 1, hash: 'a'.repeat(64) }, active: null, calls: [], failApply: false, lostSave: false, setupActive: false };
    state.active = clone(state.stored);
    const api = async (path, body, method) => {
        state.calls.push({ path, body, method });
        if (path === '/api/setup/status') return { ok: true, active: state.setupActive, status: 'idle' };
        if (path === '/api/config/validate') return { ok: true, valid: true, apply_ready: true };
        if (path === '/api/config/diff') {
            const previous = state[body.base]?.configuration;
            const projected = { revision: state.stored.revision + 1, hash: 'b'.repeat(64), retired_ids: state.projectedArchive ?? body.configuration.retired_ids };
            return { ok: true, projected, changes: previous && JSON.stringify(previous) === JSON.stringify(body.configuration) ? [] : [{ entity: 'example' }] };
        }
        if (path === '/api/config' && method === 'PUT') {
            assert.equal(body.expected.hash, state.stored.hash);
            if (state.concurrent) {
                state.stored = { ...state.stored, hash: 'c'.repeat(64), revision: 2 };
                state.active = clone(state.stored);
                throw state.lostSave ? new AdminError([{ code: 'network_unknown', path: '', message: 'lost' }], true)
                    : new AdminError([{ code: 'revision_conflict', path: '', message: 'conflict' }]);
            }
            state.stored = { ok: true, configuration: clone(body.configuration), revision: 2, hash: 'b'.repeat(64) };
            if (state.lostSave) throw new AdminError([{ code: 'network_unknown', path: '', message: 'lost response' }], true);
            return state.stored;
        }
        if (path === '/api/config/apply') {
            assert.equal(body.expected.hash, state.stored.hash);
            if (state.failApply) throw new AdminError([{ code: 'apply_failed', path: '', message: 'fixture failure' }]);
            state.active = clone(state.stored);
            if (state.lostApply) throw new AdminError([{ code: 'network_unknown', path: '', message: 'lost reply' }], true);
            return { ok: true };
        }
        throw Error('Unexpected endpoint ' + path);
    };
    const read = async path => {
        if (state.failedReadback && state.stored.revision === 2) throw Error('Read failed');
        return path === '/api/config' ? state.stored : { ok: true, active: state.active };
    };
    state.store = createManualStore(api, read, async () => {});
    return state;
}
const writes = state => state.calls.filter(c => c.method === 'PUT' || c.path === '/api/config/apply');

test('offline runtime retains manual edits and validation while final Apply stays blocked', async () => {
    const stored = { ok: true, configuration: clone(fixture), revision: 1, hash: 'a'.repeat(64) };
    const calls = [];
    const api = async (path, body, method) => {
        calls.push({ path, method });
        if (path === '/api/setup/status') return { ok: true, active: false, status: 'idle' };
        if (path === '/api/config/validate') return { ok: true, valid: true, apply_ready: false, runtime_preflight: 'unavailable' };
        if (path === '/api/config/diff') return { ok: true, changes: [{ entity: 'system' }] };
        throw Error('Unexpected write ' + path);
    };
    const store = createManualStore(api, async path => path === '/api/config' ? stored : { ok: true, active: null }, async () => {});
    await store.begin('system'); store.task.value.buffer.system.name = 'Offline plan';
    assert.equal(await store.stage(), true);
    await store.prepare(); assert.equal(store.canConfirm.value, false);
    assert.ok(store.issues.value.some(issue => issue.code === 'not_apply_ready'));
    await store.confirm();
    assert.equal(store.candidate.value.system.name, 'Offline plan');
    assert.equal(stored.configuration.system.name, fixture.system.name);
    assert.equal(writes({ calls }).length, 0);
});

test('incomplete TaskBuffer stays isolated; Cancel retains previously staged task and unknown fields', async () => {
    const h = harness(); h.stored.configuration.extension = { rare: 'retained' };
    await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Цех';
    assert.equal(h.store.candidate.value.system.name, fixture.system.name);
    assert.equal(await h.store.stage(), true);
    const previous = clone(h.store.candidate.value);
    await h.store.begin('zone'); h.store.task.value.buffer.rooms.at(-1).name = '';
    h.store.cancel(); assert.deepEqual(h.store.candidate.value, previous);
    assert.equal(h.store.candidate.value.extension.rare, 'retained'); assert.equal(writes(h).length, 0);
});

test('whole review then explicit CAS Save/Apply uses saved identity; edit invalidates review', async () => {
    const h = harness(); await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Склад'; await h.store.stage();
    await h.store.prepare(); assert.equal(writes(h).length, 0); assert.equal(h.store.canConfirm.value, true);
    await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Лаборатория';
    assert.equal(h.store.canConfirm.value, false); await h.store.confirm(); assert.equal(writes(h).length, 0);
    await h.store.stage(); await h.store.prepare(); await h.store.confirm();
    assert.equal(writes(h).length, 2); assert.equal(h.active.hash, h.stored.hash); assert.match(h.store.outcome.value, /применены/);
});

test('stale stored or active after review causes zero mutations', async () => {
    for (const key of ['stored', 'active']) {
        const h = harness();
        await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Новая версия'; await h.store.stage();
        await h.store.prepare(); assert.equal(h.store.canConfirm.value, true);
        h[key] = { ...h[key], hash: 'c'.repeat(64) };
        await h.store.confirm(); assert.equal(writes(h).length, 0); assert.ok(h.store.issues.value.length);
        assert.match(h.store.outcome.value, /не сохранены/);
        assert.equal(h.store.candidate.value.system.name, 'Новая версия');
    }
});

test('saved-not-active and lost Save response reconcile with reads; never blind retry', async () => {
    for (const flag of ['failApply', 'lostSave']) {
        const h = harness(); h[flag] = true; await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Изменение'; await h.store.stage(); await h.store.prepare(); await h.store.confirm();
        assert.match(h.store.outcome.value, /Версия сохранена, но не активирована/);
        assert.equal(h.active.revision, 1); assert.equal(h.stored.revision, 2);
        assert.equal(writes(h).filter(x => x.method === 'PUT').length, 1);
        assert.equal(writes(h).filter(x => x.path === '/api/config/apply').length, flag === 'lostSave' ? 0 : 1);
        assert.deepEqual(h.store.issues.value.map(issue => issue.code), flag === 'lostSave' ? [] : ['apply_failed']);
        assert.equal(h.store.canConfirm.value, false);
    }
});

test('only a verified write resolves a lost reply, without retrying Save or Apply', async () => {
    for (const failedReadback of [false, true]) {
        const h = harness(); h.lostApply = true; h.failedReadback = failedReadback;
        await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Цех';
        await h.store.stage(); await h.store.prepare(); await h.store.confirm();
        assert.deepEqual(writes(h).map(c => c.path), ['/api/config', '/api/config/apply']);
        assert.equal(h.stored.hash, h.active.hash);
        assert.match(h.store.outcome.value, failedReadback ? /Проверить состояние не удалось/ : /Активная версия подтверждена/);
        assert.deepEqual(h.store.issues.value.map(issue => issue.code), failedReadback ? ['network_unknown'] : []);
    }
});

test('lost deletion Save matches only the hash calculated before PUT, including automatic retirements', async () => {
    const h = harness(); h.lostSave = true;
    const candidate = clone(h.stored.configuration);
    const removed = candidate.devices.pop().id;
    h.stored.configuration.retired_ids = ['device_old'];
    h.projectedArchive = [removed, 'device_old'].sort();
    await h.store.replaceCandidate(candidate);
    await h.store.prepare();
    assert.deepEqual(h.store.review.value.candidate.retired_ids, h.projectedArchive);
    assert.deepEqual(h.store.changes.value.find(c => c.title.includes('retired_ids')).after, h.projectedArchive);
    await h.store.confirm();
    assert.match(h.store.outcome.value, /Версия сохранена, но не активирована/);
    assert.deepEqual(h.store.issues.value, []);
    assert.equal(h.store.base.value.hash, h.stored.hash);
    assert.equal(h.calls.filter(c => c.path === '/api/config/diff').length, 2, 'no diff against a new base after PUT');
    assert.equal(writes(h).length, 1);
    await h.store.prepare();
    assert.equal(h.store.review.value.mode, 'activate');
    assert.equal(writes(h).length, 1);
    await h.store.confirm();
    assert.deepEqual(writes(h).map(c => c.path), ['/api/config', '/api/config/apply']);
    assert.equal(h.active.hash, h.stored.hash);
    assert.deepEqual(h.store.issues.value, []);
});

test('delayed setup Apply cannot confirm a later save or activation, even with both reads matching each other', async () => {
    for (const activated of [false, true]) {
        const h = harness(), plan = clone(h.stored.configuration);
        plan.system.name = 'План Альфа';
        await h.store.replaceCandidate(plan);
        const original = h.store.base.value;
        h.setupActive = true;
        h.store.connectSetup({ owns: () => true, ready: () => true, apply: async () => {
            const own = { ...original, revision: 2, hash: 'b'.repeat(64), configuration: plan };
            h.stored = { ...own, revision: 3, hash: 'c'.repeat(64), configuration: clone(plan) };
            h.stored.configuration.system.name = 'План Бета';
            h.active = activated ? h.stored : own;
            return own;
        } });
        await h.store.prepare();
        assert.equal(h.store.canConfirm.value, true);
        await h.store.confirm();
        assert.equal(h.store.issues.value[0].code, 'apply_conflict');
        assert.doesNotMatch(h.store.outcome.value, /Активная версия проверена/);
        assert.equal(h.store.base.value, original);
        assert.equal(h.store.candidate.value.system.name, 'План Альфа');
        assert.equal(writes(h).length, 0);
    }
});

test('setup ownership blocks manual mutation without discarding local task', async () => {
    const h = harness(); await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Новый план'; h.setupActive = true;
    assert.equal(await h.store.stage(), false); assert.equal(h.store.task.value.buffer.system.name, 'Новый план'); assert.equal(writes(h).length, 0);
});

test('shared consumers, typed values and rare mapping fields survive review projection', () => {
    const config = clone(fixture); config.connections = [{ id: 'connection_shared', name: 'Контроллер', enabled: true, type: 'http', http: { base_url: 'http://127.0.0.1' } }];
    config.bindings = config.devices.slice(0, 2).map(d => ({ target_id: d.id, action_id: 'action_on', connection_id: 'connection_shared', http: { method: 'POST', path: '/x', body: { on: true }, expected_status: 202, headers: { 'X-Mode': 'manual' } } }));
    const next = clone(config); next.connections[0].http.base_url = 'http://127.0.0.2';
    const change = readableDiff(config, next).find(c => c.title.startsWith('Подключение'));
    assert.deepEqual(change.consumers, ['Вентилятор', 'Сигнальная лампа']);
    assert.equal(next.bindings[0].http.expected_status, 202); assert.equal(next.bindings[0].http.body.on, true);
});

test('power-only template has exactly two actions; command intent pins target; door never synthesized', () => {
    const config = clone(fixture); const device = { id: 'device_new', name: 'Насос', kind: 'generic', enabled: true, room_id: null, spoken_aliases: ['насос'], action_ids: [], state: [] };
    config.devices.push(device); powerOnly(config, device); assert.equal(device.action_ids.length, 2);
    const action = config.actions.find(a => a.id === device.action_ids[0]);
    const intent = commandIntent(config, device, action, {}); assert.equal(intent.text, 'включи насос'); assert.equal(intent.expected_action.target_id, device.id);
    assert.equal(commandIntent(config, { ...device, kind: 'entrance_door' }, action, {}), null);
    assert.equal(commandIntent(config, { ...device, spoken_aliases: [] }, action, {}), null);
});

test('unaccepted import invalidates review and blocks publication without replacing accepted candidate', async () => {
    const h = harness();
    await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Новая версия'; await h.store.stage();
    await h.store.prepare(); const candidate = h.store.candidate.value;
    assert.equal(h.store.canConfirm.value, true);
    h.store.importBuffer.value = '{"unfinished":'; assert.equal(h.store.canConfirm.value, false);
    await h.store.prepare(); assert.equal(h.store.issues.value[0].code, 'import_pending'); assert.equal(h.store.candidate.value, candidate);
    await h.store.confirm(); assert.equal(writes(h).length, 0);
    h.store.importBuffer.value = ''; await h.store.prepare(); assert.equal(h.store.canConfirm.value, true);
    h.store.voiceBusy.value = true; assert.equal(h.store.canConfirm.value, false);
});

test('same hash but changed active generation requires another review', async () => {
    const h = harness(); h.active.generation_id = 1;
    await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Изменение'; await h.store.stage();
    await h.store.prepare(); assert.equal(h.store.canConfirm.value, true);
    h.active = { ...h.active, generation_id: 2 };
    await h.store.confirm(); assert.equal(writes(h).length, 0); assert.ok(h.store.issues.value.length);
});

test('zone examples never populate TaskBuffer; missing speech blocks validation without losing edits', async () => {
    for (const name of ['Цех', 'Склад', 'Лабораторный стенд']) {
        const h = harness(); await h.store.begin('zone');
        const zone = h.store.task.value.buffer.rooms.at(-1); zone.name = name;
        assert.deepEqual(zone.speech, { mentions: [], locations: [] });
        const before = clone(h.store.candidate.value);
        const count = () => h.calls.filter(c => c.path === '/api/config/validate').length;
        assert.equal(await h.store.stage(), false);
        assert.equal(count(), 0); assert.equal(h.store.task.value.buffer.rooms.at(-1).name, name);
        assert.deepEqual(h.store.issues.value.map(e => e.path.split('/').at(-1)), ['mentions', 'locations']);
        assert.deepEqual(h.store.candidate.value, before);
        zone.speech.mentions = [name.toLowerCase()];
        assert.equal(await h.store.stage(), false); assert.equal(count(), 0);
        assert.match(h.store.issues.value[0].message, /местоположение/);
        zone.speech.locations = ['на участке'];
        assert.equal(await h.store.stage(), true); assert.equal(count(), 1);
        assert.deepEqual(h.store.candidate.value.rooms.at(-1).speech, { mentions: [name.toLowerCase()], locations: ['на участке'] });
    }
});

test('zone group keeps existing backend rule; whitespace is not an explicit speech value', async () => {
    const h = harness(); await h.store.begin('zone');
    const zone = h.store.task.value.buffer.rooms.at(-1); zone.name = 'Участки';
    zone.speech = { mentions: ['   '], locations: ['\t'] };
    assert.equal(await h.store.stage(), false);
    zone.metadata.container = true;
    assert.equal(await h.store.stage(), false); assert.equal(h.store.issues.value[0].code, 'group_speech');
    zone.speech = { mentions: [], locations: [] };
    assert.equal(await h.store.stage(), true);
    assert.equal(h.calls.filter(c => c.path === '/api/config/validate').length, 1);
});

test('backend zone errors have human presentation without changing technical details or other errors', async () => {
    const { issueMessage } = await import('../.test-build/adapters/manualValidation.js');
    const issue = { code: 'invalid_alias', path: '/rooms/3', message: 'Command location requires explicit mentions and phrases; use a container for grouping only.' };
    const original = clone(issue);
    assert.match(issueMessage(issue), /Укажите, как обращаться/);
    assert.deepEqual(issue, original);
    const unrelated = { ...issue, message: 'Duplicate alias' };
    assert.equal(issueMessage(unrelated), 'Duplicate alias');
});

test('line editing preserves spaces/newlines until explicit blur normalization', async () => {
    const { rawLines, lines } = await import('../.test-build/adapters/editing.js');
    let editing = rawLines('в '); assert.equal(editing.join('\n'), 'в ');
    editing = rawLines(editing.join('\n') + 'цехе\n\nна складе ');
    assert.equal(editing.join('\n'), 'в цехе\n\nна складе ');
    assert.deepEqual(lines(editing.join('\n')), ['в цехе', 'на складе']);
    assert.deepEqual(lines('eco mode \n normal\n normal '), ['eco mode', 'normal']);
});

test('wizard projection includes new and Observe-only consumers and removes detached consumers without writes', async () => {
    const { projectConnectivity, consumers } = await import('../.test-build/adapters/editing.js');
    const config = clone(fixture), before = clone(config), device = config.devices[0];
    const connection = { id: 'connection_new', name: 'Контроллер', enabled: true, type: 'http', http: { base_url: 'http://127.0.0.1:8765' } };
    const mapping = { target_id: device.id, action_id: 'action_on', connection_id: connection.id, executor: 'http', http: { method: 'POST', path: '/relay/1', body: { on: true } } };
    let projected = projectConnectivity(config, connection, device.id, [mapping]);
    assert.deepEqual(consumers(projected, connection.id), [device.name]); assert.deepEqual(config, before);
    projected = projectConnectivity(projected, connection, device.id, []);
    assert.deepEqual(consumers(projected, connection.id), []);
    projected = projectConnectivity(projected, connection, device.id, [], { target_id: device.id, connection_id: connection.id, fields: { on: 'power' }, http: { method: 'GET', path: '/relay/1' } });
    assert.deepEqual(consumers(projected, connection.id), [device.name]);
});

test('Simple review shows HTTP contract without internals; exact data and technical-only changes remain reviewable', () => {
    const before = clone(fixture), after = clone(fixture);
    after.connections = [{ id: 'connection_new', name: 'Контроллер', enabled: true, type: 'http', timeout_ms: 2000, http: { base_url: 'http://127.0.0.1:8765' } }];
    after.bindings = [{ target_id: 'device_fan', action_id: 'action_on', connection_id: 'connection_new', executor: 'http', http: { method: 'POST', path: '/relay/1', body: { on: true }, timeout_ms: 0, content_type: 'application/json', expected_status: 200 } }];
    after.observations = [{ target_id: 'device_fan', connection_id: 'connection_new', executor: 'http', http: { method: 'GET', path: '/relay/1', timeout_ms: 0 }, fields: { on: 'power' } }];
    const changes = readableDiff(before, after), simple = changes.map(c => c.afterText).join('\n');
    assert.match(simple, /POST http:\/\/127.0.0.1:8765\/relay\/1/); assert.match(simple, /on = Да/); assert.match(simple, /on →/);
    assert.doesNotMatch(simple, /executor|timeout|Timeout|Content-Type|application\/json|connection_new|device_fan/);
    assert.equal(changes.find(c => c.title.startsWith('Настройка действия')).after.http.timeout_ms, 0);
    const technical = clone(after); technical.connections[0].timeout_ms = 3000;
    const diff = readableDiff(after, technical);
    assert.equal(diff.length, 1); assert.match(diff[0].afterText, /Изменены технические параметры/);
});


test('M20 MQTT broker-only TaskBuffer Cancel/review requires one explicit CAS Save and one Apply', async () => {
    const { newMqttConnection, projectMqttWizard } =
        await import('../.test-build/adapters/editing.js');
    const h = harness(), baseline = clone(h.stored.configuration);
    await h.store.begin('connection');
    let connection = newMqttConnection(h.store.task.value.buffer);
    connection.name = 'Local MQTT test';
    Object.assign(h.store.task.value.buffer, projectMqttWizard({
        config: h.store.task.value.buffer, connection, local: true, host: 'ignored',
        port: 1883, tls: false, credentialsId: '', targetId: '', mappings: [],
        replaceOtherObservation: false
    }));
    assert.equal(writes(h).length, 0);
    h.store.cancel();
    assert.deepEqual(h.store.candidate.value, baseline);
    assert.deepEqual(h.stored.configuration, baseline, 'Cancel cannot alter persisted configuration');

    await h.store.begin('connection');
    connection = newMqttConnection(h.store.task.value.buffer);
    connection.name = 'Local MQTT staged';
    Object.assign(h.store.task.value.buffer, projectMqttWizard({
        config: h.store.task.value.buffer, connection, local: true, host: '',
        port: 1883, tls: false, credentialsId: '', targetId: '', mappings: [],
        replaceOtherObservation: false
    }));
    assert.equal(await h.store.stage(), true);
    assert.equal(writes(h).length, 0, 'stage only validates candidate');
    await h.store.prepare();
    assert.equal(writes(h).length, 0, 'Review must perform zero persistence or hardware mutations');
    assert.equal(h.store.canConfirm.value, true);
    await h.store.confirm();
    assert.deepEqual(writes(h).map(x => (x.method ?? 'POST') + ' ' + x.path),
        ['PUT /api/config', 'POST /api/config/apply']);
    assert.equal(h.stored.configuration.connections.at(-1).name, 'Local MQTT staged');
    assert.equal(h.active.hash, h.stored.hash);
    assert.match(h.store.outcome.value, /Активная версия проверена/);
});

test('M20 MQTT candidate cannot bypass CAS when stored changes after review', async () => {
    const { newMqttConnection, projectMqttWizard } =
        await import('../.test-build/adapters/editing.js');
    const h = harness();
    await h.store.begin('connection');
    const connection = newMqttConnection(h.store.task.value.buffer);
    connection.name = 'External MQTT';
    Object.assign(h.store.task.value.buffer, projectMqttWizard({
        config: h.store.task.value.buffer, connection, local: false,
        host: 'mqtt.example.invalid', port: 8883, tls: true, credentialsId: '',
        targetId: '', mappings: [], replaceOtherObservation: false
    }));
    assert.equal(await h.store.stage(), true);
    await h.store.prepare();
    h.stored = { ...h.stored, revision: 2, hash: 'c'.repeat(64) };
    await h.store.confirm();
    assert.equal(writes(h).length, 0, 'stale MQTT Review never executes Save or Apply');
    assert.ok(h.store.issues.value.length);
});

test('opening final review clears obsolete task-staged status while preserving pending changes', async () => {
    const h = harness(); await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Склад'; await h.store.stage();
    assert.match(h.store.outcome.value, /добавлены в план/);
    await h.store.prepare(); assert.equal(h.store.outcome.value, ''); assert.equal(h.store.review.value.candidate.system.name, 'Склад');
});

test('voice preferences stay local until one Save then Apply, and Cancel keeps stored bytes', async () => {
    const h = harness(), before = JSON.stringify(h.stored);
    await h.store.begin('system');
    h.store.task.value.buffer.system.voice_dialogue = { responses: 'detailed', questions_enabled: true };
    h.store.cancel();
    assert.equal(JSON.stringify(h.stored), before); assert.equal(writes(h).length, 0);
    await h.store.begin('system');
    h.store.task.value.buffer.system.voice_dialogue = { responses: 'brief', questions_enabled: true };
    await h.store.stage(); await h.store.prepare();
    assert.equal(writes(h).length, 0); assert.equal(h.store.canConfirm.value, true);
    await h.store.confirm();
    assert.deepEqual(writes(h).map(c => c.method === 'PUT' ? 'Save' : 'Apply'), ['Save', 'Apply']);
    assert.deepEqual(h.active.configuration.system.voice_dialogue, { responses: 'brief', questions_enabled: true });
});

test('voice preference conflict never retries Save/Apply or overwrites another tab', async () => {
    const h = harness(); await h.store.begin('system');
    h.store.task.value.buffer.system.voice_dialogue = { responses: 'off', questions_enabled: false };
    await h.store.stage(); await h.store.prepare();
    h.stored = { ...h.stored, revision: 2, hash: 'c'.repeat(64) };
    await h.store.confirm();
    assert.equal(writes(h).length, 0); assert.ok(h.store.issues.value.length);
});


test('review states the exact speech mode and question policy in readable language', () => {
    const before = clone(fixture), after = clone(fixture);
    after.system.voice_dialogue = { responses: 'detailed', questions_enabled: true };
    const changes = readableDiff(before, after);
    assert.equal(changes.length, 1); assert.equal(changes[0].title, 'Голосовые ответы и вопросы');
    assert.match(changes[0].beforeText, /выключены/);
    assert.match(changes[0].afterText, /подробно/); assert.match(changes[0].afterText, /включены/);
    assert.doesNotMatch(changes[0].afterText, /технические параметры/);
});

test('inline voice preference uses draft Cancel and exactly one normal Review Save→Apply', async () => {
    const h = harness(); const original = clone(h.stored.configuration);
    await h.store.begin('system'); h.store.task.value.buffer.system.voice_input = { inline_commands: true };
    h.store.cancel(); assert.deepEqual(h.stored.configuration, original); assert.equal(writes(h).length, 0);
    await h.store.begin('system'); h.store.task.value.buffer.system.voice_input = { inline_commands: true };
    await h.store.stage(); assert.deepEqual(h.stored.configuration, original); assert.equal(writes(h).length, 0);
    assert.ok(readableDiff(original, h.store.candidate.value).some(c => JSON.stringify(c).includes('Ввод голосовых команд')));
    await h.store.prepare(); assert.equal(writes(h).length, 0); await h.store.confirm();
    assert.equal(writes(h).length, 2); assert.equal(h.active.configuration.system.voice_input.inline_commands, true);
    assert.deepEqual(h.active.configuration.system.voice_dialogue, original.system.voice_dialogue);
});

test('an unchanged plan cannot create a revision or apply the current configuration', async () => {
    const h = harness();
    await h.store.begin('device', fixture.devices[0].id);
    assert.equal(h.store.taskChanged.value, false);
    await h.store.stage();
    assert.equal(h.store.dirty.value, false, 'opening a device must not stage metadata defaults');
    await h.store.prepare();
    assert.equal(h.store.review.value.mode, 'unchanged');
    assert.equal(h.store.canConfirm.value, false);
    await h.store.confirm();
    assert.equal(writes(h).length, 0);
});

test('failed activation may be reviewed again and activated without a duplicate save', async () => {
    const h = harness(); h.failApply = true;
    await h.store.begin('system'); h.store.task.value.buffer.system.name = 'После ремонта';
    await h.store.stage(); await h.store.prepare(); await h.store.confirm();
    assert.notEqual(h.stored.hash, h.active.hash);
    h.failApply = false;
    await h.store.prepare();
    assert.equal(h.store.review.value.mode, 'activate');
    assert.equal(h.store.changes.value.length, 0);
    assert.equal(h.store.activeChanges.value.length, 1);
    assert.equal(h.store.canConfirm.value, true);
    await h.store.confirm();
    assert.deepEqual(writes(h).map(x => x.path), ['/api/config', '/api/config/apply', '/api/config/apply']);
    assert.equal(h.active.revision, 2);
    assert.equal(h.active.hash, h.stored.hash);
});

test('pending activation checks both versions and never bypasses active setup', async () => {
    for (const change of ['active', 'stored', 'setup']) {
        const h = harness();
        h.active.hash = 'f'.repeat(64);
        await h.store.prepare(); assert.equal(h.store.canConfirm.value, true);
        if (change === 'setup') h.setupActive = true;
        else h[change] = { ...h[change], revision: 3 };
        await h.store.confirm();
        assert.equal(writes(h).length, 0);
        assert.ok(h.store.issues.value.length);
    }
});

test('new device inherits an existing zone only, edits track user input, cancel keeps the plan clean', async () => {
    const h = harness();
    const id = fixture.rooms[0].id;
    for (const requested of [id, 'removed', '', 'none']) {
        await h.store.begin('device', '', undefined, requested);
        const device = h.store.task.value.buffer.devices.at(-1);
        assert.equal(device.room_id, requested === id ? id : null);
        assert.equal(h.store.taskChanged.value, false);
        device.name = 'Свет'; assert.equal(h.store.taskChanged.value, true);
        device.name = ''; assert.equal(h.store.taskChanged.value, false);
        h.store.cancel();
        assert.equal(h.store.dirty.value, false);
    }
});

test('editing a setup proposal cannot stage it if the session has ended in the meantime', async () => {
    const h = harness(); h.setupActive = true;
    const proposal = clone(fixture); proposal.system.name = 'Тест';
    h.store.connectSetup({ owns: () => true, ready: edit => edit === proposal });
    await h.store.begin('system', '', proposal);
    assert.equal(h.store.task.value.buffer.system.name, 'Тест');
    h.setupActive = false;
    assert.equal(await h.store.stage(), false);
    assert.equal(h.store.candidate.value.system.name, fixture.system.name);
    assert.equal(writes(h).length, 0);
});

test('another tab wins before or during PUT, including a lost reply, without claiming its save or rebasing the plan', async () => {
    for (const mode of ['before', 'during', 'unknown']) {
        const h = harness();
        await h.store.begin('system'); h.store.task.value.buffer.system.name = 'План Альфа';
        await h.store.stage(); await h.store.prepare();
        if (mode === 'before') {
            const next = clone(h.stored);
            next.configuration.system.name = 'План Бета';
            next.hash = 'c'.repeat(64); next.revision++;
            h.stored = next; h.active = clone(next);
        } else {
            h.concurrent = true; h.lostSave = mode === 'unknown';
        }
        await h.store.confirm();
        assert.match(h.store.outcome.value, mode === 'unknown' ? /не подтверждены/ : /не сохранены/);
        if (mode === 'unknown') assert.equal(h.store.issues.value[0].code, 'network_unknown');
        if (mode === 'during') assert.equal(h.store.issues.value[0].code, 'revision_conflict');
        assert.equal(h.store.candidate.value.system.name, 'План Альфа');
        assert.equal(h.store.base.value.revision, 1);
        assert.equal(writes(h).length, mode === 'before' ? 0 : 1);
        assert.ok(!writes(h).some(c => c.path === '/api/config/apply'));
    }
});

test('server-side Setup draft blocks discarding the local plan even if the owner can edit', async () => {
    const h = harness();
    h.store.connectSetup({ owns: () => true, ready: () => true });
    await h.store.begin('system'); h.store.task.value.buffer.system.name = 'Не сбрасывать';
    await h.store.stage();
    h.setupActive = true; // status changed since Advanced was rendered
    await h.store.reset();
    assert.match(h.store.issues.value[0].message, /завершите настройку с ИИ/);
    assert.equal(h.store.candidate.value.system.name, 'Не сбрасывать');
    assert.equal(h.store.dirty.value, true);
    h.setupActive = false;
    await h.store.reset();
    assert.equal(h.store.dirty.value, false);
    assert.equal(writes(h).length, 0);
});
