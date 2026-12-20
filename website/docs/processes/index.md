# 进程设计

EMS 分为采集与上送、实时数据库、存储、策略和 Web 五类进程。`ems-rtdb` 在所有后端下常驻并读取统一配置，管理实时数据接入和生命周期。业务只调用 `RealtimeClient`，由公共客户端内部发现、组装并直接访问选定后端，不经管理 RPC 逐次转发。采集与上送共用 `ems-collector`，可按负载分片。

```mermaid
flowchart TB
    Device[现场设备] <--> Collector[采集与上送]
    Peer[北向系统] <--> Collector
    Collector -->|更新最新值| RT[(权威实时后端)]
    Data[实时数据库进程] -.初始化 / 生命周期 / 授权投影.-> RT
    Data -.管理接入 / 部署描述.-> Collector
    RT -->|读取快照| Strategy[策略]
    RT -->|实时查询契约| Web[Web 后端]
    Web -->|人工意图| MYSQL[("MySQL<br/>配置 / 意图 / 审计 / outbox")]
    Collector -->|北向意图| MYSQL
    MYSQL -->|待仲裁意图| Strategy
    Strategy -->|命令与 outbox| MYSQL
    MYSQL -->|已提交事实| Storage[存储]
    Collector -->|原始遥测| Storage
    Strategy -->|派生样本| Storage
    Storage -->|命令交接| Collector
    Web -->|历史 gRPC| Storage
    Storage --> Series[(时序数据库)]
    UI[前端] <--> Web
```

| 进程 | 语言 | 负责 | 不负责 |
| --- | --- | --- | --- |
| [采集与上送](collector/index.md) | C++17 | 南向采样/执行、北向状态出口/外部控制意图受理、协议和会话管理 | 绕过策略直接执行上级控制、生成优化决策 |
| [实时数据库](data/index.md) | C++17 | 配置驱动的后端选择、统一客户端接入、生命周期/健康、授权投影安装与维护 | 每次读写转发、状态聚合、告警、控制仲裁、MySQL 代理 |
| [存储](storage/index.md) | C++17 | 历史审计、配置/outbox 发布、历史查询服务 | 现场协议、告警规则、调度仲裁、实时访问代理 |
| [策略](strategy/index.md) | C++17 | 聚合、告警、优化调度、控制来源仲裁 | 持有现场协议句柄、直接写设备 |
| [Web 后端](web/index.md) | C++17 + Drogon | 身份权限、工程配置保存、业务 API、实时展示 | 直连设备、将界面提交等同动作完成 |

各进程调用同一套[公共数据库访问层](../common/database/)，复用 ORM 映射、Repository、连接池与事务实现；运行时各自持有独立实例。进程间交换版本化数据，生命周期和健康状态独立管理。

共享内存由实时数据库进程创建并持有，其他进程只挂接；Redis 模式各进程独立连接。
daemon 正常关闭时先停止并回收全部托管进程，再删除本部署的共享内存段及命名锁；
再次启动重新采集实时值，数据库配置和点表保留。单个客户端退出或子进程自动重启不删除后端，
Redis 数据也不参与该清理。详见[实时数据库进程详细设计](data/design.md)。

优先阅读 [系统架构](../architecture/system-design.md)，再按负责的进程进入相应目录。设备、通道、协议模型统一引用 [公共业务设计](../architecture/channel-protocol.md)，不在不同进程重复定义。

## 运行日志

已实现的进程共用 `<EMS_ROOT>/conf/log.json`，`modules` 的键与可执行文件名一致：
`ems-daemon`、`ems-rtdb`、`ems-collector`、`ems-web`、`ems-storage`。各进程独立读取自己的
`level`、`file_size`（MiB）和 `count`（滚动备份文件数），重启进程后生效。
`level` 支持 `trace`、`debug`、`info`、`warn`、`error`、`critical`、`off`。
缺失配置时默认使用 `info`、10 MiB、10 个备份；未设置 `EMS_ROOT` 时使用构建根目录。

日志写入 `<EMS_ROOT>/log/<进程名>/<进程名>.log`；配置等级为 `debug` 时文件名为
`<进程名>-debug.log`。启动、就绪、退出和错误写入各自的文件，正常退出时等待异步日志刷盘。
Web 的 Drogon/Trantor 框架日志也写入 `ems-web` 文件，沿用相同等级和滚动配置。
默认日志器及异步线程池由各进程入口的 `ProcessLogger` 初始化，`net` 库不在全局初始化阶段创建
默认日志器。正式采集入口为 `ems-collector`，采集示例使用自己的可执行文件名作为日志器名；
通道报文日志写入 `<EMS_ROOT>/log/ems-collector/channels/<通道编码>/`。

## 守护进程启动

`ems-daemon` 读取 `<EMS_ROOT>/conf/proc_manage.json`，可先用 `--check-config` 校验进程清单，校验模式不连接数据库。

默认清单通过顶层字段 `"databaseConfig": "conf/db.json"` 启用 MySQL 补表，相对路径从 `EMS_ROOT` 解析。
自定义清单省略此字段时跳过补表。守护进程取得单实例锁后，先校验
`<EMS_ROOT>/data/mysql/ems.sql` 和 `ems_web.sql` 与构建时的摘要一致，检查配置指定的工程库和固定的
`ems_web` 库，再按依赖顺序创建缺失的表和表内索引。已有表和数据保持原样。
文件缺失、库不可访问或建表失败时，守护进程记录原因并退出，所有子进程均未启动。
MySQL 已成功执行的建表语句会保留，排除故障后重启可继续补齐。首次部署仍需初始化数据库及登录策略。

默认先启动 `ems-rtdb`，随后启动依赖它的 `ems-collector` 和 `ems-web`；
各进程的工作目录设为 `EMS_ROOT`，配置路径从该目录解析，不依赖启动守护进程时的工作目录。
Windows 控制台输出使用 UTF-8，可直接运行 EXE 查看中文日志。
Windows 10 及以上通过 Job Object 绑定托管进程树的生命周期，创建子进程时即加入 Job，
Job 句柄仅由 daemon 持有。正常退出仍先请求子进程退出并等待回收；关闭窗口、崩溃或
强制结束 daemon 时，系统会终止仍在 Job 内的进程，避免 `ems-web` 等后台进程残留。
强制结束不会执行 `cleanupArgs`，共享资源仍需在确认使用者全部退出后显式清理。

`ems_rtdb` 配置项的 `cleanupArgs` 默认是
`["--config", "conf/realtime.json", "--cleanup"]`。全部托管进程退出后，daemon 使用该进程的
命令、工作目录、环境和单实例保护执行清理，即使实时库曾因遗弃锁初始化失败也会清理。
仍有子进程存活时禁止清理；清理失败或超时会记录错误并使 daemon 以非零状态退出。
`--cleanup` 不获取旧共享内存锁，因此能处理持锁进程崩溃留下的资源。
普通客户端的 `close()`、独立运行的 `ems-rtdb --init-only` 不删除共享后端。
外部独立挂接的客户端应先退出，再关闭 daemon；部署管理者不得在使用者仍运行时单独执行清理。

`ems-storage` 已列入配置，默认 `start.cnt` 为 `0`（禁用）。启用前需以
`EMS_WITH_ZEROMQ=ON` 和可用的 MySQL 客户端构建，并配置存储连接、站域及遥测环境变量；
将 `start.cnt` 改为 `-1` 后由守护进程持续托管。策略进程尚无可执行入口，暂不加入托管清单。
