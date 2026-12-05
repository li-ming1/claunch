# 门禁的自检（canary）：每一条不变量都塞一颗「必须炸的雷」，炸不响就说明那条门禁已腐。
#
# 为什么需要它：本仓已经吃过两次同类亏——不变量 17 被追加到文件末尾、文档列表断成
# 1..16（不变量 21 就是为它写的）；`Pin*` 同时指拼音和置顶，靠人眼从没发现过。
# 门禁自己不会报「我其实什么都没检查」：正则改了个字、段名改了个词、函数改了个名，
# 它就静默地永远绿下去——绿字面下藏着一个没人知道的约束。这个脚本把「门禁能红」
# 本身也变成一条可执行的断言。
#
# 用法（本地与 CI 同一条命令）：
#   pwsh -File docs/canary.ps1
#   pwsh -File docs/canary.ps1 -Only '8','22'    # 只跑指定几条
#
# 不做 canary 的两条：不变量 1（导入表）与 5（体积预算）看的是编译产物，得先改
# 源码再重建二进制才谈得上「种雷」，跑一轮要几秒×20，留给 CI 的整链路足够。
# 它们本身是几十行的直读判定，看一眼就知道会不会失效。
param([string[]]$Only)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Set-Location $root
$inv = Join-Path $root 'docs/invariants.ps1'
$utf8 = New-Object System.Text.UTF8Encoding($false)     # 仓库里所有源文件都是无 BOM UTF-8

# Mode：prepend / append / replace / create
#   prepend/append 不用锚点：文件首尾天然唯一，不写正则也不怕锚点改名
#   replace 用于必须落在结构体/表格里的雷（锚点是那句原文，改了就报 SKIP 提醒同步）
$canaries = @(
    @{ N = '2  ini 读写对称';   M = 'create-line'; F = 'claunch.c'; V = '    FmtLine(L"CanaryBogus=%d\r\n", 1);';  E = 'ini key drift' }
    @{ N = '3  禁 CRT 原语';    M = 'prepend'; F = 'claunch.c'; V = 'void *canary(void) { return malloc(1); }';   E = 'forbidden primitive' }
    @{ N = '3b SelfPath 唯一';  M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { GetModuleFileNameW(0, 0, 0); }'; E = 'GetModuleFileNameW 应只出现在' }
    @{ N = '4  单编译单元';     M = 'create';  F = 'canary_stray_tu.c'; V = 'int canary_stray;';                      E = 'translation units changed' }
    @{ N = '6  分段表逐条对应'; M = 'replace'; F = 'claunch.c'; Find = '// ---------------------------------------------------------------- 工具'; Rep = '// ---------------------------------------------------------------- 工具X'; E = '段对不上' }
    @{ N = '7  调色板 SSOT';    M = 'replace'; F = 'claunch.c'; Find = '    COLORREF btnPr;    // 按钮按下底'; Rep = "    COLORREF btnPr;    // 按钮按下底`n    COLORREF canaryColor;"; E = 'Palette 字段与 kPalKeys 不一致' }
    @{ N = '8  全局状态登记';   M = 'prepend'; F = 'claunch.c'; V = 'static int g_canaryState;';                      E = '全局状态未登记' }
    @{ N = '9  契约名存在性';   M = 'replace'; F = 'docs/ARCHITECTURE.md'; Find = '`wcpy wcat SplitField SameTextI`'; Rep = '`wcpy wcat SplitField SameTextI CanaryContractFn`'; E = '契约名在代码里找不到' }
    @{ N = '10 设置页四路径';   M = 'replace'; F = 'claunch.c'; Find = 'case IDS_THEME_DARK:'; Rep = 'case IDS_THEME_DARKX:'; E = '设置页控件建了但没行为' }
    @{ N = '11 撤销快照同构';   M = 'replace'; F = 'claunch.c'; Find = 'memcpy(w, g_items[i].tip, SZ_ITEM_TIP)'; Rep = 'memcpy(w, g_items[i].tip, SZ_ITEM_ARGS)'; E = '读写不同构' }
    @{ N = '12 容量字面量';     M = 'prepend'; F = 'claunch.c'; V = 'void canary(WCHAR *p) { wcpy(p, 64, p); }';      E = '容量实参是字面量' }
    @{ N = '13 前置声明归位';   M = 'prepend'; F = 'claunch.c'; V = 'static void CanaryForward(void);';               E = '前置声明必须只在' }
    @{ N = '14 构建开关 SSOT';  M = 'append';  F = 'README.md'; V = 'cl /c claunch.c /link';                          E = '抄了一份编译命令行' }
    @{ N = '15 单行文字入口';   M = 'prepend'; F = 'claunch.c'; V = 'void canary(int dc) { SetBkMode(dc, TRANSPARENT); }'; E = '手写单行文字绘制' }
    @{ N = '16 区域判据';       M = 'prepend'; F = 'claunch.c'; V = 'int canary(POINT pt) { return pt.x < g_sideW; }'; E = '手写区域判据' }
    @{ N = '17 不透明度入口';   M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { SetLayeredWindowAttributes(0, 0, 0, 0); }'; E = '手写窗口不透明度' }
    @{ N = '18 探针清单同步';   M = 'create';  F = 'tests/canary_bogus.c'; V = 'int canary_stray;';                     E = '没登记进 tests/run.ps1' }
    @{ N = '19 ADR 引用落地';   M = 'append';  F = 'docs/BACKLOG.md'; V = '参照 ADR-999。';                            E = '引用了不存在的 ADR' }
    @{ N = '20 唤醒单一收尾';   M = 'prepend'; F = 'claunch.c'; V = 'void canary(void) { ShowWindow(g_hwnd, SW_SHOW); }'; E = '自己写面板显示' }
    @{ N = '21 清单与实现同步'; M = 'append';  F = 'docs/invariants.ps1'; V = '# 99 只在脚本里存在、文档里没有';       E = '已实现但没写进' }
    @{ N = '22 术语表与代码';   M = 'append';  F = 'docs/GLOSSARY.md'; V = '| 金丝雀 | `CanaryNoSuchId` | 无 | — |';  E = 'GLOSSARY 里的标识符' }
)

$bad = 0
$dirtyBefore = git status --porcelain
foreach ($c in $canaries) {
    if ($Only -and ($Only -notcontains ($c.N -split '\s+')[0])) { continue }
    $path = Join-Path $root $c.F
    $orig = if (Test-Path $path) { [IO.File]::ReadAllBytes($path) } else { $null }
    $text = if ($orig) { $utf8.GetString($orig) } else { '' }
    $mutated = switch ($c.M) {
        'prepend'     { $c.V + "`n" + $text }
        'append'      { $text + "`n" + $c.V + "`n" }
        'create-line' { "`n" + $c.V + "`n" + $text }
        'create'      { $c.V + "`n" }
        'replace'     { if (-not $text.Contains($c.Find)) { $null } else { $text.Replace($c.Find, $c.Rep) } }
    }
    if ($null -eq $mutated) {
        $bad++
        Write-Host "FAIL $($c.N): 锚点找不到（$($c.F)）——代码改了名就同步这条 canary"
        continue
    }
    try {
        [IO.File]::WriteAllBytes($path, $utf8.GetBytes($mutated))
        $out = (& pwsh -NoProfile -File $inv 2>&1 | Out-String)
        if ($out -notmatch 'FAIL:') {
            $bad++
            Write-Host "FAIL $($c.N): 种了雷却还是绿的——这条不变量已经失效（$($c.F)）"
        } elseif ($out -notmatch [regex]::Escape($c.E)) {
            $bad++
            $got = ($out -split "`r?`n" | Where-Object { $_ -match 'FAIL:' } | Select-Object -First 2) -join ' / '
            Write-Host "FAIL $($c.N): 红了，但不是因为期望的那条「$($c.E)」：$got"
        } else {
            Write-Host "ok   $($c.N)"
        }
    } finally {
        if ($orig) { [IO.File]::WriteAllBytes($path, $orig) } else { Remove-Item $path -Force -ErrorAction SilentlyContinue }
    }
}

# 兜底：任何一次 canary 漏了还原，工作区就会带着一句假话继续演化
$dirty = git status --porcelain | Where-Object { $dirtyBefore -notcontains $_ }
if ($dirty) { $bad++; Write-Host "FAIL canary 没还原干净：`n$dirty" }

Write-Host $(if ($bad) { "canary FAILED: $bad 条" } else { 'canary: 每条不变量都能炸（门禁有效）' })
exit $(if ($bad) { 1 } else { 0 })
