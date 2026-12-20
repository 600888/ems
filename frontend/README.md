# EMS Web 前端

Vue、TypeScript、Pinia 与 Element Plus 实现的站端管理和设备监视界面。页面使用真实 C++ Web API，后台各页面共享统一标题栏。

## 开发与验证

在 `frontend` 目录执行：

```powershell
Copy-Item .env.example .env.local
npm install
npm run dev
npm run build
npm test
```

默认访问 `http://127.0.0.1:5173`（也可使用 `http://localhost:5173`），Vite 将 `/api` 代理到 `.env.local` 中的 `EMS_API_TARGET`（默认 `http://127.0.0.1:8080`），保留原始 Origin。后端 `conf/web.json` 的 `allowed_origins` 已列入这两个开发地址；使用其他域名或端口时同步修改精确允许列表，并重启 Web 使配置生效。

`EMS_IDENTITY_MOCK=false` 是真实对接模式。仅身份界面演示可显式改成 `true`，演示账号见 `.env.example`；设备管理与监视没有模拟数据回退，生产构建不挂载模拟身份服务。

## 首页 · 运行概览

拥有整站监视权限的用户登录后进入 `/monitor/dashboard`。设备监视仍使用 `/monitor/overview`。首页每轮调用一次 [`POST /api/monitor/dashboard`](../website/docs/processes/web/dashboard.md)，结束 3 秒后刷新。仅在测点设置中选择设备时分页读取该设备的遥测。功率曲线按 5 分钟间隔查询历史数据，活动告警显示最新 3 条，分别需要历史和告警读取权限。

后端按全站设备和部件遥测的语义编码、编码或名称自动匹配。每项指标取一个汇总点，存在多个候选时需要手动指定。默认功率约定如下。

| 支路 | 编码 | 正值 | 负值 |
| --- | --- | --- | --- |
| 光伏 | `pv_power` | 发电 | 反送 |
| 电网 | `grid_power` | 购电 | 上网 |
| 储能 | `storage_power` | 放电 | 充电 |
| 负载 | `load_power` | 用电 | 回馈 |

自动匹配“并网有功”时沿用主接线图送出为正的约定，换算为首页符号。若现场编码或方向不同，在「测点设置」中为每个指标选择全站汇总遥测，按需勾选「反转测点正负号」。手动选择优先，清除设备选择恢复自动匹配。设置按账号、站点保存在当前浏览器，不写入站端。功率支持 W、kW、MW，电量支持 Wh、kWh、MWh。未匹配、过期或质量无效的读数显示为“—”，对应线路和零功率线路均不显示移动箭头。

可在右上角切换「午间演示」或「傍晚演示」查看画板 48、49 的示例数据。演示不会修改站端，刷新即返回实时监视。流向图标题旁可暂停或播放动画，系统开启减少动态效果时默认暂停。

## 主接线图

从前台导航进入「主接线图」（`/monitor/wiring`），需要设备监视读取权限和整站范围，编辑还需要设备写权限。运行页和编辑页共用 AntV G6 画布。运行页可切换图层、缩放或全屏查看。空站可新建空白图或使用不含示例读数的储能站模板。

点击「编辑接线图」修改当前图纸，或从图名下拉菜单新建空白图纸。拖入图元后，选择「连接线」并依次点击两个图元。按住空格可平移画布，按住 Shift 点击可多选。右侧可修改尺寸、选择设备和点位、设置遥信分合闸映射。预览可返回编辑，保存后进入运行视图。图纸和绑定通过 `/api/wiring/save` 以 JSON 存入 `ems_web.wiring_diagram`，保存后站内共享。发生编辑冲突时可另存或重新打开。

原有浏览器图纸可通过「导入本机图纸」逐张校验、确认，保留本机原件。测点通过 `/api/monitor/points` 分页读取，每轮完成后间隔 3 秒刷新。无效、过期和缺失数据以「—」或未知开关符号显示。界面只读取遥测、遥信，不发送设备控制命令。

## 字体与字号

全站字体族、字号和正文/表格行距统一在 `src/styles/typography.css` 中维护。默认正文与表格正文为 14px，表头与次要文字为 13px，辅助标注为 12px；表格继续使用紧凑行高。

- 调整全站正文：修改 `--font-size-body`，表格和常规控件默认随之变化。
- 单独调整表格：修改 `--font-size-table` 和 `--font-size-table-head`。
- 调整字体族：修改 `--font-family-sans` 和 `--font-family-mono`，Element Plus 同步使用。
- 页面按用途使用 `text-body`、`text-small`、`text-caption`、`text-section`、`text-title` 等语义类；表格使用 `text-table` / `text-table-head`，表单使用 `text-control` / `text-label`，避免在页面写死像素字号。

## 页面滚动布局

后台与设备监视统一使用 `src/styles/layout.css`：顶部栏和后台导航保持固定，右侧 `workspace-scroll` 是页面纵向滚动容器。正文随内容自然撑开，表格仅保留横向滚动。设备页使用 `device-workspace` / `workspace-content`，左侧 `workspace-sidebar` 设备树吸附在可视区内，超长树节点单独滚动；抽屉与选择器保留自身的滚动行为。

后台工作区顶部使用 `AdminPageHeader` 展示当前路由 `meta.title` 与 `meta.description`，统一呈现页面名称、用途说明和模块图标。标题栏保持可见，正文在下方滚动；设备树可用高度会扣除标题栏高度。

页面级刷新、新建、保存授权等操作通过 `AdminPageActions` 放在标题栏右侧，窄屏下排列在标题下方；查询、重置、行操作和表单提交保留在对应内容区域。`AdminPageActions` 使用 Teleport 保留页面自身的事件处理与权限控制，路由卸载时同步移除按钮。

## 后端配置

从 `backend` 目录启动已构建的 `ems-web --config conf/web.json`。需要先按仓库数据库和身份文档初始化 MySQL 表、身份密钥及管理员；Web 启动不自动建表。数据库连接配置使用 `database_config` 或现有 `EMS_MYSQL_*` 环境变量，身份密钥使用 `identity_key_file` 或 `EMS_WEB_EDIT_KEY_FILE`。

生产部署可在 Web 配置中把 `document_root` 指向 `frontend/dist` 的绝对路径。已知前端页面支持直接访问和刷新，未知 API 仍返回 JSON 404。外部访问须按 Web 配置要求使用 TLS 代理和安全 Cookie。

实时读取需要 `realtime_config` 指向与采集进程一致的实时库配置，`realtime_scope_code` 与采集进程作用域一致。历史查询需要现有历史目录、已编译的 TDengine 驱动和 `EMS_TAOS_HOST`、`EMS_TAOS_PORT`、`EMS_TAOS_USER`、`EMS_TAOS_PASSWORD`、`EMS_TAOS_DATABASE` 配置。凭据不写入前端。

## 已对接功能

- 身份：登录、会话、个人资料、密码、角色、用户权限和登录策略。
- 工程：设备树及档案、设备和部件创建修改删除、全局通信通道、设备绑定、四张点表、固有语义映射、型号模板应用和配置检查。
- 导入：CSV/XLSX 上传、持久任务和分页预览、行修正与确认、校验及应用；整站 ZIP 导入生成分设备任务，进入点表导入页继续确认。
- 监视：实时遥测和遥信、真实采样质量与更新时间、分页；历史曲线和 CSV 导出。
- 运维：审计日志和 Web 系统指标。

告警中心已按设计图实现实时列表、历史查询、设备范围筛选、生命周期详情、单条/批量确认、CSV 导出及只读/断线/未知结果反馈。共用主题、设备树、指标卡、按钮、页签、面板与表单组件；窄屏使用告警卡片和抽屉设备选择。入口为 `/alarms`，历史视图为 `/alarms?view=history`。

告警后端尚未实现，页面会明确提示服务未接通，不回退模拟数据或伪造确认结果。[告警接口约定](docs/alarm-api.md) 列出待对接接口与服务端授权、审计、并发要求。

## 前台策略配置

从「能量管理」进入 `/monitor/strategy`。本地模式显示计划曲线和手动模式，远程模式显示 AGC / AVC、虚拟电厂和其他调度。AGC 有功和 AVC 无功分别配置、绘图和保存。浏览模式切换不会转移控制权。

默认使用 `ems-web` 读取配置和 `ems-strategy` 运行状态，详见[策略接口约定](docs/strategy-api.md)。仅在 Vite 开发环境中，登录后访问 [AGC 演示](http://127.0.0.1:5173/monitor/strategy?demo=1&mode=remote&grid=agc) 或 [AVC 演示](http://127.0.0.1:5173/monitor/strategy?demo=1&mode=remote&grid=avc) 可显式启用内存示例。可按 `.env.example` 开启身份演示。示例使用固定时钟，离开页面或重新加载浏览器后清空，不向设备下发指令。

## 功率控制

入口为 `/monitor/power`。需量控制和防逆流沿用站端策略查询和分项保存接口，原能量管理链接自动跳转并保留调度域。无并网功率调节数据时默认展示需量控制。

八个页签都通过站端接口读取配置和运行状态。电表、额定功率、急停输入与通信状态按[调度域绑定](../website/docs/processes/strategy/index.md)提供，缺测显示为空。访问[功率控制开发演示](http://127.0.0.1:5173/monitor/power?demo=1) 可在 Vite 开发模式下体验全部八个页签。演示修改仅保留在当前页面内存中，不写入站端。

页面入口置于 `src/views`，功能组件置于 `src/components`，业务计算和校验置于 `src/domain`，组合式逻辑置于 `src/composables`，接口请求置于 `src/api`，类型定义置于 `src/types`，独立样式置于 `src/styles`，图片置于 `src/assets`。页面与组件目录只存放 Vue 单文件组件。

## 配置与数据规则

配置保存即生效，不使用草稿、发布或配置版本。写请求携带读取表单时的站根 `config_revision`；冲突要求重新加载，不自动覆盖。新建设备、通道和点位默认停用，补齐配置后再启用。消费者比对修订计数后重建运行目录。

实时接口为 `POST /api/monitor/points`；历史接口为 `POST /api/history/query`，支持最多 6 个遥测点、24 小时时间窗口和 10000 行上限。历史按实际时间绘图，超过上限提示截断。无样本显示空值，过期和质量异常不会显示为正常值。实时服务不可用时仍可读取配置点位用于历史查询。

当前验证包含前端构建、API 合约测试、C++ Web 回归测试，以及隔离 SQLite 数据下的真实浏览器保存和刷新回读。实际 MySQL、TDengine、实时库和设备采集链路需在对应服务运行的部署环境联调。

## 清空整站配置

在设备管理工具栏点击“清空整站”，输入当前站编码确认，可同时填写新站名称和编码。清空成功后直接使用“整站导入”加载新配置。该入口仅向拥有全部设备范围及全部工程写权限的用户显示。

操作会删除站内全部下级节点、通道、绑定、四遥点、导入记录及通信统计和状态记录，保留空站入口、账号权限、审计日志、设备类型和型号模板。清空不可撤销；后台在同一事务中检查权限、确认编码和编辑修订号并执行删除，失败时整体回滚。
