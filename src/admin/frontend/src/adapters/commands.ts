import type { ActionDto, ConfigurationDto, DeviceDto, Scalar } from '../types/wire.js';
import type { DeviceView } from './catalog.js';
import { supportsPowerContract } from './setup.js';
export interface CommandIntent { text: string; expected_action: { target_id: string; action_id: string; arguments: Record<string, Scalar> } }
export function commandIntent(config: ConfigurationDto, device: DeviceDto, action: ActionDto, args: Record<string, Scalar>): CommandIntent | null {
    // Protected entry door always needs explicitly authored manual text.
    if (device.kind === 'entrance_door' || action.operation === 'entrance_door.open.v1') return null;
    const alias = action.speech_aliases?.[0], mention = device.spoken_aliases?.[0];
    if (!alias || !mention || action.parameters.length > 1) return null;
    const zone = config.rooms.find(z => z.id === device.room_id);
    const location = zone?.speech?.locations[0];
    if (device.room_id && !location) return null;
    if (action.parameters.some(p => !Object.hasOwn(args, p.id))) return null;
    const values = action.parameters.map(p => String(args[p.id]));
    const text = [alias, mention, location, ...values].filter(Boolean).join(' ');
    if (new TextEncoder().encode(text).length > 192) return null;
    return { text, expected_action: { target_id: device.id, action_id: action.id, arguments: { ...args } } };
}

export function disabledReason(config: ConfigurationDto, device: DeviceDto, action: ActionDto): string {
    if (!device.enabled) return 'Устройство отключено в настройках';
    if (!action.enabled || !device.action_ids.includes(action.id)) return 'Действие отключено';
    if (config.safety?.restrictions.some(r => r.device_id === device.id && r.action_id === action.id))
        return 'Действие запрещено настройками безопасности';
    const matches = config.bindings.filter(b => b.target_id === device.id && b.action_id === action.id);
    if (!matches.length) return 'Подключение для действия не настроено';
    if (matches.length > 1) return 'Найдено несколько подключений для действия';
    const binding = matches[0];
    if (!binding.connection_id) return binding.http?.url ? '' : 'Не указан адрес подключения';
    const connection = config.connections?.find(c => c.id === binding.connection_id);
    if (!connection?.enabled) return 'Подключение недоступно или отключено';
    if (!['http', 'mqtt', 'modbus_tcp', 'modbus_rtu'].includes(connection.type) || connection.type !== binding.executor)
        return 'Проверьте протокол подключения';
    return '';
}

export function observationMode(config: ConfigurationDto, target: string) {
    const binding = config.observations?.find(o => o.target_id === target);
    if (!binding) return 'none';
    const connection = config.connections?.find(c => c.id === binding.connection_id);
    if (!connection?.enabled) return 'disabled';
    if (binding.mqtt || binding.executor === 'mqtt' || connection.type === 'mqtt') return 'automatic';
    return ['http', 'modbus_tcp', 'modbus_rtu'].includes(connection.type) ? 'manual' : 'disabled';
}

export function confirmedPower(device: DeviceView): boolean | null {
    const value = device.properties.find(p => p.id === 'power')?.confirmedValue;
    return device.availability !== 'offline' && typeof value === 'boolean' ? value : null;
}

// Both quick controls require the same complete, unambiguous contract.
// The server independently checks the exact guarded action.
function powerPair(config: ConfigurationDto, view: DeviceView) {
    if (view.availability === 'offline' || !supportsPowerContract(config, view.id)) return null;
    const device = config.devices.find(item => item.id === view.id)!;
    const pair = config.actions.filter(action => device.action_ids.includes(action.id));
    if (pair.length !== 2 || pair[0].id === pair[1].id ||
        pair.some(action => action.operation !== 'mock.assign.v1' || disabledReason(config, device, action))) return null;
    const [a, b] = pair.map(action => commandIntent(config, device, action, {}));
    if (!a || !b || a.text === b.text) return null;
    return pair[0].assignments![0].value ? { on: a, off: b } : { on: b, off: a };
}

export function powerSwitch(config: ConfigurationDto, view: DeviceView): CommandIntent | null {
    const current = confirmedPower(view);
    if (current === null) return null;
    const pair = powerPair(config, view);
    return pair ? (current ? pair.off : pair.on) : null;
}

export function unknownPower(config: ConfigurationDto, view: DeviceView) {
    return view.properties.some(p => p.id === 'power' && p.unobserved) ? powerPair(config, view) : null;
}
