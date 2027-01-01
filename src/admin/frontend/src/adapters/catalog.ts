import type { Identity, ActionDto, CatalogDto, ConfigurationDto, DeviceDto, DeviceStateDto, PropertyDto, Scalar, StatesDto } from '../types/wire.js';
import { connectionEndpoint } from './editing.js';
import { observationMode } from './commands.js';

// Same lifetime as kDefaultStateTtlMs. Age is measured on the server's steady
// clock. Add elapsed time in the browser, never subtract clocks across hosts.
export const stateTtlMs = 60_000;

export interface ZoneView { readonly id: string; readonly name: string; readonly parentId: string | null; readonly description: string; readonly path: string; readonly deviceCount: number }
export interface PropertyView { readonly id: string; readonly name: string; readonly value: string; readonly confirmedValue: Scalar | null; readonly unobserved: boolean; readonly label: string; readonly tone: string; readonly stale: boolean; readonly timestamp: number | null; readonly observationAge: number | null; readonly lastObserved: string | null }
export interface DeviceView {
    readonly id: string; readonly name: string; readonly locationId: string | null; readonly location: string;
    readonly enabled: boolean; readonly description: string; readonly actions: readonly ActionDto[];
    readonly properties: readonly PropertyView[]; readonly connection: string; readonly reachability: string;
    readonly connectionNames: readonly string[]; readonly endpoints: readonly string[]; readonly observation: boolean; readonly lastSuccess: number | null;
    readonly observationMode: ReturnType<typeof observationMode>;
    readonly availability: 'online' | 'offline' | 'unknown'; readonly availabilityReason: string;
    readonly lastObservation: number | null; readonly observationAge: number | null;
}
export function sameGeneration(a: Identity | null | undefined, b: Identity | null | undefined): boolean {
    return !!a && !!b && a.hash === b.hash && a.revision === b.revision && a.generation_id === b.generation_id;
}
export function zones(config: ConfigurationDto): ZoneView[] {
    const path = (id: string, visited = new Set<string>()): string => {
        if (visited.has(id)) return 'Иерархия недоступна';
        visited.add(id);
        const zone = config.rooms.find(item => item.id === id);
        if (!zone) return 'Зона недоступна';
        return zone.metadata?.parent_id ? `${path(zone.metadata.parent_id, visited)} / ${zone.name}` : zone.name;
    };
    return config.rooms.map(zone => ({ id: zone.id, name: zone.name, parentId: zone.metadata?.parent_id ?? null,
        description: zone.metadata?.description ?? '', path: path(zone.id), deviceCount: config.devices.filter(d => d.room_id === zone.id).length }));
}
function propertyView(id: string, name: string, unit: string, property: PropertyDto | undefined, elapsed: number, unreachable: boolean): PropertyView {
    const observationAge = property?.observation_age_ms == null ? null : property.observation_age_ms + elapsed;
    const stale = !!property?.stale || (property?.knowledge === 'confirmed' && (unreachable || (observationAge ?? elapsed) > stateTtlMs));
    const known = property && ['predicted', 'confirmed'].includes(property.knowledge) && property.value !== null;
    const display = (v: unknown) => typeof v === 'boolean' ? (id === 'power'
        ? (v ? 'Да / включено' : 'Нет / выключено') : (v ? 'Да' : 'Нет'))
        : String(v) + (unit ? ` ${unit === 'percent' ? '%' : unit}` : '');
    const historical = property?.last_observed_value != null;
    const value = known ? display(property.value) : historical ? display(property.last_observed_value) : '—';
    return { id, name, value,
        confirmedValue: property?.knowledge === 'confirmed' && !stale ? property.value : null,
        // A missing snapshot, old reading or generation mismatch is not an explicit unknown.
        unobserved: property?.knowledge === 'unknown' && property.stale === false && !historical,
        label: !known ? historical ? 'Последнее известное · сейчас не подтверждено' : 'Состояние неизвестно' : stale ? 'Последнее известное · данные устарели' : property.knowledge === 'predicted' ? 'Команда принята · не подтверждено' : 'Подтверждено устройством',
        tone: !known ? historical ? 'stale' : 'unknown' : stale ? 'stale' : property.knowledge,
        stale: (!known && historical) || stale,
        observationAge,
        lastObserved: historical ? display(property.last_observed_value) : null,
        timestamp: !known ? historical ? property?.observed_at_ms ?? null : null : (property.knowledge === 'confirmed' ? property.observed_at_ms : property.updated_at_ms) || null };
}
export function properties(device: DeviceDto, state?: DeviceStateDto, elapsed = 0): PropertyView[] {
    const fields = device.kind === 'light' ? [{ id: 'brightness', name: 'Яркость', unit: '%' }]
        : device.kind === 'entrance_door' ? [{ id: 'position', name: 'Положение', unit: '' }] : device.state ?? [];
    // Config initial and legacy/playground state are intentionally never read here.
    return fields.map(field => propertyView(field.id, field.name, field.unit ?? '', state?.properties[field.id], elapsed, state?.connectivity === 'unreachable'));
}
export function devices(config: ConfigurationDto, active: CatalogDto | null, state: StatesDto | null, elapsed = 0): DeviceView[] {
    const locations = zones(config);
    const coherent = sameGeneration(active, state?.active) && config === active?.configuration;
    return config.devices.map(device => {
        const evidence = coherent ? state?.devices.find(item => item.targetId === device.id) : undefined;
        const observationAge = evidence?.observation_age_ms == null ? null : evidence.observation_age_ms + elapsed;
        const expired = evidence?.availability === 'online' && (observationAge ?? elapsed) > stateTtlMs;
        const interrupted = evidence?.connectivity === 'unreachable' && evidence.availability_reason !== 'observation_disconnected';
        const availability = expired ? 'offline' : evidence?.availability ?? 'unknown';
        const actions = config.actions.filter(action => device.action_ids.includes(action.id));
        const usable = actions.filter(action => action.enabled);
        const bindings = config.bindings.filter(binding => binding.target_id === device.id && usable.some(action => action.id === binding.action_id));
        const configured = bindings.length;
        const connectionIds = new Set(bindings.map(binding => binding.connection_id).filter(Boolean));
        const observation = config.observations?.find(item => item.target_id === device.id);
        if (observation) connectionIds.add(observation.connection_id);
        const connectionNames = (config.connections ?? []).filter(connection => connectionIds.has(connection.id))
            .map(connection => connection.name + (connection.enabled ? '' : ' · отключено'));
        if (bindings.some(binding => !binding.connection_id)) connectionNames.push('HTTP · отдельный адрес');
        return { id: device.id, name: device.name, locationId: device.room_id,
            location: device.room_id === null ? 'Без зоны' : locations.find(zone => zone.id === device.room_id)?.path ?? 'Зона недоступна',
            enabled: device.enabled, description: device.metadata?.description ?? '', actions,
            properties: properties(device, evidence, elapsed),
            connection: configured === 0 ? 'Подключение не настроено' : `Настроено действий: ${configured} из ${usable.length}`,
            connectionNames, endpoints: [...(config.connections ?? []).filter(c => connectionIds.has(c.id)).map(connectionEndpoint), ...bindings.filter(b => b.http?.url).map(b => b.http!.url!)], observation: !!observation,
            reachability: evidence?.connectivity === 'reachable' ? 'Последний обмен успешен' : evidence?.connectivity === 'unreachable' ? 'Последняя попытка связи неуспешна' : 'Связь не проверена',
            lastSuccess: evidence?.last_success_at_ms ?? null,
            observationMode: observationMode(config, device.id),
            availability: interrupted && availability === 'online' ? 'unknown' : availability,
            availabilityReason: interrupted ? 'transport_unreachable' : expired ? 'telemetry_timeout' : evidence?.availability_reason ?? 'no_observation',
            lastObservation: evidence?.last_observation_at_ms ?? null, observationAge };
    });
}
export function formatTime(stamp: number | null): string {
    return stamp ? new Date(stamp).toLocaleString('ru-RU') : '—';
}
export function formatAge(age: number | null): string {
    if (age === null || age < 0 || !Number.isFinite(age)) return 'Данных ещё нет';
    const seconds = Math.floor(age / 1000);
    return seconds < 60 ? `${seconds} с назад` : seconds < 3600 ? `${Math.floor(seconds / 60)} мин назад` : `${Math.floor(seconds / 3600)} ч назад`;
}
