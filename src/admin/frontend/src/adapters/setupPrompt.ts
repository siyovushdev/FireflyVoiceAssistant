export interface PromptLimits { message_codepoints: number; message_bytes: number }
export const fallbackPromptLimits: PromptLimits = { message_codepoints: 4000, message_bytes: 16000 };
// These are transport admission limits, not a promise about model context capacity.
export function promptLimits(value?: Partial<PromptLimits>): PromptLimits {
    const valid = (n: unknown) => typeof n === 'number' && Number.isSafeInteger(n) && n > 0;
    return {
        message_codepoints: valid(value?.message_codepoints) ? value!.message_codepoints! : fallbackPromptLimits.message_codepoints,
        message_bytes: valid(value?.message_bytes) ? value!.message_bytes! : fallbackPromptLimits.message_bytes,
    };
}
export function measurePrompt(text: string, limits: PromptLimits) {
    const codepoints = [...text].length, bytes = new TextEncoder().encode(text).length;
    return { codepoints, bytes, exceeds: codepoints > limits.message_codepoints || bytes > limits.message_bytes };
}
export function planningLabel(progress?: { phase?: string; step?: number; total_steps?: number }): string {
    const phase = progress?.phase === 'reading' ? 'Разбираем описание'
        : progress?.phase === 'language_profile' ? 'Подбираем речевые фразы' : 'Готовим план';
    const step = progress?.step, total = progress?.total_steps;
    return typeof step === 'number' && typeof total === 'number' && Number.isInteger(step) && Number.isInteger(total) && step > 0 && total >= step
        ? `${phase}: шаг ${step} из ${total}…` : `${phase}…`;
}
// Credentials belong to the dedicated secret form, never the model or retry storage.
// Reference IDs such as credentials_id remain ordinary configuration facts.
export function containsPrivateCredentials(text: string): boolean {
    const value = text.toLowerCase().replace(/(?:без пароля|без паролей|пароль введу отдельно|пароли введу отдельно|пароли задаются отдельно в настройках доступа|не придумывай (?:логин и пароль|пароль и логин|пароль|пароли)|no password|without password)([ \t]*[.,;!?]|$)/g, '$1');
    // Shared cases with C++ in tests/admin/setup-credential-cases.json.
    // A provider prefix inside a device name (desk-lamp) isn't a key.
    return /парол|password|passwd/.test(value)
        || /(?:secret|token|username|login|логин|authorization)["' \t]*[=:]/.test(value)
        || /(?:токен|секрет)(?:а|у|е|ом|ы|ов|ам|ами|ах|ный|ного|ным)?(?!\p{L})/u.test(value)
        || /(?:bearer|token)\s+\S|\/\/[^\s/?#@]+@/.test(value)
        || /(?:api|апи)[\s_-]*(?:key|ключ)|ключ(?:а|ом|и)?[\s_-]+(?:доступа|api|апи)/.test(value)
        || /(?:^|[^a-z0-9])(?:sk-|gsk_|xai-|pza_|aiza|bce-v3\/altak-)[a-z0-9_-]{8}/.test(value);
}
