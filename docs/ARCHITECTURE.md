# 架构地图（claunch）

本文件是**唯一的架构事实源**。代码里的 `// ---- 段名` 分段标记必须与本文件的
「分段表」逐条对应；`docs/invariants.ps1` 与 CI 会检查这件事，改代码不改这里会红。

命名是另一份单一事实源：`docs/GLOSSARY.md` 给出「概念 → 唯一标识符」的对照。
写代码前先查那里，术语表里没有的概念先补一行（不变量 22 会卡住幻觉标识符）。

## 0. 项目定位与硬约束

单文件、单编译单元、不链 CRT 的 Win32 桌面启动器（x64，约 90KB）。

| 约束 | 值 | 来源 |
|---|---|---|
| 编译单元 | 恰好 `claunch.c` + `claunch.asm` | `docs/invariants.ps1` 不变量 4 |
| 运行时 | 不导入 VCRUNTIME/ucrtbase/msvcp | 同上 不变量 1 |
| 导入表 | 7 个系统 DLL（kernel32 user32 shell32 gdi32 imm32 advapi32 ole32） | 同上 |
| 体积 | `claunch.exe` ≤ 100000 字节 | 同上 不变量 5 |
| 禁用原语 | `malloc/sprintf/swprintf/strcpy/wcscpy/strcat/wcscat` | 同上 不变量 3 |
| 字符串 | 只用 `wcpy/wcat/wfmt/wlen_/wcmp_/wchr_…`（自带实现） | 同上 |
| 配置对称 | 读的键集 == 写的键集 | 同上 不变量 2 |

**为什么不分文件**：`/GL /LTCG` 的跨函数优化与「单文件 ~90KB」是这个产品的卖点，
拆 `src/*.c` 会直接牺牲它。所以模块化的载体是**文件内的分段 + 单向依赖**，
不是目录。任何「拆文件」的提案默认拒绝，除非同时给出体积与启动耗时的实测收益。

## 1. 分层与依赖方向

依赖只能**自上而下**（下面的段可以调上面的段，反过来不行）：

```
L0 原语        宽字符原语
L1 基础        常量 · 工具 · 格式化 · 拼音首字母
L2 模型        数据 · 状态 · 布局 · 图标 · .lnk 解析 · 相对路径
L3 领域        条目与分组 · 撤销 · 槽位操作 · 配置 I/O · 配置 · 剪贴板
L4 呈现        资源（主题/字体/画刷） · 绘制 · 标题栏按钮图形 · 悬停文字 · 悬停小卡片
L5 交互        显示/隐藏 · 设置页 · 对话框（含消息处理/分发） · 外观设置 · 开机自启 ·
               托盘 · 热键捕获 · 菜单
L6 平台集成    全局双击唤醒 · 窗口消息（含唤醒快捷键） · 拖放（含 OLE 拖放） · 窗口过程分发
L7 入口        崩溃取证 · 程序入口 · 无 CRT 入口
```

跨层调用必须走该层的**公开契约**（本文件第 3 节），不允许 L5 直接改 L2 的
缓存字段再让 L4 猜（例：改主题必须走 `ApplyTheme()` 统一收尾）。

反向依赖（前面的段调用定义在后面的段的函数）在单编译单元里只能通过前置声明，
它们全部住在第 2 节的「跨段契约」段；不变量 13 只允许声明出现在那里。

## 2. 分段表（代码顺序即依赖顺序）

| # | 段名 | 层 | 职责（单一） | 对外契约 |
|---|---|---|---|---|
| 1 | 宽字符原语 | L0 | 无 CRT 的 `wcs*` 等价物 | `wlen_ wcmp_ wchr_ wrchr_ wstr_` |
| 2 | 常量 | L1 | 尺寸/时长/上限/类名与私有消息 | `MAX_* APP_CLASS WM_APP_* TIMER_* IDM_*` |
| 3 | 数据 | L2 | 条目/分组/视图索引的内存模型 | `Item Group ClipItem g_items g_groups g_viewIdx` |
| 4 | 状态 | L2 | 全局可变状态（窗口、滚动、悬停、淡入淡出、托盘、拖放、热键） | 全部 `g_*` |
| 5 | 跨段契约 | L0 | 反向依赖的唯一声明区：定义在后面、却被前面的段调用的函数 | 全部前置声明（`static ...;`） |
| 6 | 工具 | L1 | 有界字符串与比较 | `wcpy wcat SplitField SameTextI` |
| 7 | 格式化 | L1 | 自备 `printf` 子集（含 ini 行）+ 各域的唯一钳制/校验谓词 | `wfmt wfmtv wNum wStr wToI wScanU2 S_ ClampCellBase ClampOpacity IconSize HotkeyOk IsModVk EscField UnescField FindTextI IsSepW` |
| 8 | 拼音首字母 | L1 | 中文搜索的拼音首字母映射（`Py*` 专指拼音，`Pin*` 专指置顶） | `PyMapInit PyInitial NameInitials MatchScore` |
| 9 | 布局 | L2 | 格子/侧栏/滚动条的几何与命中 | `UpdateCell Rows ColX CellRect SlotAt CellAt InSidebar InGridArea DropGroupAt ScrollMax ClampScroll ScrollTo SidebarContentH` |
| 10 | 图标 | L2 | 图标按需解析与缓存（关联图标、虚拟项、文件夹） | `IconFor DropIcon EnsureIcon` |
| 11 | .lnk 解析 | L2 | MS-SHLLINK 最小实现：只取 target/iconLoc/args | `LnkInfo ParseLnk ParseLnkBuf LnkPutW LnkPutA` |
| 12 | 相对路径 | L2 | U 盘便携：绝对 ↔ 相对存储 | `AbsPath MakeRelative` |
| 13 | 条目与分组 | L3 | 条目的增删改与分组归属 | `AddItemRaw AddItemByPath AddNamedItem SetItemTarget RemoveItemAt MoveGroup` |
| 14 | 撤销 | L3 | 快照式撤销栈（5 层） | `UndoCmd UndoPush UndoPop` |
| 15 | 槽位操作 | L3 | 视图槽位的插入/清空/删除与收尾 | `InsertSlotAt ClearSlotAt DeleteSlotAt PruneInvalidItems` |
| 16 | 启动 | L3 | 拉起目标进程 / 打开位置 | `Launch OpenLocation` |
| 17 | 配置 I/O | L3 | 流式行读写与缓冲输出（低内存，不整文件进内存）。一行最长 `LINE_MAX` 个 WCHAR，读包行缓冲、冲盘余量、写包/读包的行缓冲全由它派生 | `RdLine OutLine FmtLine IniPath` |
| 18 | 配置 | L3 | ini 语义：加载、保存、落盘失败语义、调色板键表。`[Items]`/`[Groups]` 键里的序号只当标签（断号/乱号仍全收，写回时修成连续） | `LoadConfig SaveConfig CommitSettings PaletteField kPalKeys PresetPalette PaletteDerive` |
| 19 | 剪贴板 | L3 | 格子复制/粘贴（私有格式 + 文本兜底） | `ClipSet ClipGet PasteItemAt PasteItemNew` |
| 20 | 显示/隐藏 | L5 | 唤醒、淡入淡出、自动隐藏、贴边停靠 | `ShowLauncher BeginHide StepFade StepHeartbeat ClampToWorkArea` |
| 21 | 资源 | L4 | 主题落地：字体、画刷、画笔、派生色；Win11 非客户区（暗色/圆角） | `ScaleMetrics MakeFontsAndBrushes ApplyTheme ApplyDwmTheme MixColor` |
| 22 | 悬停文字 | L4 | 标题栏悬停文案与按钮命中 | `SetHover UpdateHoverText HoverFromPoint` |
| 23 | 悬停小卡片 | L4 | 条目悬停卡片的定位与内容 | `UpdateCard RefreshCard` |
| 24 | 绘制 | L4 | 整窗绘制与失效 | `DrawText1 PaintWindow InvalidateCell SetDropCell SetDropGroup InvalidateSidebar FlashMsg Notify NotifyFmt LaunchView TogglePin` |
| 25 | 标题栏按钮图形 | L4 | 钉住/齿轮/关闭三枚按钮的字形 | `PaintTitleButtons DrawGearGlyph` |
| 26 | 对话框 | L5 | 通用模态小窗的基础设施（字段描述、自绘、子类化） | `DlgField RunDialog` |
| 27 | 设置页 | L5 | 非模态设置页：创建、自绘、命令分派 | `CreateSettingsPage HandleSettingsCommand DrawSettingsItem` |
| 28 | 对话框：消息处理 | L5 | 通用对话框的每条消息一个小函数 | `OnDlgCreate OnDlgPaint OnDlgNcHitTest …` |
| 29 | 对话框：分发 | L5 | `DlgProc` 只做分派 | `DlgProc` |
| 30 | 外观设置 | L5 | 自定义主题：表驱动颜色的录入 + 不透明度 | `ShowAppearanceDialog DlgResetColors` |
| 31 | 开机自启 | L5 | HKCU Run 键是唯一事实源 | `QueryAutostart SetAutostart ToggleAutostart` |
| 32 | 托盘 | L5 | 托盘图标、提示、气球 | `TrayAdd TrayRemove TrayBalloon MakeTrayIcon` |
| 33 | 热键捕获 | L5 | 唤醒快捷键录入对话框 | `ModsName RunHotkeyCapture CapProc` |
| 34 | 菜单 | L5 | 四个右键菜单的构建与分派 | `PopupAt ShowCellMenu ShowGroupMenu ShowTitleMenu TrayShowMenu` |
| 35 | 全局双击唤醒 | L6 | 鼠标钩子 + 桌面图标命中 | `HookThread MouseProc HookButtonDown HookDragWake HookEdgeWake HookWheel IsDesktopPoint` |
| 36 | 唤醒快捷键 | L6 | 快捷键的注册/更换与可读名 | `ApplyHotkey HotkeyName ModsName` |
| 37 | 窗口过程：消息处理 | L6 | 主窗口每条消息一个小函数 | `OnCreate OnPaint OnMouseMove OnKeyDown …` |
| 38 | 拖放 | L6 | 两条投放路径（WM_DROPFILES / OLE）汇入同一落点逻辑 | `DropBegin DropApply DropFinish` |
| 39 | OLE 拖放 | L6 | shell 项 PIDL → 落位的解析与目标解析 | `HandleShellIdList DtDrop` |
| 40 | 窗口过程：分发 | L6 | `WndProc` 只做分派 | `WndProc` |
| 41 | 崩溃取证 | L7 | 未处理异常 → `claunch_crash.txt` | `CrashFilter` |
| 42 | 程序入口 | L7 | 单实例、类注册、消息循环 | `AppMain FindLauncherWindow RegClass` |
| 43 | 无 CRT 入口 | L7 | `CLAUNCH_NOCRT` 下的自举与 `__security_*` 桩 | `wWinMain wWinMainCRTStartup __security_check_cookie` |
新增代码必须放进上表已有的段；确实需要新段时，同一次提交里更新本表与
`docs/invariants.ps1` 的白名单。

## 3. 状态所有权

同一个事实只能有一个写入点。任何「派生状态」必须由所有者提供刷新函数，
禁止在别处重算。

| 状态 | 所有者 | 派生/收尾 |
|---|---|---|
| `g_pal` / `g_theme` / `g_opacity` / `g_gridLines` | 配置 | `ApplyTheme()` 重建 GDI + 重绘；`SaveConfig()` 落盘 |
| `g_cellBase` / `g_cell` / `g_cols` / `g_gapR` | 布局 | `ApplyCellBase()` → `UpdateCell()`；图标尺寸变了发 `TIMER_ICONS` |
| `g_scroll` / `g_scrollTo` / `g_grpScroll` | 布局 | `ClampScroll()` / `ClampGrpScroll()`；缓动由 `TIMER_SCROLL` |
| `g_viewIdx` / `g_viewN` / `g_viewEnd` / `g_viewValid` | 布局 | 条目/分组/过滤变更后 `ViewDirty()`，读取走 `ViewCount/ItemAtView` |
| `g_items[].icon` / `ownIcon` / `iconTried` | 图标 | `EnsureIcon()` 按需加载，`DropIcon()` 失效 |
| `g_hoverCell` / `g_hoverGroup` / `g_hoverBtn` / `g_hoverText` | 悬停 | `UpdateHoverText()` 单点重算 |
| `g_alpha` / `g_fadeDir` | 显示/隐藏 | `StartFadeIn()` / `BeginHide()` / `StepFade()` |
| `g_cfgDirty` | 配置 | 置脏后由 `TIMER_HIDE` 心跳统一 `SaveConfig()`；只有「立即生效」的路径直接写。落盘失败统一走 `CfgSaveFailed()`：置脏重试 + 解释一次（`g_cfgWarned`，写成功复位） |
| `g_undo*` / `g_redo*` | 撤销 | 变更前 `UndoPush()`；撤销/重做走 `UndoCmd()` / `RedoCmd()`（同一段 `SnapStep`） |
| 数据收尾 | 条目/分组数据变更 | `SyncAndSave` |
| `g_nid.szTip` | 托盘 | 派生视图，不单独维护：`SyncAndSave()` 收尾时按 `g_curGroup/g_pinned/g_autostart` 重算（`BuildTrayTip`），文本未变不发 `NIM_MODIFY` |
| 托盘/热键/自启 | 托盘 / 热键 / 自启 | `TrayAdd/Remove`、`ApplyHotkey`、`SetAutostart` |

### 3.1 全局状态清单（按声明所在的段）

文件级状态只允许出现在下列位置；新增一个 `g_*` 必须同时在本表登记，否则
`docs/invariants.ps1` 不变量 8 会红。命名约定：`g_*` 跨段可见（本表登记），
`s_*` 段内私有（不得被其他段引用），`p*` 只读的函数指针缓存。

| 声明段 | 状态 |
|---|---|
| 常量 | `g_pal g_theme g_opacity g_gridLines` |
| 数据 | `g_items g_nItems g_groups g_nGroups g_viewIdx g_viewN g_viewEnd g_viewValid` |
| 状态 | `g_inst g_once g_hwnd g_dpi g_font g_fontT g_fontIcon g_brBG g_brSide g_brCell g_brCellHi g_brLine g_brAccent g_brAccel g_brPanel g_brShadow g_brSideSel g_penLine g_penAccent g_penGlyphW g_penDimW g_brPinOff g_brPinOn g_brGlyph g_brBtnPress g_brClose g_brClosePr g_brWhite g_cw g_ch g_memDC g_memBmp g_memFresh g_titleH g_sideW g_gap g_cell g_grpH g_grpPadX g_grpPadTop g_grpRowGap g_grpPadY g_grpSelBar g_cols g_slots g_gapR g_cellBase g_pinned g_dock g_dlgOpen g_dockPos g_dockDrag g_needPrune g_firstRun g_hotMods g_hotVk g_hotOk g_autostart g_clipFmt g_cfgDirty g_cfgWarned g_curGroup g_filter g_scroll g_scrollTo g_grpScroll g_scrollMemo g_hoverCell g_hoverGroup g_hoverBtn g_hoverText g_cardOn g_cardRect g_cardText g_flashText g_flashColor g_flashAt g_pressCell g_dragging g_dropCell g_dropIn g_dropGrp g_extDrag g_oleOk g_oleAllow g_oleAutoDir g_oleAutoPt g_dragAutoDir g_dragAutoPt g_dragAutoSide g_dropOn g_oleInit g_cfShellIdList g_oleFilter g_oleFilterSaved g_pressGroup g_dragGroup g_dropGroup g_pressPt g_hoverActive g_tracking g_outSince g_wakeAt g_entered g_alpha g_fadeDir g_menuOpen g_hook g_hookH g_hookTid g_ini g_exeDir g_savedX g_savedY g_savedW g_savedH g_applySavedRect g_trayIcon g_traySz g_msgTaskbarCreated g_nid` |
| 拼音首字母 | `g_pyMap` |
| 布局 | `g_btnRect g_pressBtn g_btnZoneW` |
| 撤销 | `g_undo g_undoN g_redo g_redoN` |
| 配置 I/O | `g_outFile g_outBuf g_outLen g_outErr` |
| 对话框 | `g_dlg g_set` |
| 热键捕获 | `g_capMods g_capVk g_capOk g_capWarn` |
| OLE 拖放 | `g_drop` |
| 程序入口 | `g_searchHit` |

## 4. 已确立的不变量（可执行）

`docs/invariants.ps1` 是唯一实现，CI 直接调用。当前包含：

1. 导入表恰好 7 个系统 DLL。
2. ini 读键集 == 写键集（含 `kPalKeys` 表驱动的调色板键）。
3. 禁用 CRT 拼装原语；自身 exe 路径只经 `SelfPath()`（唯一实现，统一封 NUL——
   裸调 `GetModuleFileNameW` 超长时不写结尾 0）。
4. 编译单元集合 == `{claunch.asm, claunch.c}`。
5. `claunch.exe` ≤ 100000 字节。
6. 分段表：`claunch.c` 里每个 `// ---- 段名` 都与本文件第 2 节逐条对应——
   顺序一致、不重复、无未登记段。
7. 调色板：`Palette` 的字段集 == `kPalKeys` 的键集（加字段必须同时给 ini 键与
   对话框标签，否则编译/CI 红）。
8. 全局状态清单：每个跨段 `g_*` 声明必须在第 3.1 节登记（双向，含总数）。
9. 契约名存在性：第 2 节「对外契约」列里写的每个标识符必须在代码里真存在。
10. 设置页四路同步：`CreateSettingsPage` 建的每个自绘控件必须在
    `HandleSettingsCommand` 里有 `case`，反之亦然（漏了就是白按钮）。
11. 撤销快照读写同构：`UndoPush` 写进去的字段宽度序列必须与 `UndoPop`
    读回来的一一对应，且算长表达式与写入序列**双向**包含对方用到的宽度（宽度由
    `SZ_* ((int)sizeof(...))` 从 `Item`/`Group` 派生，改字段尺寸不会再三处错位）。
    每个用到的宽度都必须是 `#define SZ_*` 定义表的成员：两端同时换成字面量 `4` 时
    两侧依然「同构」，但尺寸的真源头从 `sizeof` 退化成两份抄写。
12. 容量参数不写字面量：形参名 `int cch/cap` 的函数（`wcpy/wcat/wfmt/wfmtv/EscField/
    NameInitials/NameFromPath/SelfPath/AbsPath/RdLine/RegValueToPath/QueryAutostart/
    BuildTrayTip/ModsName/HotkeyName`）其容量实参、`DlgField` 初始化的容量列、
    截断判定 `if (wfmt(buf, ACNT(buf), ...) < 300)`，以及 `memcpy/memmove/CopyMemory/
    RtlCopyMemory` 的字节数位，都必须是 `ACNT(目标数组)` / `SZ_*`（现算的派生表达式除外）。
    否则数组尺寸就有第二份手抄副本：写短了静默截断，
    写长了越界写，比较写错则把“已截断”当成“成功”。这一条由**签名**发现带缓冲的
    函数，不维护白名单：新加一个 `int cch` 函数，检查自动覆盖它。写进调用方
    缓冲的函数显式收 `int cch`，因为数组参数在函数内已退化成指针、`ACNT` 失效。
13. 前置声明集中：`static ...(...);` 形式的前置声明只允许出现在第 2 节的「跨段契约」
    段里。单编译单元中，前面的段要调后面的段只能靠前置声明（C 的硬要求），它是
    唯一的合法「反向依赖」渠道；散在各处的声明让「谁提前使上了谁」无法在一处读完。
    该段只装声明，不装实现（行首的 `{` 就是函数体）：`SyncAndSave` 曾住在那里，
    找「谁提前用上后面的段」的人会先读到一段业务代码。实现回自己的段，调用点早
    于定义的才把声明留在契约段（当前只有 `SyncAndSave` / `ExitApp`）。
14. 构建开关单一来源：产品编译/链接命令行只住在 `build.ps1`；CI 必须调它
    （`./build.ps1`），任何入库文件（`*.md/*.yml/*.ps1/*.c`）里再出现一行
    可粘贴的 `cl ... /link` / `ml64 ... /c` 即红。以前开关有三份副本（本地
    `build.bat`、workflow 的 `run:`、README），改一处另两处静默不跟。
15. 单行文字绘制单一入口：选字体 + 透明底 + 单行垂直居中标志 + 文字色这四件套
    只住在绘制段的 `DrawText1`（原来十几处各写一遍，漏一件就是白底或换行）。
    只留两处「例外：」——`PaintWindow` 给三个绘制段共选一次正文字体、格子标签
    不为每格加一次 `SelectObject`；例外处必须就近写明理由，否则红。
16. 区域判据单一来源：光标落在侧栏 / 网格 / 标题栏的判断只住在布局段的
    `InSidebar` / `InGridArea` / `DropGroupAt`（`GroupAt` / `CellAt` 是它们的底）。
    这两条判据曾在内部拖动、外部拖放、右键、滚轮五处各抄一遍：改一处就有一处「光标
    算在网格区」与另一处不一致，表现为落点高亮、右键菜单、滚轮去向各说一套。
17. 窗口不透明度单一入口：`g_alpha` 是唯一所有者，落到窗口只经 `ApplyAlpha`。
    从前六处各写一遍 `SetLayeredWindowAttributes`，其中两处各自算 `AlphaMax()`，
    于是「窗口写成满不透明、状态里却是 0」的不一致活了下来。
18. 探针清单与文件同步：`tests/run.ps1` 的 `$probes` 必须与 `tests/*.c` 一一对应。
    新增一个 `tests/xxx.c` 却忘了登记，探针就永不运行——比没有探针更糟（假绿）。
19. ADR 引用必须落地且一号一条：`BACKLOG.md` / 本文件 / README 里写的 `ADR-NNN` 必须在
    `DECISIONS.md` 里有定义，且同号不得出现两次。这个仓库已两次出现「引用了不存在的
    ADR」（ADR-007、ADR-023/024）：读者跳过去发现空，等于把决策上下文丢了；而重复号
    更阴——同一个决策两份记录，改了签名只跟着新写的那份走（ADR-021/024 实际发生过）。
    作废时留墓碑（`## ADR-NNN ·（已并入 …）`）不重编，引用就不会断。
20. 面板唤醒单一收尾：显示 + 淡入 + 重启隐藏心跳只在显示段的 `ShowPanel(cmd, activate)`
    里做（带显示命令的 `ShowWindow(g_hwnd, …)` 与 `StartFadeIn()` 都只许在那里出现）。
    热键/贴边/拖放兜底/钩子四条唤醒路径曾各写一遍，唆一条就是「面板弹出来三秒后
    自己消失」；`SW_HIDE` 不在此列（隐藏另有出口）。cmd 的差异由调用方就近写理由。
    唤醒**前置**同理收在同一个函数：`HotkeyRetry()`（被占时自愈）、`InitOleDrop(g_hwnd)`
    （先注册拖放目标再显示）、`WakePrune()`（失效清理，排在最后——它可能 `SaveConfig`）。
    三条都是幂等的，各路径自带一份的代价不是多跑一次，而是**某条路径漏写**：拖放/钩子
    唤醒曾经不注册 OLE 目标，首次由它们唤醒时面板接不住拖放。
21. 清单与实现同步：本文件的编号列表 == `docs/invariants.ps1` 里 `# <n>` 形式的检查编号
    （双向）。只加了检查不写文档，读者就看不到这条约束；写了文档没实现就是假承诺。
22. 术语表与代码同步：`docs/GLOSSARY.md` 反引号里的标识符必须在代码里真实存在。
    术语表的价值是「概念 → 唯一标识符」；写个不存在的名字就成了幻觉，反而引着后来者
    去造一个平行的新实现（正是它要治的病）。
23. 窗口几何单一来源：`FitRectToWorkArea(RECT wa, x, y, w, h)` 收「想放哪 + 多大」、
    返回唯一矩形，不收指针形参（`&wr` 即红）。in/out 形状要调用方在函数之外自己摆
    `right/bottom`，四条定位路径就成了双份维护：`MoveToPoint` 钳制后位置走了新矩形、
    `SetWindowPos` 仍传旧宽高（面板大于工作区时越界），`SettleDocked` 得写注释解释
    为什么要先摆右边。调用方只回答「放哪、多大」，收进工作区的算法就只在一处。
24. 命令行容量单一来源：`CreateProcessW` 的 `lpCommandLine`、`HKCU Run` 里登记的启动串、
    以及 `explorer /select` 的参数，缓冲宽一律写 `CMD_MAX`——它由 `Item.path` / `Item.args`
    的**字段声明**派生（`ACNT(((Item *)0)->…)`）。此前四处各写一个手算值
    （`MAX_PATH + 208` / `+16` / `+4` / `+8`），每个都是「`args` 宽 192」这条知识的副本：
    字段一改宽，命令行就在别处静默截断——而 `wfmt` 写满即停、不报错，截断后的命令行
    会去启动另一个程序（比启动失败危险得多）。拼装点也只剩 `CmdLine()` 一个。
25. 回执通道单一来源：`FlashMsg`（标题栏闪现，纯绘制原语）与 `TrayBalloon`（托盘气球）
    只许在 `Notify(text)` 体内被调用，面板可见性判据（`IsWindowVisible(g_hwnd)`）也只许
    写在那里。此前每个调用点自己决定闪在哪，于是设置页（从托盘菜单打开时面板是隐藏的）
    里点开机自启、改外观颜色、调不透明度，回执全落在看不见的标题栏上——「操作有反馈」
    在界面上等于没有。同页的热键冲突提示却走气球，同一屏两种通道。
26. 钩子线程的两条「状态来自外部事件」约束：读左键镜像 `s_lbtnDown` 一律走
    `LBtnHeld()`（镜像说「按着」时用 `GetAsyncKeyState` 核对），因为 `WH_MOUSE_LL`
    在 UAC 安全桌面收不到事件，漏一次 `WM_LBUTTONUP` 就永久卡死；且 `HookThread`
    必须先建线程消息队列再 `SetWindowsHookExW`，否则 `PostThreadMessage(WM_QUIT)`
    无处可落——线程等不到退出，底下的 `UnhookWindowsHookEx` 也跟着不执行。
27. 配置字段转义成对：ini 条目行用 `|` 分五个字段，名/路径/参数/提示里出现 `|`、`%`、`CR`、`LF`
    时由 `EscField` 按转义表 `kEsc` 编码成 `%7C` / `%25` / `%0D` / `%0A`，读回时 `UnescField` 按**同一张表**
    解码。此前写侧只把 `|` 就地改成 `_`：用户的参数（`cmd /c "a|b"`）被静默篡改，存进去
    就再也不是原来那句——而用户只看到条目启动失败。风险从「静默截断」变成「存得进读
    不回」，所以门禁盯两件事：两个函数都必跑 `kEsc`表，且 `'|'` 字面量只许出现在
    `SplitField`/`EscField`/`UnescField` 三处（别处手写分隔符就是分、合各记一遍）。
    CR/LF 一并在表里：一个字段占一行是这个格式唯一的硬约束，写侧不自己守就是「条目
    被拆成两行」——后半截成孤儿行，下次落盘永久抹掉（粘一列路径就是这种输入）。
    行长 `LINE_MAX` 也随之从字段声明派生（`ESC_MAX`=3×字宽）：转义会把一行拉长到
    三倍，旧的手写 1200 会静默截掉最长那个参数——同样是数据丢失而不是显示问题。
28. 人工验证清单不得悬空：`docs/MANUAL.md` 里反引号中的标识符必须在代码里真存在，
    且清单不能为空。这份清单装的是「CI 测不了、只能人手验」的断言（UAC 安全桌面
    丢事件、钩子线程退出时序、首次唤醒接拖放、回钐落点、转义字段实机往返）。
    不登记的未覆盖断言与已验过的断言在仓库里长得一模一样；而写个不存在的函数名，
    验证失败时人会去查一个不存在的实现。`tests/smoke.ps1` 同理不进门禁，但至少
    有紧跟可跑的一条命令。
29. 读不懂的配置不裸覆盖：LoadConfig 确实读到了行、却一个分组/条目都没解析出来时
    （UTF-16 存错、ANSI 乱码、格式改过），保存会拿默认值整体覆盖整份文件。原文必须
    先进 `claunch.bak`，且备份不覆盖已有备份。换尾名一律走 `IniSibling`：它要求尾名与
    ini 名等长（`claunch.tmp` / `claunch.bak` 都是 11 字符），不等长就拒绝——两边各手写
    一份换名，早晚会漂。`tests/e2e.ps1` 场景 2 用真二进制验这条。
30. 可视带只有一个内容坐标上界：`SlotLimit()`（屏幕末行往后一格）。绘制行上界、
    `CellAt`/`SlotAt` 的命中上界、键盘悬停末界三处都读它。这三处曾各写 `g_slots`
    ——那是「一屏能装多少格」（屏幕容量），跟内容坐标不是一个空间：一滚动，屏幕
    末行映射出的内容下标就超过 `g_slots`，整行成死区（画不出也点不中，点下去变成
    拖窗口）；滚过 `Rows()` 拍后整个格子区一行都画不出来。`tests/gridtest.c` 用
    「格子几何中心必须命中回自己」逐滚动位验这条；`g_slots` 现在只出现在
    `UpdateCell`（算）与 `ScrollMax`/翻页步长（一屏几格）里。
    同一条还管「滚动终点必须是整行」：`ScrollCellIntoView` 的可见带高必须是
    `Rows()*RowPitch()-g_gap`（整行），不能用 `g_ch - g_titleH`（含不足一行距的
    零头）——后者算出的终点落在半行上，首行被切开、目标格底部被截断。
31. 探针「编译成功才算跑过」：`tests/run.ps1` 编译前先 `Remove-Item $exe`，编译后
    再判 exe 是否存在。原先只判存在，编译报错时上一次的二进制还在，坏源码照样
    报 PASS——门禁自己在说谎。装不下的配置（超 `MAX_GROUPS`/`MAX_ITEMS`）同样算
    「读不懂」的一类：超限部分会被下次保存永久削掉，所以也必须先进 `claunch.bak`
    （`dropped` 计数）。`tests/cfgtest.c` 第 9 组验这条。
32. 撤销快照包含「分组滚动位」：`SnapSave`/`SnapLoad` 把 `g_scrollMemo`（`MAX_GROUPS*4`
    字节）写进快照。删组会把备忘录整体顺移，快照里没有它就回不去——撤销后切组
    停在前一个组的滚动位，看着像没撤销。新组由 `AddGroup` 清零，不继承顺移留下的
    尾巴。`tests/cfgtest.c` 第 10 组用 `UndoCmd()`/`RedoCmd()` 真入口验往返。
33. 直启必须带工作目录：`CreateRun` 在调用方没给工作目录时回退到**目标自己的目录**
    （`DirOf`，Explorer 的惯例）；`ShellExecuteW` 兜底带同一个目录。继承本进程的
    CWD 是一类静默错结果：自启时 CWD 是 `System32`，便携程序会在 `System32` 里找
    自己旁边的配置文件，`cmd /c x.bat` 里的相对路径也落到别处去。裸命令名
    （`explorer.exe` 这类靠 PATH 找的）与装不下的路径返回空串——只能继承。
    `tests/cmdtest.c` 第 6 组验目录推导（含盘根 `C:\`、UNC、裸命令名、装不下）。
35. 驻留不许泄漏：`tests/e2e.ps1` 场景 4 用 `GetGuiResources` 量真进程的 GDI/USER
    对象数，跑 40 轮「换主题 → 显示 → Esc 隐藏」（笔/刷/笔重建、双缓冲惰性建与
    释放全在这条路上）。这一类只能实测：泄漏只是静默变多，几百次唤出后画不出帧、
    图标变空白，没有哪一步会报错。只打印不断言等于没测，所以断言写在同一个场景里。
34. 撤销栈降级必须出声，且先断重做：`UndoPush` 在 `SnapSave` 失败（OOM）时仍要
    先把重做栈清掉再返回。留着重做栈的后果不是“多一层历史”，而是 `Ctrl+Y` 把
    刚做的这次破坏性操作整个弹掉（撤销方向可逆、重做方向不可逆）。失败分支必须
    `Notify`：静默跳过一层时 `Ctrl+Z` 会回到更早的状态，用户会以为“撤销把这也
    一起撤了”。这条只能靠源码级不变量守（OOM 无法在探针里稳定复现）。

不变量编号只有一个解析处（`docs/invnums.ps1` 的 `Get-InvariantNumbers`）：双向同步与「每条不变量
都得有雷」都读它，且只认 `# NN 标题` 一种头部写法——两种写法就是两份口径，漏掉的那份不出声。

「行为」由另一套门禁看着：`tests/run.ps1` 编译并跑一批 `#include "../claunch.c"`
的探针（名字推导、搜索打分、配置读写失败语义、撤销快照往返、行缓冲、格式化原语、
相对路径往返、托盘提示、键盘导航的可见性、网格几何互逆与滚动可视带、拖动中点键的
守卫、四个外来数据入入口（ini 值 / 拖放文件 / .lnk 快捷方式 / 注册表 Run 值）的
对抗测试、逐 bug 属性、交互延迟预算）。改到这些语义时应先加/改探针再改代码——
门禁与代码同库同提交，CI 不区分「本地才能跑」。真的需要窗口/键鼠的探针
（悬停、拖放、截图差分）放 `tmp/`，那是实验台，不入库。

“哪些函数从来没有一条断言提过”不再靠感觉：`tools/covermap.ps1` 扫 `claunch.c` 的
所有 `static` 函数（解析器与不变量 12 共用 `docs/invnums.ps1` 的 `Get-SourceFunctions`），
按函数体行数倒序列出**测试语料里零引用**的。两个口径分开数：`tests/` 提过 = 行为，
`docs/*.ps1` 提过 = 形状（有人读过，不等于被跑过）。零引用也不等于没测：消息处理器
只能经 PostMessage 走到。R112 首张图上，327 个函数有 236 个（72%）没被提过，它挑出的
第一个真洞是 `ClipGet` 的粘贴归一逻辑（已拆成 `ClipNormalize` 并用 19 条期望值钉住）。

`tests/latprobe.c` 是唯一量**运行时预算**的探针（QPC 微秒级：每敲一个字含视图重建、
128 个文件一次落位、一次整屏重建）。它不能靠源码形状守——所以 `docs/canary.ps1`
有第二种回执来源：雷名带 `P` 字段的条目会真去跑一次探针，收 `FAIL` 行当回执。
它的编号故意不是纯数字（`P1`）：纯数字会被当成「某条不变量的雷」，把
「这条不变量没有雷」的警告顶掉。

## 5. 扩展手册（改这里有唯一正确答案）

- **加一个配置项**：`LoadConfig` 的 `[Main]` 分支加读、`SaveConfig` 加一行
  `FmtLine`，再在 `docs/ARCHITECTURE.md` 第 3 节登记所有者。CI 的键集对称
  检查会逼你两边都写。
- **加一个主题颜色**：`Palette` 加一个字段 + `kPalKeys[]` 加一行（键名、
  `offsetof(Palette,…)`、对话框标签或 `NULL`）。读、写、外观对话框全部由表
  驱动，无需改别处；两处不一致时 CI 不变量 7 会红。需要派生色时在
  `PaletteDerive()` 里加。
- **加一个设置页开关**：`CreateSettingsPage` 建控件、`DrawSettingsItem` 给外观、
  `HandleSettingsCommand` 给行为、`RefreshSettings` 给初始读数，四者缺一不可
  （自绘控件不会自己同步）。不变量 10 会双向卡「建了没行为 / 行为没控件」，
  但外观与读数仍需人看：它们没有机器可验的对齐关系，所以设置页刻意不表驱动
  （见 ADR-008）。
- **加一个编译开关**：只改 `build.ps1` 里的命令行。README 与 CI 不再各自
  抄一份（不变量 14 卡住）；CI 跑的就是你本地跑的那一份。
- **加一个菜单项**：`IDM_*` 常量 + 对应 `Show*Menu` 的 `AppendMenuW` + 同一函数
  里的 `switch (cmd)`。菜单只做分派，业务放在被调用的函数里。
- **命名与术语**：先查 `docs/GLOSSARY.md`（概念 → 唯一标识符 + 禁用同义词）。
  新概念就补一行；那里没有自己的行，就先给它定词再写代码——同义词是平行实现
  的入口。反引号里的名字必须真实存在（不变量 22）。
- **加一个 `Item` 字段**：四处代码 + 两处持久化。代码侧是 `Item` 声明（尺寸的
  唯一来源，`AddItemRaw`/`ItemToClip`/`PasteItem*` 的容量全取 `ACNT`）、
  `AddItemRaw` 的参数与赋值、`ClipItem` 结构 + `ItemToClip`/粘贴两侧赋值、
  `UndoPush`/`UndoPop` 的 `SZ_*` 与读写、属性对话框的 `DlgField f[...]`；
  持久化侧是 `SaveConfig`/`LoadConfig` 的 `Items` 五字段行。抄错其中任意一处都是
  静默数据丢失，所以不变量 2/11/12 与 `_Static_assert` 各自卡一段。
36. 「注册得上」与「该不该给用户注」是两条规则。`HotkeyOk` 判前者（修饰位合法、键不是
    修饰键），`HotkeyRisky` 判后者：单一修饰键 + 单键的组合（Ctrl+字母/数字、Alt+空格/
    回车/F4）一旦注册成全局热键，系统就把它从**所有**程序手里抽走——复制突然没反应、
    标签/窗口关不掉，而面板还藏在托盘里，用户根本想不到是启动器干的。两个入口都要问：
    捕获框拦手误（控制+字母是肌肉记忆，最容易误按），`LoadConfig` 拦已经写进 ini 的
    组合（旧版本写的、手改的）。双修饰组合（含默认 Ctrl+Alt+K）撞不上单修饰惯例，放行。
    它拦手误，不是安全边界：真想要 Ctrl+Q 也给。
36. 模态期两扇窗双向互斥：主面板与设置页可以同时在屏上，而属性/外观/热键三个模态框
    都只遮住自己的 owner。不遮另一扇时它照样能点（外观框开着还能去设置页换主题），
    而外观框落地时写的是整份 17 个颜色 + 不透明度，刚改的就被盖回去且一声不响。
    `RunModal` 因此成对禁/放「另一扇窗」；也正因如此，模态建窗只允许走它
    （`CreateCenteredPopup` 调用点恒为 2 处，新框绕开就没有互斥）。
37. 拖面板贴边改的是 `g_dock` 本身，而「贴边唤出」五枚胶囊的选中态是绘制出来的
    （`DrawSettingsItem` 里按 `g_dock` 现算），不会跟着变量走。设置页非模态、面板拖拽期间一直能用，于是「把标题栏
    拖到屏幕边缘」之后磁盘上已是 `Dock=1`、胶囊还停在旧选中，两套说法一直维持到下次
    打开设置页。改 `g_dock` 的交互路径一律要顺带刷设置页。
38. 模态框的位置是按 owner 居中算的。面板贴边停靠又很短时（贴下沿、只有几条），owner
    的中心就落在屏幕下三分之一，算出来的框会把底部那排按钮压到任务栏下面，小屏上还
    会横向出界（1536x816 实测右 94px / 下 79px），点不到也没有任何提示。居中之后必须
    过一遍 `FitRectToWorkArea`——面板自己摆位也是这么收的。

39. 菜单项得按状态各自判断，不能借一个 flag 嵌住另一个。标题栏右键菜单把「重做」写在
    `if (g_undoN)` 里面：撤销到底之后 `g_undoN==0` 而 `g_redoN==1`（栈非空、只是撤销
    指针到头），这一项就从菜单里消失了——同一时刻格子弹的菜单里它还在。两项各自独立
    判断。另一条：同一张弹出菜单里两个条目不许争同一个助记符（`格子属性(&R)` 与
    `重做(&R)` 撞了，后者永远选不到）。
40. 键盘得能从零起步。热键唤出时鼠标常常不在面板上，`g_hoverCell` 是 -1；方向键分支
    原来把 `c=-1` 归一成 0 后立刻 `nc=c-1=-1` 撞上越界返回——左/上按了没反应，右/下
    还跳过第 0 格，而回车只启动悬停格，于是整块键盘用不了（同一段里的 Home/End/翻页
    却能建立悬停，所以这是不一致而不是设计）。无悬停时方向键先建立高亮、不多走一格，
    这个落点必须写在越界返回**之前**；旧悬停值要单独存一份，否则重绘时撤不掉高亮。
41. 启动要去抖，而且只去“同一格”。键盘自动重复 30ms 一发，而面板要等新进程抢焦点
    （或鼠标移出自动隐藏）才收起：实测按住回车 400ms 把同一格开了 4 次。`LaunchView`
    对“同一格 + 600ms”忽略后续命令；**换格不去抖**，否则“方向键选下一个再回车”这种
    正常连操会被误杀（那是路径，不是重复）。
42. 名字剥完什么都不剩时，退回路径。`NameFromPath` 是条目/粘贴/拖放/对话框四条取名
    路径的唯一入口；盘根（`C:\`）和尾随分隔符（`C:\a\`）剥完是空串，格子就成了
    “没字的砖”——图标还在、悬停文字变成 ` · 常用`。兜底写在 `NameFromPath` 里，
    顺手把尾斜杠回收（`C:\a\` → `C:\a`，`C:\` → `C:`），不许分叉到各调用方各自补。
43. 条目文字只从 `ItemSetText` 进来，名字为空只该发生在“路径也为空”。配置是文本，
    `N=` 可以手改成空——那种条目的路径是好的、名字却空，仍然是一格没字的砖。
    所以 `ItemSetText` 收尾处兜一层：有路径却没名字就 `NameFromPath`（不许各调用方
    各自补，那正是上一条禁止的形状）。分组同理：`G0=` 空一个就是看不见的页签，
    `AddGroup` 必须落成 `未命名`。

44. 分组顺序变了，它的“上次看到哪”也得跟着变。`g_scrollMemo` 按下标存滚动位；
    删组那条路已经搬了它（否则剩下的组全继承邻组的滚动位置），拖动排序却只搬
    `g_groups`——同一个坑的另一半：排完序两组互换滚动位置，切组时跳到别人的位置。
    凡是重排 `g_groups` 的地方，`g_scrollMemo` 必须按同样的位移搬一次。

45. 视图变了，悬停托管的两样得一起重算。标题栏文字与悬停卡片都在回答“当前这个
    下标里现在是谁”；滚动缓动一拍、Ctrl+滚轮缩放、窗口改尺寸、删组——这四处都会
    在不换悬停下标的前提下把内容换人。若只刷卡片，文字就停在旧条目名上，而回车
    启动的是新条目（`g_hoverText` 的唯一写入点是 `SetHover`，不重算就一定不变）。
    四处只许走 `RefreshHoverView`（= `UpdateHoverText` + `RefreshCard`）。
    数据变更（增/删/换/互换/清理）另走 `SyncAndSave`（那两样 + 托盘提示 + 重绘 +
    落盘）；拖入文件落到当前组也算——`DropFinish` 只刷卡片就是第三节手搓组合。
46. 撤销栈是整份状态的快照，不是操作日志。某个入口改了快照里的状态却没 `UndoPush`，
    Ctrl+Z 并不会“跳过”它：弹出来的快照来自更早的一次操作，于是一次撤销回到两件事
    之前（用户看到的是“撤销把上一个也撤了”），Ctrl+Y 同样。条目/分组入口逐个点名
    （插格/清格/删格/剪枝/粘贴/分组重排/新建组/删组/批量拖入/拖放互换/两个右键菜单），
    漏压栈 = 一次数据改动没有退路。视图变更（滚动/缩放/主题/贴边）不进此表：它们
    不在快照里，压了反而多出一层空撤销。分组名只有一个写入口 `GroupSetName`（空名
    落成「未命名」只在那里一次）；模态框改副本、确认才落地，否则“先压栈”压在改动之前。
47. 两个滚动区一条钳制规则。格子区是 `g_scroll`/`g_scrollTo`（动画一对），侧栏是
    `g_grpScroll`；两者都是「像素偏移 × 内容高 × 可视高」，所以内容或可视高一变
    就得钳回范围。`OnSize` 一直是两个都钳，删组却只钳了格子区：16 个分组滚到底、
    删到只剩两组，侧栏每一行都画在窗口上方（看起来像分组全没了），点空白还会命中
    原先看不见的那一行——只有「滚轮恰好滑过侧栏」能把它拉回来。写 `g_grpScroll`
    的地方逐行点名（钳制 4 行 + 滚入视图 + 滚轮 + 拖动自动滚），白名单外的写入点
    门禁直接报出来；`DeleteGroup` 必须两个都钳。`tests/gridtest.c` 第 ⑧ 组真入口
    删组验往返。
48. 条目换组只有一个写入口 `ItemSetGroup`，它顺手 `ViewDirty()`。视图 `g_view` 是
    按当前组（有过滤词则全组）过滤出来的表，形状依赖「条目挂在哪个组」；先改
    `group` 再读 `ViewCount`/`ItemAtView` 就拿到旧成员表。`SelectGroup` 在「拖进的
    正是当前组」时早退（不换组就不收尾），所以「过滤视图下把别组条目拖到当前组行」
    这条路没人兜：归属变了、屏幕还是旧排布。裸写 `g_items[].group =` 只准出现在
    `ItemSetGroup` 体内；`AddItemRaw`/`UndoRestore` 的 `it->group =` 是给刚分配/
    刚恢复的槽赋值，各自随后 `ViewDirty()`。
49. 模态框的键盘闭环靠 `IsDialogMessage`（`RunModal` 里 `!tabNav || IsDialogMessageW`）：
    Tab 换焦点、回车点默认按钮、Esc 发 `WM_COMMAND(IDCANCEL)`，全在它肚子里。
    去掉它，属性框/外观框就只剩鼠标，用户拿不到「取消」的退路。热键捕获框是例外
    （`tabNav = FALSE`）：它自己吃 `WM_KEYDOWN`，所以 Esc 必须自己处理
    （`CapProc` 里 `vk == VK_ESCAPE && !mods`）。这两处都是系统的约定而不是我们
    写的逻辑，被「简化」掉时不会报错，只会静默失效；`tests/pixels.ps1` 第 4 条
    从真实对话框上验回车/Esc。
50. 对话框的编辑框上限 = 字段容量（`EM_SETLIMITTEXT cch - 1`），不设就是 Win32 默认
    的 32767。字段只有 48/260/192/96 字，超长输入在 OK 时被 `GetWindowTextW` **静默
    截断**——屏幕上看到一个值、存下去是另一个（参数可能被截在引号中间，启动就错）。
    上限按 `c->f[i].cch` 算而不是写死数字：加字段时带对容量，不用再想这件事。
51. 配置落盘失败不可静默（`SaveConfig` 两条失败路径都走 `CfgSaveFailed`）：置脏让心跳
    重试，并且**只解释一次**。磁盘满、目录只读、安全软件锁住时，不写盘没人知道；
    用户看到的是「设置都生效了」，重启后全变回去，只会以为这程序记不住东西。
    「只一次」是刻意的：这是个每秒都在重试的失败，说一次是告知，说一万次是把用户
    训练成忽略提示：写成功一次就复位，下次再失败仍会说。`tests/e2e.ps1` 的「只读配置」
    场景从真文件上验：钉只读→改动不落盘且进程活着→解锁→改动自己补上去。
52. 容量到顶必须出声：`InsertSlotAt`（插入格子）、`PasteItemNew`（Ctrl+V 追加）、
    `NewGroup`（新建分组）到顶时原本都是「按了没反应」；粘贴那条还无条件回一句
    「已粘贴」——给没发生的事盖章（与 R35 的空剪贴板、假 COPY 回执同源）。
    三处都要 `Notify*` 解释原因，粘贴的回执必须看 `PasteItemNew` 的返回值。
    配置装载不在此列：装不下的行另有 `.bak` 兜底，启动时弹「格子已满」只是噪音。
53. DPI 切换（`OnDpiChanged`）必须一次换完五样：`ScaleMetrics()` / `MakeFontsAndBrushes()` /
    `UpdateCell()` / `DropAllIcons()`，末尾还要 `ClampScroll(); ClampGrpScroll();`。
    漏一样就是「挪到另一个显示器后只有一半跟着变」。收钳那两条尤其隐荫：跨屏后像素
    尺寸不变时系统**不发 WM_SIZE**，`OnSize` 里的收钳就不会跑，而行高随 DPI 变了 →
    滚到中段再换屏＝滚过尾部，格子整排画到标题栏上方（与 47 逐组那处同一个病）。
    这条只能做形状门禁：本机只有一块 96dpi 屏，而 `WM_DPICHANGED` 的 `lParam` 是进程内
    `RECT*`，跨进程塞不进去。

54. 滚位是「行高中子 × 内容长度」的派生量，两处写点都要重算：
    - `UpdateCell()`：换栅格（改单元格大小 / 改窗宽 / 换 DPI）后行高变了，旧滚位停在
      旧行高的中间 → 顶行被切一半，鼠标往下指永远是错位的一行，得盲滚一格才对齐。
      `g_scroll = g_scroll / RowPitch() * RowPitch();` 往下对齐到新行高。
    - `ItemSetGroup()`：把条目挪出当前组（删组重编号、拖去别组）后视图变短、滚动上限
      变小，旧滚位没人收 → 整屏空白，要自己滚回去才看得见东西。和 `ViewDirty()` 一起收钳。
    两条都由 `tests/seqtest.c` 的随机操作序列守着（它不看画面，但「滚位不是行高的整数倍」
    与「滚位越过滚动上限」都是纯算术事实）。`UpdateCell` 那条单靠 52 的成对检查发现不了：
    `OnSize` 里那一对只保证「收到尺寸就收钳」，收钳到一个非整行倍的位置仍然是错的。

55. 真机门禁不得抢占用户的桌面。以前的画面门禁会 `SetCursorPos` 把鼠标拽走、用
    `IDM_TRAY_SHOW` 抢前台——测的东西是对的，代价是人还在打字就跳出一个大窗口、
    鼠标自己跑掉。规矩写在 `tests/uiquiet.ps1`，三件事：
    - `Wait-UserIdle`：`GetLastInputInfo` 等 1.5 秒没输入才动屏幕，最多等 30 秒，
      等不到就报「不碰屏幕」直接退出（宁可不测，也不抢）。
    - `Show-Quiet` / `Show-PanelQuiet`：先 `SW_SHOWNOACTIVATE`（只显示、不激活、
      不改 Z 序）；这个面板靠前台活着，不行才回落到命令 ID，且说清回落了。
    - 完全不调 `SetCursorPos`：`tests/cellpix.ps1` 已改成零鼠标（数字与旧版逐字相同），
      因为悬停高亮在「所有场景同位置」时会在差分里抵消，不需要把鼠标钉在窗外。

56. 摘取式自己得先命中。所有不变量都是「`Match($src, '(?s)static foo(…)\r?\n\{(.*?)\r?\n\}')`
    拿到函数体，再对函数体做断言」。函数一改名，`Match` 失败 → 组是**空字符串**，于是：
    - 「函数体必须含 X」类（`-notmatch`）→ 空串不含 X → 偶然报红（能发现，但报的是别的错）；
    - 「函数体不得含 Y」类（`-match`）→ 空串不含 Y → **静默通过**：不变量变成装饰。
    所以 `docs/invariants.ps1` 开头拿它自己审一遍：文件里每个以 `(?s)` 开头的字面量都必须在
    `claunch.c` 里命中，否则立刻报红（不等汇总：空串继续往下跑时可能提前抛异常把汇总吞掉）。
    同时监三条自保：捕获组必须非空且以 `(?s)` 开头、扫出的条数不得 < 30、注释里的反例用
    省略号（`...` 或 `…`）标出并跳过。
    **这条门禁自己曾是一个空转**：`$selfPat` 第一次写时丢了括号 → `Groups[1]` 是空串 →
    `Match($src, '')` 永远命中 → 整段自审什么也没检查却全绿。是 56 号的雷把它抓出来
    （雷期待「摘取式没命中」，实际只红了别的，于是 canary 报“红了，但不是因为期望的那条”）。
    门禁的自卫措施与产品代码一样，也需要一颗雷。
57. 滚位只有一套对齐口径。`RowPitch()` 是 `g_cell + g_gap`，而 `g_cell` 由列数反推——
    每拉一下窗宽行距就变，于是「行距的整数倍」这个口径同时过期在**三份**副本上：当前值
    `g_scroll`、缓动目标 `g_scrollTo`、切组备忘 `g_scrollMemo[]`（撤销快照里存的也是备忘）。
    54 条以前只有 `UpdateCell` 对齐了当前值，于是「拉宽窗口 → 切到另一组 / Ctrl+Z」会把
    旧行距的滚位原样恢复回来：首行被切掉一截，而且滚轮步长也是行距的整数倍，怎么滚都
    平移不掉这个偏移（只有滚回 0 才消失）。现在口径只有 `AlignScrolls()` 一个实现，
    `UpdateCell` 与 `SnapLoad` 两个恢复入口都必须走它，它自己必须覆盖三份。
    `tests/seqtest.c` 的随机序列 3000 步 × 4 种子撞出 216 次。

58. 清单与代码同步。`docs/ARCHITECTURE.md` 反引号里的标识符必须在真实文件/代码里存在：
    带已知扩展名的按 `Test-Path` 核（裸文件名允许落在 `docs/` 下），纯标识符者要求在
    源码+测试+文档里出现 ≥2 次（只出现一次的多半是笔误）。口径是逐行取反引号对——
    整文件正则会因为散文里一个落单的反引号把整段正文吞成一个「标识符」（实测整文件
    428、逐行 399，后者才是真的）。`docs/GLOSSARY.md`（22）与 `docs/MANUAL.md`（28）
    早有同款，唯独体量最大的这份没有。

59. 每个窗口类至少被人碰过一次。`RegClass(NAME, …)` 注册的每个类，其字符串字面量必须在
    `tests/` 里出现过。零引用不一定漏测（可以直接用类名），但零引用一定是这个窗口从来
    没人验证过：`ClaunchCapWnd`（全局热键的按键捕获框）就这么躺了十几轮，而它一旦卡死，
    `RunModal` 的模态循环不返回、整个消息泵停摆。这条只防「完全没人看过」，不代替行为断言。

60. 像素探针的区域边界必须从产品几何派生。`tests/pixels.ps1` 的侧栏宽与标题高得从
    `g_sideW` 与 `TITLEBAR_H` 的初值算出来（`Round(N * $kdpi / 96)`），不许写百分比：
    曾经用 10% / 5.5%，而真值是 `S_(84)=105` / `S_(34)=42`，差 20%——标题区把侧栏顶上那格
    挖了进去，悬停名字的变化量被稀释到 0.38%，门禁绿着却量着一块不存在的区域。

61. 移动物理鼠标只许有一个落点。全 `tests/*.ps1` 里只有 `tests/pixels.ps1` 允许真调
    `SetCursorPos`——它的自动移出收起（`HIDE_DELAY_MS`=30 + 心跳 120ms）要判「面板真被
    人占着」，这只有真光标在框内才能证。其余脚本一律不碰光标：规矩 55 只要求「调它就得等
    用户空闲」，但等空闲只是把打扰挪到人没在打字的时候，人看着屏幕时鼠标自己跑掉同样是抢
    电脑。要测悬停就用不可见输入（PostMessage），要测真实光标就归 `tests/pixels.ps1`。

67. 探针不许自带产品副本。`tests/libtest.c`、`tests/rdlinetest.c`、`tests/nametest.c`
    曾经各自抄了一份 `wcpy` / `RdLine` / `NameFromPath` 来测，于是产品改了、探针照样绿：
    R104 在 `RdLine` 里真找到一处——行缓冲被填满且截断处正切在半个 UTF-8 字上时，严格
    解码失败→退 ANSI→宽化后又超 `out` 容量→返回 0，整行读成空字符串，条目凭空消失。
    规矩：探针直接 `#include "../claunch.c"`；没有 include 的探针不得定义与产品同名的
    `static` 函数（`docs/invariants.ps1` 扫全 `tests/*.c` 查这一条）。

68. 入库的 `.ps1` 必须是带 BOM 的 UTF-8。Windows 自带的 `powershell.exe`（5.1）按 ANSI
    代码页读无 BOM 的文件：中文注释解码成乱码不说，连行尾都会被吃掉（`。` 的 UTF-8 尾字节
    在 GBK 下当引导字节，把下一个字符连同换行一起吞了）。后果不是“注释乱码”，而是
    **整份脚本语法错**：README 写的 `pwsh -File build.ps1` 换成 `powershell -File build.ps1`
    直接报 `Unexpected token 'ml64'`，全仓 17 个脚本一起哑掉。`pwsh` 是额外安装的，
    默认机器上只有 5.1，所以 BOM 不是可选项。`*.c`/`*.asm`/`*.md` 保持无 BOM（编译器带
    `/utf-8`，GitHub 也不认 BOM）。

69. 门禁必须跑静态分析器。`build.ps1 -Analyze` 加一道 `/analyze` 编译（只看编译期，
    不链接），`tests/gate.ps1` 的 build 步骤带 `-Analyze` 跑。R111 头一次跑就抓到一条
    真隐患：对话框的条目数 `c->n` 只在拷贝字段的循环里被夹过
    （`i < c->n && i < DLG_MAX_FIELDS`），`c->n` 本身没夹；改由 `RunDialog` 入口夹，
    两个循环再各自当场夹一次（不靠“上一个函数应该已经夹了”）。同时删掉 4 个固定
    80 字节的路径字段，宽度改用 `GetWindowTextW` 的返回值定：告警不值得一条条
    suppress 掉。只认本文件（`claunch.c(N)`）的 C6xxx：`winreg.h` 的 C6553 与
    `__security_check_cookie` 的 C28251 不是本仓库的代码缺陷。这条不变量守着的是
    「分析器不许被拆下去」——它不因代码退化而红，只会因有人把 `-Analyze` 删了而红
    （雷就打在 `tests/gate.ps1` 上）。

