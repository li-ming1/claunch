# 术语与命名对照（Naming SSOT）

一个业务概念只允许一组词。写代码前先查这里；这里没有的概念，先补一行再来写。
「别叫它」列出的叫法在评审时视为错词——不是风格偏好，而是并列实现的入口
（同一个东西两个名字，早晚长出两套代码）。

| 概念 | 权威标识符 | 住哪段 | 别叫它 |
|---|---|---|---|
| 条目 | `Item` `g_items` `g_nItems` | 数据 | entry / link / record / shortcut |
| 分组 | `Group` `g_groups` `g_nGroups` | 数据 | category / tag / folder |
| 空位 | 条目存在但 `path[0]==0`（用户留的落点） | 数据 | placeholder / empty item / hole |
| 槽位数 | `g_slots`（一屏能装几格，屏幕容量） | 状态 / 布局 | capacity / size / count |
| 可视带上界 | `SlotLimit()`（可视带在内容坐标里的唯一上界） `g_scrollTo` | 状态 / 布局 | slot count / g_slots / visible end |
| 视图 | `s_viewIdx` `s_viewN` `s_viewEnd` `s_viewValid`，读走 `ViewCount` `ItemAtView`，失效走 `ViewDirty` | 布局 | visible list / filtered array / cache |
| 格子 | `g_cell` `g_cellBase` `CellRect` `CellAt` `UpdateCell` `ApplyCellBase` | 状态 / 布局 / 设置页 | tile / box / square |
| 网格区 | `InGridArea` `PaintGrid` `g_gridLines` | 布局 / 绘制 | content area / main area |
| 侧栏 | `g_sideW` `PaintSidebar` `InSidebar` `SidebarContentH` `SidebarViewH` `GroupAddRect` | 布局 / 绘制 | nav / left bar |
| 标题栏 | `g_titleH` `PaintTitle` `PaintTitleButtons` `g_btnRect` | 状态 / 绘制 | header / top bar |
| 卡片 | `g_cardOn` `g_cardRect` `g_cardText` `DrawCard` `UpdateCard`（悬停小卡片） | 悬停小卡片 | tooltip / popup / hint |
| 面板 | 主窗口整体：`g_hwnd`；显示收尾唯一入口 `ShowPanel` | 状态 / 显示隐藏 | window / main window |
| 抽屉 | `g_dock` `g_dockPos` `g_dockDrag` `ShowDocked` `SettleDocked` | 状态 / 显示隐藏 | slide / edge panel |
| 唤醒 | `StartFadeIn` `g_wakeAt` `HookEdgeWake` `HookDragWake` | 显示隐藏 / 唤醒快捷键 | show / activate / open |
| 隐藏 | `BeginHide` `StepFade` `g_alpha` `ApplyAlpha` | 显示隐藏 | close / dismiss |
| 置顶 | `g_pinned` `BTN_PIN` `PaintTitleButtons`（`Pin*` 只指置顶） | 状态 / 标题栏按钮图形 | always-on-top / stick |
| 拼音首字母 | `PyMapInit` `PyInitial` `g_pyMap` `PINYIN_GROUPS`（`Py*` 只指拼音） | 拼音首字母 | pinyin / py / initial |
| 修剪 | `PruneInvalidItems` `g_needPrune`；手动体检 `SweepCmd` | 槽位操作 | clean / validate / verify |
| 撤销 | `Snap` `SnapSave` `SnapLoad` `UndoPush` `UndoCmd` `RedoCmd` | 撤销 | history / rollback / revert |
| 剪贴板 | `ClipItem` `ClipGet` `ClipSet` `PasteItem` | 剪贴板 | copy buffer / pasteboard |
| 命令行 | `CmdLine` `CreateRun` `CMD_MAX`（exe + 参数的唯一拼装点与容量） | 启动 / 托盘 | command string / cmdline / lpCommandLine |
| 托盘 | `s_tray` `TrayAdd` `TrayRemove` `TrayShowMenu` `BuildTrayTip` | 托盘 | notification area / systray |
| 回执 | `Notify` `NotifyFmt`（唯一入口，按面板可见性选通道）；原语 `FlashMsg`（标题栏）`TrayBalloon`（气球） | 交互反馈 / 托盘 | feedback / toast / status message |
| 主题 | `g_theme` `ApplyTheme`；调色板 `Palette` `g_pal` `kPalKeys` `PaletteDerive` | 常量 / 资源 | skin / color scheme |
| 相对路径 | `MakeRelative` `AbsPath`（ini 存相对、运行期拼绝对） | 相对路径 | relpath / normalize |
| shell 虚拟项 | 回收站/此电脑：只有 PIDL，走 `CFSTR_SHELLIDLIST`（`g_cfShellIdList`） | OLE 拖放 / OLE 生命周期 | special folder / special item |
| 独占前缀 | `g_*` 跨段（须在 ARCHITECTURE 3.1 登记）`s_*` 段内私有 `p*` 只读函数指针缓存 | 状态 | — |
| 字段转义 | `kEsc`（`|`→`%7C`、`%`→`%25` 唯一来源）；编/解成对 `EscField` `UnescField`；行长 `LINE_MAX` `ESC_MAX` | 配置 | escape / quote |

## 已知的跨域同名（不算冲突，别合并）

- `Palette.panel`（卡片/对话框底色）vs 「面板」（主窗口整体）：一个颜色域、
  一个窗口域，同时出现时以 `C_PANEL` 和 `g_hwnd` 区分。
- `g_dropIn`（落点在格子区内）vs `InGridArea`（光标在网格区）：前者是拖放
  进行中的状态位，后者是几何判据；拖放状态来自布局判据，别反过来。
