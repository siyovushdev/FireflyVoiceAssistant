<script setup lang="ts">
import { foreground } from '../stores/foreground.js';
import { onUnmounted, ref } from 'vue';
import { setupAuth } from '../api/setup.js';
import { queued } from '../api/transport.js';
const text = defineModel<string>({ required: true });
const transcript = ref('');
const emit = defineEmits<{ busy: [value: boolean] }>();
const recording = ref(false), processing = ref(false), error = ref(''), seconds = ref(0), permission = ref(false);
let clock: ReturnType<typeof setInterval> | undefined;
let disposed = false;
let voiceProgress: ReturnType<typeof foreground.begin> | undefined;
const supported = window.isSecureContext && !!navigator.mediaDevices?.getUserMedia;
let context: AudioContext | undefined, stream: MediaStream | undefined, processor: ScriptProcessorNode | undefined, source: MediaStreamAudioSourceNode | undefined;
let chunks: Float32Array[] = [], samples = 0, attempt = 0, timer: ReturnType<typeof setTimeout> | undefined;
async function release() {
    recording.value = false; clearTimeout(timer); clearInterval(clock);
    const oldContext = context, oldStream = stream, oldProcessor = processor, oldSource = source;
    processor = undefined; source = undefined; stream = undefined; context = undefined;
    oldProcessor?.disconnect(); oldSource?.disconnect(); oldStream?.getTracks().forEach(t => t.stop());
    await oldContext?.close();
}
function useTranscript(action: 'append' | 'replace' | 'discard') {
    if (action === 'replace') text.value = transcript.value;
    if (action === 'append') text.value += (text.value && !/\s$/.test(text.value) ? ' ' : '') + transcript.value;
    transcript.value = '';
    emit('busy', false);
    error.value = action === 'discard' ? '' : 'Проверьте текст перед отправкой.';
}
async function transcribe(wav: Blob, progress = foreground.begin('stt')) {
    const current = ++attempt; processing.value = true; emit('busy', true); error.value = '';
    voiceProgress = progress;
    try {
        if (wav.size > 15 * 48000 * 2 + 256) throw Error('WAV превышает лимит: 15 секунд mono PCM16, до 48 kHz.');
        const reply = await queued(async () => { const response = await fetch('/api/admin/transcribe', { method: 'POST', headers: { 'Content-Type': 'audio/wav', 'X-Firefly-Admin': '1', ...(setupAuth.token ? { 'X-Firefly-Setup': setupAuth.token } : {}) }, body: wav, credentials: 'same-origin', redirect: 'error', signal: AbortSignal.timeout(120000) }); const data = await response.json(); if (!response.ok || data.ok === false) throw Error(data.errors?.map((e: { message: string }) => e.message).join('; ') ?? 'Локальное STT недоступно'); return data; });
        if (current === attempt) {
            transcript.value = String(reply.text ?? '');
            if (!transcript.value.trim()) { transcript.value = ''; error.value = 'Речь не распознана.'; }
            else if (!text.value) useTranscript('replace');
            else error.value = '';
        }
    } catch (failure) { if (current === attempt) error.value = failure instanceof Error ? failure.message : 'STT недоступно'; }
    finally { progress.finish(); if (current === attempt) { processing.value = false; emit('busy', !!transcript.value); } }
}
async function start() {
    if (processing.value || recording.value) return;
    const current = ++attempt; processing.value = true; permission.value = true; emit('busy', true); error.value = '';
    const progress = foreground.begin('microphone'); voiceProgress = progress;
    try {
        const obtained = await navigator.mediaDevices.getUserMedia({ audio: { channelCount: 1, echoCancellation: true, noiseSuppression: true } });
        if (current !== attempt) { obtained.getTracks().forEach(t => t.stop()); return; }
        stream = obtained; context = new AudioContext({ sampleRate: 48000 });
        source = context.createMediaStreamSource(stream); processor = context.createScriptProcessor(4096, 1, 1); chunks = []; samples = 0; seconds.value = 0; recording.value = true; permission.value = false; clock = setInterval(() => seconds.value++, 1000);
        processor.onaudioprocess = event => { if (!recording.value) return; const data = event.inputBuffer.getChannelData(0).slice(0, Math.max(0, context!.sampleRate * 15 - samples)); chunks.push(data); samples += data.length; };
        source.connect(processor); processor.connect(context.destination); timer = setTimeout(stop, 15000);
    } catch (failure) { if (current === attempt) { try { await release(); } finally { error.value = failure instanceof Error ? failure.message : 'Микрофон недоступен'; emit('busy', false); } } }
    finally { progress.finish(); if (current === attempt) { processing.value = false; permission.value = false; } }
}
async function stop() {
    if (!context || !recording.value) return;
    const current = attempt, rate = context.sampleRate, total = samples, parts = chunks;
    processing.value = true; emit('busy', true);
    const progress = foreground.begin('stt'); voiceProgress = progress;
    try {
        await release();
        if (current !== attempt || disposed) return;
        const buffer = new ArrayBuffer(44 + total * 2), view = new DataView(buffer);
        const word = (offset: number, text: string) => [...text].forEach((c, i) => view.setUint8(offset + i, c.charCodeAt(0)));
        word(0, 'RIFF'); view.setUint32(4, 36 + total * 2, true); word(8, 'WAVE'); word(12, 'fmt '); view.setUint32(16, 16, true); view.setUint16(20, 1, true); view.setUint16(22, 1, true); view.setUint32(24, rate, true); view.setUint32(28, rate * 2, true); view.setUint16(32, 2, true); view.setUint16(34, 16, true); word(36, 'data'); view.setUint32(40, total * 2, true);
        let offset = 44; for (const part of parts) for (const value of part) { const sample = Math.max(-1, Math.min(1, value)); view.setInt16(offset, Math.round(sample * (sample < 0 ? 32768 : 32767)), true); offset += 2; }
        chunks = []; samples = 0;
        if (!disposed) await transcribe(new Blob([buffer], { type: 'audio/wav' }), progress);
    } catch (failure) { if (current === attempt) error.value = failure instanceof Error ? failure.message : 'Не удалось подготовить запись'; }
    finally { progress.finish(); if (current === attempt) { processing.value = false; emit('busy', !!transcript.value); } }
}
function cancelVoice() { voiceProgress?.finish(); attempt++; chunks = []; samples = 0; processing.value = false; permission.value = false; void release(); emit('busy', false); }
onUnmounted(() => { voiceProgress?.finish(); disposed = true; attempt++; chunks = []; void release(); emit('busy', false); });
</script>
<template>
    <details class="voice-input" :aria-busy="processing || recording">
        <summary>Локальный голосовой ввод</summary>
        <p>До 15 секунд. Firefly распознает запись локально. Отправка только вручную.</p>
        <p v-if="!supported" class="notice warning">Для микрофона откройте админку через защищённое соединение или localhost.</p>
        <div class="inline-actions">
            <button type="button" :disabled="!supported || processing || !!transcript" @click="recording ? stop() : start()">{{ recording ? 'Остановить и распознать' : 'Записать голос' }}</button>
            <button v-if="recording || processing" type="button" @click="cancelVoice">Отменить голосовой ввод</button>
        </div>
        <label>Или загрузите монофайл WAV PCM16<input type="file" accept="audio/wav,.wav" :disabled="processing || recording || !!transcript" @change="($event.target as HTMLInputElement).files?.[0] && transcribe(($event.target as HTMLInputElement).files![0])"></label>
        <p v-if="permission">Разрешите доступ к микрофону…</p>
        <p v-else-if="processing">Распознавание…</p>
        <p v-if="recording" role="status">Запись · {{ seconds }} с</p>
        <p v-if="error" role="status">{{ error }}</p>
    </details>
    <div v-if="transcript" class="notice">
        <p role="status">Распознано «{{ transcript }}»</p>
        <div class="inline-actions">
            <button type="button" @click="useTranscript('append')">Добавить к тексту</button>
            <button type="button" @click="useTranscript('replace')">Заменить текст</button>
            <button type="button" @click="useTranscript('discard')">Отбросить запись</button>
        </div>
    </div>
</template>
<style scoped>
.voice-input { margin: 12px 0; min-width: 0; }
.voice-input summary { font-weight: 600; color: var(--green); cursor: pointer; }
.voice-input p { margin: 10px 0; color: var(--sub); font-size: 14px; }
.voice-input input { min-width: 0; max-width: 100%; }
</style>
