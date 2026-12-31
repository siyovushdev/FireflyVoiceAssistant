import SetupView from '../views/SetupView.vue';
import ConnectionsView from '../views/ConnectionsView.vue';
import AiModelsView from '../views/AiModelsView.vue';
import AdvancedView from '../views/AdvancedView.vue';
import DiagnosticsView from '../views/DiagnosticsView.vue';
import PlaygroundView from '../views/PlaygroundView.vue';
import { createRouter, createWebHashHistory } from 'vue-router';
import OverviewView from '../views/OverviewView.vue';
import ZonesView from '../views/ZonesView.vue';
import DevicesView from '../views/DevicesView.vue';
import DeviceDetailView from '../views/DeviceDetailView.vue';
import StatesView from '../views/StatesView.vue';

import SystemView from '../views/SystemView.vue';

export const navigation = [
    { path: '/overview', title: 'Дом', icon: 'home' },
    { path: '/devices', title: 'Устройства', icon: 'grid' },
    { path: '/setup', title: 'Настройка', icon: 'ai' },
    { path: '/system', title: 'Система', icon: 'settings' },
];
export function section(path: string) {
    if (path === '/overview' || path === '/setup') return path;
    if (path.startsWith('/devices') || ['/states', '/zones'].includes(path)) return '/devices';
    return '/system';
}
export const router = createRouter({
    history: createWebHashHistory('/'),
    routes: [
        { path: '/', redirect: '/overview' },
        { path: '/setup', component: SetupView, meta: { title: 'Настройка с ИИ' } },
        { path: '/overview', component: OverviewView, meta: { title: 'Мой дом' } },
        { path: '/zones', component: ZonesView, meta: { title: 'Зоны' } },
        { path: '/devices', component: DevicesView, meta: { title: 'Устройства' } },
        { path: '/devices/:id', component: DeviceDetailView, meta: { title: 'Устройство' } },
        { path: '/states', component: StatesView, meta: { title: 'Состояния' } },
        { path: '/system', component: SystemView, meta: { title: 'Система' } },
        { path: '/settings/ai', component: AiModelsView, meta: { title: 'Настройки ИИ', modelSettings: true } },
        { path: '/connections', component: ConnectionsView, meta: { title: 'Подключения' } },
        { path: '/advanced', component: AdvancedView, meta: { title: 'Дополнительно' } },
        { path: '/advanced/playground', component: PlaygroundView, meta: { title: 'Проверка команд' } },
        { path: '/diagnostics', component: DiagnosticsView, meta: { title: 'Диагностика' } },
        // Previous vanilla anchors remain safe bookmarks after upgrading.
        { path: '/copilot-section', redirect: '/setup' },
        { path: '/locations-section', redirect: '/zones' },
        { path: '/devices-section', redirect: '/devices' },
        { path: '/capabilities-section', redirect: '/advanced' },
        { path: '/playground', redirect: '/advanced/playground' },
        { path: '/states-section', redirect: '/states' },
        { path: '/revisions-section', redirect: '/advanced' },
        { path: '/:pathMatch(.*)*', redirect: '/overview' },
    ],
    scrollBehavior(to, from, saved) {
        if (saved) return saved;
        return to.path === from.path ? false : { top: 0 };
    },
});
router.afterEach(to => { document.title = `${String(to.meta.title)} · Firefly`; });
