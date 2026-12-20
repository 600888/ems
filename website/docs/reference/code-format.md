# 代码格式化规范（clang-format）

本文说明 `backend/` 下 C/C++ 代码的格式化规则、工具链接入方式和已知边界。规则以仓库根目录 `.clang-format` 为准。全项目入口同时处理自有 CMake、前端和 Python 源码。

## 适用范围

| 范围 | 是否格式化 | 说明 |
| --- | --- | --- |
| `backend/include` `backend/src` `backend/tests` `backend/examples` | 是 | 项目自有代码 |
| `backend/third_party/**` | 否 | 第三方依赖，跟随上游版本更新 |

`third_party/` 目录内另有 `.clang-format`（`DisableFormat: true`）作为兜底，防止 IDE 或编辑器自动格式化误改第三方代码。

> 注意：`third_party/iec104/depends/catch` 与 `lib60870` 自带 `.clang-format`，就近配置会覆盖上面的兜底文件。执行脚本与 CMake 目标不会进入 `third_party/`，因此不受影响；但如果编辑器对这两个子目录开启「保存时格式化」，仍可能误改。**不要对 `backend/third_party/` 打开保存时格式化。**

## 工具版本

clang-format 的对齐细节（尤其是中文行尾注释的列宽计算）在版本间存在差异，因此**固定使用 22.1.8**：

```bash
python -m pip install clang-format==22.1.8
```

该版本在 Windows(x64/arm64)、macOS、Linux(x86_64/aarch64/armv7) 均有 wheel，`backend/` 与 ARM 开发机可保持同一版本。使用其他版本不会报错，但会提示，且 `format-check` 可能出现假告警。

## 使用方式

### 全项目入口（Windows / Linux / macOS）

在仓库根目录执行：

```bash
python -m pip install --upgrade --target .cache/format-tools -r scripts/requirements-format.txt
npm --prefix frontend ci
python scripts/format.py
python scripts/format.py --check
python scripts/format.py --diff
python scripts/format.py --scope cpp backend/src/web
python scripts/format.py --scope web
python scripts/format.py --scope python
```

默认就地格式化全部自有源码，包含未暂存文件，跳过依赖、构建与缓存目录。`--check` 仅检查，`--diff` 仅预览差异。C/C++、前端和 Python 使用下方提交门禁的同一套规则。手动全量运行还会使用 `.cmake-format.yaml` 格式化自有 CMake 文件。

### 函数和逻辑块之间的空行

手动脚本和提交门禁在 clang-format 与 Prettier 的基础上，用 Tree-sitter 解析 C/C++、JS/TS 和 Vue 的脚本区。请使用 Python 3.10+ 并安装上方依赖。

- 相邻函数、方法和函数声明之间留一行。Doxygen 等前置注释随声明一起分组。
- 前端导入区与后续代码分开，独立的箭头函数和较长的顶层初始化语句之间留一行。
- 函数体内按多行分支、循环、异常处理等结构分段。连续的短校验可放在一起。
- 业务含义发生变化时仍可手动留一行，例如连续调用分别完成数据转换和持久化。

单独运行 clang-format 或 Prettier 不会执行这些补空行规则。修改规则后可运行 `python scripts/test_format_spacing.py` 检查注释、字符串、宏和 Vue 模板等边界情况。

### 既有 Bash 脚本（仅 C/C++）

```bash
./scripts/format.sh                    # 就地格式化全部自有代码
./scripts/format.sh --check            # 仅检查，不符合时以非 0 退出
./scripts/format.sh --diff             # 打印 unified diff，不改动文件
./scripts/format.sh --check backend/src/net     # 只处理指定目录或文件
./scripts/format.sh -j 8               # 指定并行度
```

脚本通过 `CLANG_FORMAT` 环境变量可指定可执行文件路径。

### CMake 目标

```bash
cd backend && mkdir -p build && cd build
cmake -DCLANG_FORMAT_EXECUTABLE=/path/to/clang-format ..
make format          # 就地格式化
make format-check    # 仅检查
```

关闭方式：`cmake -DEMS_ENABLE_FORMAT_TARGET=OFF ..`。

### 提交前检查

按仓库根目录 README 的「提交前自动格式化」安装依赖和 Git 钩子。每次 `git commit` 时，pre-commit 按 `.pre-commit-config.yaml` 对暂存文件执行以下操作。

| 工具 | 文件范围 | 配置 |
| --- | --- | --- |
| clang-format | 后端自有 C/C++ 源码和头文件 | 复用 `scripts/format.py --scope cpp` 和根目录 `.clang-format` |
| Prettier | `frontend/` 下的 Vue、JS/TS、样式和 HTML，包括开发脚本和测试，以及 `website/theme/` 和 Rspress 配置 | 使用前端安装的 Prettier 和根目录 `.prettierrc.json`、`.prettierignore` |
| Ruff | 自有 `.py` 和 `.pyi` 文件，包括后端测试和仓库脚本 | `backend/python/pyproject.toml`，行宽 100 |

门禁跳过第三方依赖、构建输出和缓存目录。格式化作用于暂存文件的完整内容。pre-commit 会临时保存未暂存的改动，结束后恢复。如果恢复时与格式化结果冲突，pre-commit 会撤销自动格式化并恢复原改动。

```bash
python -m pre_commit run      # 提前运行提交门禁
git diff                      # 查看自动修改
git add -p                    # 选择需要暂存的改动
```

工具改写文件后需要重新暂存并再次提交。若工具执行失败，请先按报错修复环境或源码。

## 规则说明

基础为 Google C++ Style Guide，以下差异是有意为之：

| 选项 | Google 默认 | 本项目 | 原因 |
| --- | --- | --- | --- |
| `IndentWidth` | 2 | **4** | 沿用既有代码缩进，避免全量重排 |
| `ColumnLimit` | 80 | **100** | 既有代码绝大多数在 80 列内，放宽以减少无意义折行 |
| `ReflowComments` | `Always` | **`false`** | 项目内大量中文 Doxygen 注释，CJK 显示宽度计算在版本间不一致，重排结果不可控 |

其余关键约定均与 Google 一致：大括号同行、访问修饰符左移一格、`case` 缩进一级、指针贴左（`int* p`）、命名空间内容不缩进并补全 `}  // namespace xxx`、头文件按「主头文件 → C 系统 → C++ 标准 → 其他」分组排序、行尾注释前保留 2 个空格。

未显式开启的选项：`InsertBraces`（不自动为单语句分支补大括号）、`InsertNewlineAtEOF`（不为缺失末尾换行的文件补换行）。如需调整，改 `.clang-format` 后重新全量格式化即可。

## 行尾约定

`.clang-format` 中 `LineEnding: LF`，同时根目录 `.gitattributes` 声明 `* text=auto eol=lf`。

这两项必须成对存在：Windows 上 git 常配置 `core.autocrlf=true`，会把 checkout 出的文件转成 CRLF；若不固定 `eol=lf`，每次 checkout 后 `format-check` 都会误报，且每次提交都会产生整文件的行尾 diff。

## 格式化是有损的吗

clang-format 会调整空白、头文件顺序、命名空间行尾注释，以及在必要时为跨行宏补续行反斜杠。格式化后仍应执行对应构建和检查，尤其注意依赖包含顺序的旧代码。

可以接受的少数非空白改动：

- **宏定义折行**：超过列宽的 `#define` 会被拆成多行并补 `\`，展开结果不变。
- **长字符串字面量拆分**：相邻字面量在编译期拼接，运行结果不变；但按完整 message 文本 grep 时会失效，如不接受可将 `BreakStringLiterals` 设为 `false`。

## 常见问题

**为什么 `make format-check` 报的文件我本地看起来没问题？**
先确认 clang-format 版本为 22.1.8，再确认工作区文件行尾为 LF（`file <name>` 或 `git ls-files --eol -- <name>`）。CRLF 会被判定为不合规。

**改动别人的文件造成大 diff 怎么办？**
先只格式化自己改动的文件：`./scripts/format.sh <改动的文件列表>`。全量格式化只在需要时做一次，并单独提交。

**`backend/include/util/` 下的文件看起来是旧代码，也要格式化吗？**
该目录只保留项目自研通用工具头；第三方 `rapidcsv.h` 位于 `backend/third_party/rapidcsv/`，日志包装头位于 `backend/src/common/log/`。`date.hpp`、`time.hpp`、`date_time.hpp`、`timer.hpp`、`task.hpp`、`map.hpp`、`crc_check.h` 等旧风格文件仍在格式化范围内。其中 `crc_check.h` 依赖未定义的 `hUChar`，本身已无法编译，属于遗留代码，如需排除请加入 `.clang-format-ignore`。
