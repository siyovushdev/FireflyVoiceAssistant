import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { devices } from '../.test-build/adapters/catalog.js';
import { confirmedPower, disabledReason, observationMode, powerSwitch, unknownPower } from '../.test-build/adapters/commands.js';
import { changedDevices, deviceStatus } from '../.test-build/adapters/deviceDisplay.js';

const source = JSON.parse(readFileSync(new URL('../../../../tests/admin/v2/system.json', import.meta.url)));
function fixture() {
    const config = structuredClone(source);
    const device = config.devices[0];
    config.connections = [{ id: 'relay', type: 'mqtt', name: 'Брокер', enabled: true }];
    config.bindings = device.action_ids.map((action_id, i) => ({
        action_id, target_id: device.id, executor: 'mqtt', connection_id: 'relay',
        mqtt: { topic: 'fan/set', payload: i ? 'OFF' : 'ON', qos: 0, retain: false },
    }));
    config.observations = [{ target_id: device.id, executor: 'mqtt', connection_id: 'relay',
        mqtt: { topic: 'fan/state', format: 'text', qos: 0 } }];
    const active = { revision: 1, generation_id: 1, hash: 'test', configuration: config };
    function view(overrides = {}, availability = 'online', version = active) {
        const power = { value: false, knowledge: 'confirmed', stale: false, observed_at_ms: 10, updated_at_ms: 10, ...overrides };
        return devices(config, active, { active: version, devices: [{ targetId: device.id, availability, properties: { power } }] })
            .find(item => item.id === device.id);
    }
    return { config, device, active, view };
}

test('power switch submits only the guarded opposite of an independently confirmed Boolean', () => {
    const { config, device, view, active } = fixture();
    assert.equal(confirmedPower(view()), false);
    assert.deepEqual(powerSwitch(config, view()), {
        text: 'включи вентилятор в цехе',
        expected_action: { target_id: device.id, action_id: 'action_on', arguments: {} },
    });
    assert.equal(powerSwitch(config, view({ value: true })).expected_action.action_id, 'action_off');
    const predicted = view({ value: true, knowledge: 'predicted', last_observed_value: false });
    assert.match(deviceStatus(predicted), /Ждём ответ/);
    for (const sample of [predicted, view({ knowledge: 'unknown' }), view({ value: 0 }), view({ stale: true }),
        view({}, 'offline'), view({}, 'online', { ...active, generation_id: 2 })]) {
        assert.equal(confirmedPower(sample), null);
        assert.equal(powerSwitch(config, sample), null);
    }
});

test('only an explicit unknown reading allows separate guarded on and off commands', () => {
    const { config, device, active, view } = fixture();
    const unknown = { value: null, knowledge: 'unknown' };
    config.actions.reverse();
    config.observations = [];
    const sample = view(unknown, 'unknown');
    assert.equal(deviceStatus(sample), 'Состояние неизвестно');
    assert.equal(deviceStatus(view({ ...unknown, stale: true })), 'Данные устарели');
    assert.equal(powerSwitch(config, sample), null);
    const pair = unknownPower(config, sample);
    for (const direction of ['on', 'off']) {
        assert.deepEqual(pair[direction].expected_action, {
            target_id: device.id, action_id: 'action_' + direction, arguments: {},
        });
    }
    for (const blocked of [view(), view({ knowledge: 'predicted' }), view({ ...unknown, stale: true }),
        view({ ...unknown, last_observed_value: false }), view(unknown, 'offline'),
        view(unknown, 'unknown', { ...active, generation_id: 2 }), devices(config, active, null)[0]]) {
        assert.equal(unknownPower(config, blocked), null);
    }
});

test('quick controls are unavailable for protected, ambiguous, disabled or incomplete actions', () => {
    for (const change of [
        ({ device }) => device.kind = 'entrance_door',
        ({ device }) => device.enabled = false,
        ({ config }) => config.actions[0].enabled = false,
        ({ config }) => config.actions[0].assignments[0].value = false,
        ({ config }) => config.actions[0].parameters = [{ id: 'x' }],
        ({ config }) => config.actions[0].operation = 'entrance_door.open.v1',
        ({ config }) => config.actions[0].speech_aliases = config.actions[1].speech_aliases,
        ({ config }) => config.connections[0].enabled = false,
        ({ config }) => config.connections = [],
        ({ config }) => config.bindings.pop(),
        ({ config }) => config.bindings.push(config.bindings[0]),
        ({ config, device }) => config.safety.restrictions.push({ device_id: device.id, action_id: 'action_off' }),
    ]) {
        const data = fixture();
        change(data);
        assert.equal(powerSwitch(data.config, data.view()), null, String(change));
        assert.equal(unknownPower(data.config, data.view({ value: null, knowledge: 'unknown' })), null, String(change));
    }
    const { config, device } = fixture();
    config.bindings = [];
    assert.match(disabledReason(config, device, config.actions[0]), /не настроено/);
});

test('MQTT uses subscribed data, only enabled HTTP and Modbus observations allow direct reads', () => {
    const { config, device } = fixture();
    assert.equal(observationMode(config, device.id), 'automatic');
    assert.equal(observationMode(config, 'unknown'), 'none');
    config.connections[0].enabled = false;
    assert.equal(observationMode(config, device.id), 'disabled');
    config.connections[0].enabled = true;
    for (const executor of ['http', 'modbus_tcp', 'modbus_rtu']) {
        config.connections[0].type = executor;
        config.observations = [{ target_id: device.id, executor, connection_id: 'relay' }];
        assert.equal(observationMode(config, device.id), 'manual');
    }
});

test('a clean draft does not duplicate the catalog and only affected rows appear in the plan', () => {
    const { config, device } = fixture();
    const draft = structuredClone(config);
    assert.deepEqual(changedDevices(config, draft), []);
    draft.system.name = 'Другая система';
    assert.deepEqual(changedDevices(config, draft), []);
    draft.bindings[0].mqtt.topic = 'new/set';
    assert.deepEqual(changedDevices(config, draft).map(d => d.id), [device.id]);
    draft.devices[1].name = 'Новая лампа';
    draft.devices.push({ ...device, id: 'new' });
    assert.deepEqual(changedDevices(config, draft).map(d => d.id), [device.id, draft.devices[1].id, 'new']);
});
