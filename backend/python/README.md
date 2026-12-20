# 数据库 ORM 与迁移

`db/models/` 使用 SQLAlchemy 2 的 `DeclarativeBase`、`Mapped`、`mapped_column` 定义工程库
25 张业务表（含告警协调三表和策略两表）；`web_db/models/` 独立定义 Web 库的 6 张表。两套模型不共用 Base 或 metadata。
四遥对应 `YcPoint` / `YxPoint` / `YkPoint` / `YtPoint`，共享抽象 `PointBase`，
仍是四张物理表。Alembic 管理数据库结构的初始化和迁移，守护进程在启动子进程前补齐缺失的 MySQL 表。

工程库业务表统一具有数据库生成的整数 `id` 主键。设备类型、类型固有点、模板、导入任务、
通信统计和历史表的原业务主键改为唯一约束；外键继续引用这些稳定业务字段。
`alembic_version` 是 Alembic 自己维护的迁移记录表，不属于业务模型。

## 安装与配置

在仓库根目录执行（Python 3.11+）：

```powershell
python -m pip install -e ./backend/python
# 按需安装驱动；SQLite 使用 Python 自带驱动。
python -m pip install -e "./backend/python[mysql]"
python -m pip install -e "./backend/python[postgresql]"
```

使用 uv 时，在 `backend/python` 中按所选数据库安装依赖：

```powershell
uv sync --extra mysql          # MySQL，包含 PyMySQL 与认证依赖
# 或 uv sync --extra postgresql
ems-db init
```

仅运行 `uv sync` 不会安装可选数据库驱动；切换数据库后需同步对应 extra。
SQLite 不需要额外驱动。安装命令需在运行 `ems-db` 的同一虚拟环境中执行。

拉取新增顶层包（例如 `web_db`）的代码后，旧的可编辑安装映射需要重新生成。
若命令提示 `Missing Python module 'web_db'`，在本目录执行
`uv sync --extra mysql --reinstall-package ems-db`；使用 pip 的环境执行
`python -m pip install -e ".[mysql]"`。切换到源码目录不会刷新已安装命令的包映射。

编辑本目录的 [`database.yaml`](database.yaml)。它**仅供 Python 数据库迁移工具使用**，
不是全局配置，也不改变 C++ 进程的数据库配置。
两库共用这一份连接配置，通过 `--database ems` / `--database ems_web` 选择模型及目标库。

```yaml
database: postgresql
databases:
  sqlite:
    url: sqlite:///./ems.sqlite3
  mysql:
    url: mysql+pymysql://
    host: 127.0.0.1
    port: 3306
    username: ems
    password: ""
    database: ems
  postgresql:
    url: postgresql+psycopg://
    host: 127.0.0.1
    port: 5432
    username: ems
    password: ""
    database: ems
```

`database` 选择使用哪一组配置；SQLite 不需要账号和端口。`url` 也可以填完整连接 URL，
同组显式填写的 `host` / `port` / `username` / `password` / `database` 覆盖 URL 对应字段。
密码作为单独字段填写时无需 URL 转义。相对 SQLite 文件路径相对 **YAML 所在目录**解析，
默认文件是 `backend/python/ems.sqlite3`，已加入 Git 忽略规则。

默认配置位置固定为 `backend/python/database.yaml`，与运行命令时的工作目录无关。
用 `ems-db --config /path/to/database.yaml ...` 指定其他文件。配置优先级：
`EMS_DATABASE_URL` > `--config` > `EMS_DATABASE_CONFIG` > 本目录默认 YAML。
选中 MySQL 时，`EMS_MYSQL_*` 可以覆盖该组连接字段；仍兼容原来的 MySQL JSON 文件。
实际密码建议通过环境变量或本地独立配置提供，仓库模板保持空密码。

指定 `--database` 时，只覆盖连接 URL 的数据库名称；host、port、username、password、驱动
与连接选项仍来自同一份配置和既有环境变量。CLI 目标优先于配置及环境变量中的库名。
SQLite 使用配置文件所指目录下的 `ems.sqlite3` / `ems_web.sqlite3`，分别初始化与迁移，
不把两套表写入同一个文件。未指定参数时保留原有工程库及连接配置行为。
YAML 的 `database: mysql` 仍表示数据库后端；CLI 的 `--database ems_web` 表示业务库。

## 初始化与常用命令

先创建空 MySQL / PostgreSQL 数据库并授予部署账号 DDL 权限；SQLite 自动创建文件，父目录需存在。
修改 YAML 选定数据库后：

```powershell
ems-db init                   # 升级结构到 head，不自动写业务数据
ems-db seed catalog           # 显式初始化站根、11 个类型、47 个固有点
ems-db seed demo              # 可选开发演示数据
ems-db current
ems-db history
ems-db check                  # 比对 ORM 与当前库；差异返回非零退出码
```

目录种子重复执行更新指定目录字段，保留已有站根；演示种子以业务编码查找，保留已有数据，
并使用数据库生成的 ID，避免 PostgreSQL 序列与固定演示 ID 冲突。部署命令应单点串行运行。
种子使用 ORM `Session`，由调用方统一提交或回滚，不使用数据库专属的 UPSERT SQL。

安装后可以在任意工作目录调用 `ems-db`。在本目录中也可以使用 `python -m db ...`。

## 导出守护进程使用的 MySQL 建表 SQL

修改模型后，在 `backend/python` 下执行以下命令，随模型一起提交生成的文件并重新构建守护进程。

```powershell
python -m db export-sql --output-dir ../data/mysql
```

命令直接编译两套 SQLAlchemy metadata，不连接数据库。可在 `export-sql` 前加
`--database ems` 或 `--database ems_web` 只导出一个库。两份 SQL 按外键依赖排序，
每条 `CREATE TABLE IF NOT EXISTS` 包含该表的索引和约束。测试会核对导出内容与仓库文件。
CMake 将 `ems.sql` 和 `ems_web.sql` 复制到构建目录的 `data/mysql/`，并按相同路径安装。
部署时保持这两份文件与 `ems-daemon` 配套，目标机无需安装 Python 即可补表。

默认的 `conf/proc_manage.json` 通过 `"databaseConfig": "conf/db.json"` 启用补表。
路径相对 `EMS_ROOT`，也可以指定独立的部署账号配置。守护进程沿用 `EMS_MYSQL_*` 覆盖规则，
请确认与业务进程指向相同实例和工程库。自定义清单省略该字段时跳过检查。

首次部署先创建并初始化工程库和 `ems_web`。守护进程要求 MySQL 8.0.16+，
账号须能查看两库的表，补表时还需建表及相应外键引用权限。守护进程不创建数据库，
不更新 Alembic 迁移记录，不改已有表，不填充账号、登录策略或站点数据。
如果丢失的是数据表，补建只能恢复结构，仍需从备份恢复数据或按需运行种子命令。
缺少登录策略时可执行 `ems-db --database ems_web seed policy`。

## 独立 Web 业务库

目录与工程库保持对应，模型只在 `models/` 中定义，迁移历史只在各自的 `migrations/` 中维护：

```text
backend/python/
  database.yaml                 # 两库共用的唯一连接配置
  db/
    models/                     # 工程库业务表，Base
    migrations/                 # 工程库独立迁移历史
    tests/
    seeds.py                    # catalog / demo
    cli.py                      # 唯一 ems-db 命令入口
    config.py                   # 共用连接配置、Engine、Session
  web_db/
    models/
      __init__.py               # 独立 WebBase / metadata
      identity.py               # 账号、授权、会话、策略、审计 5 表
    migrations/                 # Web 库独立迁移历史
    tests/
    seeds.py                    # 默认登录策略与管理员
```

先准备独立空库 `ems_web`，部署账号需具有相应建表权限。命令不自动创建 MySQL / PostgreSQL
数据库；SQLite 初始化会创建独立文件。在 `backend/python` 内运行：

```powershell
ems-db --database ems init
ems-db --database ems seed catalog

ems-db --database ems_web init
ems-db --database ems_web seed policy
ems-db --database ems_web check
ems-db --database ems_web current
ems-db --database ems_web history
ems-db --database ems_web upgrade head --sql --dialect mysql
```

Web 初始化只创建 `auth_user`、`auth_user_scope`、`auth_session`、`auth_login_policy`、
`audit_log` 和本库自己的 `alembic_version`。工程库的初始迁移不变；两库同名的
`alembic_version` 位于不同数据库，各自记录独立 revision 链。
`ems-db --database ems_web init` 建表后自动补齐默认策略和管理员：账号 `admin`，
密码 `888888`，启用状态、admin 角色、全部站点范围，可直接登录。
数据库只保存随机盐的 PBKDF2-SHA256 哈希，格式与 Web 后端验证器兼容。
重复初始化保留已有同名账号（包括密码、角色及停用/删除状态），不重置密码或生成会话。
已有 Web 库执行 `ems-db --database ems_web ensure-wiring` 补齐主接线图表，随后执行
`ems-db --database ems_web check` 核对结构。命令只补缺表，不修改已有图纸和账号。
已有库可执行 `ems-db --database ems_web seed admin` 单独补建缺失账号；该命令也补齐默认策略。
`seed policy` 仍仅补齐策略 `id=1`，保留已有设置，不创建用户或会话。
Web 不支持 catalog/demo 种子，工程库不支持 policy/admin 种子。

命令在 DDL、结构比对、自动生成迁移与种子操作之前检查库范围，遇到另一套模型的表会拒绝，
不会试图删除或“修复”另一业务库。Web 库也拒绝混入其他业务表。
自动生成迁移同样使用当前选择的 metadata 和迁移目录：

```powershell
ems-db --database ems_web revision --autogenerate -m "adjust web field"
ems-db --database ems_web upgrade head
```

Web 的默认值、约束、索引与库划分见 [EMS Web 数据库设计](../../website/docs/common/database/ems-web.md)。
账号生命周期、授权归一化、会话撤销及审计追加策略仍需业务 Service 实现；ORM 不代替认证服务。

```python
from db.config import load_url, make_engine, session_factory
from web_db.models import AuthLoginPolicy

engine = make_engine(load_url(database="ems_web"))
try:
    with session_factory(engine)() as session:
        policy = session.get(AuthLoginPolicy, 1)
finally:
    engine.dispose()
```

## 修改结构与迁移

表结构只在 `db/models/` 的 ORM 模型中定义，先修改模型，再让 Alembic 生成迁移：

```powershell
ems-db revision --autogenerate -m "add device field"
# 审查生成文件，补齐必要的数据转换、CHECK、枚举和函数索引操作。
ems-db upgrade head
ems-db check
ems-db downgrade <revision>
```

SQLite 自动生成迁移采用 Alembic batch 模式以支持表重建。初始迁移保存固定的表定义，
不在执行时导入当前 ORM 元数据或读取会变化的旧 SQL 文件。后续迁移采用 Alembic revision ID，
不增加 `004_*.sql` / `*_v2.*`。当前初始迁移已从 ORM 模型重新生成，包含全部业务表的 `id`。
`upgrade head` 不会重放同一 revision；后续模型变更仍需先生成新的 Alembic 迁移。

四遥点表的 `byte_order` 同时支持 `ab/ba` 和 `ABCD/BADC/CDAB/DCBA`。已有 MySQL 库若
仍只有前两项，需原地扩充枚举后导入四字节点位；此操作保留现有取值及点位数据：

```sql
ALTER TABLE cfg_point_yc MODIFY COLUMN byte_order ENUM('ab','ba','ABCD','BADC','CDAB','DCBA') NULL COMMENT '空=单寄存器';
ALTER TABLE cfg_point_yx MODIFY COLUMN byte_order ENUM('ab','ba','ABCD','BADC','CDAB','DCBA') NULL;
ALTER TABLE cfg_point_yk MODIFY COLUMN byte_order ENUM('ab','ba','ABCD','BADC','CDAB','DCBA') NULL;
ALTER TABLE cfg_point_yt MODIFY COLUMN byte_order ENUM('ab','ba','ABCD','BADC','CDAB','DCBA') NULL;
```

迁移工具对 SQLite 显式开启 DDL 事务。重建表时在事务外暂停外键约束，避免删除旧表触发级联；
提交前执行外键检查，失败则回滚，最后恢复外键约束。包含函数索引的表在 batch 重建时仍需在
迁移脚本中显式保留或重建这些索引，不能依赖 SQLite 反射自动恢复。

`alembic_version` 只记录**数据库结构迁移位置**；不引入配置草稿、发布、快照或配置版本表。
设备配置仍保存即生效，热加载仍依赖站根 `cfg_device.config_revision`。

不连接数据库也能检查某个后端的初始化 SQL：

```powershell
ems-db upgrade head --sql --dialect sqlite
ems-db upgrade head --sql --dialect mysql
ems-db upgrade head --sql --dialect postgresql
```

`--autogenerate` 是候选迁移生成工具。表达式索引、枚举 CHECK、复杂约束以及重命名需要人工审查；
`check` 比对表、字段、默认值、常规索引、外键和主键，并核对预期函数索引是否存在，
不保证跨方言的全部 CHECK 和函数索引表达式等价。

既有数据库先执行 `ems-db check` 并人工核验 CHECK 与函数索引。
只有表结构已与当前模型一致，才能使用
`alembic -c backend/python/db/alembic.ini stamp c7b19f2a6d40` 登记当前初始迁移。
重置过迁移历史的开发库也必须先确认结构一致，再重新登记；这不会执行建表或修改业务数据。
旧库如果缺少 `id` 或其他字段，不能用 `stamp` 冒充已迁移，应先按模型差异生成并审查迁移。
`stamp` 只登记位置，不执行表结构变更，也不验证兼容性。

## ORM 使用与兼容范围

```python
from sqlalchemy import select
from db.config import load_url, make_engine, session_factory
from db.models import Device

engine = make_engine(load_url())
try:
    with session_factory(engine).begin() as session:
        stations = session.scalars(select(Device).where(Device.node_kind == "station")).all()
finally:
    engine.dispose()
```

三种数据库共用 ORM 字段、约束及 ORM 种子逻辑。SQLite 自增主键使用 `INTEGER`；
PostgreSQL 使用自己的序列与类型；MySQL 通过类型 variant 保留原有 unsigned、ENUM、
微秒时间戳和 BLOB 兼容。跨库整数业务值应限制在有符号 64 位范围内，SQLite 的 NUMERIC
精度和时间精度不等同于服务端数据库。`updated_at` 在 ORM 更新时维护，MySQL 还保留服务端
`ON UPDATE`；SQLite / PostgreSQL 的外部原生 SQL 更新不会自动改该字段。

设备配置只保留 `cfg_device`、`cfg_channel`、`cfg_binding` 和四张 `cfg_point_*` 表。
旧的 `device`、`channel`、`point_yc/yx/yk/yt` ORM 模型和建表定义已删除；采集进程读取同一套新表。
开发演示数据也写入新表，设备和通道默认禁用，配置真实端点后再启用。
开发阶段直接更新初始迁移；已经执行过旧基线的数据库不会因为再次 `init` 自动删除旧表，
`ems-db check` 会报告这些退役表；通过 `ems-db revision --autogenerate -m "remove legacy tables"`
可从当前 ORM 自动生成删除变更，审查后再 `ems-db upgrade head`。不能用 `stamp` 代替结构变更。

本工具覆盖工程库关系表，表结构与种子数据分别维护在 `db/models/` 和 `db/seed_data.py`。
另外通过独立 `web_db` 模型与迁移覆盖 Web 业务库的 5 表，使用同一命令显式选择目标。
原 `backend/data` 下的 SQL 脚本已移除。TDengine 历史库不在当前 SQLAlchemy 迁移范围内，
需根据[存储设计](../../website/docs/processes/storage/design.md#31-表结构与时间)由部署单独准备。
现有 C++ 运行时仍通过 MySQL/ormpp 访问数据库；本次支持三库的是 Python ORM 与迁移工具，
切换 C++ 运行时的驱动需要另行改造。

## 验证

```powershell
python -m pip install -e "./backend/python[test]"
python -m pytest backend/python/db/tests backend/python/web_db/tests
```

测试包含 SQLite 实际建表、ORM 读写、外键/CHECK/级联、种子幂等/回滚、迁移升降级、
batch 重建时的关联数据保留和 DDL 回滚，
以及三个方言下固定迁移与 ORM 建表 DDL 的一致性。MySQL / PostgreSQL 的 DDL 编译检查
不等同于真实服务器联调。

Web 测试另覆盖：两库 metadata/迁移历史隔离、单份配置选择不同库及 SQLite 文件、
误选库拒绝、种子隔离、默认策略保留、整站授权唯一性、逻辑删除用户名保留、
会话摘要唯一性、账号/策略 CHECK，以及三个方言下独立冻结迁移与 ORM DDL 的一致性。

实现参考 [SQLAlchemy 声明式映射](https://docs.sqlalchemy.org/en/20/orm/declarative_tables.html)
和 [Alembic 自动迁移](https://alembic.sqlalchemy.org/en/latest/autogenerate.html)。
