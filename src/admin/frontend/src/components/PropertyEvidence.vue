<script setup lang="ts">
import type { PropertyView } from '../adapters/catalog.js';
import { formatTime, formatAge } from '../adapters/catalog.js';
defineProps<{ property: PropertyView }>();
</script>
<template>
    <div class="property" :data-knowledge="property.tone">
        <div class="property-value"><span>{{ property.name }}</span><strong>{{ property.value }}</strong></div>
        <span class="evidence" :class="property.tone"><span class="evidence-dot"></span>{{ property.label }}</span>
        <p v-if="property.tone === 'predicted' && property.lastObserved !== null" class="muted">
            Последнее показание · {{ property.lastObserved }} · {{ formatAge(property.observationAge) }}
        </p>
        <small v-if="property.timestamp">{{ formatTime(property.timestamp) }}<template v-if="property.observationAge !== null && property.tone !== 'predicted'"> · {{ formatAge(property.observationAge) }}</template></small>
    </div>
</template>
<style scoped>
.property { padding: 12px 0; overflow-wrap: anywhere; }
.property + .property { border-color: var(--line); }
.property-value { display: flex; justify-content: space-between; flex-wrap: wrap; gap: 8px; margin-bottom: 4px; font-size: 16px; }
.property-value strong { color: var(--ink); font-weight: 600; }
.property-value span, .property .evidence { color: var(--sub); }
.property .evidence { font-size: 14px; }
.property .confirmed { color: var(--green); }
.property :is(.predicted,.stale) { color: var(--orange); }
.property small { display: block; font-size: 13px; margin-top: 5px; }
</style>
