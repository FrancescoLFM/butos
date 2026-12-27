<!-- <Diagram name="syscall" />: a drawing of diagrams.ts, in the language of the page -->
<script setup lang="ts">
import { computed } from 'vue'
import { useData } from 'vitepress'
import { diagrams, type Text } from './diagrams'

const props = defineProps<{ name: string }>()
const { lang } = useData()
const d = computed(() => diagrams[props.name])
const say = (t?: Text) => (t === undefined ? '' : typeof t === 'string' ? t : t[lang.value === 'it' ? 'it' : 'en'])
</script>

<template>
  <figure class="diagram">
    <!-- Layers, from top to bottom -->
    <div v-if="d.kind === 'flow'" class="flow">
      <template v-for="(row, i) in d.rows" :key="i">
        <div v-if="i > 0" class="arrow" aria-hidden="true">
          <span>{{ d.both ? '↕' : '↓' }}</span><small v-if="row.via">{{ say(row.via) }}</small>
        </div>
        <div class="row" :class="row.tone">
          <span v-if="row.side" class="side">{{ say(row.side) }}</span>
          <div class="boxes">
            <div v-for="(b, j) in row.boxes" :key="j" class="box">
              <b>{{ say(b.name) }}</b><small v-if="b.note">{{ say(b.note) }}</small>
            </div>
          </div>
        </div>
      </template>
    </div>

    <!-- Ranges of addresses or sectors -->
    <div v-else-if="d.kind === 'map'" class="map" :class="{ across: d.across }">
      <div v-for="(r, i) in d.ranges" :key="i" class="range" :class="r.tone" :style="{ '--size': r.size ?? 1 }">
        <code v-if="r.at !== undefined">{{ r.at }}</code>
        <div><b>{{ say(r.name) }}</b><small v-if="r.note">{{ say(r.note) }}</small></div>
      </div>
    </div>

    <!-- States and what leads from one to the other -->
    <svg v-else :viewBox="`0 0 ${d.width} ${d.height}`" role="img" :aria-label="say(d.caption)">
      <defs>
        <marker :id="`tip-${name}`" viewBox="0 0 10 10" refX="9" refY="5" markerWidth="7" markerHeight="7" orient="auto-start-reverse">
          <path d="M0 0 10 5 0 10z" />
        </marker>
      </defs>
      <g v-for="(e, i) in d.edges" :key="`e${i}`">
        <path class="edge" :d="e.path" :marker-end="`url(#tip-${name})`" />
        <text class="label" :x="e.x" :y="e.y" :text-anchor="e.anchor ?? 'middle'">{{ say(e.label) }}</text>
      </g>
      <g v-for="(s, i) in d.states" :key="`s${i}`">
        <rect class="state" :x="s.x - 62" :y="s.y - 20" width="124" height="40" rx="6" />
        <text :x="s.x" :y="s.y + 5" text-anchor="middle">{{ say(s.name) }}</text>
      </g>
    </svg>
    <figcaption>{{ say(d.caption) }}</figcaption>
  </figure>
</template>
