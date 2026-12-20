# 前台策略配置接口约定

正常入口从工程库读取策略。在页面可见且未编辑、无弹窗和写入时，每 3 秒刷新一次。进程离线时仍可编辑配置，不能接管。

## 请求与响应

共用 [HTTP 客户端](../src/api/http.ts) 的同源会话、CSRF 和错误处理。接口均使用 POST 和 JSON。具体字段见 [Workspace、Settings 和 Change](../src/types/strategy.ts) 及[策略请求实现](../src/api/strategy.ts)。

| 路径 | 请求字段 | 用途 |
| --- | --- | --- |
| `/api/strategy/query` | `domain?` | 不传时返回当前用户有权限的默认调度域 |
| `/api/strategy/configure` | 公共写字段、`kind: "configure"`、`section`、`value` | 仅更新一个配置分项，保存即生效 |
| `/api/strategy/control` | 公共写字段、`kind: "control"`、`source`、`reason`，按来源附加 `manual` 或 `platform` | 显式切换控制来源或更新手动设定 |
| `/api/strategy/intent` | 公共写字段、`kind: "intent"`、`section`、`channel`、`sent_at`，可附加 `power` 或 `periods` | 已授权北向客户端提交心跳或目标 |

公共写字段为 `domain`、`request_id`、`expected_control` 和读取时的站根 `config_revision`。成功响应的 `data` 是完整的当前调度域 `Workspace`，`meta.config_revision` 是字符串。调度域不匹配或缺少必要数据时拒绝使用响应。配置写入沿用站根修订计数，配置并发冲突或控制权已改变时返回 HTTP 409。冲突、超时或操作结果未知时禁止重复提交，重新读取并核实后再操作。

## 功率控制前端对接

功率控制与能量管理共享调度域、权限、轮询和并发检查。需量控制用 `demand`，防逆流用 `export`，仍通过上面的 query 和 configure 读写，切换功率页签不会发起 control 操作。

站端返回的运行数据对应 [PowerReadings](../src/types/power.ts)，位于 `Workspace.power`。配置对应 [PowerSettings](../src/types/power.ts)，各分项放入 `Workspace.settings`。前端只提交当前分项，右侧运行数据以已保存配置为准。旧工程缺失的配置由策略服务补齐，新增开关默认关闭。

| 功能 | 分项 | 说明 |
| --- | --- | --- |
| 并网功率调节 | limits | 电表、取电与馈网限制，功率使用 kW |
| 变压器保护 | overload | 单台或并联变压器配置，容量使用 kVA |
| 备用电策略 | backup | 保护值、补电触发值、补电功率与 K 值 |
| SOC 保护 | socGrid / socIsland | 并网与离网分别保存，百分数范围为 0 至 100 |
| DI 功率调节 | di | 保存前核对触点及联动，另附变更原因 reason |
| 异常策略 | dispatchLoss / lcLoss / loggerLoss | 第三方调度、本地控制器和采集器各自独立 |

`power.capabilities` 返回并网点表计 `gridMeter`、主动补电功率是否已绑定 `socRecharge` 及三种通信来源的绑定状态。并联变压器从 `meters` 排除并网点后选择。以 `%` 填写馈网上限或使用正 K 值需要 `ratedKw`。DI 分项须在请求顶层附上非空 `reason`，接线和动作匹配由服务端校验。

策略进程仅支持并网总有功遥调。离网 SOC 参数可独立保存。急停触发时 EMS 撤销接管并停止遥调，停机及脱扣由现场联锁执行。通信异常策略支持有功降零和保持当前值，LC 仅支持降零。

## 数据语义

- `control` 表示当前控制来源，无接管时为 `null`。本地为 `plan`、`manual`，远程为 `grid`、`vpp`、`dispatch`。浏览页签独立于控制来源。需量控制和防逆流按调度域共用。
- `grid` 下的 `agc` 和 `avc` 分别提供通道、参数、趋势、指令记录。每次只保存一项。AGC 使用 kW，AVC 使用 kvar，无功方向沿用站端约定。偏差为同一时刻实测值减指令值。
- `time` 和采样时间是 Unix 毫秒，`zone` 为 IANA 时区。趋势按时间升序，同一时间只返回一条，缺测为 `null`，零功率为 `0`。
- 计划时段按站端当日分钟数表示，左闭右开，结束时间可为 1440。储能功率放电为正、充电为负，并网点购电为正、上网为负。线性插值只连接相邻时段。CSV 使用 UTF-8 和英文逗号，可带表头 `开始时间,结束时间,功率`，例如 `00:00,06:00,-200`。导入只替换当前表格，点击保存才提交。
- 手动操作必须填写原因和持续分钟数。服务端负责到期处理、通道超时、控制互锁及保护执行，不能依赖浏览器保持在线。

## 权限和校验

前端沿用 `monitor.read` 和资源范围入口。配置编辑同时检查 `device.write` 与 `canConfigure`，控制操作同时检查 `command.yt` 与 `canControl`，确认时检查 `ready`。虚拟电厂还检查平台在线、可控及就绪状态。服务端按站根授权范围、当前会话权限、通道绑定、实时就绪条件和控制权复核。请求 ID 使用 UUID。同一主体原样重试返回当前工作区，同一 ID 携带不同参数会冲突。写入、去重、审计在同一事务中完成。详见[进程部署说明](../../website/docs/processes/strategy/index.md)。

北向接口沿用登录会话、CSRF 和遥调权限。部署配置中 `routes[].actor` 填调用方用户 ID，`section` 分别为 `agc`、`avc`、`vpp` 或 `dispatch`。`channel` 等于前台所选通道或平台 ID。`sent_at` 使用 UTC 毫秒，单通道严格递增，允许最多 5 秒延迟。省略功率和时段即心跳。先通过心跳建立就绪状态，操作员接管后发送新目标。远程计划按站端当日时间发送，心跳失效或跨日后须重新提供。记录中的“已接收”表示已进入仲裁。
