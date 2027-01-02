import { ref } from 'vue';
import { fetchSettings, modelLabel } from './aiModels.js';

const empty = { commands: '', setup: '', localCommands: true, localSetup: true };
export const modelLabels = ref(empty);
let request = 0;

export async function refreshLabels(invalidate = false) {
    // A reply requested before Setup admission must never replace its locked selection.
    const current = ++request;
    if (invalidate) modelLabels.value = empty;
    const settings = await fetchSettings().catch(() => undefined);
    if (current !== request) return;
    if (!settings) { modelLabels.value = empty; return; }
    modelLabels.value = {
        commands: modelLabel(settings, 'commands'), setup: modelLabel(settings, 'setup'),
        localCommands: settings.commands === 'local', localSetup: settings.setup === 'local',
    };
}
