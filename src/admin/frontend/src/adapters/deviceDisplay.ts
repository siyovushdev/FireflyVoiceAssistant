import { formatAge, type DeviceView } from './catalog.js';
import { confirmedPower } from './commands.js';
import type { ConfigurationDto, DeviceDto } from '../types/wire.js';

// The glyph is purely decorative. Only typed actions determine which
// commands (if any) are available for this device.
export function deviceIcon(name: string) {
    if (/вентилятор|вытяжк/i.test(name)) return 'fan';
    if (/розетк/i.test(name)) return 'plug';
    if (/торшер|настольн/i.test(name)) return 'lamp';
    if (/люстр|потолочн|^свет$/i.test(name)) return 'ceiling';
    if (/свет|ламп|ночник|освещени/i.test(name)) return 'light';
    return 'device';
}

// A failed read can leave a recent historical sample and a reachable endpoint.
// Use the same warning on tiles, in the device filter and in both summaries.
export function telemetryIssue(device: DeviceView) {
    if (!device.enabled) return '';
    if (device.availabilityReason === 'transport_unreachable' || device.availabilityReason === 'observation_disconnected')
        return 'Нет связи';
    const primary = device.properties.find(p => p.id === 'power') ?? device.properties[0];
    return device.availability === 'offline' || primary?.stale ? 'Данные устарели' : '';
}

export function deviceStatus(device: DeviceView) {
    if (!device.enabled) return 'Устройство отключено в настройках';
    const issue = telemetryIssue(device);
    if (issue) {
        if (device.availabilityReason === 'transport_unreachable' && device.observationMode === 'manual')
            return issue + ' · Проверьте состояние в карточке';
        if (device.availabilityReason === 'telemetry_timeout' && device.observationAge !== null)
            return issue + ' · ' + formatAge(device.observationAge);
        return issue;
    }
    const power = confirmedPower(device);
    if (power !== null) return (power ? 'Включено' : 'Выключено') + ' · Подтверждено';
    const property = device.properties.find(p => p.id === 'power') ?? device.properties[0];
    if (property?.tone === 'predicted') {
        if (device.observationMode === 'automatic') return 'Ждём ответ устройства по MQTT';
        if (device.observationMode === 'manual') return 'Команда принята · Проверьте состояние в карточке';
        return 'Команда принята · Нет подтверждения';
    }
    if (property?.tone === 'confirmed') return `${property.name} · ${property.value}`;
    if (!device.connectionNames.length) return 'Подключение не настроено';
    return property?.unobserved || device.observation ? 'Состояние неизвестно' : 'Нет обратной связи';
}

// Draft values are for editing only. A device in the running catalog keeps
// its original name and evidence until Apply succeeds.
export function changedDevices(base: ConfigurationDto, draft: ConfigurationDto) {
    function signature(config: ConfigurationDto, d: DeviceDto) {
        const bindings = config.bindings.filter(b => b.target_id === d.id);
        const observations = config.observations?.filter(o => o.target_id === d.id) ?? [];
        const ids = new Set([...bindings, ...observations].map(b => b.connection_id));
        return JSON.stringify([d, config.actions.filter(a => d.action_ids.includes(a.id)),
            bindings, observations, config.connections?.filter(c => ids.has(c.id)) ?? []]);
    }
    const before = new Map(base.devices.map(d => [d.id, d]));
    const changes: (DeviceDto & { change: 'added' | 'changed' | 'removed' })[] = [];
    for (const device of draft.devices) {
        const previous = before.get(device.id);
        if (!previous || signature(base, previous) !== signature(draft, device))
            changes.push({ ...device, change: previous ? 'changed' : 'added' });
        before.delete(device.id);
    }
    for (const device of before.values()) changes.push({ ...device, change: 'removed' });
    return changes;
}
