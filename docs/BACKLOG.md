# 治理任务池与进度

工作方式：每轮一个闭环 = 扫描 → 定方案 → 行为基线 → 迁移全部调用方 → 删旧实现
→ 复审 → 验证（build + `docs/invariants.ps1` + `tmp/` 探针）→ 加防回归约束 →
记进度。**禁止只建新抽象不迁调用方**。

验证三件套（每轮结束前必须全绿）：

```bat
build.bat                                   :: 体积必须仍 ≤ 100000
pwsh -File docs\invariants.ps1              :: 架构不变量
pwsh -File tests\run.ps1                    :: 行为门禁（纯函数探针集，CI 同命令）
```

前两件查「形状」，第三件查「行为」。`tests/` 是入库的门禁集（不碰窗口/键鼠，
换机器能跑）；`tmp/` 是真机 UI 探针的实验台（键鼠驱动、截图差分），两者不要混。

## 进行中

（无）

## 待办（按价值排序，均已核实存在）

- [ ] R8 设置页四件套：**已评估，结论是不做表驱动**（ADR-008）——七个控件异构，
      表只会把 `switch` 变「表 + 解释器 + 函数指针」。已落地可执行的那半：不变量 10
      双向卡「建了没行为 / 行为没控件」，漏 `case` 当场红。剩`DrawSettingsItem`
      与 `RefreshSettings` 的人工对齐（无非同构关系可推，参见 ADR-008）

## 已核实并关闭（不形成重构）

- R9 图标解析链：`IconFor` 是决策树（虚拟项/网络/目录/lnk/普通文件），
  `IconFromDefaultKey` 是供 `AssocIcon`/`FolderIcon` 复用的注册表取图子程序，
  两者是上下层调用不是平行实现——没有可删的重复逻辑
- R10 仓库卫生：`tmp_build.log` 已删；README 体积/行数声明待随下次发布核对
- `g_*` 写侧归属：Ponytail 视角下没有对应缺陷。真实缺口是「谁写它/改它去哪改」，
  已由 `ARCHITECTURE.md` 3.1 节 + 不变量 8 覆盖；写入方逐条建表只有审计价值，
  改动成本与漂移风险大于收益
- `s_*` 段私有的机器校验：需要逐函数解析作用域，成本高且与 3.1 节重叠，不做

## 待确认（需产品决策，先记录不动）

- [ ] 自定义主题只暴露 7 个核心色，其余 9 色按基色派生。是否要暴露全部 16 色？
- [ ] 是否对外提供「导出/导入配置」？（会引入新的文件契约与校验面）

## 已完成

- [x] **R8 评估 + 不变量 10**（ADR-008）。扫描设置页四条路径的 13 个自绘控件：
      建/画/行为/读数各一套，但七行语义各异（预设重绘、模态取色、系统状态、
      ±5 钳制、±4 与滚轮同路径、五选一、热键回滚），表驱动不减少总复杂度 →
      不抽表，改为机器校验：`CreateSettingsPage` 的 `SettingsBtn` id 集 ==
      `HandleSettingsCommand` 的 `case` 集（双向，`IDS_DOCK_OFF + i` 展开五个，
      `DLG_CANCEL` 是对话框自己的关闭不算设置项）。负向测试：删一行
      `case IDS_GRIDLINES:`，立即报「建了但没行为」。
- [x] **ADR 断链修复**：BACKLOG 引用了 ADR-007，而 `DECISIONS.md` 只有 001–006。
      补齐 ADR-007（绘制/悬停/撤销归一，从 `ead4e37` 回推）、ADR-008（本轮）、
      ADR-009（行为门禁入库）。决策记录被引用却不存在 = SSOT 漏洞。
- [x] **托盘提示行为门禁：`tests/traytiptest.c`**。R11 把 `BuildTrayTip` 收成纯函数
      后它仍只靠真鼠标悬停截图覆盖（`tmp/traytip4.exe`），CI 跑不了。新探针直接摆
      `g_groups/g_curGroup/g_pinned/g_autostart` 四个输入，断言无组名、组名嵌括号、
      置顶在前自启在后的固定顺序、越界组下标当空、以及 `cch` 很小时的截断安全
      （cch 内必留 NUL、cch 外哨兵不动）。负向测试：把分隔符改成 ` — 置顶X`，
      门禁如期 `FAIL traytiptest (rc=1)`。
- [x] **行为门禁入库：`tests/` + `tests/run.ps1`，CI 同名调用**。此前 8 个纯函数
      探针（`nametest searchtest cfgtest rdlinetest libtest fmtfmt parsefuzz proptest`）
      只存在本机 `tmp/`（不入库），换机器/换 agent 就拿不到门禁——「Enforceable
      Architecture」因此只剩 CI 那半截。现在探针入库，`tests/run.ps1` 负责找 MSVC
      （PATH 上的 cl → 各盘 `Program Files` 下的 vcvars64/vsdevcmd）并逐个编译跑，
      失败打印探针输出并 `exit 1`；CI 在 invariants 之后调同一条命令。负向测试：
      故意把 `nametest` 的比较改成恒 0，门禁如期 `FAIL nametest (rc=1)`。
- [x] **R11 `SyncAndSave()` 协议：8 处调用点逐个核对**。结论：视图侧
      （`ViewDirty`/`ClampScroll`）无遗漏（粘贴、槽位操作、格子属性、撤销、
      分组重排都先置脏再收尾）。但发现真 bug：**托盘提示是派生视图却没进收尾**——
      `MoveGroup`、分组改名/删组/新建都会改 `g_curGroup` 或组名，悬停提示却
      还写着旧组名。修法：`UpdateTrayTip()` 并入 `SyncAndSave()`（删掉
      `UndoPop` 里那行显式调用），并在 `UpdateTrayTip` 里文本未变就提前返回，
      免得每次粘贴都去敲 shell。`ARCHITECTURE.md` 状态所有权表新增
      `g_nid.szTip` 行说明它是派生视图。体积 96256B 不变。
- [x] **R3+R6+R7 绘制/悬停/撤销回执归一**（ADR-007）。悬停刷新收敛到
      `RefreshHoverSpots()`；绘制与菜单各自留下单一入口；`UndoCmd()` 收掉
      格子菜单/标题菜单/Ctrl+Z 三处内联的「UndoPop + FlashMsg」序列。
      体积 96256B 不变；invariants 1–9 全绿。
- [x] **状态清单与契约名入机器校验**（本轮）。`ARCHITECTURE.md` 3.1 节列出
      全部 116 个跨段 `g_*` 及其声明段；不变量 8 双向比对代码与表（未登记 /
      已删名字都会红），不变量 9 校验 §2 契约列里每个名字真实存在。两条均已
      用改坏副本实测能报出具体名字。同时收口声明段：`g_once` 移入状态段、
      删 `TrayBalloon` 重复前置声明、`SyncAndSave` 去掉会腐烂的「六处」计数。
- [x] **R1+R2 调色板/主题 SSOT**（ADR-002/003）。删掉的平行实现：`PaletteField()`
      的 16 支 if 链、`SaveConfig()` 的 16 行 `FmtLine`、`DlgResetColors()` 的 7 色
      数组、`ShowAppearanceDialog()` 的 8 个 `DlgField`+8 支解析链+9 行派生色赋值、
      `SetThemePreset()` 与 `DlgResetColors()` 两份预设硬编码。新增 `kPalKeys[]`、
      `PresetPalette()`、`PaletteDerive()`、`CommitSettings()`。防回归：不变量 7
      （`Palette` 字段集 == `kPalKeys` 键集）。验证：体积 94720B 不变；
      `cfgtest/parsefuzz/proptest/searchtest/nametest/libtest/fmtfmt/rdlinetest` 全绿。
- [x] **R4+R5 分段表与不变量脚本化**（ADR-006）。42 个段名归一（去括号噪音、
      拆分同名段、补 `程序入口`/`无 CRT 入口`），`docs/ARCHITECTURE.md` 第 2 节成为
      唯一分段事实源；`docs/invariants.ps1` 含 1–7 条不变量（含新的分段表检查 6 与
      调色板检查 7），CI 只调用它。防回归：不变量 6 已实测（改一个段名即红，且报出
      第几段、两边各叫什么）。

## 已知风险

- 单文件：两人同时改同一段必冲突。缓解=分段边界 + 段内聚 + 不变量脚本。
- `tmp/` 探针套件不入库（`.gitignore`），换机器要重新从主工作树同步；
  重构期间已同步到本工作树并全量编译通过。
