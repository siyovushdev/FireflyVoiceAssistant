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

export function deviceStatus(device: DeviceView) {
    if (!device.enabled) return 'Устройство отключено в настройках';
    if (device.availability === 'offline') return device.observationAge === null
        ? 'Нет связи' : 'Нет связи · Данные ' + formatAge(device.observationAge);
    const power = confirmedPower(device);
    if (power !== null) return (power ? 'Включено' : 'Выключено') + ' · Подтверждено';
    const property = device.properties.find(p => p.id === 'power') ?? device.properties[0];
    if (property?.tone === 'predicted') return device.observation ? 'Ждём ответ устройства' : 'Команда принята · Нет подтверждения';
    if (property?.stale) return 'Данные устарели';
    if (property?.tone === 'confirmed') return `${property.name} · ${property.value}`;
    if (!device.connectionNames.length) return 'Подключение не настроено';
    return property?.unobserved || device.observation ? 'Состояние неизвестно' : 'Нет обратной связи';
}

// Draft values are for editing only. A device in the running catalog keeps
// its original name and evidence until Apply succeeds.
export function changedDevices(base: ConfigurationDto, draft: ConfigurationDto) {
    function signature(config: ConfigurationDto, d: DeviceDto) {
        return JSON.stringify([d, config.actions.filter(a => d.action_ids.includes(a.id)),
            config.bindings.filter(b => b.target_id === d.id), config.observations?.filter(o => o.target_id === d.id) ?? []]);
    }
    return draft.devices.filter(d => {
        const original = base.devices.find(item => item.id === d.id);
        return !original || signature(base, original) !== signature(draft, d);
    });
}
