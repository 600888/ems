<script setup lang="ts">
import { onMounted, ref, watch } from 'vue'
import { useRouter } from 'vue-router'

import AppIcon from '@/components/common/AppIcon.vue'
import { useDeviceStore } from '@/stores/device'
import type { DeviceNode } from '@/types/domain'

const router = useRouter()
const device = useDeviceStore()
const treeRef = ref()
const keyword = ref('')

// 设备树由 store 异步加载；直接进入子页面时在这里兜底拉取一次
onMounted(() => {
  if (!device.tree.length) device.load()
})

function filterNode(value: string, data: DeviceNode) {
  if (!value) return true
  return data.name.includes(value) || data.code.includes(value)
}

watch(keyword, (value) => {
  treeRef.value?.filter(value)
})

function hasChildren(data: DeviceNode) {
  return Boolean(data.children && data.children.length > 0)
}

function open(data: DeviceNode) {
  device.selectNode(data.id)

  if (data.isDevice) {
    router.push(`/admin/devices/${data.id}/basic`)
    return
  }

  if (data.kind === 'component') {
    router.push(`/admin/hierarchy/${data.id}`)
  }
}

// 自定义箭头直接调用的 node.expand/collapse 是内部模型方法，不触发
// node-expand/node-collapse 事件，必须手动同步 store，否则换路由重建树后展开状态丢失
function toggle(
  data: DeviceNode,
  node: { expanded: boolean; expand: () => void; collapse: () => void },
) {
  if (node.expanded) {
    node.collapse()
    device.collapseNode(data.id)
  } else {
    node.expand()
    device.expandNode(data.id)
  }
}

function onNodeClick(
  data: DeviceNode,
  node: { expanded: boolean; expand: () => void; collapse: () => void },
) {
  // 设备/部件点击选中并跳转详情
  if (data.isDevice || data.kind === 'component') open(data)
  // 有子节点的节点，点击名称等价于点箭头（展开/收起）
  if (hasChildren(data)) toggle(data, node)
}
</script>

<template>
  <aside
    class="workspace-sidebar flex w-[256px] shrink-0 flex-col gap-1 overflow-hidden rounded-[6px] border border-line bg-panel p-[14px]"
  >
    <div class="flex items-center justify-between">
      <h2 class="text-body font-semibold text-ink">设备层级</h2>
      <AppIcon name="list-tree" :size="15" class="text-muted" />
    </div>

    <el-input
      v-model="keyword"
      class="ctl search-input mt-1"
      placeholder="搜索名称或编码"
      clearable
    >
      <template #suffix>
        <AppIcon name="search" :size="14" class="text-subtle" />
      </template>
    </el-input>

    <div class="my-1 h-px w-full bg-line" />

    <div class="min-h-0 flex-1 overflow-y-auto">
      <el-tree
        ref="treeRef"
        class="ems-tree"
        :data="device.tree"
        node-key="id"
        :props="{ label: 'name', children: 'children' }"
        :indent="13"
        :default-expanded-keys="device.expandedIds"
        :current-node-key="device.currentId"
        highlight-current
        :expand-on-click-node="false"
        :filter-node-method="filterNode"
        @node-click="onNodeClick"
        @node-expand="(data: DeviceNode) => device.expandNode(data.id)"
        @node-collapse="(data: DeviceNode) => device.collapseNode(data.id)"
      >
        <template #default="{ node, data }">
          <div class="flex w-full min-w-0 items-center gap-[7px]">
            <button
              v-if="hasChildren(data as DeviceNode)"
              type="button"
              class="flex shrink-0 items-center text-muted"
              @click.stop="toggle(data as DeviceNode, node)"
            >
              <AppIcon :name="node.expanded ? 'chevron-down' : 'chevron-right'" :size="12" />
            </button>
            <span v-else class="w-3 shrink-0" />
            <AppIcon
              :name="(data as DeviceNode).icon"
              :size="13"
              :class="data.id === device.currentId ? 'text-accent' : 'text-muted'"
            />
            <span
              class="truncate text-small"
              :class="data.id === device.currentId ? 'font-semibold text-accent' : 'text-ink'"
            >
              {{ data.name }}
            </span>
            <span v-if="(data as DeviceNode).count" class="ml-auto text-caption text-subtle">
              {{ (data as DeviceNode).count }}
            </span>
          </div>
        </template>
      </el-tree>
    </div>

    <div class="h-px w-full bg-line" />
    <p class="text-caption text-accent">当前范围：{{ device.tree[0]?.name ?? '—' }}</p>
    <p class="text-caption text-muted">站 → 单元 → 设备 → 部件</p>
  </aside>
</template>
