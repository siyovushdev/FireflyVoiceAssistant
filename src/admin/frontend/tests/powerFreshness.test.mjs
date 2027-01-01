import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { queued } from '../.test-build/api/transport.js';
import { createSystemStore, system } from '../.test-build/stores/system.js';
import { devices } from '../.test-build/adapters/catalog.js';
import { confirmedPower, powerSwitch, unknownPower } from '../.test-build/adapters/commands.js';
import { deviceStatus, telemetryIssue } from '../.test-build/adapters/deviceDisplay.js';
import { useDeviceCommand } from '../.test-build/composables/useDeviceCommand.js';

const source = JSON.parse(readFileSync(new URL('../../../../tests/admin/v2/system.json', import.meta.url)));
function fixture(protocol = 'http') {
    const config = structuredClone(source), device = config.devices[0], id = device.id;
    config.connections = [{ id: 'relay', type: protocol, name: 'Relay', enabled: true }];
    config.bindings = device.action_ids.map(action_id => ({ action_id, target_id: id, executor: protocol, connection_id: 'relay' }));
    config.observations = [{ target_id: id, executor: protocol, connection_id: 'relay' }];
    const catalog = { ok: true, hash: 'test', revision: 1, generation_id: 1, configuration: config };
    const power = { value: false, knowledge: 'confirmed', stale: false, observed_at_ms: 10, updated_at_ms: 10, observation_age_ms: 59500 };
    const evidence = { targetId: id, properties: { power }, availability: 'online', observation_age_ms: 59500,
        connectivity: 'reachable', last_success_at_ms: 10, last_failure_at_ms: null };
    const replies = {
        '/api/status': { ok: true, active: catalog, stored: catalog, runtime_ready: true, runtime_busy: false, needs_apply: false },
        '/api/config/active': { ok: true, active: catalog }, '/api/config': catalog,
        '/api/devices/state': { ok: true, active: catalog, devices: [evidence] },
        '/api/executions': { ok: true, active: catalog, executions: [] },
        '/api/devices/command': { ok: true, execution: { success: true } },
    };
    return { id, config, catalog, power, evidence, replies };
}

test('power expires between polls, including while another property has fresher telemetry', () => {
    const { config, catalog, evidence, replies } = fixture();
    const view = elapsed => devices(config, catalog, replies['/api/devices/state'], elapsed)[0];
    assert.equal(confirmedPower(view(500)), false);
    assert.equal(view(501).availability, 'offline');
    assert.equal(view(501).availabilityReason, 'telemetry_timeout');
    assert.match(deviceStatus(view(501)), /устарели/);
    evidence.observation_age_ms = 25;
    assert.equal(view(501).availability, 'online');
    assert.equal(confirmedPower(view(501)), null);
    assert.equal(powerSwitch(config, view(501)), null);
});

test('loss of transport blocks a switch until a new power reading, even inside the TTL', () => {
    for (const protocol of ['http', 'modbus_tcp', 'modbus_rtu']) {
        const { config, catalog, evidence, power, replies } = fixture(protocol);
        const view = () => devices(config, catalog, replies['/api/devices/state'])[0];
        evidence.observation_age_ms = power.observation_age_ms = 25;
        power.last_observed_value = false;
        assert.ok(powerSwitch(config, view()));
        assert.equal(telemetryIssue(view()), '');
        evidence.connectivity = 'unreachable';
        assert.equal(telemetryIssue(view()), 'Нет связи');
        assert.equal(view().observationMode, 'manual');
        assert.notEqual(view().availability, 'online');
        assert.match(deviceStatus(view()), /Нет связи/);
        assert.match(view().properties[0].lastObserved, /выключено/);
        assert.equal(confirmedPower(view()), null);
        assert.equal(powerSwitch(config, view()), null);
        assert.equal(unknownPower(config, view()), null);
        evidence.connectivity = 'reachable';
        power.stale = true;
        assert.equal(view().availability, 'online', 'recent contact does not prove a valid reading');
        assert.equal(telemetryIssue(view()), 'Данные устарели');
        assert.equal(powerSwitch(config, view()), null);
        power.stale = false;
        assert.equal(telemetryIssue(view()), '');
        power.value = true;
        assert.equal(powerSwitch(config, view()).expected_action.action_id, 'action_off');
    }
});

test('the first failed connection and expired telemetry stay in the shared warning list, unlike an unobserved device', () => {
    const { config, catalog, evidence, power, replies } = fixture();
    const warnings = () => devices(config, catalog, replies['/api/devices/state']).filter(telemetryIssue);
    evidence.availability = evidence.connectivity = power.knowledge = 'unknown';
    evidence.observation_age_ms = power.observation_age_ms = power.value = null;
    assert.equal(warnings().length, 0);
    evidence.connectivity = 'unreachable';
    assert.deepEqual(warnings().map(d => d.id), [evidence.targetId]);
    assert.equal(telemetryIssue(warnings()[0]), 'Нет связи');
    evidence.availability = 'offline';
    assert.equal(telemetryIssue(warnings()[0]), 'Нет связи');
    evidence.connectivity = 'reachable';
    assert.equal(telemetryIssue(warnings()[0]), 'Данные устарели');
    evidence.availability_reason = 'observation_disconnected';
    assert.equal(telemetryIssue(warnings()[0]), 'Нет связи');
});

test('returning to a tab discards in-flight evidence and waits for a new snapshot', async () => {
    let now = 0;
    const { replies } = fixture();
    const held = Promise.withResolvers(), reading = Promise.withResolvers();
    let reads = 0;
    const store = createSystemStore(async path => {
        if (path === '/api/devices/state' && ++reads === 2) {
            reading.resolve(); await held.promise;
        }
        return replies[path];
    }, () => now);
    const power = () => confirmedPower(store.devices.value[0]);
    await store.refresh(false, false);
    assert.equal(power(), false);
    const previous = store.refresh(false, false);
    await reading.promise;
    store.invalidateSnapshot();
    assert.equal(power(), null);
    const resumed = store.refresh(false, false);
    held.resolve(); await previous;
    assert.equal(power(), null);
    await resumed;
    assert.equal(reads, 3);
    assert.equal(power(), false);
    now += 501;
    store.ageSnapshot();
    assert.equal(power(), null);
});

test('a late history response cannot renew a reading close to expiry', async () => {
    let now = 0;
    const { replies } = fixture();
    const store = createSystemStore(async path => {
        if (path === '/api/executions') now += 501;
        return replies[path];
    }, () => now);
    await store.refresh();
    assert.equal(confirmedPower(store.devices.value[0]), null);
    assert.equal(store.devices.value[0].availability, 'offline');
});

test('only MQTT predictions promise an asynchronous response', () => {
    for (const protocol of ['http', 'modbus_tcp', 'modbus_rtu', 'mqtt']) {
        const { config, catalog, power, replies } = fixture(protocol);
        power.knowledge = 'predicted';
        const view = devices(config, catalog, replies['/api/devices/state'])[0];
        if (protocol === 'mqtt') assert.match(deviceStatus(view), /Ждём ответ/);
        else assert.match(deviceStatus(view), /Проверьте состояние/);
    }
});

test('a queued click cannot outlive its telemetry or its tab, and fresh clicks refresh history without polling hardware', async t => {
    const { id, config, replies, power, evidence } = fixture();
    const calls = [];
    globalThis.document = { hidden: false };
    t.after(() => { delete globalThis.document; });
    let now = 0;
    t.mock.method(performance, 'now', () => now);
    t.mock.method(globalThis, 'fetch', async (path, options) => {
        calls.push({ path, body: options.body && JSON.parse(options.body) });
        return Response.json(replies[path]);
    });
    const control = useDeviceCommand(id);
    const commands = () => calls.filter(c => c.path === '/api/devices/command');
    await system.refresh(true, false);
    const on = powerSwitch(config, system.devices.value[0]);
    for (const invalidate of [() => { now += 501; }, () => system.invalidateSnapshot()]) {
        const gate = Promise.withResolvers();
        const blocker = queued(() => gate.promise);
        const pending = control.send(on, false);
        invalidate();
        gate.resolve(); await blocker; await pending;
        assert.equal(commands().length, 0);
        assert.match(control.error.value, /не отправлена/);
    }
    evidence.observation_age_ms = power.observation_age_ms = 0;
    await system.refresh(true, false);
    const gate = Promise.withResolvers();
    const blocker = queued(() => gate.promise);
    const pending = control.send(on, false);
    now += 10001;
    gate.resolve(); await blocker; await pending;
    assert.equal(commands().length, 0, 'old intent expires even while telemetry itself is fresh');
    power.value = true;
    await system.refresh(true, false);
    await control.send(on, false);
    assert.equal(commands().length, 0, 'a changed reading does not reverse or send the queued intent');
    const off = powerSwitch(config, system.devices.value[0]);
    calls.length = 0;
    await Promise.all([control.send(off, true), control.send(off, true)]);
    assert.equal(commands().length, 1);
    assert.deepEqual(commands()[0].body, { ...off, expected_hash: 'test', expected_power: true });
    assert.ok(calls.some(c => c.path === '/api/executions'));
    assert.ok(!calls.some(c => c.path === '/api/devices/poll'));
    power.knowledge = 'unknown'; power.value = null;
    await system.refresh(true, false);
    const pair = unknownPower(config, system.devices.value[0]);
    await control.send(pair.on, null);
    assert.deepEqual(commands()[1].body, { ...pair.on, expected_hash: 'test' });
});
