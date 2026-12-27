<!-- A screenshot of public/img, with its caption: <Shot src="xfce.png" alt="...">caption</Shot> -->
<script setup lang="ts">
import { withBase } from 'vitepress'
defineProps<{ src: string; alt: string; width?: number; height?: number }>()
</script>

<template>
  <figure class="shot">
    <img :src="withBase(`/img/${src}`)" :alt="alt" :width="width ?? 1024" :height="height ?? 768" loading="lazy">
    <figcaption v-if="$slots.default"><slot /></figcaption>
  </figure>
</template>
