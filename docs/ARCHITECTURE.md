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

分段表的层号约束显式调用。调用方可使用同层或更低层的公开入口，段内函数可以共享实现。
同层之间同样检查循环。按 `pwsh -File docs/callmap.ps1 -All` 查看每段的直接依赖，
`-Edges` 返回函数级调用点。

| 层 | 职责 |
|---|---|
| L0–L1 | 原语、编译契约、字符串、格式化、搜索匹配与值域校验 |
| L2 | 数据与状态定义、布局、路径、快捷方式、窗口定位、热键和文件流 |
| L3 | 条目与分组、启动、绘制资源、图标和反馈通道 |
| L4 | 配置语义、分组视图、快照与槽位命令、剪贴板和整窗合成 |
| L5 | 面板和对话框生命周期、交互命令与 OLE 注册 |
| L6–L7 | 钩子、消息、拖放与进程入口 |

Windows 通过 `RegClass` 绑定窗口过程，`g_dtVtbl` 绑定 OLE 回调，钩子经私有消息通知 UI。
这些间接入口由真实窗口、拖放和消息探针验证。源码顺序决定前置声明的位置，依赖方向由第 2 节的
契约与层号决定。第 3 节记录状态写入和刷新职责。

## 2. 分段表（按源码顺序）

| # | 段名 | 层 | 职责（单一） | 对外契约 |
|---|---|---|---|---|
| 1 | 宽字符原语 | L0 | 无 CRT 的 `wcs*` 等价物 | `wlen_ wcmp_ wchr_ wrchr_ wstr_` |
| 2 | 常量 | L1 | 尺寸/时长/上限/类名与私有消息 | `MAX_* APP_CLASS WM_APP_* TIMER_* IDM_*` |
| 3 | 数据 | L2 | 条目、分组、剪贴板的内存模型 | `Item Group ClipItem g_items g_groups` |
| 4 | 状态 | L2 | 全局可变状态（窗口、滚动、悬停、淡入淡出、托盘、拖放、热键） | 全部 `g_*`、`AlphaMax` |
| 5 | 跨段契约 | L0 | 反向依赖的唯一声明区：定义在后面、却被前面的段调用的函数 | 全部前置声明（`static ...;`） |
| 6 | 工具 | L1 | DPI 换算、有界字符串与比较 | `wcpy wcat SplitField SameTextI`、`S_ ACNT`、`LowW` |
| 7 | 格式化 | L1 | 自备 `printf` 子集（含 ini 行）+ 各域的唯一钳制/校验谓词 | `wfmt wfmtv wNum wStr wToI wScanU2 ClampCellBase ClampOpacity IconSize HotkeyOk IsModVk EscField UnescField FindTextI IsSepW`、`wScanI4 ClampGroup HotkeyRisky` |
| 8 | 拼音首字母 | L1 | 中文搜索的拼音首字母映射（`Py*` 专指拼音，`Pin*` 专指置顶） | `PyMapInit PyInitial NameInitials MatchScore` |
| 9 | 布局 | L2 | 格子/侧栏/滚动条的几何与命中 | `UpdateCell Rows ColX CellRect SlotAt AddSlotAt GridSlotAt CellAt InSidebar InGridArea DropGroupAt ScrollMax ClampScroll ScrollTo SidebarContentH SidebarViewH GroupAddRect GroupVisible RememberGroupScroll RestoreGroupView SwitchGroup`、`AlignScrolls UpdateBtnRects RowPitch RowTop ViewDirty ViewCount ItemAtView BuildSearchView IsBlank EmptyView ShowEmptyGuide GuideAction GuideButtonRect SlotLimit NavigationTarget ScrollCellIntoView ClampGrpScroll GroupRect GroupAt InGridColumn BtnAt` |
| 10 | .lnk 解析 | L2 | MS-SHLLINK 的目标、图标、参数、工作目录 | `LnkInfo ParseLnk ParseLnkBuf LnkPutW LnkPutA` |
| 11 | 相对路径 | L2 | 便携路径、虚拟项和文件系统检查边界 | `SelfPath AbsPath MakeRelative PathDriveType PathCheckable HasExt IsVirtualPath` |
| 12 | 图标 | L3 | 图标获取、状态刷新与缓存生命周期 | `IconFor DropIcon DropAllIcons EnsureIcon RefreshVirtualIcons`、`CanvasBegin CanvasEnd` |
| 13 | 条目与分组 | L3 | 条目的增删改与分组归属 | `AddItemRaw ItemSetText ItemSetGroup RemoveItems GroupSetName AddGroup DefaultGroup TargetGroup`、`NameFromPath` |
| 14 | 分组视图 | L4 | 分组切换、投影刷新与变更提交 | `SelectGroup RefreshGroupView SyncAndSave` |
| 15 | 撤销 | L4 | 快照式撤销栈（5 层） | `UndoCmd UndoPush UndoPop`、`RedoCmd` |
| 16 | 槽位操作 | L4 | 视图槽位的插入、清空、删除、按名称整理与收尾 | `ReserveSlot SwapSlots InsertSlotAt ClearSlotAt DeleteSlotAt PruneInvalidItems DeleteGroup MoveGroup MoveItemToGroup SortGroupByName NotifyItemsFull`、`SlotOpRefresh SweepCmd` |
| 17 | 启动 | L3 | 拉起目标进程 / 打开位置 | `Launch OpenLocation`、`CmdLine` |
| 18 | 配置 I/O | L2 | 流式行读写与缓冲输出（低内存，不整文件进内存）。一行最长 `LINE_MAX` 个 WCHAR，读包行缓冲、冲盘余量、写包/读包的行缓冲全由它派生 | `RdLine OutFlush FmtLine IniPath`、`SetDefaultRect` |
| 19 | 配置 | L4 | ini 语义：加载、保存、落盘失败语义、调色板键表。`[Items]`/`[Groups]` 键里的序号只当标签（断号/乱号仍全收，写回时修成连续） | `LoadConfig WriteConfig SaveConfig PaletteField kPalKeys PresetPalette`、`RgbToHex ParseHexColor` |
| 20 | 剪贴板 | L4 | 格子复制/粘贴（私有格式 + 文本兜底） | `ClipSet ClipGet PasteItem`、`ItemToClip` |
| 21 | 窗口定位 | L2 | 工作区、矩形约束与前台激活 | `ForceForeground WorkAreaAt FitRectToWorkArea PlacePanel ClampToWorkArea MoveToPoint` |
| 22 | 显示/隐藏 | L5 | 唤醒、淡入淡出、自动隐藏、贴边停靠 | `ShowLauncher BeginHide StepFade StepHeartbeat ShowPanel WakePrune`、`ShowDocked CloseToTray TrimWS SettleDocked` |
| 23 | 资源 | L3 | 主题落地：字体、画刷、画笔、派生色；Win11 非客户区（暗色/圆角） | `ScaleMetrics MakeFontsAndBrushes ReleaseFonts ReleaseThemeObjects ApplyTheme ApplyAlpha ApplyDwmTheme IsDarkColor MixColor PaletteDerive` |
| 24 | 悬停文字 | L3 | 标题栏悬停文案与按钮命中 | `SetHover UpdateHoverText HoverFromPoint` |
| 25 | 悬停与搜索刷新 | L3 | 悬停目标、标题、搜索结果和滚动位置的刷新 | `RefreshHoverView ClearFilter RefreshHoverSpots ApplyFilter` |
| 26 | 绘制 | L3 | 局部失效、绘制原语和拖动高亮 | `DrawText1 DrawRoundFill InvalidateCell SetDropCell SetDropGroup InvalidateSidebar InvalidateBtn InvalidateTitleText PaintHit`、`FrameInset InvalidateCells PastDragThreshold InvalidateGroup InvalidateGroups DropClear DragEnd DragGroupEnd` |
| 27 | 交互反馈 | L3 | 回执通道与启动反馈 | `FlashMsg Notify NotifyFmt LaunchView FlashActive` |
| 28 | 标题栏按钮图形 | L3 | 搜索、置顶、设置、收起或退出的系统图标与短标签 | `PaintTitleButtons` |
| 29 | 整窗绘制 | L4 | 根据更新区域合成标题、侧栏和网格 | `PaintWindow PaintSidebar PaintTitle PaintGrid EnsureMemBuffer ReleaseMemBuffer DropWallCache DropCellCache CellTile` |
| 30 | 对话框 | L5 | 模态生命周期、通用控件上下文与系统选色和文件选择；壁纸图片的解码 | `DlgCtxOf DlgControl DlgButton PickColor PickPath BrowseForFile CreateCenteredPopup RunDialog RunModal LoadWall` |
| 31 | 设置页 | L5 | 非模态设置页的创建、高级选项展开、绘制和状态刷新 | `CreateSettingsDialog CreateSettingsPage ToggleAdvanced CloseSettings TogglePin DrawSettingsItem CommitSettings ApplyCellBase RefreshSettings RefreshStepValues` |
| 32 | 对话框：消息处理 | L5 | 通用对话框的每条消息一个小函数 | `HandleSettingsCommand OnDlgCreate OnDlgPaint OnDlgNcHitTest DlgResetColors`、`OnDlgDrawItem OnDlgCommand` |
| 33 | 对话框：分发 | L5 | 对话框窗口过程与非模态设置页入口 | `DlgProc ShowSettingsDialog` |
| 34 | 外观设置 | L5 | 自定义主题：表驱动颜色的录入 + 不透明度 | `ShowAppearanceDialog SetThemePreset` |
| 35 | 开机自启 | L5 | HKCU Run 键是唯一事实源 | `QueryAutostart SetAutostart ToggleAutostart`、`InitAutostart` |
| 36 | 托盘 | L3 | 托盘图标、提示、气球 | `TrayAdd TrayRemove TrayBalloon TrayAvailable RefreshTrayIcon`、`UpdateTrayTip` |
| 37 | 热键捕获 | L5 | 唤醒快捷键录入对话框 | `RunHotkeyCapture CapProc` |
| 38 | 菜单 | L5 | 四个右键菜单的构建与分派 | `NewGroup PickFileAt PopupAt ShowCellMenu ShowGroupMenu ShowTitleMenu TrayShowMenu`、`RunCommand`。空白格菜单和空组按钮共用多选入口，整批检查后一次提交 |
| 39 | 全局双击唤醒 | L6 | 鼠标钩子 + 桌面图标命中 | `HookThread MouseProc HookButtonDown HookDragWake HookEdgeWake HookWheel IsDesktopPoint DragIsStill` |
| 40 | 唤醒快捷键 | L2 | 快捷键的注册/更换与可读名 | `ApplyHotkey HotkeyName ModsName` |
| 41 | 窗口过程：消息处理 | L6 | 主窗口每条消息一个小函数 | `OnCreate OnPaint OnMouseMove OnKeyDown IsAutoRepeatLaunchKey`、`OnSize OnNcHitTest OnDpiChanged InternalDragScroll OnMouseLeave OnLButtonDown OnLButtonUp OnCaptureLost OnRButtonUp OnWheel OnChar` |
| 42 | 拖放 | L6 | WM_DROPFILES 与 OLE 共用落位逻辑，整批写入后检查目标组的重复路径 | `DropBegin DropApply DropFinish SuspendDropFilter RestoreDropFilter`、`HandleDroppedFiles OnDropFiles` |
| 43 | OLE 拖放 | L6 | shell 项 PIDL → 落位的解析与目标解析 | `HandleShellIdList DtDrop`、`OleUpdateOver OleClearOver` |
| 44 | OLE 生命周期 | L5 | 主窗 OLE 延迟注册、撤销注册与释放 | `InitOleDrop CloseOleDrop` |
| 45 | 窗口过程：生命周期与分发 | L6 | 心跳与定时器调度、窗口销毁和分派 | `OnTimer OnDestroy WndProc` |
| 46 | 崩溃取证 | L7 | 未处理异常 → `claunch_crash.txt` | `CrashFilter` |
| 47 | 程序入口 | L7 | 单实例、类注册、消息循环 | `AppMain FindLauncherWindow RegClass` |
| 48 | 无 CRT 入口 | L7 | `CLAUNCH_NOCRT` 下的自举与 `__security_*` 桩 | `wWinMain wWinMainCRTStartup __security_check_cookie` |

新增跨段调用应先核实目标段职责，将新增入口登记到该段最后一列。私有实现留在本段。

## 3. 状态所有权

同一个事实只能有一个写入点。任何「派生状态」必须由所有者提供刷新函数，
禁止在别处重算。

| 状态 | 所有者 | 派生/收尾 |
|---|---|---|
| `g_pal` / `g_theme` / `g_opacity` / `g_gridLines` | 设置页 / 外观设置 | `CommitSettings()` 更新主题、保存并刷新控件，简洁模式开启时保存 GridLines=0 并刷新面板 |
| `g_fontGen` / `g_themeGen` | 资源 | `MakeFonts()` / `MakeThemeObjects()` 重建对象时递增；文字度量缓存与整格贴片按代数失效；图标替换、贴片释放与网格线开关也推 `g_themeGen` |
| `g_cellBase` / `g_cell` / `g_cols` / `g_gapR` | 布局 | `ApplyCellBase()` 统一按钮和滚轮的步长与边界，`UpdateCell()` 重排，`TIMER_ICONS` 延迟重载图标 |
| `g_scroll` / `g_scrollTo` / `g_grpScroll` | 布局 | `ClampScroll()` / `ClampGrpScroll()`；缓动由 `TIMER_SCROLL` |
| `s_viewIdx` / `s_viewN` / `s_viewEnd` / `s_viewValid` | 布局 | 条目/分组/过滤变更后 `ViewDirty()`，读取走 `ViewCount/ItemAtView` |
| `g_items[].icon` / `ownIcon` / `iconTried` | 图标 | `EnsureIcon()` 按需加载，`DropIcon()` 失效 |
| `g_hoverCell` / `g_hoverGroup` / `g_hoverBtn` / `g_hoverText` | 悬停 | `UpdateHoverText()` 单点重算。搜索输入清除旧高亮，回车选择首个匹配 |
| `g_searchInput` / `g_filter` | 搜索 | 点击搜索后可输入数字开头的关键词，退格删空后继续接收数字。清除后恢复原组滚位 |
| `g_alpha` / `g_fadeDir` | 显示/隐藏 | `StartFadeIn()` / `BeginHide()` / `StepFade()` |
| `g_cfgDirty` | 配置 | 置脏后由 `TIMER_HIDE` 心跳统一 `SaveConfig()`；只有「立即生效」的路径直接写。落盘失败统一走 `CfgSaveFailed()`：置脏重试 + 解释一次（`g_cfgWarned`，写成功复位） |
| OLE 注册 | OLE 生命周期 | `InitOleDrop` 首次显示时安装目标，`CloseOleDrop` 在销毁时按逆序释放，标志只由本段访问 |
| `g_undo*` / `g_redo*` | 撤销 | 变更前 `UndoPush()`；撤销/重做走 `UndoCmd()` / `RedoCmd()`（同一段 `SnapStep`） |
| 钩子计时与拖入 | 全局双击唤醒 / OLE 拖放 | 钩子发布 `s_lastMoveAt`，UI 调用 `DragIsStill()`。`s_oleFilter` 和 `s_oleEffect` 仅在拖入期间保存搜索页和协商效果 |
| 数据收尾 | 条目/分组数据变更 | `SyncAndSave` |
| `s_tray` / `s_traySize` | 托盘 | `TrayAdd` 注册，`TrayRemove` 释放。图标、尺寸、提示在 Shell 成功后更新，失败可重试。按钮绘制、点击和悬停共用 `TrayAvailable` |
| 托盘/热键/自启 | 托盘 / 热键 / 自启 | `TrayAdd/Remove`、`ApplyHotkey`、`SetAutostart` |
| `g_wall` / `g_wallShow` / `g_wallBmp` | 设置页 / 整窗绘制 | `SetWallShow()` 改比例并落盘，`LoadWall()` 解码并丢合成缓存，`PaintWall()` 按尺寸/透出度/底色复用合成层。换图与改尺寸丢缓存，换主题或改比例按 key 重建 |

### 3.1 全局状态清单（按声明所在的段）

文件级状态只允许出现在下列位置；新增一个 `g_*` 必须同时在本表登记，否则
`docs/invariants.ps1` 不变量 8 会红。命名约定：`g_*` 跨段可见（本表登记），
`s_*` 段内私有（不得被其他段引用），`p*` 只读的函数指针缓存。

| 声明段 | 状态 |
|---|---|
| 常量 | `g_pal g_theme g_opacity g_gridLines g_wall g_wallBmp g_wallW g_wallH g_wallDC g_wallShow` |
| 数据 | `g_items g_nItems g_groups g_nGroups` |
| 状态 | `g_inst g_once g_hwnd g_dpi g_font g_fontT g_fontIcon g_fontGen g_themeGen g_brBG g_brSide g_brCell g_brCellHi g_brLine g_brAccent g_brAccel g_brPanel g_brSideSel g_penLine g_penAccent g_brPinOff g_brBtnPress g_brClose g_brClosePr g_brWhite g_cw g_ch g_memDC g_memBmp g_updRgn g_memFresh g_exactClip g_paintClip g_titleH g_sideW g_gap g_cell g_grpH g_grpPadX g_grpPadTop g_grpRowGap g_grpPadY g_grpSelBar g_cols g_slots g_gapR g_cellBase g_pinned g_dock g_dlgOpen g_dockPos g_dockDrag g_needPrune g_firstRun g_hotMods g_hotVk g_hotOk g_autostart g_clipFmt g_cfgDirty g_cfgWarned g_curGroup g_filter g_searchInput g_scroll g_scrollTo g_grpScroll g_hoverCell g_hoverGroup g_hoverBtn g_hoverText g_flashText g_flashColor g_flashAt g_pressCell g_dragging g_dropCell g_dropIn g_dropGrp g_extDrag g_oleAutoDir g_oleAutoPt g_dragAutoDir g_dragAutoPt g_dragAutoSide g_cfShellIdList g_pressGroup g_dragGroup g_dropGroup g_pressPt g_hoverActive g_tracking g_outSince g_wakeAt g_entered g_alpha g_fadeDir g_menuOpen g_hook g_hookH g_hookTid g_ini g_exeDir g_savedX g_savedY g_savedW g_savedH g_applySavedRect g_msgTaskbarCreated` |
| 拼音首字母 | `g_pyMap` |
| 布局 | `g_btnRect g_pressBtn g_titleText g_titleW` |
| 撤销 | `g_undo g_undoN g_redo g_redoN` |
| 对话框 | `g_dlg g_set` |
| 热键捕获 | `g_capMods g_capVk g_capOk g_capWarn` |
| OLE 生命周期 | `g_drop g_dtVtbl` |

## 4. 已确立的不变量（可执行）

`docs/invariants.ps1` 是唯一实现，CI 直接调用。当前包含：

1. 导入表恰好 7 个系统 DLL。
2. INI 设置按小节名和键名精确匹配，大小写敏感。读写键集相等且键唯一。
   `kPalKeys` 在调色板读写处分别展开。`[Main] Cell` 是格子边长，`[Theme] Cell` 是颜色。
3. 禁用 CRT 拼装原语；自身 exe 路径只经 `SelfPath()`（唯一实现，统一封 NUL——
   裸调 `GetModuleFileNameW` 超长时不写结尾 0）。
4. 编译单元集合 == `{claunch.asm, claunch.c}`。
5. `claunch.exe` ≤ 100000 字节。体积自检使用恰好超出 1 字节的副本，见 ADR-095。
6. 分段表：`claunch.c` 里每个 `// ---- 段名` 都与本文件第 2 节逐条对应——
   顺序一致、不重复、无未登记段。
7. 调色板：`Palette` 的字段集 == `kPalKeys` 的键集（加字段必须同时给 ini 键与
   对话框标签，否则编译/CI 红）。
8. `g_*` 逐一核对声明段和唯一登记。`s_*` 只能由声明段的函数访问。
9. 按大小写核实标识符，公开函数必须定义在登记段。跨段直接调用必须使用公开函数，
   调用方的层号大于或等于目标段层号。
10. 设置页四路同步：`CreateSettingsPage` 建的每个自绘控件必须在
    `HandleSettingsCommand` 里有 `case`，反之亦然。`RefreshStepValues` 同步初始读数与后续更新。
    唯一的豁免是自绘滑杆 `IDS_WALL_SHOW`：它在自己的 `WM_LBUTTONDOWN` 里取值，父窗收不到
    `BN_CLICKED`；豁免必须自带证据（该 id 必须真在那个按下分支里），证据消失即按漏 `case` 报。
    `ApplyCellBase` 处理按钮和滚轮共用的尺寸变化。钩子与原生滚轮都按事件中的 Ctrl 状态处理。
11. 撤销快照读写同构：`SnapSave` 写进去的字段宽度序列必须与 `SnapLoad`
    读回来的一一对应，且算长表达式与写入序列**双向**包含对方用到的宽度（宽度由
    `SZ_* ((int)sizeof(...))` 从 `Item`/`Group` 派生，改字段尺寸不会再三处错位）。
    每个用到的宽度都必须是 `#define SZ_*` 定义表的成员：两端同时换成字面量 `4` 时
    两侧依然「同构」，但尺寸的真源头从 `sizeof` 退化成两份抄写。
    `ClaunchItem` 是独立的私有剪贴板协议。`ClipItem` 固定四个字段的容量与顺序，
    `ItemToClip` 先清零整个载荷。`cliptest` 以历史字节布局验证输出。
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
    该段只装声明。每个先调用后定义的函数恰有一条声明，最后一个提前调用点删除后同步删除声明。
14. 产品编译、链接开关归 `build.ps1`。CI 与两份 README 共用 `tests/gate.ps1 -NoReal`，
    顺序由门禁脚本维护，桌面验证运行同一脚本并省略开关。
15. 单行文字绘制单一入口：选字体 + 透明底 + 单行垂直居中标志 + 文字色这四件套
    只住在绘制段的 `DrawText1`（原来十几处各写一遍，漏一件就是白底或换行）。
    没有例外：标题、侧栏、格子贴片、悬停/拖动标签全走它；不变量连直接
    `DrawTextW`、手写透明底或单行标志都拒（R158 起）。R157 起，
    无控制符且 `GetTextExtentPoint32W` 量得下的文字走 `ExtTextOutW` 直排，对齐
    用与 `DrawTextW` 相同的取整公式；放不下、空串或含控制符必须回退 `DrawTextW`
    保住省略号/裁剪语义。`tests/textprobe.c` 对原 `DrawTextW` 逐像素验全部路径。
    R161 起度量结果按 64 槽直接映射缓存，键含 `HFONT`、字体代数 `g_fontGen` 与
    完整原文；`ReleaseFonts` 必须递增代数，20 字以上的串不缓存仍现算。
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
    显示前置同理收在同一个函数：`HotkeyRetry()`（被占时自愈）和 `InitOleDrop(g_hwnd)`
    （先注册拖放目标再显示）。静默启动遗留的失效项由可见面板的 `StepHeartbeat()` 延后清理，
    等淡入结束、设置页/菜单/拖放和鼠标手势空闲后再扫盘。这样首次绘制和正在进行的手势都不受
    文件系统检查影响；发生删除时复用 `SyncAndSave()` 刷新悬停提示、托盘和配置。
21. 第 4 节的规则编号与 `docs/invariants.ps1` 中的检查双向对应。先检查重号，再核对子判据。
    `docs/invnums.ps1` 读取脚本编号，子判据（`10a` 一类）按主编号归并。
22. 术语表与代码同步：`docs/GLOSSARY.md` 反引号里的标识符必须在代码里真实存在。
    术语表的价值是「概念 → 唯一标识符」；写个不存在的名字就成了幻觉，反而引着后来者
    去造一个平行的新实现（正是它要治的病）。
23. `FitRectToWorkArea` 按工作区缩小并平移矩形，弹窗创建、面板定位和 DPI 建议矩形共用计算。
    `PlacePanel` 把矩形的位置与尺寸一起交给 `SetWindowPos`，将结果交还贴边偏移计算。
    光标唤醒、工作区变动、贴边唤醒、松手停靠四条路径均走此入口。`wmsgtest` 读取
    隐藏窗口的实际边界，验证超大建议矩形、面板定位和高缩放下高级设置末行的可点击区域。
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
    `LINE_MAX` 取转义后四字段所需的字符容量和历史读行下限 `LEGACY_LINE_CCH` 中的较大者。
    `LINE_BYTES` 按 UTF-8 最大字节数留足空间，`rdlinetest` 验证 3607 个中文字符可完整读回。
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
31. 每次 `tests/run.ps1` 在独立源码副本中编译和运行，共享仓库仅在 `tests/build/` 留下
    每次运行的独立日志。选定的探针必须全部存在，编译成功、产物存在且运行退出码为零。
32. `Group.scroll` 保存上次离组或进入搜索前的位置。`SnapSave` 先同步组内实际滚位，
    再按有效组数保存整组。`SnapLoad` 恢复同一布局。`AddGroup` 将滚位清零。
    `cfgtest` 验证后台组，`undotest` 验证当前组和未离组时的撤销。
33. 直启必须带工作目录：`CreateRun` 在调用方没给工作目录时回退到**目标自己的目录**
    （`DirOf`，Explorer 的惯例）；`ShellExecuteW` 兜底带同一个目录。继承本进程的
    CWD 是一类静默错结果：自启时 CWD 是 `System32`，便携程序会在 `System32` 里找
    自己旁边的配置文件，`cmd /c x.bat` 里的相对路径也落到别处去。裸命令名
    （`explorer.exe` 这类靠 PATH 找的）与装不下的路径返回空串——只能继承。
    `tests/cmdtest.c` 第 6 组验目录推导（含盘根 `C:\`、UNC、裸命令名、装不下）。
34. 撤销栈降级必须出声，且先断重做：`UndoPush` 在 `SnapSave` 失败（OOM）时仍要
    先把重做栈清掉再返回。留着重做栈的后果不是“多一层历史”，而是 `Ctrl+Y` 把
    刚做的这次破坏性操作整个弹掉（撤销方向可逆、重做方向不可逆）。失败分支必须
    `Notify`：静默跳过一层时 `Ctrl+Z` 会回到更早的状态，用户会以为“撤销把这也
    一起撤了”。`dropprobe` 模拟堆分配失败，验证拖入仍生效、旧操作不可重做，且重复提示不会盖住错误。
35. `MakeThemeObjects` 创建的画刷和画笔必须全部登记在 `ReleaseThemeObjects`。主题更新与
    主窗销毁共用释放清单，字体按 DPI 重建并由 `ReleaseFonts` 回收。`cfgtest` 在销毁后检查
    句柄清空、旧画刷失效和三轮 GDI 计数。
    `tests/e2e.ps1` 场景 4 用 `GetGuiResources` 量真进程的 GDI/USER
    对象数，跑 40 轮「换主题 → 显示 → Esc 隐藏」（画笔与画刷重建、双缓冲惰性建与
    释放全在这条路上）。这一类只能实测：泄漏只是静默变多，几百次唤出后画不出帧、
    图标变空白，没有哪一步会报错。只打印不断言等于没测，所以断言写在同一个场景里。

不变量编号只有一个解析处（`docs/invnums.ps1` 的 `Get-InvariantNumbers`）：双向同步读它，
且只认 `# NN 标题` 一种头部写法——两种写法就是两份口径，漏掉的那份不出声。

「行为」由另一套门禁看着：`tests/run.ps1` 编译并跑一批 `#include "../claunch.c"`
的探针（名字推导、搜索打分、配置读写失败语义、撤销快照往返、行缓冲、格式化原语、
相对路径往返、托盘提示、键盘导航的可见性、网格几何互逆与滚动可视带、标签贴片失效契约
（`tests/labeltest.c`：整格贴片的文字/图标/相位/换肤代数/尺寸/换代/槽位顶替/GDI 句柄）、裁剪准入与
滚动整片网格及单格局部重绘的逐像素对照（`tests/clipcachetest.c`：冷建表/精确区冷态拒绝/
精确裁剪复用已有整格贴片/切口回退/整格简单裁剪）、文字直排快路径
逐像素对照（`tests/textprobe.c`：字体/对齐/省略号/裁剪/控制符回退）、悬停与标题失效
矩形（`tests/hoverinvaltest.c`：按钮/分组/格子/移出只脏旧+新+文字区）、拖动中点键的
守卫、四个外来数据入入口（ini 值 / 拖放文件 / .lnk 快捷方式 / 注册表 Run 值）的
对抗测试、逐 bug 属性、交互延迟预算）。改到这些语义时应先加/改探针再改代码——
门禁与代码同库同提交，CI 不区分「本地才能跑」。真的需要窗口/键鼠的探针
（悬停、拖放、截图差分）放 `tmp/`，那是实验台，不入库。

`docs/source.ps1` 是架构门禁与 `docs/callmap.ps1` 共用的源码索引：包含探针与发布入口两种
条件编译分支，按函数给出所属段、行号与去注释正文。

`tests/latprobe.c` 是唯一量**运行时预算**的探针（QPC 微秒级：每敲一个字含视图重建、
128 个文件一次落位、一次整屏重建）。它不能靠源码形状守，只能真跑一次：超预算时它自己
打 `FAIL` 行并以非零码退出，由 `tests/run.ps1` 收。

36. 「注册得上」与「该不该给用户注」是两条规则。`HotkeyOk` 判前者（修饰位合法、键不是
    修饰键），`HotkeyRisky` 判后者：单一修饰键 + 单键的组合（Ctrl+字母/数字、Alt+空格/
    回车/F4）一旦注册成全局热键，系统就把它从**所有**程序手里抽走——复制突然没反应、
    标签/窗口关不掉，而面板还藏在托盘里，用户根本想不到是启动器干的。两个入口都要问：
    捕获框拦手误（控制+字母是肌肉记忆，最容易误按），`LoadConfig` 拦已经写进 ini 的
    组合（旧版本写的、手改的）。双修饰组合（含默认 Ctrl+Alt+K）撞不上单修饰惯例，放行。
    它拦手误，不是安全边界：真想要 Ctrl+Q 也给。
36b. 模态期两扇窗双向互斥：主面板与设置页可以同时在屏上，而属性/外观/热键三个模态框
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
40. `NavigationTarget` 计算方向键与翻页键的落点。无悬停时方向键先建立首格高亮。
    末尾空格只允许选到滚动后能完整显示的范围。八个导航键在 `OnKeyDown` 中共用
    跟随滚动、高亮和标题刷新。`navtest` 覆盖跨屏、无悬停、全空与部分空的视图。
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

44. 分组重排和删除整体移动 `Group`，组名和滚位一同移动。`MovedGroupIndex` 将同一
    置换应用到条目和当前组。`RestoreGroupView` 在最终成员表上定位并确保侧栏可见。

45. 高亮项的详情由标题栏显示。滚动、缩放、调整尺寸和内容变化均经 `RefreshHoverView`
    重算悬停文字，变化时重绘标题。`RefreshGroupView` 同时刷新托盘与窗口。
    增删和清理条目经 `SyncAndSave` 保存。拖入新内容后 `DropFinish` 同步高亮项的标题。
46. 撤销栈是整份状态的快照，不是操作日志。某个入口改了快照里的状态却没 `UndoPush`，
    Ctrl+Z 并不会“跳过”它：弹出来的快照来自更早的一次操作，于是一次撤销回到两件事
    之前（用户看到的是“撤销把上一个也撤了”），Ctrl+Y 同样。条目/分组入口逐个点名
    （插格/清格/删格/剪枝/粘贴/分组重排/新建组/删组/批量拖入/拖放互换/两个右键菜单）。
    `SortGroupByName` 在首次移动条目前保存快照，跳过空位，保留同名条目的相对次序。
    `SwapSlots`、`PasteItem`、`AddSelectedFiles`、`DropApply` 在 `ReserveSlot` 补位和创建默认组前压栈。
    视图变更（滚动/缩放/主题/贴边）不进此表：它们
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
48. 条目换组只有一个写入口 `ItemSetGroup`，它顺手 `ViewDirty()`。布局段的私有视图是
    按当前组（有过滤词则全组）过滤出来的表，形状依赖「条目挂在哪个组」；先改
    `group` 再读 `ViewCount`/`ItemAtView` 就拿到旧成员表。`SelectGroup` 在「拖进的
    正是当前组」时早退（不换组就不收尾），所以「过滤视图下把别组条目拖到当前组行」
    这条路没人兜：归属变了、屏幕还是旧排布。裸写 `g_items[].group =` 只准出现在
    `ItemSetGroup` 体内；`AddItemRaw`/`SnapLoad` 的 `it->group =` 是给刚分配/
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
    分组新建和改名共用 `CCH_GROUP_NAME`，从组名字段的 WCHAR 个数派生。
51. 配置落盘失败不可静默（`TrySaveConfig` 的失败统一由 `SaveConfig` 交给 `CfgSaveFailed`）：置脏让心跳
    重试，并且**只解释一次**。主窗销毁时总是保存最后的窗口矩形，失败时立即再试一次。
    磁盘满、目录只读、安全软件锁住时，不写盘没人知道；
    用户看到的是「设置都生效了」，重启后全变回去，只会以为这程序记不住东西。
    「只一次」是刻意的：这是个每秒都在重试的失败，说一次是告知，说一万次是把用户
    训练成忽略提示：写成功一次就复位，下次再失败仍会说。`tests/e2e.ps1` 的「只读配置」
    场景从真文件上验：钉只读→改动不落盘且进程活着→解锁→改动自己补上去。
52. 容量到顶必须出声：`InsertSlotAt`（插入格子）、`PasteItem`（Ctrl+V 追加）、
    `NewGroup`（新建分组）到顶时原本都是「按了没反应」；粘贴那条还无条件回一句
    「已粘贴」——给没发生的事盖章（与 R35 的空剪贴板、假 COPY 回执同源）。
    三处都要 `Notify*` 解释原因，粘贴的回执必须看 `PasteItem` 的返回值。
    配置装载不在此列：装不下的行另有 `.bak` 兜底，启动时弹「格子已满」只是噪音。
53. DPI 切换（`OnDpiChanged`）必须一次换完五样：`ScaleMetrics()` / `MakeFontsAndBrushes()` /
    `UpdateCell()` / `DropAllIcons()`，末尾还要 `ClampScroll(); ClampGrpScroll();`。
    漏一样就是「挪到另一个显示器后只有一半跟着变」。收钳那两条尤其隐荫：跨屏后像素
    尺寸不变时系统**不发 WM_SIZE**，`OnSize` 里的收钳就不会跑，而行高随 DPI 变了 →
    滚到中段再换屏＝滚过尾部，格子整排画到标题栏上方（与 47 逐组那处同一个病）。
    这条只能做形状门禁：本机只有一块 96dpi 屏，而 `WM_DPICHANGED` 的 `lParam` 是进程内
    `RECT*`，跨进程塞不进去。

54. `UpdateCell` 在行距变化时对齐滚位。`ItemSetGroup` 只写归属并作废缓存，
    逐条改号时可能出现临时空组。换组、重排、删组与槽位命令在归属确定后再钳制，
    由 `seqtest` 和 `undotest` 核对整行、上限和操作前后的位置。

55. 真机门禁不得抢占用户的桌面。以前的画面门禁会 `SetCursorPos` 把鼠标拽走、用
    `IDM_TRAY_SHOW` 抢前台——测的东西是对的，代价是人还在打字就跳出一个大窗口、
    鼠标自己跑掉。规矩写在 `tests/uiquiet.ps1`，三件事：
    - `Wait-UserIdle`：`GetLastInputInfo` 等 1.5 秒没输入才动屏幕，最多等 30 秒，
      等不到就报「不碰屏幕」直接退出（宁可不测，也不抢）。
    - `Show-Quiet` / `Show-PanelQuiet`：先 `SW_SHOWNOACTIVATE`（只显示、不激活、
      不改 Z 序）；这个面板靠前台活着，不行才回落到命令 ID，且说清回落了。
    - 完全不调 `SetCursorPos`：`tests/cellpix.ps1` 已改成零鼠标（数字与旧版逐字相同），
      因为悬停高亮在「所有场景同位置」时会在差分里抵消，不需要把鼠标钉在窗外。

56. 门禁按函数名取唯一完整定义。源码索引跳过注释与字面量，配平大括号，支持单行、
    多行、指针返回、带调用约定或签名末尾注释的定义。缺失或同名重复定义直接失败。
57. 滚位只有一套对齐口径。`RowPitch()` 是 `g_cell + g_gap`，而 `g_cell` 由列数反推——
    每拉一下窗宽行距就变，于是「行距的整数倍」这个口径同时过期在**三份**副本上：当前值
    `g_scroll`、缓动目标 `g_scrollTo`、切组备忘 `Group.scroll`（撤销快照里存的也是备忘）。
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

70. `tools/msvc.ps1` 为构建、探针、导入表检查定位工具。`build.ps1` 验证输入、清理
    旧产物，对汇编、编译链接、静态分析分别检查进程退出码和新产物。见 ADR-064。

71. `tests/e2e.ps1` 的外观重启必须启动临时目录里的副本，确认它确实重写了这份配置。
    `IniPath` 按 exe 所在目录取配置，进程工作目录和参数无法选择配置。

72. 显式函数调用和按所属段聚合的调用都必须无环。段图只保留跨段边。`docs/callmap.ps1` 默认列前向调用，`-All` 给出全部
    跨段依赖，`-Edges` 逐条输出调用者与被调用者。间接回调、宏展开及系统消息不在直接调用图内。

73. `tools/workcopy.ps1` 收集项目输入。静态与行为变异只在独立副本中修改并验证，
    每片在原始副本验证所需的源码、产物与探针，行为变异先运行各选定测试的原版。
    基线失败、编译失败、未选中和断言不符均报失败。桌面测试只回收本次启动的进程。

74. `GetMessageW` 只在正值时派发消息。模态框关闭时由内层循环消费退出消息，主窗已销毁时
    `ModalGetMessage` 将退出码交还外层循环。`wmsgtest` 验证队列，`e2e` 验证模态期间退出。

75. 拼音表（`PINYIN_PACKED`）只能由 `tools/genpinyin.ps1` 生成。源码注释里的可读表是唯一
    人读副本，`-Migrate` 由它重建打包图，`-Write` 覆写，`-Check` 逐条比对；手改打包图、
    或改了可读表没同步，`docs/invariants.ps1` 第 75 条直接红。

76. 悬停移动只失效真正变化的目标，不再存在整条标题栏重画：普通悬停文字变化只脏新旧文字带宽
    的居中共心带（`g_titleW` 记上次已画出的带宽；放不下、闪示、过滤、搜索或未画出时退回
    整段 `g_titleText`），按钮变只脏旧/新按钮矩形（`InvalidateBtn`），分组悬停只脏旧/新行
    （`InvalidateGroup` 同时接管新建与引导按钮）。离开窗口、方向键换格和按钮抬起都要同时
    擦旧悬停按钮与 `g_pressBtn`，少擦一个就在标题栏留下按压残影。

## 5. 扩展手册（改这里有唯一正确答案）

- **加一个配置项**：`LoadConfig` 的 `[Main]` 分支加读、`WriteConfig` 加一行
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
  唯一来源，`AddItemRaw`/`ItemToClip`/`PasteItem` 的容量全取 `ACNT`）、
  `AddItemRaw` 的参数与赋值、`ItemToClip`/粘贴两侧赋值与历史载荷兼容性、
  `SnapSave`/`SnapLoad` 的 `SZ_*` 与读写、属性对话框的 `DlgField f[...]`；
  持久化侧是 `WriteConfig`/`LoadConfig` 的 `Items` 五字段行。抄错其中任意一处都是
  静默数据丢失，所以不变量 2/11/12 与 `_Static_assert` 各自卡一段。
