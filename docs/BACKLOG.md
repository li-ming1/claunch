# 治理任务池与进度

工作方式：每轮一个闭环 = 扫描 → 定方案 → 行为基线 → 迁移全部调用方 → 删旧实现
→ 复审 → 验证（build + `docs/invariants.ps1` + `tmp/` 探针）→ 加防回归约束 →
记进度。**禁止只建新抽象不迁调用方**。

验证三件套（每轮结束前必须全绿）：

```bat
build.bat                                   :: 体积必须仍 ≤ 100000
pwsh -File docs\invariants.ps1              :: 架构不变量
tmp\nametest.exe && tmp\searchtest.exe && tmp\cfgtest.exe && tmp\rdlinetest.exe
tmp\libtest.exe（从仓库根跑） && tmp\fmtfmt.exe && tmp\cidaasan.exe && tmp\lnkasan.exe
```

## 进行中

- [ ] R3 自绘按钮归一：`DrawRoundFill` 收半径参数，删 `OnDlgDrawItem` 里的平行实现；
      `C_ON_ACCENT` 取代散落的 `RGB(255,255,255)`
- [ ] R6 悬停刷新协议：4+ 处手写「UpdateHoverText + InvalidateCell +
      InvalidateSidebar + InvalidateTitle + RefreshCard」，应收敛为 `RefreshHoverSpots()`

## 待办（按价值排序，均已核实存在）

- [ ] R6 悬停刷新协议：`OnMouseLeave` / 鼠标抬起 / 拖放落点等 4+ 处手写
      「UpdateHoverText + InvalidateCell + InvalidateSidebar + InvalidateTitle +
      RefreshCard」，应收敛为 `RefreshHoverSpots()`（已存在于 claunch.c:2953）
- [ ] R7 菜单减重：`IDM_UNDO`+`FlashMsg(L"已撤销")` 三处重复、`IDM_EXIT` 两处
- [ ] R8 设置页四件套：控件创建（`CreateSettingsPage`）/自绘（`DrawSettingsItem`）/
      命令（`HandleSettingsCommand`）/读数（`RefreshSettings`）靠约定同步，加控件
      要改四处；评估用控件表驱动（高风险，先做只读清单）
- [ ] R9 图标解析链：`IconFor` 的分支（shell 虚拟项/命名空间/关联图标/文件夹/
      默认键）与 `IconFromDefaultKey` 的兜底是否重叠
- [ ] R10 仓库卫生：`tmp_build.log` 是误入库的构建日志；README 里的体积/行数
      声明是否与实际一致
- [ ] R11 `SyncAndSave()` 协议：条目变更后「同步 + 刷新 + 落盘」是否每次都对
      （漏 `ViewDirty` 会造成过滤视图陈旧）

## 待确认（需产品决策，先记录不动）

- [ ] 自定义主题只暴露 7 个核心色，其余 9 色按基色派生。是否要暴露全部 16 色？
- [ ] 是否对外提供「导出/导入配置」？（会引入新的文件契约与校验面）

## 已完成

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
