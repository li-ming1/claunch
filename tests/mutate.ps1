# 变异测试：canary 证明「不变量会红」，这里证明「行为断言会红」。
# 两者不是一回事：不变量看源码形状（改一行就能种雷），e2e/pixels/journey 看真进程的行为，
# 而行为断言最危险的失效形态是「产品坏了它照样绿」——那种绿没法从源码看出来，只能真的把
# 产品弄坏一次，看测试会不会叫。
#
# 每颗变异：改 claunch.c → 重建 → 跑它指定的测试 → 期望 rc!=0 → 还原。
# 不进测试门禁（每颗 ~30-40s），按需跑：
#   pwsh -NoProfile -File tests/mutate.ps1                 # 跑全部
#   pwsh -NoProfile -File tests/mutate.ps1 -Test pixels    # 只跑 pixels 那几颗
#   pwsh -NoProfile -File tests/mutate.ps1 -Only M3
param([string[]]$Only, [string]$Test = '')
# `-Only C1,C2` 经 -File 传进来是一个字符串 "C1,C2"，[string[]] 不会自己按逗号切：
# 两个都不匹配，于是报「没有一颗变异被执行」——同一个坑 canary.ps1 在 R9x 已经踩过。
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ -ne '' })
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$utf8 = New-Object System.Text.UTF8Encoding($false)
$c = 'claunch.c'
# 开工体检：上一次被强杀（Ctrl+C / 工具超时）时 finally 不会跑，源码就停在变异态。
# 那种状态下再跑，所有锚点都悄悄错位，「红了」还会被当成「抓住了」——所以先对 HEAD。
$hNow = (& git -C $root hash-object $c 2>$null | Out-String).Trim()
$hHead = (& git -C $root rev-parse "HEAD:$c" 2>$null | Out-String).Trim()
if ($hNow -and $hHead -and $hNow -ne $hHead) {
    Write-Host "claunch.c 与 HEAD 不一致：上次变异多半没还原（先 git checkout -- $c）"
    exit 2
}
$src = [IO.File]::ReadAllText((Join-Path $root $c))

# 锚点必须唯一命中：锚点撞了，变异就没落在想改的那一行上。宁可报「锚点了」也不要悄悄改错。
$muts = @(
    # 不可达的变异：ESC_MAX(n) = 3n，而未解码值最长 n-1，转义后最长 3(n-1) = cch-3 ≤ cch-1，
    # 所以这条差一永远碰不到。「产品被改坏但测试绿」与「改了等于没改」是两回事，
    # 工具必须分得开——否则它会天天报一种不存在的失明，人就学会忽略它了。
    @{ N = 'M1 EscField 容量判断差一'; T = 'e2e'; Find = 'if (o + n + 1 > cch) break;'; Rep = 'if (o + n > cch) break;'
       Why = '不可达：ESC_MAX(n)=3n，转义输出最长 3(n-1)=cch-3，永远碰不到 cch-1' }
    # 单实例有两道防线：命名互斥体（权威）+ 兜底找已有窗口（给无互斥体的旧版本进程留的）。
    # 只抽掉互斥体时 e2e 依旧绿——不是断言的锅，是兜底接住了：行为真没变。所以这条变异必须
    # 把两道一起抽掉，才是「产品真会开两个面板」的那个世界。
    @{ N = 'M2 单实例（互斥体+兜底窗口都抽）'; T = 'e2e'; E = '单实例：第二个进程'; Find = 'if (g_once && GetLastError() == ERROR_ALREADY_EXISTS) {'; Rep = 'if (0) {'
       Find2 = 'if (WakeExistingInstance()) return 0;'; Rep2 = ';' }
    # 原子替换退化成「替换永不成功」→ 所有保存都失败
    @{ N = 'M3 原子替换'; T = 'e2e'; E = '退出时没落盘'; Find = 'MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH'; Rep = '0' }
    # 读不懂配置时不先备份：场景 2 的两条断言（没有 .bak / .bak 内容不一致）都该报红
    @{ N = 'G1 坏配置不备份'; T = 'e2e'; E = 'claunch.bak'
       Find = 'CopyFileW(g_ini, bak, FALSE)'; Rep = 'CopyFileW(L"", bak, FALSE)' }
    # 落盘失败不置脏 → 权限恢复后没人重试，用户的改动就这么丢了（场景 10 的最后一条）
    @{ N = 'G2 失败不置脏'; T = 'e2e'; E = '置脏重试是断的'
       Find = "static void CfgSaveFailed(void)`n{`n    g_cfgDirty = TRUE;"; Rep = "static void CfgSaveFailed(void)`n{`n    ;" }
    # 换主题时只重建不删旧刷：每换一次漏 10 个 HBRUSH → 场景 4 的 GDI 增长断言
    @{ N = 'G3 笔刷泄漏'; T = 'e2e'; E = 'GDI 对象多出'
       Find = 'for (int i = 0; i < 10; i++) DeleteObject(olds[i]);'; Rep = 'for (int i = 0; i < 0; i++) DeleteObject(olds[i]);' }
    # DPI 变化这条路以前零门禁：字体不删就重建 → 每切一次漏 3 个 HFONT
    @{ N = 'D1 换 DPI 不删旧字体'; T = 'probes'; E = '重建路径上有没删的'
       Find = "if (g_font)  { DeleteObject(g_font);  g_font  = NULL; }"
       Rep  = "if (g_font)  { g_font  = NULL; }" }
    # 不重建字体：dpi 改了、字还是旧字号（画面永远小一号，且不模糊）
    @{ N = 'D2 换 DPI 不重建字体'; T = 'probes'; E = '正文字体没按新 DPI 重建'
       Find = "    g_dpi = LOWORD(w);`r`n    ScaleMetrics();`r`n    MakeFontsAndBrushes();"
       Rep  = "    g_dpi = LOWORD(w);`r`n    ScaleMetrics();`r`n    MakeBrushes(); MakeGdiObjects();" }
    # 换 DPI 不重钳滚位：行高变了，滚到中段就滚过尾部（R68 同型，修了但没测试守）
    @{ N = 'D3 换 DPI 不重钳滚位'; T = 'probes'; E = '滚位'
       Find = "    ClampScroll();`r`n    ClampGrpScroll();`r`n    // 图标尺寸 = S_(格基)×3/7"
       Rep  = "    // 图标尺寸 = S_(格基)×3/7" }
    # 全局热键：模态在开时被吞掉的那一行（否则面板会盖在捕获框/对话框上）
    @{ N = 'H2 模态不吞热键'; T = 'e2e'; E = '模态在开时按全局热键'
       Find = 'if (g_dlgOpen) return 0;'
       Rep  = 'if (0) return 0;' }
    # 全局热键：藏着时那段分支弄成空转 → “按了唤不醒”
    @{ N = 'H3 热键唤不醒'; T = 'e2e'; E = '面板藏着时按一下没出来'
       Find = 'else ShowLauncher();'
       Rep  = 'else return 0;' }
    # 面板可见时热键必须收起：把“可见→收起”那半支掐掉（只留 ShowLauncher），
    # 场景 14 第②步这时才有区分力（光标在面板里时自动移出不会替它回答）
    @{ N = 'H4 可见时热键不收'; T = 'e2e'; E = '面板可见时再按一下没收起来'
       Find = "    if (IsWindowVisible(h) && g_fadeDir >= 0) BeginHide(TRUE);"
       Rep  = "    if (0) BeginHide(TRUE);" }
    # 热键捕获框：ESC 不销窗 → 模态循环永远不返回（整个消息泵卡死，托盘还在但没人应答）
    @{ N = 'H1 捕获框 ESC 不销窗'; T = 'e2e'; E = '模态循环出不来'
       Find = "        if (vk == VK_ESCAPE && !mods) { g_capOk = FALSE; DestroyWindow(h); return 0; }"
       Rep  = "        if (vk == VK_ESCAPE && !mods) { g_capOk = FALSE; return 0; }" }
    # 缩放宏失效（永远按 96 算）：任何“尺寸 == S_(n)”的断言都必须能看见
    @{ N = 'D4 缩放宏失效'; T = 'e2e'; E = '设置页真宽'
       Find = '#define S_(v) (((v) * g_dpi + 48) / 96)'
       Rep  = '#define S_(v) (((v) * 96 + 48) / 96)' }
    # 设置页开得开、关得掉：这两条以前完全没人验（无任何测试写过 IDM_SETTINGS）。
    # WM_CLOSE 不关窗 → “关不掉”，再点齿轮就再也开不出来
    @{ N = 'S1 设置页关不掉'; T = 'e2e'; E = 'WM_CLOSE 后 2.5 秒还开着'
       Find = "    case WM_CLOSE:             DestroyWindow(h);                   return 0;"
       Rep  = "    case WM_CLOSE:             return 0;" }
    # 去掉“已开着就抬到前面”的早返回 → 连点两次开两页，两页各写同一份 ini
    @{ N = 'S2 设置页可以开两页'; T = 'e2e'; E = '连点两次开了'
       Find = "    if (g_set.hwnd && IsWindow(g_set.hwnd)) {   // 已开着：抬到前面即可"
       Rep  = "    if (0) {" }
    # 设置页控件真的能改东西：不经 CommitSettings 就不落盘——场景 15 的
    # 「点了胶囊配置里没出现 Preset=light」必须报红
    # —— ClipNormalize（R112 从 ClipGet 里拆出来的纯字符串逻辑）——
    # 三条规矩里去掉两条，看 cliptest 会不会说话
    @{ N = 'C1 不去首尾空白'; T = 'probes:cliptest'; E = 'FAIL N2'
       Find = '    while (*b && *b <= L'' '') b++;'; Rep = '    b = s;' }
    @{ N = 'C2 剥引号不看右引号'; T = 'probes:cliptest'; E = 'FAIL N9'
       Find = 'if (L >= 2 && s[0] == L''"'' && s[L - 1] == L''"'')'; Rep = 'if (L >= 2 && s[0] == L''"'')' }

    # —— 设置页数值行（场景 16）——
    # 边界上真正执行的规矩是“按钮变灰”，不是那句 `if (v == g_opacity) break;`：
    # 后者不可达（禁用的按钮收不到点击）。所以雷要挂在 EnableWindow 上。
    @{ N = 'V1 到顶了加号还可点'; T = 'e2e'; E = '加号还是可点的'
       Find = 'EnableWindow(GetDlgItem(h, IDS_OPACITY_INC), g_opacity < OPACITY_MAX);'; Rep = 'EnableWindow(GetDlgItem(h, IDS_OPACITY_INC), TRUE);' }
    @{ N = 'V2 格子加号步长不一致'; T = 'e2e'; E = '再加一次得'
       Find = 'ApplyCellBase(g_cellBase + (id == IDS_CELL_INC ? 4 : -4));'; Rep = 'ApplyCellBase(g_cellBase + (id == IDS_CELL_INC ? 8 : -4));' }

    # —— 外观对话框（场景 16 ⑥）：唯一没被碰过的窗口 ——
    # 改了颜色却不把主题标成 custom → 下次启动又被预设覆盖回去
    @{ N = 'A1 自定义主题不记 Preset'; T = 'e2e'; E = 'Preset 还是'
       Find = 'g_theme = THEME_CUSTOM;'; Rep = 'g_theme = THEME_DARK;' }
    # 不透明度不夹取 → 直接吃下 200（Alpha 只允许 0-100）
    @{ N = 'A2 不透明度不夹取'; T = 'e2e'; E = '不透明度填 200 被接受了'
       Find = 'return v < OPACITY_MIN ? OPACITY_MIN : v > OPACITY_MAX ? OPACITY_MAX : v;'; Rep = 'return v;' }

    @{ N = 'S3 主题胶囊不落盘'; T = 'e2e'; E = '点了胶囊，配置里没出现'
       Find = "    ApplyTheme();
    SaveConfig();
    RefreshSettings();"
       Rep  = "    ApplyTheme();
    RefreshSettings();" }
    # 读配置时忽略 Theme/Preset → 重启后退出重写就把它抹回 dark，场景 15 第二轮看得见
    @{ N = 'S4 主题读回失效'; T = 'e2e'; E = '退出重写配置时把主题改回'
       Find = '                g_theme = !wcmp_(val, L"light")  ? THEME_LIGHT :'
       Rep  = '                g_theme = 0 ? THEME_LIGHT :' }
    # 标题栏悬停文字不画：pixels 的「标题区没变」应该报红
    @{ N = 'P1 悬停标题不画'; T = 'pixels'; E = '标题区没变'
       Find = "        DrawText1(dc, g_fontT, ttl, g_hoverText, g_hoverActive ? C_TEXT : C_DIM,`n                  DT_CENTER | DT_END_ELLIPSIS);"
       Rep = '        ;' }
    # 拖同一份文件两次只留一条（产品是刻意不去重的，同名不同路径可能是两个快捷方式）：
    # journey 的「同一文件拖两次 → 4 条」应该报红
    @{ N = 'J1 拖入去重'; T = 'journey'; E = '同一文件拖两次'
       Find = "static int AddItemByPath(const WCHAR *path, int group)`n{`n    WCHAR name[48];"
       Rep = "static int AddItemByPath(const WCHAR *path, int group)`n{`n    for (int i = 0; i < g_nItems; i++) if (!wcmp_(g_items[i].path, path)) return i;`n    WCHAR name[48];" }
)
$bad = 0
$done = 0
foreach ($m in $muts) {
    # 比前缀：-Only M3 要能选中「M3 原子替换」。写成 -notcontains 就永远匹配不上，
    # 工具会安静地一颗都不跑（而这种「什么都没跑」跟「全部通过」在输出上很难分）
    if ($Only -and -not ($Only | Where-Object { $m.N.StartsWith($_) })) { continue }
    if ($Test -and $m.T -ne $Test) { continue }
    # 锚点用 Matches 而不是 Match：`[regex]::Match(...)` 返回的是单个 Match 对象，它的 .Count
    # 在 PowerShell 里恒为 1——写成那样，**根本没命中的锚点也会被判成「恰好命中 1 处」**，于是
    # 「变异没改任何字节」被报成「产品被改坏了而测试还是绿的」。这个假红我吃了两颗。
    # 另一层：仓库是 CRLF，脚本里的多行锚点写出来是 LF——这里按文件的行尾统一锚点。
    $f = $m.Find
    if ($src.Contains("`r`n") -and $f.Contains("`n") -and -not $f.Contains("`r")) { $f = $f.Replace("`n", "`r`n") }
    $n = ([regex]::Matches($src, [regex]::Escape($f))).Count
    if ($n -ne 1) { Write-Host "SKIP $($m.N)：锚点命中 $n 处（要恰好 1 处）"; continue }
    if ($m.ContainsKey('Find2')) {
        $f2 = $m.Find2
        if ($src.Contains("`r`n") -and $f2.Contains("`n") -and -not $f2.Contains("`r")) { $f2 = $f2.Replace("`n", "`r`n") }
        if (([regex]::Matches($src, [regex]::Escape($f2))).Count -ne 1) { Write-Host "SKIP $($m.N)：第二锚点没命中"; continue }
    }
    $new = $src.Replace($f, $m.Rep)
    if ($m.ContainsKey('Find2')) { $new = $new.Replace($f2, $m.Rep2) }
    # 真正的保险：改了等于没改，就是什么都没测
    if ($new -eq $src) { Write-Host "SKIP $($m.N)：变异没有改动任何字节（锚点与文件对不上）"; continue }
    $done++
    Write-Host "== $($m.N) =="
    try {
        [IO.File]::WriteAllText((Join-Path $root $c), $new, $utf8)
        $b = & pwsh -NoProfile -File (Join-Path $root 'build.ps1') 2>&1 | Out-String
        if ($LASTEXITCODE) { Write-Host "SKIP $($m.N)：变异后编译不过（改坏的不是行为）"; continue }
        $o = if ($m.T -like 'probes*') {
            # `probes` 默认跑 seqtest（历史写法）；`probes:cliptest` 指名跑某一个探针。
            # R112 加 cliptest 时才发现这里把探针名写死了——一条探针拿不到属于自己的变异。
            $which = if ($m.T.Contains(':')) { $m.T.Split(':')[1] } else { 'seqtest' }
            & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'run.ps1') -Only $which 2>&1 | Out-String
        } else {
            & pwsh -NoProfile -File (Join-Path $PSScriptRoot "$($m.T).ps1") 2>&1 | Out-String
        }
        $rc = $LASTEXITCODE
        $hits = @([regex]::Matches($o, '(?m)^FAIL.*') | ForEach-Object { $_.Value })
        if ($rc -eq 0) {
            if ($m.ContainsKey('Why')) {
                Write-Host "ok   $($m.N)：产品不受影响（$($m.Why)）"
            } else {
                $bad++
                Write-Host "FAIL $($m.N)：产品被改坏了，$($m.T) 还是绿的——这条行为没有断言"
            }
        } else {
# 断言之间有重叠：改了 A，红的是 B，那 A 仍然是没牙的。只要求「有红」等于给重叠放行。
            if ($m.ContainsKey('E') -and -not ($hits | Where-Object { $_ -match [regex]::Escape($m.E) })) {
                $bad++
                Write-Host "FAIL $($m.N)：红了，但不是该红的那条（要含「$($m.E)」，实得 $(($hits | Select-Object -First 2) -join ' / ')）"
            } else {
                Write-Host "ok   $($m.N)：$($m.T) 红了（$(($hits | Select-Object -First 2) -join ' / ')）"
            }
        }
    } finally {
        # H1 那种变异会把消息泵卡死：e2e 失败退出后，claunch 孙子进程还在跑，
        # 而且它握着单实例互斥体——下一颗变异、下一次手跑都跟着奇怪。按路径前缀扫干净，
        # 只杀临时目录里的那份，不碰用户的 claunch.exe。
        Get-Process claunch -ErrorAction SilentlyContinue | Where-Object { $_.Path -like "$tmp\*" } |
            ForEach-Object { try { $_.Kill() } catch { } }
        [IO.File]::WriteAllText((Join-Path $root $c), $src, $utf8)
        & pwsh -NoProfile -File (Join-Path $root 'build.ps1') *> $null
    }
}
if (-not $done) { Write-Host '没有一颗变异被执行（-Only / -Test 写法不对？）'; exit 1 }
Write-Host $(if ($bad) { "mutate FAILED: $bad 颗变异没被抓住" } else { "mutate: $done 颗变异全部被抓住" })
exit $(if ($bad) { 1 } else { 0 })
