# 门禁的自检（canary）：每一条不变量都塞一颗「必须炸的雷」，炸不响就说明那条门禁已腐。
#
# 为什么需要它：本仓已经吃过两次同类亏——不变量 17 被追加到文件末尾、文档列表断成
# 1..16（不变量 21 就是为它写的）；`Pin*` 同时指拼音和置顶，靠人眼从没发现过。
# 门禁自己不会报「我其实什么都没检查」：正则改了个字、段名改了个词、函数改了个名，
# 它就静默地永远绿下去——绿字面下藏着一个没人知道的约束。这个脚本把「门禁能红」
# 本身也变成一条可执行的断言。
#
# 用法（本地与 CI 同一条命令）：
#   pwsh -File docs/canary.ps1                  # 默认分 4 片并行
#   pwsh -File docs/canary.ps1 -Shards 1        # 不分片，便于看完整顺序
#   pwsh -File docs/canary.ps1 -Only 8,22       # 只跑指定几条
#
# 雷种在**临时副本**里，永不碰工作区：早先直接在仓里改再还原，一次
# `| Select-Object -First 1` 就能在种雷后把进程杀掉，工作区带着一句假话继续演化。
# 隔离副本 + 只在副本里跑，把「还原」这件事变成根本不存在。
#
param([string[]]$Only, [int]$Shard = -1, [int]$Shards = 0)

$ErrorActionPreference = 'Stop'
# `-Only 16,17` 经 -File 传进来是一个字符串 "16,17"，[string[]] 不会自己按逗号切。
# 不切的话两个编号一条也match 不上，于是「一条都没选中」——历史上我把它当成「这两条不可用」绕过去了。
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ -ne '' })
$root = Split-Path -Parent $PSScriptRoot
$utf8 = New-Object System.Text.UTF8Encoding($false)     # *.c/*.asm/*.md 无 BOM；*.ps1 必须有（不变量 68），所以改 ps1 的雷天然会踩到它

. (Join-Path $root 'tools/workcopy.ps1')
$inv = Join-Path $PSScriptRoot 'invariants.ps1'

# Mode：prepend / append / replace / create
#   prepend/append 不用锚点：文件首尾天然唯一，不写正则也不怕锚点改名
#   replace 用于必须落在结构体/表格里的雷（锚点是那句原文，改了就报失败提醒同步）
$canaries = @(
    @{ N = '2 同名键漏写'; M = 'replace'; F = 'claunch.c'; Find = '    FmtLine(out, L"Cell=%d\r\n", g_cellBase);'; Rep = ''; E = 'Main.Cell' }
    @{ N = '2 跨小节写错'; M = 'replace'; F = 'claunch.c'; Find = 'FmtLine(out, L"[Theme]\r\n");'; Rep = 'FmtLine(out, L"[Main]\r\n");'; E = 'ini key drift' }
    @{ N = '2 大小写'; M = 'replace'; F = 'claunch.c'; Find = 'wcmp_(key, L"Hotkey")'; Rep = 'wcmp_(key, L"HotKey")'; E = 'ini key drift' }
    @{ N = '3  禁 CRT 原语';    M = 'prepend'; F = 'claunch.c'; V = 'void *canary(void) { return malloc(1); }';   E = 'forbidden primitive' }
    @{ N = '3b SelfPath 唯一';  M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { GetModuleFileNameW(0, 0, 0); }'; E = 'GetModuleFileNameW 应只出现在' }
    @{ N = '4  单编译单元';     M = 'create';  F = 'canary_stray_tu.c'; V = 'int canary_stray;';                      E = 'translation units changed' }
    @{ N = '6  分段表逐条对应'; M = 'replace'; F = 'claunch.c'; Find = '// ---------------------------------------------------------------- 工具'; Rep = '// ---------------------------------------------------------------- 工具X'; E = '段对不上' }
    @{ N = '6b 空段';       M = 'append';  F = 'claunch.c'; V = "`n// ---------------------------------------------------------------- 金丝雀空段"; E = '空段' }
    @{ N = '7  调色板 SSOT';    M = 'replace'; F = 'claunch.c'; Find = '    COLORREF btnPr;    // 按钮按下底'; Rep = "    COLORREF btnPr;    // 按钮按下底`n    COLORREF canaryColor;"; E = 'Palette 字段与 kPalKeys 不一致' }
    @{ N = '8  全局状态登记';   M = 'prepend'; F = 'claunch.c'; V = 'static int g_canaryState;';                      E = '全局状态未登记' }
    @{ N = '8 声明段'; M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '| 拼音首字母 | `g_pyMap` |'; Rep = '| 布局 | `g_pyMap` |'; E = 'g_pyMap 声明段不符' }
    @{ N = '8 绘制直读缓存'; M = 'replace'; F = 'claunch.c'; Find = '            int ii = ItemAtView(vi);'; Rep = '            int ii = vi < n ? s_viewIdx[vi] : -1;'; E = '段私有状态越界: PaintGrid 使用 s_viewIdx' }
    @{ N = '8 私有状态'; M = 'append'; F = 'claunch.c'; V = 'static void Canary(void) { s_dlgHot = 0; }'; E = '段私有状态越界' }
    @{ N = '9 契约归属'; M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '`wcpy wcat SplitField SameTextI`'; Rep = '`wcpy wcat SplitField SameTextI SaveConfig`'; E = '契约归属不符' }
    @{ N = '9  契约名存在性';   M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '`wcpy wcat SplitField SameTextI`'; Rep = '`wcpy wcat SplitField SameTextI CanaryContractFn`'; E = '契约名在代码里找不到' }
    @{ N = '9 跨段调用未登记'; M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = 'AddItemRaw ItemSetText'; Rep = 'ItemSetText'; E = '跨段调用未公开' }
    @{ N = '9 依赖倒置'; M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '| 工具 | L1 |'; Rep = '| 工具 | L6 |'; E = '跨层依赖倒置' }
    @{ N = '10 设置页四路径';   M = 'replace'; F = 'claunch.c'; Find = 'case IDS_THEME_DARK:'; Rep = 'case IDS_THEME_DARKX:'; E = '设置页控件建了但没行为' }
    @{ N = '10 滚轮手写步长'; M = 'replace'; F = 'claunch.c'; Find = 'ApplyCellBase(d > 0);'; Rep = 'g_cellBase += 4;'; E = '设置页和滚轮须共用格子缩放规则' }
    @{ N = '10 转发丢修饰键'; M = 'replace'; F = 'claunch.c'; Find = 'MAKEWPARAM(keys, HIWORD(p->mouseData))'; Rep = 'p->mouseData'; E = '滚轮转发应保留事件发生时的修饰键' }
    @{ N = '10 初始读数缺失'; M = 'replace'; F = 'claunch.c'; Find = '    RefreshStepValues(h);'; Rep = ''; E = '设置页创建与刷新应共用读数和按钮边界' }
    @{ N = '11 撤销快照同构';   M = 'replace'; F = 'claunch.c'; Find = 'memcpy(w, g_items[i].tip, SZ_ITEM_TIP)'; Rep = 'memcpy(w, g_items[i].tip, SZ_ITEM_ARGS)'; E = '读写不同构' }
    @{ N = '11b 宽度必须是 SZ_ 表成员'; M = 'replace'; F = 'claunch.c'; Find = ', SZ_ITEM_TIP)'; Rep = ', SZ_CANARY_TIP)'; E = '不在 SZ_ 定义表' }
    @{ N = '12 容量字面量';     M = 'prepend'; F = 'claunch.c'; V = 'void canary(WCHAR *p) { wcpy(p, 64, p); }';      E = '容量实参是字面量' }
    @{ N = '12b memcpy 尺寸字面量'; M = 'prepend'; F = 'claunch.c'; V = 'void canary(WCHAR *a, WCHAR *b) { memcpy(a, b, 48); }'; E = '裸字面量当容量' }
    @{ N = '13 前置声明归位';   M = 'prepend'; F = 'claunch.c'; V = 'static void CanaryForward(void);';               E = '前置声明必须只在' }
    @{ N = '13b 契约段不重复声明'; M = 'replace'; F = 'claunch.c'; Find = 'static void SaveConfig(void);'; Rep = "static void SaveConfig(void);`nstatic void SaveConfig(void);"; E = '跨段契约段重复声明' }
    @{ N = '13 多余声明'; M = 'replace'; F = 'claunch.c'; Find = 'static void SaveConfig(void);'; Rep = "static void SaveConfig(void);`nstatic void ClampToWorkArea(void);"; E = '多余前置声明' }
    @{ N = '13c 契约段不放实现'; M = 'replace'; F = 'claunch.c'; Find = 'static void SaveConfig(void);'; Rep = "static void SaveConfig(void);`nstatic void CanaryBody(void) { }"; E = '跨段契约段里出现函数体' }
    @{ N = '14 构建开关 SSOT';  M = 'append';  F = 'README.md'; V = 'cl /c claunch.c /link';                          E = '抄了一份编译命令行' }
    @{ N = '15 单行文字入口';   M = 'prepend'; F = 'claunch.c'; V = 'void canary(int dc) { SetBkMode(dc, TRANSPARENT); }'; E = '手写单行文字绘制' }
    @{ N = '16 区域判据';       M = 'prepend'; F = 'claunch.c'; V = 'int canary(POINT pt) { return pt.x < g_sideW; }'; E = '手写区域判据' }
    @{ N = '17 不透明度入口';   M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { SetLayeredWindowAttributes(0, 0, 0, 0); }'; E = '手写窗口不透明度' }
    @{ N = '18 探针清单同步';   M = 'create';  F = 'tests/canary_bogus.c'; V = 'int canary_stray;';                     E = '没登记进 tests/run.ps1' }
    @{ N = '19 ADR 引用落地';   M = 'append';  F = 'docs/BACKLOG.md'; V = '参照 ADR-999。';                            E = '引用了不存在的 ADR' }
    @{ N = '19b 一个决策一个号'; M = 'append'; F = 'docs/DECISIONS.md'; V = '## ADR-012 · 金丝雀的重复号';            E = '出现了 2 次' }
    @{ N = '20 唤醒单一收尾';   M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { ShowWindow(g_hwnd, SW_SHOW); }'; E = '自己写面板显示' }
    @{ N = '20b 唤醒前置';      M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { WakePrune(); }'; E = '唤醒前置' }
    @{ N = '21 重复文档编号'; M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '36b. 模态期'; Rep = '36. 模态期'; E = '文档不变量重号' }
    @{ N = '21 重复检查编号'; M = 'append'; F = 'docs/invariants.ps1'; V = '# 36 重复检查'; E = '脚本不变量重号' }
    @{ N = '21 清单条目越界'; M = 'append'; F = 'docs/ARCHITECTURE.md'; V = '99. 放错章节'; E = '不变量条目位于第 4 节之外' }
    @{ N = '21 子判据编号不符'; M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '36b. 模态期'; Rep = '36c. 模态期'; E = '写了不变量 36c' }
    @{ N = '21 清单与实现同步'; M = 'append';  F = 'docs/invariants.ps1'; V = '# 99 只在脚本里存在、文档里没有';       E = '已实现但没写进' }
    @{ N = '22 术语表与代码';   M = 'append';  F = 'docs/GLOSSARY.md'; V = '| 金丝雀 | `CanaryNoSuchId` | 无 | — |';  E = 'GLOSSARY 里的标识符' }
    @{ N = '23 光标唤醒绕过矩形提交'; M = 'replace'; F = 'claunch.c'; Find = 'PlacePanel(wa, pt.x - w / 2, pt.y - h / 2, w, h)'; Rep = 'SetWindowPos(g_hwnd, NULL, pt.x, pt.y, w, h, SWP_NOZORDER)'; E = 'MoveToPoint 必须由 PlacePanel 同时提交位置与尺寸' }
    @{ N = '23 窗口几何单一来源'; M = 'prepend'; F = 'claunch.c'; V = 'void canary(RECT *r) { (void)FitRectToWorkArea(&(*r), 0, 0, 0, 0); }'; E = '用指针形参' }
    @{ N = '24 命令行容量单一来源'; M = 'replace'; F = 'claunch.c'; Find = 'cmd[CMD_MAX]'; Rep = 'cmd[MAX_PATH + 208]'; E = '手算命令行容量' }
    @{ N = '24a CMD_MAX 从字段派生'; M = 'replace'; F = 'claunch.c'; Find = 'ACNT(((Item *)0)->args) + 8)'; Rep = '192 + 8)'; E = '没从 Item.args 的字段声明派生' }
    @{ N = '25 回执通道单一来源'; M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { FlashMsg(L"x"); }'; E = '回执一律走 Notify' }
    @{ N = '25a 通道判据在 Notify 里'; M = 'replace'; F = 'claunch.c'; Find = 'if (IsWindowVisible(g_hwnd)) FlashMsg(text);'; Rep = 'FlashMsg(text);'; E = '没有面板可见性判据' }
    @{ N = '26 左键镜像走 LBtnHeld'; M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { if (s_lbtnDown) { } }'; E = '直接读 s_lbtnDown' }
    @{ N = '26b 先队列后装钩'; M = 'replace'; F = 'claunch.c'; Find = "    PeekMessageW(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE);`r`n    g_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, NULL, 0);"; Rep = "    g_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, NULL, 0);`r`n    PeekMessageW(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE);"; E = '先 SetWindowsHookExW 后建消息队列' }
    # 27：转义表少一项 = '|' 或 '%' 不编码，分隔符能被打进数据里
    @{ N = '27 转义表两项'; M = 'replace'; F = 'claunch.c'; Find = "    { L'%', L`"%25`" },`r`n"; Rep = ''; E = '转义表 kEsc 不完整' }
    # 27b：解码改成写死的字面量 = 表不再被读侧使用（表抄成两份的起点）
    @{ N = '27b 解码走表'; M = 'replace'; F = 'claunch.c'; Find = "                if (p[1] == kEsc[i].code[1] && p[2] == kEsc[i].code[2]) {"; Rep = "                if (p[1] == L'7' && p[2] == L'C') {"; E = '没拿表里的 .code' }
@{ N = '27c 换行也要转'; M = 'replace'; F = 'claunch.c'; Find = "    { L'\n', L`"%0A`" },`r`n"; Rep = ''; E = '转义表 kEsc 不完整' }
    # 28：清单里写一个代码里不存在的名字 = 验证失败时去查一个不存在的实现
    @{ N = '28 清单标识符存在'; M = 'prepend'; F = 'docs/MANUAL.md'; V = '`NoSuchFnQ`'; E = 'MANUAL.md 里的标识符在代码里不存在' }
    # 29：尾名改成不等长 = IniSibling 拒绝换名，备份/原子写那一路静默失效
    @{ N = '29 尾名等长'; M = 'replace'; F = 'claunch.c'; Find = '#define BAKNAME         L"claunch.bak"'; Rep = '#define BAKNAME         L"claunch.backup"'; E = '与 ini 名不等长' }
    @{ N = '29 已有备份保留'; M = 'replace'; F = 'claunch.c'; Find = 'CopyFileW(g_ini, bak, TRUE)'; Rep = 'CopyFileW(g_ini, bak, FALSE)'; E = '备份会覆盖已有' }
    @{ N = '29b 装不下留底'; M = 'replace'; F = 'claunch.c'; Find = 'if (AddGroup(val) < 0) dropped++;'; Rep = 'AddGroup(val);'; E = '超 MAX_GROUPS）时没记进 dropped' }
    @{ N = '30 可视带上界'; M = 'replace'; F = 'claunch.c'; Find = 'row * g_cols < SlotLimit()'; Rep = 'row * g_cols < g_slots'; E = '拿屏幕容量 g_slots 当内容坐标上界' }
    @{ N = '30b 拖动中 Esc'; M = 'replace'; F = 'claunch.c'; Find = 'if (g_pressCell >= 0 || g_pressGroup >= 0) {'; Rep = 'if (0) {'; E = '拖动中 Esc 没走取消拖动' }
    @{ N = '32 快照含滚动位'; M = 'replace'; F = 'claunch.c'; Find = 'memcpy(g_groups, r, (size_t)g_nGroups * SZ_GROUP);'; Rep = ''; E = 'SnapLoad 没从快照恢复分组和滚位' }
    @{ N = '32 快照前同步当前滚位'; M = 'replace'; F = 'claunch.c'; Find = '    RememberGroupScroll();'; Rep = ''; E = 'SnapSave 没同步当前滚位' }
    @{ N = '33 直启工作目录'; M = 'replace'; F = 'claunch.c'; Find = 'if (!work[0]) work = DirOf(exe, dir, ACNT(dir));'; Rep = ''; E = 'CreateRun 没回退到目标目录' }
    @{ N = '31 共享相对路径'; M = 'replace'; F = 'tests/run.ps1'; Find = 'Set-Location -LiteralPath $work'; Rep = 'Set-Location -LiteralPath $root'; E = '缺少独立编译和运行目录' }
    @{ N = '31 编译失败继续执行'; M = 'replace'; F = 'tests/run.ps1'; Find = '$compilers[$p].ExitCode -ne 0'; Rep = '$false'; E = '必须检查编译退出码和探针产物' }
    @{ N = '30c 整行滚动'; M = 'replace'; F = 'claunch.c'; Find = 'int view = Rows() * RowPitch() - g_gap;'; Rep = 'int view = g_ch - g_titleH;'; E = '可见带高不是整行' }

    @{ N = '71 重启隔离'; M = 'replace'; F = 'tests/e2e.ps1'; Find = 'Invoke-Exit $dst ''自定义主题'''; Rep = 'Invoke-Exit $Exe ''自定义主题'''; E = '外观重启必须使用临时副本' }
    @{ N = '69 静态分析接线'; M = 'replace'; F = 'tests/gate.ps1'; Find = "a = @('-Analyze')"; Rep = "a = @('')"; E = '静态分析没接进门禁' }
    @{ N = '14 CI 单一入口'; M = 'replace'; F = '.github/workflows/build.yml'; Find = 'run: ./tests/gate.ps1 -NoReal'; Rep = 'run: ./build.ps1'; E = 'CI 必须经' }

    @{ N = '70 链接失败'; M = 'replace'; F = 'build.ps1'; Find = '$LASTEXITCODE -ne 0'; Rep = '$false'; E = '构建必须检查退出码' }
    @{ N = '70 工具链定位'; M = 'replace'; F = 'tests/run.ps1'; Find = 'tools/msvc.ps1'; Rep = 'other.ps1'; E = '没有统一使用' }
@{ N = '34 撤销降级出声'; M = 'replace'; F = 'claunch.c'; Find = 'if (!b) { Notify(L"内存不足：这次操作没进撤销栈"); return FALSE; }'; Rep = 'if (!b) return FALSE;'; E = '撤销栈降级没出声' }
@{ N = '34b 失败先断重做'; M = 'replace'; F = 'claunch.c'; Find = '    SnapDropAll(g_redo, &g_redoN);'; Rep = ''; E = '没在失败返回之前断掉重做栈' }
@{ N = '35 悬停画刷遗漏'; M = 'replace'; F = 'claunch.c'; Find = '&g_brCell, &g_brCellHi, &g_brLine'; Rep = '&g_brCell, &g_brLine'; E = '主题画刷和画笔的创建与释放清单不一致' }
@{ N = '35 驻留泄漏实测'; M = 'replace'; F = 'tests/e2e.ps1'; Find = 'if ($g1 -gt ($g0 + 4)) { $fail += "GDI 对象多出 $($g1 - $g0) 个：显示/隐藏/换主题路径上有没释放的笔刷或 DC" }'; Rep = '# noop'; E = 'GDI 增长没有断言' }
@{ N = '36b 模态互斥'; M = 'replace'; F = 'claunch.c'; Find = '    if (other && other != owner && IsWindow(other)) EnableWindow(other, FALSE);'; Rep = ''; E = 'RunModal 不再成对禁/放另一扇窗' }
@{ N = '37 贴边刷胶囊'; M = 'replace'; F = 'claunch.c'; Find = '        RefreshSettings();      // 设置页开着时五枚「贴边唤出」胶囊跟着走'; Rep = ''; E = 'SettleDocked 改 g_dock 后未刷新设置页胶囊' }
@{ N = '38 模态框收边'; M = 'replace'; F = 'claunch.c'; Find = '        RECT fit = FitRectToWorkArea(wa, x, y, w, h);'; Rep = '        RECT fit = { x, y, x + w, y + h };'; E = 'CreateCenteredPopup 没把居中后的框收进工作区（面板贴边时框会出屏）' }
@{ N = '39 标题菜重做不被嵌'; M = 'replace'; F = 'claunch.c'; Find = ('    if (g_redoN) AppendMenuW(m, MF_STRING, IDM_REDO, L"重做(&R)\tCtrl+Y");' + "`r`n" + '    if (g_undoN || g_redoN) AppendMenuW(m, MF_SEPARATOR, 0, NULL);'); Rep = '        if (g_redoN) AppendMenuW(m, MF_STRING, IDM_REDO, L"重做(&R)\tCtrl+Y");'; E = 'ShowTitleMenu 的撤销/重做不再同级独立判断' }
@{ N = '39b 菜单助记符不撞'; M = 'replace'; F = 'claunch.c'; Find = 'L"格子属性(&P)..."'; Rep = 'L"格子属性(&R)..."'; E = '格子菜单助记符重复' }
@{ N = '40 箭头从零起步'; M = 'replace'; F = 'claunch.c'; Find = 'if (fresh) return 0;'; Rep = 'if (fresh) return -1;'; E = '初次方向键未选中首格'; P = 'navtest' }
@{ N = '40 导航缺少滚动'; M = 'replace'; F = 'claunch.c'; Find = 'BOOL moved = ScrollCellIntoView(target);'; Rep = 'BOOL moved = FALSE;'; E = '键盘导航必须共用一次 ScrollCellIntoView' }
@{ N = '41 同格启动去抖'; M = 'replace'; F = 'claunch.c'; Find = '    if (vi == lastVi && now - lastAt < 600) return;'; Rep = ''; E = 'LaunchView 没有同一格的启动去抖' }
@{ N = '42 空名字退路径'; M = 'replace'; F = 'claunch.c'; Find = '    if (!out[0]) {'; Rep = '    if (0) {'; E = 'NameFromPath 缺“空名字退回路径”的兜底' }
@{ N = '43 条目文字入口兜底名'; M = 'replace'; F = 'claunch.c'; Find = '    if (!it->name[0] && it->path[0]) NameFromPath'; Rep = '    if (0) NameFromPath'; E = 'ItemSetText 没有“有路径却没名字就取路径名”的兜底' }
@{ N = '43 分组名不得为空'; M = 'replace'; F = 'claunch.c'; Find = '         (name && name[0]) ? name : L"未命名"'; Rep = '         name'; E = 'GroupSetName 允许空分组名' }
@{ N = '44 重排同步映射组号'; M = 'replace'; F = 'claunch.c'; Find = '    g_curGroup = MovedGroupIndex(g_curGroup, from, to);'; Rep = ''; E = 'MoveGroup 应移动整组' }
@{ N = '45 缩放后刷新悬停文字'; M = 'replace'; F = 'claunch.c'; Find = '    RefreshHoverView();       // 布局变了'; Rep = '    // 布局变了'; E = 'ApplyCellBase 视图变了却没走 RefreshHoverView' }
@{ N = '45 拖拽互换后刷悬停文字'; M = 'replace'; F = 'claunch.c'; Find = '        RefreshHoverView();  // 互换后同一悬停格对应的条目变了'; Rep = ''; E = 'OnLButtonUp 视图变了却没走 RefreshHoverView' }
@{ N = '45 清理失效项走统一收尾'; M = 'replace'; F = 'claunch.c'; Find = '    if (removed) SyncAndSave();'; Rep = '    if (removed) SaveConfig();'; E = 'SweepCmd 清了失效项却不收尾' }
@{ N = '45 拖入文件落到当前组'; M = 'replace'; F = 'claunch.c'; Find = '    RefreshHoverView();  // 落点那格可能换了目标'; Rep = ''; E = 'DropFinish 视图变了却没走 RefreshHoverView' }
@{ N = '46 整理分组压撤销栈'; M = 'replace'; F = 'claunch.c'; Find = '        if (!changed) UndoPush();'; Rep = ''; E = 'SortGroupByName 改了快照里的状态却没压撤销栈' }
@{ N = '46 分组重排压撤销栈'; M = 'replace'; F = 'claunch.c'; Find = '    UndoPush();   // 分组顺序与组的归属都在快照里：不压栈，Ctrl+Z 就越过这次重排去撤上一次'; Rep = ''; E = 'MoveGroup 改了快照里的状态却没压撤销栈' }
@{ N = '46 新建组压撤销栈'; M = 'replace'; F = 'claunch.c'; Find = '    UndoPush();                              // 建组是可撤回的：不压栈 Ctrl+Z 会撤掉上一次'; Rep = ''; E = 'NewGroup 改了快照里的状态却没压撤销栈' }
@{ N = '46 删组压撤销栈'; M = 'replace'; F = 'claunch.c'; Find = ('    if (i < 0 || i >= g_nGroups) return;    // 分组完全用户自治：首组也可删（连同其条目）' + "`r`n" + '    UndoPush();'); Rep = '    if (i < 0 || i >= g_nGroups) return;'; E = 'DeleteGroup 改了快照里的状态却没压撤销栈' }

@{ N = '46 先补位再压栈'; M = 'replace'; F = 'claunch.c'; Find = ('    UndoPush();' + "`r`n" + '    int ii = ReserveSlot(vi, -1);'); Rep = '    int ii = ReserveSlot(vi, -1); UndoPush();'; E = 'PasteItem 落位前没压撤销栈' }
@{ N = '46 批量拖入压撤销栈'; M = 'replace'; F = 'claunch.c'; Find = '    if (!c->applied) c->undoable = UndoPush();'; Rep = ''; E = 'DropApply 落位前没压撤销栈' }
@{ N = '36 危险热键拦截'; M = 'replace'; F = 'claunch.c'; Find = 'if (HotkeyRisky(mods, vk)) {'; Rep = 'if (0) {'; E = '捕获框不再拒「各程序常用」组合' }
@{ N = '47 删组钳侧栏'; M = 'replace'; F = 'claunch.c'; Find = '        ClampGrpScroll();'; Rep = ''; E = 'DeleteGroup 没钳侧栏滚动' }
@{ N = '47 侧栏写入点白名单'; M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { g_grpScroll = 0; }'; E = 'g_grpScroll 出现新的写入点' }
@{ N = '47 OnSize 成对钳制'; M = 'replace'; F = 'claunch.c'; Find = ('    ClampScroll();' + "`r`n" + '    ClampGrpScroll();' + "`r`n" + '    RefreshHoverView();  // 尺寸变了'); Rep = ('    ClampScroll();' + "`r`n" + '    RefreshHoverView();  // 尺寸变了'); E = 'OnSize 不再同时钳两个滚动区' }
@{ N = '48 条目换组裸写'; M = 'append'; F = 'claunch.c'; V = "`r`nstatic void canary(void) { g_items[0].group = 0; }`r`n"; E = '应只走 ItemSetGroup' }
@{ N = '48 ItemSetGroup 不作废缓存'; M = 'replace'; F = 'claunch.c'; Find = ('    g_items[ii].group = group;' + "`r`n" + '    ViewDirty();'); Rep = '    g_items[ii].group = group;'; E = '改了归属却没作废视图缓存' }
@{ N = '49 RunModal 不接 IsDialogMessage'; M = 'replace'; F = 'claunch.c'; Find = 'if (!tabNav || !IsDialogMessageW(dlg, &msg)) {'; Rep = 'if (!tabNav || FALSE) {'; E = '没把 IsDialogMessage 接上' }
@{ N = '49 捕获框没有 Esc'; M = 'replace'; F = 'claunch.c'; Find = 'if (vk == VK_ESCAPE && !mods) { g_capOk = FALSE; DestroyWindow(h); return 0; }'; Rep = 'if (vk == 0 && !mods) { g_capOk = FALSE; DestroyWindow(h); return 0; }'; E = '没有 Esc 分支' }
@{ N = '50 分组改名误用字节数'; M = 'replace'; F = 'claunch.c'; Find = 'WCHAR nm[CCH_GROUP_NAME]'; Rep = 'WCHAR nm[sizeof(g_groups[gi].name)]'; E = '分组编辑必须使用组名字符容量' }
@{ N = '50 编辑框不设容量上限'; M = 'replace'; F = 'claunch.c'; Find = '        SendMessageW(ed, EM_SETLIMITTEXT, (WPARAM)(c->f[i].cch - 1), 0);'; Rep = ''; E = '有字段会静默截断输入' }
@{ N = '50 编辑框上限写死数字'; M = 'replace'; F = 'claunch.c'; Find = '(WPARAM)(c->f[i].cch - 1)'; Rep = '(WPARAM)255'; E = '编辑框容量上限不是按字段容量算的' }
@{ N = '51 失败路径'; M = 'replace'; F = 'claunch.c'; Find = 'if (!TrySaveConfig()) { CfgSaveFailed(); return; }'; Rep = 'if (!TrySaveConfig()) return;'; E = '保存失败没有走 CfgSaveFailed' }
@{ N = '51 心跳提前清脏'; M = 'replace'; F = 'claunch.c'; Find = 'if (g_cfgDirty) SaveConfig();'; Rep = 'if (g_cfgDirty) { g_cfgDirty = FALSE; SaveConfig(); }'; E = '成功后可以清除脏位' }
@{ N = '51 失败不解释'; M = 'replace'; F = 'claunch.c'; Find = '    if (g_hwnd) Notify(L"配置写不进去（磁盘已满或无权限）：改动只在内存里，会自动重试");'; Rep = ''; E = 'CfgSaveFailed 没有同时做到' }
@{ N = '52 插入格子静默到顶'; M = 'replace'; F = 'claunch.c'; Find = 'if (g_nItems >= MAX_ITEMS) { NotifyItemsFull(); return; }'; Rep = 'if (g_nItems >= MAX_ITEMS) return;'; E = 'InsertSlotAt 到顶时静默返回' }
@{ N = '52 粘贴回执不看返回值'; M = 'replace'; F = 'claunch.c'; Find = 'if (ok) NotifyFmt(L"已粘贴: %s", ci.name);'; Rep = 'NotifyFmt(L"已粘贴: %s", ci.name);'; E = '回执不再看返回值' }
# 53 的雷会全局删掉所有「ClampScroll(); 换行 ClampGrpScroll();」对（含 OnSize/加载/删组那几处），
# 所以除期望消息外还会带出别的红。这正好就是「有人手一栗删了收钳」的真实形态。
@{ N = '53 换屏不收钳滚动位'; M = 'replace'; F = 'claunch.c'; Find = "    ClampScroll();`r`n    ClampGrpScroll();"; Rep = ''; E = 'OnDpiChanged 不收钳滚动位' }
@{ N = '53 换屏不重算栅格'; M = 'replace'; F = 'claunch.c'; Find = "    UpdateCell();`r`n    // 行高与侧栏行高"; Rep = '    // 行高与侧栏行高'; E = 'OnDpiChanged 不重算栅格' }
@{ N = '54 换栅格不对齐滚位'; M = 'replace'; F = 'claunch.c'; Find = "    AlignScrolls();`r`n    UpdateBtnRects();"; Rep = '    UpdateBtnRects();'; E = 'UpdateCell 不对齐滚动位' }
@{ N = '54 换组不收钳滚动位'; M = 'replace'; F = 'claunch.c'; Find = ('    ItemSetGroup(ii, group);' + "`r`n" + '    ClampScroll();'); Rep = '    ItemSetGroup(ii, group);'; E = 'MoveItemToGroup 没在变更后收钳滚动位' }
@{ N = '54 批量改号中途钳制'; M = 'replace'; F = 'claunch.c'; Find = '    g_items[ii].group = group;'; Rep = '    g_items[ii].group = group; ClampScroll();'; E = 'ItemSetGroup 不得在重编号中途钳制滚位' }
@{ N = '55 移动鼠标不等空闲'; M = 'replace'; F = 'tests/pixels.ps1'; Find = '    Wait-UserIdle'; Rep = ''; E = '会移动物理鼠标却不等用户空闲' }
# 56 的雷：把函数改个名。以前这会让 Match 失败→函数体变空串→所有 -notmatch 全过→全绿
@{ N = '72 单行环路'; M = 'replace'; F = 'claunch.c'; Find = 'static int AlphaMax(void) { return'; Rep = 'static int AlphaMax(void) { StepFade(); return'; E = '调用环' }
@{ N = '72 直接递归'; M = 'replace'; F = 'claunch.c'; Find = 'static int AlphaMax(void) { return'; Rep = 'static int AlphaMax(void) { AlphaMax(); return'; E = '调用环' }
@{ N = '72 段间环无递归'; M = 'replace'; F = 'claunch.c'; Find = 'static int ViewCount(void)'; Rep = ("static void CanaryCross(void) { ItemSetGroup(0, 0); }`r`nstatic int ViewCount(void)"); E = '分段依赖环' }
@{ N = '72 跨段循环'; M = 'replace'; F = 'claunch.c'; Find = '    if (!g_hwnd) return;'; Rep = '    SyncAndSave(); if (!g_hwnd) return;'; E = '调用环' }
@{ N = '72 指针返回值'; M = 'replace'; F = 'claunch.c'; Find = '    BYTE *base = (BYTE *)HeapAlloc('; Rep = '    SnapSave(); BYTE *base = (BYTE *)HeapAlloc('; E = '调用环' }
@{ N = '56 函数改名后摘取式空转'; M = 'replace'; F = 'claunch.c'; Find = 'static void UpdateCell(void)'; Rep = 'static void UpdateCellX(void)'; E = '摘取式没命中' }
# 57 的雷：AlignScrolls 不再对切组备忘递归对齐——R78 只修了当前滚位，拉宽后切组首行依旧被切
@{ N = '57 滚位只对齐当前值'; M = 'replace'; F = 'claunch.c'; Find = '    for (int i = 0; i < g_nGroups; i++) g_groups[i].scroll = g_groups[i].scroll / p * p;'; Rep = '    ;'; E = 'AlignScrolls 没对齐切组备忘' }
@{ N = '58 清单里的名字在代码里不存在'; M = 'append'; F = 'docs/ARCHITECTURE.md'; V = '- 幽灵函数 `QqGhost9x` 查不到。'; E = 'ARCHITECTURE 里的' }
# 探针型：不带 P 的雷都由不变量脚本给回执；带 P 的真跑一次探针。编号故意不用纯数字——# 它不与任何不变量一一对应（latprobe 量的是运行时预算，不是源码形状），起了数字就会把# `59 没有雷` 那条警告顶掉。
@{ N = 'P1 交互延迟预算（探针型）'; M = 'replace'; F = 'claunch.c'; Find = '    if (s_viewValid) return;'; Rep = ''; E = '超出预算'; P = 'latprobe' }
# 67 的雷：把探针里的 include 换回自带副本（R104 之前 libtest/rdlinetest/nametest/fmtfmt 就长这样）
@{ N = '59 热键捕获窗口'; M = 'replace'; F = 'tests/e2e.ps1'; Find = 'ClaunchCapWnd'; Rep = 'OtherCapWnd'; E = '在 tests/ 里一次都没出现' }
@{ N = '60 侧栏宽度'; M = 'replace'; F = 'tests/pixels.ps1'; Find = 'Round(84 * $kdpi / 96)'; Rep = 'Round(85 * $kdpi / 96)'; E = '侧栏宽' }
@{ N = '61 物理光标'; M = 'append'; F = 'tests/e2e.ps1'; V = '[W]::SetCursorPos(0, 0)'; E = '在移动物理鼠标' }
@{ N = '67 探针自带产品副本'; M = 'replace'; F = 'tests/nametest.c'; Find = '#include "../claunch.c"                    // 产品自己的头文件顺序不能被我打乱'; Rep = 'static void NameFromPath(const WCHAR *p, WCHAR *o, int c) { (void)p; (void)o; (void)c; }'; E = '测的是副本' }
@{ N = '68 ps1 带 BOM'; M = 'create'; F = 'tests/canary_bomless.ps1'; V = 'Write-Host "金丝雀的无 BOM 雷"'; E = '无 BOM 的 .ps1' }
# 仅有的两颗看编译产物的雷：改的是副本里的 exe 字节，不是源码（种源码跑不出体积/导入表）
@{ N = '74 模态吞退出'; M = 'replace'; F = 'claunch.c'; Find = 'result == 0 && !IsWindow(g_hwnd)'; Rep = 'result > 0 && !IsWindow(g_hwnd)'; E = '模态循环未转发主窗退出码' }
@{ N = '74 读消息出错仍派发'; M = 'replace'; F = 'claunch.c'; Find = 'ModalGetMessage(&msg) > 0'; Rep = 'ModalGetMessage(&msg)'; E = '消息循环仅应派发读取成功的消息' }
@{ N = '73 架构变异跳过基线'; M = 'replace'; F = 'docs/canary.ps1'; Find = 'if ($baseline.Count) {'; Rep = 'if ($false) {'; E = '架构变异必须验证基线' }
@{ N = '73 行为变异跳过基线'; M = 'replace'; F = 'tests/mutate.ps1'; Find = 'if ($baseline.Code -ne 0) {'; Rep = 'if ($false) {'; E = '行为变异必须验证基线' }
@{ N = '73 变异写回原树'; M = 'replace'; F = 'tests/mutate.ps1'; Find = '$sourcePath = Join-Path $work'; Rep = '$sourcePath = Join-Path $root'; E = '行为变异必须写副本里的 claunch.c' }
@{ N = '73 变异编译失败跳过'; M = 'replace'; F = 'tests/mutate.ps1'; Find = 'if ($LASTEXITCODE -ne 0) { throw'; Rep = 'if ($LASTEXITCODE -ne 0) { continue'; E = '行为变异必须检查编译结果和预期断言' }
@{ N = '73 像素测试清理同名进程'; M = 'append'; F = 'tests/pixels.ps1'; V = 'Get-Process claunch'; E = '禁止扫描并清理同名进程' }
@{ N = '5 体积预算'; M = 'grow';   F = 'claunch.exe'; V = 100001; E = 'size budget exceeded' }
@{ N = '75 拼音打包图漂移'; M = 'replace'; F = 'claunch.c'; Find = '0xFC, 0x00, 0x00, 0xFC, 0xCB, 0x02, 0x8A'; Rep = '0xFC, 0x00, 0x00, 0xFC, 0xCB, 0x02, 0x8B'; E = '75. 拼音表与' }
@{ N = '1 导入表与实现同步'; M = 'garble'; F = 'claunch.exe'; V = ''; E = 'import table' }
)

# 编号解析只有一处（docs/invnums.ps1）：R102 里两份解析器各写一条正则，59/60 一起漏掉，
# 连“有没有雷”都没人问。这里连“第二种头部写法”一起报——两种口径就是两份真相。
. (Join-Path $PSScriptRoot 'invnums.ps1')
$invSet = Get-InvariantNumbers -Path $inv
if ($invSet.Duplicates) { throw "脚本不变量重号 $($invSet.Duplicates -join ',')" }
foreach ($a in $invSet.Aliens) {
    Write-Host "FAIL: 不变量头部用了第二种写法（只认行首 # NN 标题）：$a"
    exit 1
}
$implNums = @($invSet.Nums)
$mineNums = @($canaries | ForEach-Object { ($_.N -split '\s+')[0] } | Sort-Object -Unique)
foreach ($n in $implNums) {
    if ($mineNums -notcontains $n) {
        Write-Host "FAIL: 不变量 $n 没有对应的雷（在 canary.ps1 里补上对应变异）"
        exit 1
    }
}
# 反向不查：11b/12b 这类子判据的雷名带后缀，与编号一一对齐反而会逼人拆散自然分组

$unknown = @($Only | Where-Object { $_ -notin $mineNums })
if ($unknown) { throw "-Only 未知 canary: $($unknown -join ',')" }
# 主编号包含其子判据。显式选择带后缀的编号时仅执行该项。
if ($Only) {
    $Only = @($mineNums | Where-Object { $_ -in $Only -or ($_ -replace '[a-z]$', '') -in $Only })
}
# 同一轮只由父进程保存完整失败清单，其他分片和并行任务各自独立。
function Write-CanaryFailure([string[]]$Lines) {
    $log = Join-Path $root "tmp/canary-$PID.log"
    New-Item -ItemType Directory -Force -Path (Split-Path $log) | Out-Null
    Set-Content -LiteralPath $log -Value $Lines
    Write-Host "失败清单已写入 $log"
}

# 每片各用独立副本。父进程校验执行总数并汇总失败日志。
if ($Shards -le 0) { $Shards = 4 }
if ($Shard -ge $Shards -or $Shard -lt -1) { throw "无效分片 $Shard/$Shards" }
if ($Shards -gt 1 -and $Shard -lt 0) {
    # 先把全部子进程拉起来再等：早先写成 ``& pwsh @child``——它同步，四个分片排队跑，
    # 一点也没快，还白白把「并行」写进了日志。
    $kids = @()
    $failures = @()
    $childScript = $PSCommandPath.Replace("'", "''")
    for ($k = 0; $k -lt $Shards; $k++) {
        $f = Join-Path ([IO.Path]::GetTempPath()) "claunch-canary-$PID-$k.txt"
        # `-WindowStyle Hidden` 起的子进程没有控制台，它会把 Write-Host 写进文件的字节按
        # **ANSI 代码页（这里 936/GBK）**编码，父进程再按 UTF-8 读 → 中文全变乱码。
        # 判定逻辑只看 ASCII，所以乱码不报红，只是人看 FAIL 理由时全是问号。
        # 用 -Command 包一层把子进程的输出编码定成 UTF-8。
        $onlyArg = if ($Only.Count) { " -Only '$($Only -join ',')'" } else { '' }
        $cmd = "[Console]::OutputEncoding=[Text.UTF8Encoding]::new(); & '$childScript' -Shard $k -Shards $Shards$onlyArg"
        $kids += [pscustomobject]@{ k = $k; f = $f; p = (Start-Process pwsh -ArgumentList @('-NoProfile', '-Command', $cmd) -RedirectStandardOutput $f -RedirectStandardError "$f.err" -PassThru -WindowStyle Hidden) }
    }
    $done = 0; $total = -1; $badShard = 0
    foreach ($kid in $kids) {
        $kid.p.WaitForExit()
        $out = @(Get-Content $kid.f -ErrorAction SilentlyContinue)
        $errLines = @(Get-Content -LiteralPath "$($kid.f).err" -ErrorAction SilentlyContinue)
        $receipts = @($out | Where-Object { $_ -match '^#DONE [0-9]+$' })
        if ($kid.p.ExitCode -ne 0 -or $receipts.Count -ne 1) {
            $badShard++
            $failures += "FAIL 分片 $($kid.k + 1) 退出码 $($kid.p.ExitCode)，完成回执 $($receipts.Count) 条"
            $failures += @($out | Where-Object { $_ -match '^FAIL' }) + $errLines
            $errLines | ForEach-Object { Write-Host $_ }
        }
        Remove-Item -LiteralPath $kid.f, "$($kid.f).err" -Force -ErrorAction SilentlyContinue
        Write-Host "== 分片 $($kid.k + 1)/$Shards =="
        $out | Where-Object { $_ -notmatch '^#' } | ForEach-Object { Write-Host $_ }
        foreach ($l in $out) {
            if ($l -match '^#DONE (\d+)') { $done += [int]$Matches[1] }
            if ($l -match '^#TOTAL (\d+)') { $total = [int]$Matches[1] }
        }
        if ($kid.p.ExitCode -ne 0) { Write-Host "FAIL: 分片 $($kid.k + 1) 自己报错退出" }
    }
    if ($failures) { Write-CanaryFailure $failures }
    if ($total -lt 0) { Write-Host 'FAIL: 分片没报总雷数（子进程都没跑起来？）'; exit 1 }
    if ($badShard) { Write-Host "canary FAILED: $badShard 个分片失败，共执行 $done/$total 项"; exit 1 }
    if ($done -ne $total) {
        Write-Host "FAIL: 分片漏了或重了——各片共跑了 $done 颗，应有 $total 颗（雷被静默跳过等于门禁不存在）"
        exit 1
    }
    Write-Host "canary: $total 颗雷全部能炸（分 $Shards 片并行，门禁有效）"
    exit 0
}

$bad = 0
$ran = 0
$why = @()
# 按筛选后的顺序分片，空分片也要向父进程报告完成。
$selected = @($canaries | Where-Object { !$Only -or ($_.N -split '\s+')[0] -in $Only })
$totalAll = $selected.Count
Write-Host "#TOTAL $totalAll"
if ($Shards -gt 1) {
    $selected = @(for ($i = $Shard; $i -lt $totalAll; $i += $Shards) { $selected[$i] })
}

# dot-source 在独立函数作用域运行，以免不变量里的同名变量覆盖分片状态。
function Get-CheckFailures([string]$Binary) {
    $fail = @()
    try {
        if ($Binary) { . $inv -Exe $Binary 6>$null } else { . $inv -SkipBinary 6>$null }
    } catch {
        if (!$fail -or $_.Exception.Message -ne 'architecture invariants violated') { $_.Exception.Message }
    }
    $fail
}

function Get-ProbeFailures([string]$Probe) {
    $output = & pwsh -NoProfile -File (Join-Path $work 'tests/run.ps1') -Only $Probe 2>&1 | Out-String
    $rc = $LASTEXITCODE
    if ($rc -eq 0) { return }
    $hits = @($output -split '\r?\n' | Where-Object { $_ -match '^FAIL' })
    if ($rc -ne 1 -or !$hits.Count) { throw "$Probe 探针执行异常，退出码 $rc`n$output" }
    $hits
}

$previous = Get-Location
$work = New-TestCopy $root -IncludeExe
try {
    $workExe = Join-Path $work 'claunch.exe'
    $inv = Join-Path $work 'docs/invariants.ps1'
    Set-Location -LiteralPath $work
    $baseline = @()
    if ($selected.Count) {
        $binary = if ('claunch.exe' -in $selected.F) { $workExe }
        $baseline = @(Get-CheckFailures $binary)
        foreach ($probe in $selected.P | Where-Object { $_ } | Sort-Object -Unique) {
            $baseline += @(Get-ProbeFailures $probe)
        }
    }
    if ($baseline.Count) {
        $bad++
        $why = @($baseline | ForEach-Object { "FAIL 基线失败：$_" })
        $why | ForEach-Object { Write-Host $_ }
        $selected = @()
    }
    foreach ($c in $selected) {
        $ran++
        $path = Join-Path $work $c.F
        $orig = if (Test-Path $path) { [IO.File]::ReadAllBytes($path) } else { $null }
        $text = if ($orig) { $utf8.GetString($orig) } else { '' }
        $bin = $null
        $mutated = switch ($c.M) {
            'prepend'     { $c.V + "`n" + $text }
            'append'      { $text + "`n" + $c.V + "`n" }
            'create'      { $c.V + "`n" }
            'replace'     { if (-not $text.Contains($c.Find)) { $null } else { $text.Replace($c.Find, $c.Rep) } }
            # 基线已过预算检查。直接补到上限外第一个字节，避免程序变小后固定增量仍未超限。
            'grow'        { $bin = [byte[]]($orig + [byte[]]::new($c.V - $orig.Length)); '' }
            'garble'      { $bin = [byte[]]$orig.Clone()
                            for ($i = 0; $i -lt [Math]::Min(1024, $bin.Length); $i++) { $bin[$i] = 0xCC }; '' }
        }
        if ($null -eq $mutated) {
            $bad++
            $why += "$($c.N): 锚点找不到（$($c.F)）"
            Write-Host "FAIL $($c.N): 锚点找不到（$($c.F)）——代码改了名就同步这条 canary"
            continue
        }
        try {
            if ($bin) { [IO.File]::WriteAllBytes($path, $bin) } else { [IO.File]::WriteAllBytes($path, $utf8.GetBytes($mutated)) }
            if ($c.P) {
                $red = @(Get-ProbeFailures $c.P)
            } else {
                $binArg = if ($bin) { $workExe }
                $red = @(Get-CheckFailures $binArg)
            }
            if (@($red | Where-Object { $_ -isnot [string] }).Count) {
                $bad++
                $why += "$($c.N): 回执里混进了非字符串"
                Write-Host "FAIL $($c.N): 回执里混进了非字符串"
            } elseif (!$red.Count) {
                $bad++
                $why += "$($c.N): 种了雷却还是绿的"
                Write-Host "FAIL $($c.N): 种了雷却还是绿的——这条不变量已经失效（$($c.F)）"
            } elseif (-not ($red -join "`n").Contains($c.E)) {
                $bad++
                $got = ($red | Select-Object -First 2) -join ' / '
                $why += "$($c.N): 红错了「$got」"
                Write-Host "FAIL $($c.N): 红了，但不是因为期望的那条「$($c.E)」：$got"
            } else {
                Write-Host "ok   $($c.N)"
            }
        } finally {
            if ($orig) { [IO.File]::WriteAllBytes($path, $orig) } else { Remove-Item $path -Force -ErrorAction SilentlyContinue }
        }
    }
} finally {
    Set-Location -LiteralPath $previous
    Remove-TestCopy $work
}
Write-Host "#DONE $ran"
# -Only 写错了一个都跑不了的话，上面的循环会安静地报绿——同一个假绿陷阱换了地方。
# 分片时空片是正常的，只在「一条都没选中」时才报
if (-not $ran -and $totalAll -eq 0) { $bad++; Write-Host 'FAIL: 没有一条 canary 被选中执行（-Only 写法不对？）' }

if ($bad -and $Shard -lt 0) { Write-CanaryFailure $why }

# 一次红一半以上 = 副本/编译坏了，不是不变量集体腐坏。这两种红的处置方向完全相反：
# 前者去查门禁自己，后者去改代码——不分开就会被「反正红了」混过去
if ($bad * 2 -gt $canaries.Count) {
    Write-Host "FAIL: 一轮红了 $bad/$($canaries.Count) 条——先查副本与编译（门禁坏了），不要当成 $($canaries.Count) 条不变量同时失效"
}
Write-Host $(if ($bad) { "canary FAILED: $bad 条" } else { 'canary: 每条不变量都能炸（门禁有效）' })
exit $(if ($bad) { 1 } else { 0 })


