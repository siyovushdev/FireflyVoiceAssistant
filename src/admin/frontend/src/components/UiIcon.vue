<script lang="ts">
const paths: Record<string, string> = {
    home: 'M3 10 12 3 21 10V20Q21 21 20 21H15V14H9V21H4Q3 21 3 20Z',
    grid: 'M3 3h7v7H3z M14 3h7v7h-7z M3 14h7v7H3z M14 14h7v7h-7z',
    ai: 'M10 3 Q11 11 19 12 Q11 13 10 21 Q9 13 1 12 Q9 11 10 3Z M19 2v6 M16 5h6 M19 16v5 M16.5 18.5h5',
    settings: 'M4 6h7 M15 6h5 M4 18h3 M11 18h9 M4 12h11 M19 12h1 M15 6a2 2 0 1 1-4 0 2 2 0 1 1 4 0 M11 18a2 2 0 1 1-4 0 2 2 0 1 1 4 0 M19 12a2 2 0 1 1-4 0 2 2 0 1 1 4 0',
    moon: 'M20 15A9 9 0 0 1 9 3a9 9 0 1 0 11 12Z',
    sun: 'M17 12a5 5 0 1 0-10 0 5 5 0 1 0 10 0 M12 2v2 M12 20v2 M2 12h2 M20 12h2 M5 5l1 1M18 18l1 1 M19 5l-1 1 M5 19l1-1',
    plus: 'M5 12h14 M12 5v14',
    right: 'M9 5l7 7-7 7',
    close: 'M6 6l12 12M6 18 18 6',
    mic: 'M9 5a3 3 0 0 1 6 0v7a3 3 0 0 1-6 0z M5 10v2a7 7 0 0 0 14 0v-2 M12 19v3 M9 22h6',
    off: 'M3 3l18 18M2 8q1-1 3-2 M8 5q8-2 14 3 M5 12q2-2 4-2 M14 10q3 .5 5 2 M8 16q3-3 7-1 M12 20h.01',
    light: 'M9 17Q9 15 7 13a7 7 0 1 1 10 0Q15 15 15 17Z M9.5 20h5 M11 22h2 M10 10l2 2 2-2 M12 12v5',
    lamp: 'M8 3h8l4 10H4Z M12 13v8 M7 21h10 M17 13v3',
    fan: 'M14 12a2 2 0 1 1-4 0 2 2 0 1 1 4 0 M12 10C7-1 21 0 18 5L14 11 M14 12C25 7 24 21 19 18L13 14 M12 14C17 25 3 24 6 19L10 13 M10 12C-1 17 0 3 5 6L11 10',
    plug: 'M8 7V2 M16 7V2 M4 7h16 M6 7v5a6 6 0 0 0 12 0V7 M12 18v4',
    ceiling: 'M12 2v5 M4 16a8 8 0 0 1 16 0Z M9 16a3 3 0 0 0 6 0 M2 16h20',
    check: 'M4 12l5 5L20 6',
    clock: 'M21 12a9 9 0 1 0-18 0 9 9 0 1 0 18 0 M12 6v6l4 2',
    star: 'M12 2l3 6 7 1-5 5 1 7-6-3-6 3 1-7-5-5 7-1Z',
    back: 'M20 12H4 M10 6l-6 6 6 6',search: 'M18 10a8 8 0 1 0-16 0 8 8 0 0 0 16 0M16 16l6 6',
    power: 'M12 2v10 M6 5a9 9 0 1 0 12 0',heart: 'M12 21 3 12C-1 6 7 0 12 6 17 0 25 6 21 12Z',
    info: 'M22 12a10 10 0 1 0-20 0 10 10 0 0 0 20 0 M12 11v5 M12 7h.01',
    wifi: 'M2 8q10-8 20 0 M5 12q7-6 14 0 M8 16q4-4 8 0 M12 20h.01',
    warning: 'M12 3 2 21H22Z M12 10v4 M12 17v.1',
    edit: 'M15 5l4 4 M3 21l5-1 13-13-4-4L4 16Z',
    refresh: 'M20 10a8 8 0 1 0-1 7 M20 4v6h-6',
    device: 'M5 3h14v18H5z M10 16h4',
};
</script>
<script setup lang="ts">
defineProps<{ name: string }>();
</script>
<template>
    <svg viewBox="0 0 24 24" :fill="name === 'starFill' ? 'currentColor' : 'none'" stroke="currentColor"
        stroke-width="1.8" stroke-linecap="round" stroke-linejoin="round" aria-hidden="true">
        <path :d="name === 'starFill' ? paths.star : paths[name] ?? paths.device" />
    </svg>
</template>
