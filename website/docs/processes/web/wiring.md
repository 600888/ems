# 主接线图后端设计

> 对应前台 `/monitor/wiring` 的运行展示页和编辑页。AntV G6 画布通过 `/api/wiring/*` 读写站内共享图纸。已有 Web 库需在启动更新后的服务前补表，见第 6 节。

## 1. 保存一张图意味着什么

采用**站内共享、一图一行、正文为一个 JSON 对象**的方式。管理员在一台电脑上保存后，拥有该站查看权限的值班员可以在另一台电脑上打开同一张图。保存成功即生效，修改原行，删除原行。

借鉴 pen.dev 的文档式编辑体验，用户打开、编辑和保存的是一份完整图纸。EMS 自行定义电气图元、端子和测点引用的含义，不要求兼容 `.pen` 文件。图纸可以脱离 G6 实例重建，服务端无需运行浏览器或加载绘图库。

| 内容 | 归属与用途 |
| --- | --- |
| 图名、图元、分组、接线、显示样式、点位引用 | `ems_web.wiring_diagram.document`。编辑和展示共用一份正文 |
| 站、单元、设备、部件、测点定义 | 读取工程库 `cfg_device` 和 `cfg_point_yc`、`cfg_point_yx`。图纸只引用稳定 ID |
| 实时值、质量、时间、实际分合闸、潮流方向 | 由现有 `/api/monitor/points` 和前端计算提供，不随图保存 |
| 当前图纸 ID、缩放、平移、图层显隐、选区、撤销栈 | 当前用户的界面状态。仅可在本机记住上次打开的图纸 ID，其他状态留在页面内存 |

```mermaid
flowchart LR
    Edit[图元编辑与绑定] -->|整图 JSON| Service[ems-web wiring 模块]
    Service -->|同事务写入| Store[(ems_web 图纸与审计)]
    Service -->|核对归属和类型| Config[(ems 设备与点表)]
    Store -->|读取正文| Service
    Service -->|图纸与绑定诊断| View[G6 运行展示]
    View -->|按设备和类型查询| Monitor[现有监视接口]
    Monitor -->|数值与质量| View
```

图纸属于 Web 展示数据。移动断路器、调整颜色或更换显示点位均不改变现场设备、采集通道或控制策略。保存图纸**不递增**站根 `cfg_device.config_revision`。工程配置变更仍由现有机制递增该值，图纸读取方用它判断何时重新核对绑定。此模块不下发遥控、遥调。

## 2. 一份可往返的 JSON

图纸正文沿用 `frontend/src/domain/wiring.ts` 的 `Drawing`、`SymbolNode`、`Wire` 和 `Binding`，排除仅用于本机演示的 `example` 和 `demo`。服务端接收 JSON 对象，前端不对正文二次字符串化。以下新建请求中的 `document` 就是数据库保存的完整内容。示例中的设备和点号需替换成目标站已有的 ID。

```json
{
  "expected_config_revision": "37",
  "document": {
    "id": "85ae49c4-3a3d-4a6c-9ad1-c2c9004bff8f",
    "name": "10 kV Ⅰ段 · 储能单元 02",
    "nodes": [
      {
        "id": "bus0", "kind": "母线", "name": "10 kV Ⅰ段母线", "label": "10 kV Ⅰ段母线",
        "x": 304, "y": 408, "w": 496, "h": 6, "tone": "accent",
        "bindings": {
          "电压": { "device": "meter-01", "type": "yc", "point": "u-bus-01" }
        }
      },
      {
        "id": "QF102", "kind": "断路器", "name": "储能单元 02 进线断路器", "label": "QF102",
        "x": 304, "y": 488, "w": 48, "h": 64, "tone": "accent",
        "invert": false, "closedColor": "danger", "openColor": "ok",
        "bindings": {
          "状态": { "device": "protection-02", "type": "yx", "point": "qf102-position" }
        }
      },
      {
        "id": "PCS-02", "kind": "PCS", "name": "储能变流器 02", "label": "PCS-02",
        "x": 304, "y": 584, "w": 48, "h": 48, "tone": "accent", "bindings": {}
      },
      {
        "id": "BAT-02", "kind": "电池簇", "name": "储能单元 02", "label": "储能单元 02",
        "x": 304, "y": 682, "w": 44, "h": 54, "tone": "ok",
        "bindings": {
          "SOC": { "device": "bms-02", "type": "yc", "point": "soc-02" },
          "有功": { "device": "pcs-02", "type": "yc", "point": "active-power-02" }
        }
      }
    ],
    "wires": [
      { "id": "w1", "from": "bus0", "to": "QF102", "tone": "accent", "tap": 0 },
      { "id": "w2", "from": "QF102", "to": "PCS-02", "tone": "accent", "flow": "BAT-02" },
      { "id": "w3", "from": "PCS-02", "to": "BAT-02", "tone": "ok", "flow": "BAT-02" }
    ]
  }
}
```

这里有三种不同的 ID。`document.id` 标识一张图，`QF102` 是图内图元 ID，`protection-02 / yx / qf102-position` 指向真实测点。改名和拖动不会改变关联。`w2.flow` 指向图元 `BAT-02`，由该图元的“有功”绑定确定潮流，不能把 `flow` 当作点位 ID 查询。

### 2.1 正文字段与几何约定

接口外层沿用 Web 的 snake_case。`document` 内保留已有字段的拼写，特别是 `closedColor` 和 `openColor`。字段名、图元种类及绑定属性均按白名单解释。

| 对象 | 必填字段 | 约束 |
| --- | --- | --- |
| 图纸 | `id, name, nodes, wires` | 新建时前端生成 UUID，之后不可改。图名去除首尾空白后 1–48 个字符。数组保序，允许无连线 |
| 图元 | `id, kind, name, label, x, y, w, h, tone, bindings` | `name` 是面板名称，`label` 是画布标注，可为空。无绑定写 `{}`。图元和导线共用图内 ID 空间 |
| 图元选填 | `group, horizontal, invert, closedColor, openColor` | `group` 表示同组移动。`horizontal` 为横置开关。开关默认不反转、合闸红色实心、分闸绿色空心 |
| 导线 | `id, from, to, tone` | 两端必须引用本图已有图元。拒绝自连、重复边和悬空端点。允许环网、断开支路以及独立文字 |
| 导线选填 | `horizontal, tap, flow` | 默认上下接入，横向时左右接入。`tap` 是相对母线中心的宽度比例，取值 −0.5 至 0.5，默认 0。`flow` 只允许引用电网、变压器或电池簇 |
| 绑定 | `device, type, point` | 设备 ID、`yc` 或 `yx`、点位 ID。解除绑定时移除属性键，不接受半填对象 |

- 编辑空间固定为 **1216 × 824**。`x, y` 是图元中心，`w, h` 是尺寸，单位为逻辑像素。数字必须有限，尺寸至少为 4，图元主体位于画布内。面板左上角坐标由中心减去半宽、半高得到。
- 展示页通过 `project()` 展开到 1872 宽，`routeWire()` 根据端点和抽头计算折线。保存编辑坐标，禁止把展示投影、终端绝对坐标、G6 的 `parts`、路径或像素图写回。反复预览和保存不得改变布局。
- 颜色限定为 `warn / accent / ok / subtle / ink / danger`。主题负责颜色解析。图元名称和标注按纯文本绘制，拒绝自定义脚本、HTML、任意资源链接、未知字段和重复 JSON 键。
- 图内 ID 和分组 ID 建议为 1–64 位 ASCII 字母、数字、短横线或下划线。设备和点位 ID 沿用工程库的标识规则，区分大小写。`name`、`label` 最长 48 个字符。长度按字符校验，请求限额按 UTF-8 字节校验。
- 沿用普通 JSON 请求 **1 MiB** 上限，包含请求外层。每图 1–1000 个图元、最多 2000 条导线、2000 个绑定。先检查大小和结构，再批量核对工程引用。按这些上限做压测后调整。

### 2.2 绑定属性

| 图元 | 允许的属性 | 点位类型 |
| --- | --- | --- |
| 电网 | 并网有功、并网无功、电网频率、全站 SOC、今日充电量、今日放电量 | 遥测 `yc` |
| 母线 | 电压 | 遥测 `yc` |
| 变压器 | 有功、无功、负载率 | 遥测 `yc` |
| 电池簇 | SOC、有功 | 遥测 `yc` |
| 断路器、隔离开关、指示灯 | 状态 | 遥信 `yx` |
| PCS、光伏阵列、风机、负荷、电表、接地、熔断器、互感器、避雷器、数值 | 数值 | 遥测 `yc` |
| 文本、矩形、圆形 | 无 | `bindings` 必须为空 |

“连接线”是图元库中的绘图工具，仅写入 `wires`。同一个点可以驱动多个图元。校验按 `(device, type, point)` 去重，并保留所有原始字段路径以定位错误。

校验设备归属时，沿 `cfg_device.parent_device_id` 找到当前站根。按 `type` 固定选择 `cfg_point_yc` 或 `cfg_point_yx`，核对 `point_id` 和 `owner_device_id`。部件绑定使用部件自身的 ID，`source_device_id` 只说明由谁采集。禁止按名称、地址或相同点号跨表猜测。

展示沿用 `interpret()` 的单位约定，例如 1150 kW 展示为 1.15 MW，10260 V 展示为 10.26 kV。已知量纲不兼容时拒绝新绑定，缺少单位时提示核对。状态值只接受 0、1 及其布尔等价值，先判断质量，再应用 `invert`。无效信号始终为未知。正有功的箭头从 `to` 指向 `from`，负值反向，零值或不可用时隐藏箭头。仅凭有功为零不能推断断路器分闸。

## 3. 持久化和权限

### 3.1 Web 业务库

在 [Web 业务库](../../common/database/ems-web.md) 增加 `ems_web.wiring_diagram`。采用 InnoDB，复用现有 MySQL 连接池和公共仓储事务。设备库保持原有结构。首期无需按图元拆表，列表只查索引和摘要列，详情按图纸 ID 读取正文。MySQL 驱动的单列结果缓冲区为 64 KiB，仓储在同一事务内按每段 16000 个字符读取，拼接完整后再校验。

| 列 | 类型 | 写入约定 |
| --- | --- | --- |
| `station_device_id` | VARCHAR(64) | 从唯一站根取值，客户端无权指定 |
| `drawing_id` | CHAR(36) | 正文 `id` 的索引列，规范小写 UUID |
| `name` | VARCHAR(48) | 正文 `name` 的列表投影，站内唯一 |
| `document` | JSON | 完整对象，保留数组顺序。禁止存成带转义符的 JSON 字符串 |
| `created_by, updated_by` | VARCHAR(64) | 服务端从当前主体取用户 ID |
| `created_at, updated_at` | DATETIME(3) | 服务端 UTC 时间，接口输出 RFC 3339 |

主键为 `(station_device_id, drawing_id)`，唯一键为 `(station_device_id, name)`，列表索引为 `(station_device_id, updated_at, drawing_id)`。稳定 ID 用二进制排序规则，图名按去除首尾空白后的精确值判重。所有详情、写入和删除条件均带站根与图纸 ID。

`document` 是内容来源。服务端从校验后的正文提取 ID 和名称，同一条 SQL 写入对应列，禁止单独更新图名列。读回时核对列与正文，发现不一致返回 `wiring_document_corrupt`，留给运维排查。禁止用空图或示例覆盖损坏数据。

### 3.2 谁可以打开和修改

首期按**全站共享**设计。接线图可能包含主变容量、母线名称和手写文字，即使去掉绑定也可能泄露未授权区域。因此先检查站根访问范围，再查图纸，列表和详情执行相同的规则。

| 操作 | 复用权限 | 资源范围 |
| --- | --- | --- |
| 列表、详情、运行展示 | `monitor.read` | 当前站整站访问权 |
| 新建、校验、修改、删除 | `monitor.read` 和 `device.write` | 当前站整站访问权，现有角色中为管理员 |
| 实时点位 | 监视模块自身鉴权 | 仍逐设备检查范围和点位归属 |

通过 `DeviceRequest` 复核当前完整会话，调用 `req.device(station_id)` 核对整站范围。仅能看到导航祖先的账号不获得整站图纸。默认不向局部授权用户返回图名、数量、绑定或正文。前端根据服务端返回的 `can_edit` 展示编辑入口，所有写接口独立鉴权。

## 4. HTTP 契约

遵循 [Web 请求约定](device/api.md)。下表均为固定路径的 `POST application/json`，携带会话 Cookie 与 `X-CSRF-Token`。服务端从会话和实际工程确定站根。成功返回 `data` 与 `meta`，`meta.request_id` 供跟踪，`meta.config_revision` 是当前工程站根的十进制字符串。所有响应禁止缓存。

| 路径 | 请求体字段 | 成功结果 |
| --- | --- | --- |
| `/api/wiring/list` | `page, page_size`，从 1 起，默认 20，最大 100 | 200，图纸摘要、总数、分页和 `can_edit`。按更新时间降序、图纸 ID 升序排列 |
| `/api/wiring/detail` | `drawing_id` | 200，完整图纸、`edit_token`、`can_edit`、更新时间及 `issues` |
| `/api/wiring/validate` | `document, expected_config_revision` | 200，`valid, issues`。只执行结构与绑定检查，不写库，不预留名称 |
| `/api/wiring/save` | `document, expected_config_revision`，更新必带 `expected_edit_token` | 首次创建 201，更新 200。返回与详情相同的规范正文和新令牌 |
| `/api/wiring/delete` | `drawing_id, expected_edit_token` | 200，`drawing_id, deleted: true`。仅删除当前图纸，设备及点表保持原样 |

**列表响应示例**

```json
{
  "data": {
    "station_device_id": "station-01",
    "can_edit": true,
    "page": 1,
    "page_size": 20,
    "total": 1,
    "items": [
      {
        "drawing_id": "85ae49c4-3a3d-4a6c-9ad1-c2c9004bff8f",
        "name": "10 kV Ⅰ段 · 储能单元 02",
        "updated_at": "2026-12-19T09:42:00.123Z"
      }
    ]
  },
  "meta": { "request_id": "req-list", "config_revision": "37" }
}
```

**详情请求示例**

```json
{ "drawing_id": "85ae49c4-3a3d-4a6c-9ad1-c2c9004bff8f" }
```

详情和保存成功的 `data` 固定包含 `station_device_id, document, can_edit, edit_token, updated_at, issues`。`document` 与第 2 节对象同形。`edit_token` 为服务端计算的 64 个十六进制字符，只读用户取得 `null`。正常时 `issues` 为 `[]`。改名时修改 `document.name`，带上原详情中的 `edit_token` 作为 `expected_edit_token` 后整图保存。

**删除请求示例**

```json
{
  "drawing_id": "85ae49c4-3a3d-4a6c-9ad1-c2c9004bff8f",
  "expected_edit_token": "a8e4c910af13cb49d775042bff02f89d34cbe948ba60e6fc0c879a1d65cd0172"
}
```

删除仅需核对当前图纸、编辑令牌及权限。即使工程点表已更换，管理员仍可删除旧图。删除图纸不会提交任何工程配置变更。

**校验结果示例**

```json
{
  "data": {
    "valid": false,
    "issues": [
      {
        "severity": "error",
        "reason": "wiring_point_unresolved",
        "path": "/nodes/1/bindings/状态/point",
        "node_id": "QF102"
      }
    ]
  },
  "meta": { "request_id": "req-check", "config_revision": "37" }
}
```

`path` 为相对正文根节点的 JSON Pointer，数组从 0 起，前端按 `node_id` 或 `wire_id` 定位对应对象。校验接口收集业务问题，存在 `error` 时 `valid=false`。保存接口必须重新检查，存在错误返回 422，并在 `error.details` 放置相同结构的问题数组。设备或点位已停用、潮流来源尚未绑定有功属于 `warning`，可保存。未配置任何绑定的纯绘图也可保存。

### 4.1 保存与并发修改

```mermaid
sequenceDiagram
    participant UI as 编辑页
    participant W as WiringService
    participant DB as 同连接事务
    UI->>W: 提交完整 document 和并发条件
    W->>W: 检查大小、字段、几何和引用
    W->>DB: 复核身份，锁站根，检查整站权限
    W->>DB: 核对工程修订值并锁定目标图纸
    alt 并发条件不符
        W-->>UI: 409，保留本地编辑内容
    else 满足条件
        W->>DB: 批量核对设备和点位
        W->>DB: 写入正文和审计，复核会话并提交
        DB-->>W: 提交成功
        W-->>UI: 返回规范图纸、edit_token 和诊断
    end
```

1. 进入数据库前检查请求信封、文档大小、字段、ID 集合和图内引用。拒绝重复键需要在解析原始 JSON 时完成，单靠解析后的对象无法识别。
2. 在同一连接、同一事务内，沿用用户 → 会话 → 工程站根 → 图纸的锁顺序。首期复用 `DeviceRequest`，读操作共享锁，写操作独占锁，图纸更新和删除使用 `FOR UPDATE`。大对象解析及实时查询不占用写锁。
3. 新建请求省略 `expected_edit_token`，只能执行 INSERT。已有 ID 或站内同名返回 409。带令牌时只能更新已有行，行已删除则返回 404，禁止自动重建。唯一约束处理并发新建竞态。
4. 沿用[用户模块的编辑冲突处理](user/backend.md)，使用已有密钥及摘要函数，对固定用途前缀、站根 ID 和规范化正文计算 `edit_token`。统一对象键序、数字表示与可选字段，数组保序。锁行后按相同规则计算并比较。令牌不入表，不依赖时间戳精度，不参与设备热加载。
5. `expected_config_revision` 只保护编辑时看到的工程引用。取打开图纸时的 `meta.config_revision`，新建取列表中的值。工程变化返回 `config_revision_mismatch`，重新读设备树和点表、逐项校验后由用户再次保存。不得用后台轮询拿到的修订值静默替换编辑基线。
6. 对去重后的设备和点号分批查询，使用固定表映射和参数化条件。写正文和 `ems_web.audit_log`，记录动作、用户、站、图纸 ID、图元数、连线数、绑定数及请求 ID。审计不保留正文、令牌或实时值。审计失败不提交。经 `req.finish()` 复核会话和提交，图纸仓储写入不设置设备工程变更标志。

### 4.2 失败与恢复

| HTTP / reason | 客户端处理 |
| --- | --- |
| 400 `unknown_field`、`invalid_json_or_field_type`，413 `json_size` | 修正字段或压缩图纸规模，禁止静默丢弃图元 |
| 401 会话失效，403 权限或 CSRF 不满足 | 停止轮询，清理已失权的画面和样本，沿用全局会话处理 |
| 404 `wiring_not_found` 或资源不可见 | 刷新列表，不展示该资源的缓存正文 |
| 409 `wiring_id_conflict`、`wiring_name_conflict` | 按 ID 核对已有内容，或提示更名。禁止覆盖同名图 |
| 409 `edit_conflict` | 保留当前编辑，允许重新打开服务端内容或使用新 ID 和新名称另存 |
| 409 `config_revision_mismatch` | 保留图纸，重新核验设备和点位，展示差异 |
| 422 `wiring_invalid` | 按 `error.details` 定位图元、连线或绑定 |
| 503 仓储、审计或结构不可用，504 超时 | 显示服务状态，检查 `error.effect` 后决定是否重新读取 |

遇到网络断开、提交超时或 `effect=Unknown`，前端先按原图纸 ID 查详情。正文与提交内容一致时可确认当前内容已经存在。正文不同则提示核对；新建未查到时复用原 ID 再试。删除后核对列表和可见范围，不能把失权当作删除成功。任何情况下都不无条件重放覆盖写。

## 5. 接入现有前端

| 位置 | 调整 |
| --- | --- |
| `frontend/src/api/wiring.ts` | 新增五个请求函数。沿用 `requestResponse` 读取 `data` 和 `meta`，保留工程修订值及冲突详情 |
| `frontend/src/domain/wiring.ts` | 定义前后端转换函数。提交时仅选取持久化字段；读取时补 `example=false`。保留图元与导线数组顺序、分组、颜色、反转和抽头 |
| `frontend/src/composables/useDrawing.ts` | 用列表、详情和保存接口替代 `localStorage` 正文读写。编辑时保留打开时的并发条件，只有保存成功后清除未保存标记 |
| `WiringView.vue`、`WiringInspector.vue` | 根据 `can_edit` 显示操作。校验结果定位到图元和属性，删除前确认图名，预览不写库 |
| `useWiringData.ts`、`WiringCanvas.vue` | 保留设备树、实时读数和 G6 渲染。对失效绑定停止取值，切图时取消旧订阅并丢弃迟到结果 |

### 打开与刷新

1. 进入页面先查列表，优先打开本机上次选中且仍然可见的图纸，否则打开第一页首项。空列表显示空状态和有权限的创建入口。服务异常时展示错误与重试，不以示例冒充站端图纸。
2. 详情读取时核对当前工程引用。原设备或点位已删除、归属改变时，仍返回有权限查看的图形及 `issues`，在修复前显示未知。编辑者可重新选点或解除绑定。保存时拒绝仍然失效的引用。实时库离线不阻止图纸的打开和保存。
3. 运行页沿用现有每轮结束后 3 秒的实时查询，按设备与 `yc/yx` 分组分页，最多四组并行。质量不是 `good`、样本缺失或读请求失败时清掉对应旧值，不沿用最后一次合闸状态。图纸正文不参与这轮轮询。
4. 运行页切回前台、手动刷新及定期刷新列表时检查当前图纸的 `updated_at` 和工程 `config_revision`。建议列表间隔 30 秒。任一变化重新读详情，重建订阅。当前页找不到图纸时按 ID 查详情，避免把分页变化误判为删除。时间戳仅作刷新提示，手动刷新总是重新取详情。编辑页及预览页只提示外部变化，不覆盖本地操作。
5. 接线图使用 `monitorApi.pointsResponse` 读取监视响应的 `meta.config_revision`，原有 `monitorApi.points` 继续只返回 `data`。每批样本与打开图纸时的工程修订值比对，发现不一致立即丢弃整批、清空旧值并重新核验绑定。编辑中的图纸暂停取值并提示检查，防止清空工程后同 ID 的新点位短暂显示在旧图上。

### 本机旧图纸

保留 `ems.wiring.<user_id>` 原数据。仅在用户主动选择“导入本机图纸”后读取该账号的 `items`，展示待导入的图名、目标站和绑定问题。确认后每张图生成新的 UUID，图内 ID 和连线引用不变。逐张调用校验和新建接口，报告成功与失败。未获得整站编辑权限时不提供共享导入。

无论 `example` 的值如何，都剔除顶层 `example` 和每个节点的 `demo`。现有前端首次绑定真实点位后仍可能保留节点示例数值。内置示例仅允许显式作为空白接线模板使用，清除示例值后再绑定。导入失败、冲突或用户取消时保留本机原件，禁止启动时自动上传。

### 整站清空与点表变更

现有 `/api/device-management/clear` 会保留站根 ID。清空确认页显示站内图纸总数，清空时保留几何布局、撤除原设备的 `bindings`，与清空操作同事务写入并审计。原工程修订值随清空操作失效。这样即使重新导入时复用点号，旧图也不会自动显示新设备的读数。清空响应及对应审计中的 `detached_drawings` 表示实际解除绑定的图纸数。

普通点表变更不改图纸正文。重新检查时严格匹配设备、类型、点号及单位。稳定 ID 被原样复用于另一个物理量时，仅靠三个 ID 无法识别语义变化，点表维护应避免复用已改变含义的 ID。

## 6. 部署与验收

新建 Web 库执行 `ems-db --database ems_web init`。已有 Web 库缺少图纸表时，默认由[守护进程](../index.md#守护进程启动)在启动 Web 前补建。独立运行 Web 或需要手工部署时，可在 `backend/python` 的项目环境内执行以下命令。

```bash
ems-db --database ems_web ensure-wiring
ems-db --database ems_web check
```

补表命令要求已有 `auth_user`，只创建缺失的图纸表和索引。运行账号需要该表的查询、新增、更新和删除权限。部署后检查 `/health/ready`。缺表时服务拒绝就绪。

### 实现位置

1. **公共仓储。** 在 `backend/python/web_db/models/` 注册图纸模型，同步既有 `backend/python/web_db/migrations/versions/initial_schema.py`、导出的 `backend/data/mysql/ems_web.sql`、Web 库结构检查、测试建表和[数据库说明](../../common/database/ems-web.md)。通过 `MySqlDatabaseContext` 注入图纸仓储，提供摘要分页、详情、锁行、插入、更新和删除。
2. **Web 模块。** 在 `backend/src/web/modules/wiring/` 实现请求编解码、文档校验、绑定核验和服务编排。在 `app/module_registry.cpp` 注册固定路径，`app/web_application.cpp` 显式分派到 wiring，接入现有业务线程池和请求期限。同步 Web 构建清单与就绪检查。
3. **前端替换与联调。** 先验证跨账号读取和权限，再切换编辑保存入口，最后接入本机导入、整站清空提示和失效绑定修复。保留现有编辑器内部撤销、重做和预览。

| 验收场景 | 通过条件 |
| --- | --- |
| JSON 往返 | 第 2 节样例配套四个测试点，创建、读取、改名、再次保存，正文语义一致。G6 编辑与展示多次切换后坐标、抽头、反转和颜色不漂移 |
| 多人访问 | 管理员保存后，另一浏览器的整站观察员可查看但不能改图。仅有单元权限的用户无法枚举图名或按 ID 读取正文 |
| 并发 | 两人从同一详情开始，先写成功，后写返回 409。删除后使用旧令牌保存不能复活图纸。重复新建不产生两张同 ID 图 |
| 数据校验 | 错误端点、重复 ID、非法颜色、越界抽头、错误归属、跨类型绑定、控制点和超限请求均被拒绝，错误定位到具体字段 |
| 工程联动 | 仅改图时站根修订值不变。工程改点后旧编辑被拦截，已打开图纸显示诊断。清空后复用设备 ID 不恢复原绑定 |
| 故障 | 模拟实时库离线、过期信号、审计失败和提交结果未知。图纸仍可在实时库离线时编辑；审计失败不产生业务写入；超时不盲目重试 |
| 本机迁移 | 显式导入后无 `demo`、实时值、选区、历史操作或 G6 绘制对象。原浏览器图纸保留，账号间不串图 |
