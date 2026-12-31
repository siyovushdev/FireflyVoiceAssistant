import { ref } from 'vue';
import { createAiModels, providers } from './aiModels.js';

const empty = { commands: '', setup: '', localCommands: true, localSetup: true };
export const modelLabels = ref(empty);
const models = createAiModels();

export async function refreshLabels() {
    if (models.pending.value) return;
    const loaded = await models.load();
    const settings = models.saved.value;
    if (!loaded || !settings) { modelLabels.value = empty; return; }
    function label(id: string) {
        const profile = settings!.profiles.find(p => p.id === id);
        return profile ? providers[profile.provider].name + ' · ' + profile.model : settings!.local_label;
    }
    modelLabels.value = {
        commands: label(settings.commands), setup: label(settings.setup),
        localCommands: settings.commands === 'local', localSetup: settings.setup === 'local',
    };
}
