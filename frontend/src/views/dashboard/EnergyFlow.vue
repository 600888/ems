<script setup lang="ts">
import { computed } from 'vue'
import { branches, labels, formatValue, flowState, type Readings } from '@/domain/dashboard'
import equipment from '@/assets/energy-equipment.png'

const props = defineProps<{ readings: Readings; paused: boolean }>()

const nodes = computed(() =>
  branches.map((key, i) => {
    const power = props.readings[key]
    const { direction, state, duration } = flowState(key, power)
    const magnitude = Math.abs(power ?? 0)
    return {
      key,
      label: labels[key],
      state,
      direction,
      duration,
      value:
        power == null ? '—' : magnitude > 0 && magnitude < 0.005 ? '<0.01' : formatValue(magnitude),
      x: i % 2 ? 773 : 127,
      y: i > 1 ? 384 : 144,
      angle: [-159.62, -20.38, 159.62, 20.38][i],
      size: [198, 180, 188, 190][i],
      offset: [148, 148, 145, 144][i],
      detail: [
        '装机 ' + formatValue(props.readings.installed) + ' MW',
        '频率 ' + formatValue(props.readings.frequency) + ' Hz',
        'SOC ' + formatValue(props.readings.soc, 1) + '%',
        '峰值 ' + formatValue(props.readings.peak) + ' MW',
      ][i],
    }
  }),
)
</script>

<template>
  <div class="flow-area" :class="{ paused }">
    <div class="flow-scene">
      <svg class="network" viewBox="0 0 900 480" aria-hidden="true">
        <defs>
          <linearGradient id="bus-fill" x2="0" y2="1">
            <stop stop-color="var(--c-iconbox)" />
            <stop offset="1" stop-color="var(--c-sidebox)" />
          </linearGradient>
          <pattern id="floor" width="112" height="42" patternUnits="userSpaceOnUse">
            <path
              d="M0 21L56 0L112 21L56 42Z"
              fill="none"
              stroke="var(--c-muted)"
              stroke-opacity=".12"
            />
          </pattern>
          <radialGradient id="fade">
            <stop stop-color="white" />
            <stop offset="1" stop-color="black" />
          </radialGradient>
          <mask id="ground"><rect width="900" height="480" fill="url(#fade)" /></mask>
          <linearGradient id="arrow-edges">
            <stop stop-color="black" />
            <stop offset=".14" stop-color="white" />
            <stop offset=".86" stop-color="white" />
            <stop offset="1" stop-color="black" />
          </linearGradient>
          <mask id="arrows" maskUnits="userSpaceOnUse" x="0" y="0" width="126" height="30">
            <rect width="126" height="30" fill="url(#arrow-edges)" />
          </mask>
        </defs>
        <rect width="900" height="480" fill="url(#floor)" mask="url(#ground)" />
        <g
          v-for="node in nodes"
          :key="node.key"
          :style="{ color: 'var(--' + node.key + ')' }"
          :data-branch="node.key"
          :data-direction="node.direction"
        >
          <g
            :transform="'translate(450 264) rotate(' + node.angle + ')'"
            :class="{ inactive: node.direction === 'idle' }"
          >
            <path d="M0 0H345" stroke="var(--c-bg)" stroke-width="20" />
            <path d="M0 0H345" stroke="currentColor" stroke-opacity=".26" stroke-width="15" />
            <path d="M0 0H345" stroke="currentColor" stroke-width="3.5" />
            <g
              v-if="node.direction !== 'idle'"
              :transform="node.direction === 'in' ? 'translate(346 0) scale(-1 1)' : undefined"
            >
              <svg x="110" y="-15" width="126" height="30" overflow="hidden">
                <g mask="url(#arrows)">
                  <g class="moving" :style="{ animationDuration: node.duration + 's' }">
                    <path
                      v-for="n in 4"
                      :key="n"
                      :transform="'translate(' + (n * 42 - 63) + ' 15)'"
                      d="M-11 -10L11 0L-11 10L-6 0Z"
                      fill="currentColor"
                      stroke="var(--c-sidebox)"
                      stroke-width="4"
                      stroke-linejoin="round"
                      paint-order="stroke"
                    />
                  </g>
                </g>
              </svg>
            </g>
          </g>
        </g>
        <g
          v-for="(node, i) in nodes"
          :key="node.label"
          :transform="'translate(' + node.x + ' ' + node.y + ')'"
          :style="{ color: 'var(--' + node.key + ')' }"
        >
          <ellipse
            cy="6"
            rx="106"
            ry="39"
            fill="var(--c-sidebox)"
            stroke="currentColor"
            stroke-opacity=".6"
          />
          <ellipse rx="106" ry="39" fill="url(#bus-fill)" stroke="currentColor" stroke-width="2" />
          <ellipse
            rx="96"
            ry="33"
            fill="currentColor"
            fill-opacity=".1"
            stroke="currentColor"
            stroke-opacity=".35"
          />
          <svg
            :x="-node.size / 2"
            :y="-node.offset"
            :width="node.size"
            :height="node.size"
            :viewBox="(i % 2) + ' ' + (i > 1 ? 1 : 0) + ' 1 1'"
            overflow="hidden"
          >
            <image :href="equipment" width="2" height="2" preserveAspectRatio="none" />
          </svg>
        </g>
        <g transform="translate(450 264)" fill="var(--c-sidebox)" stroke="var(--c-accent)">
          <ellipse rx="108" ry="76" stroke-dasharray="4 6" stroke-opacity=".6" />
          <ellipse cy="4" rx="95" ry="67" stroke-width="2" />
          <ellipse cy="-2" rx="95" ry="67" stroke-width="3" />
          <ellipse cy="-9" rx="95" ry="67" stroke-width="2" fill="url(#bus-fill)" />
          <ellipse cy="-9" rx="88" ry="61" fill="none" stroke-opacity=".4" />
          <g text-anchor="middle" stroke="none">
            <text y="-9" font-size="27" font-weight="600" fill="var(--c-ink)">
              {{ formatValue(readings.voltage) }} kV
            </text>
            <text y="20" font-size="17" fill="var(--c-accent)">交流母线</text>
          </g>
        </g>
      </svg>
      <div
        v-for="node in nodes"
        :key="node.key"
        :class="['reading', node.key]"
        :style="{ '--tone': 'var(--' + node.key + ')' }"
      >
        <div>
          <b>{{ node.label }}</b>
          <span>{{ node.state }}</span>
        </div>
        <div class="power">
          <strong>{{ node.value }}</strong>
          MW
        </div>
        <small>{{ node.detail }}</small>
      </div>
      <span class="sr-only">交流母线 {{ formatValue(readings.voltage) }} kV</span>
    </div>
  </div>
</template>

<style scoped>
.flow-area {
  flex: 1;
  min-height: 0;
  display: grid;
  place-items: center;
  container-type: size;
}
.flow-scene {
  position: relative;
  width: min(100cqw, 270cqh);
  aspect-ratio: 2.7;
  font-variant-numeric: tabular-nums;
  container-type: inline-size;
}
.network {
  position: absolute;
  inset: 0;
  margin: auto;
  height: 100%;
  width: 70%;
}
.inactive {
  color: var(--c-subtle);
  opacity: 0.55;
}
.moving {
  animation: current-flow linear infinite;
}
@keyframes current-flow {
  to {
    transform: translateX(42px);
  }
}
.paused .moving {
  animation: none;
}
.reading {
  position: absolute;
  left: 3%;
  top: 10%;
  font-size: clamp(13px, 1.56cqw, 21px);
  font-weight: 500;
}
.grid,
.load {
  left: auto;
  right: 2%;
  width: 13%;
}
.storage,
.load {
  top: 60%;
}
.reading span {
  color: var(--tone);
  font-size: 0.86em;
  border-left: 1px solid var(--c-line);
  padding-left: 0.85em;
  margin-left: 0.85em;
}
.power,
small {
  white-space: nowrap;
  color: var(--c-muted);
  font-size: 0.81em;
}
.power {
  display: flex;
  align-items: baseline;
  gap: 0.6em;
  margin: 0.25em 0;
}
strong {
  color: var(--tone);
  font-size: 2.45em;
  line-height: 1.26;
  font-weight: 600;
}
@container (max-width:720px) {
  .flow-scene {
    width: 100%;
    aspect-ratio: auto;
    height: 100%;
  }
  .network {
    width: 100%;
    height: calc(100% - 170px);
  }
  .reading {
    top: 2%;
    left: 5%;
    font-size: 15px;
  }
  .grid,
  .load {
    left: auto;
    right: 5%;
    width: auto;
    text-align: right;
  }
  .grid .power,
  .load .power {
    justify-content: end;
  }
  .storage,
  .load {
    top: auto;
    bottom: 3%;
  }
  .power {
    margin: 0;
  }
  strong {
    font-size: 2em;
  }
}
</style>
