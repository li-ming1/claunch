# 变异测试：canary 证明「不变量会红」，这里证明「e2e 会红」。
# 两者不是一回事：不变量看源码形状（改一行就能种雷），e2e 看真进程的行为，而行为断言最
# 危险的失效形态是「产品坏了它照样绿」——那种绿没法从源码看出来，只能真的把产品弄坏。
#
# 每颗变异：改 claunch.c → 重建 → 跑 e2e → 期望 rc!=0 → 还原。
# 不进测试门禁（每颗 ~40s，三颗就两分钟），按需跑：
#   pwsh -NoProfile -File tests/mutate.ps1
#   pwsh -NoProfile -File tests/mutate.ps1 -Only 'M1'
param([string[]]$Only)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$utf8 = New-Object System.Text.UTF8Encoding($false)
$c = 'claunch.c'
$src = [IO.File]::ReadAllText((Join-Path $root $c))

# Find 必须唯一命中：锚点撞了，变异就没落在想改的那一行上。宁可报「锚点了」也不要悄悄改错。
$muts = @(
    # 不可达的变异：ESC_MAX(n) = 3n，而未解码值最长 n-1，转义后最长 3(n-1) = cch-3 ≤ cch-1，
    # 所以这条差一永远碰不到。「产品被改坏但 e2e 绿」与「改了等于没改」是两回事，
    # 工具必须分得开——否则它会天天报一种不存在的失明，人就学会忽略它了。
    @{ N = 'M1 EscField 容量判断差一'; Find = 'if (o + n + 1 > cch) break;'; Rep = 'if (o + n > cch) break;'
       Why = '不可达：ESC_MAX(n)=3n，转义输出最长 3(n-1)=cch-3，永远碰不到 cch-1' }
    # 单实例有两道防线：命名互斥体（权威）+ 兜底找已有窗口（给无互斥体的旧版本进程留的）。
    # 只抽掉互斥体时 e2e 依旧绿——不是断言的锅，是兜底接住了：行为真没变。所以这条变异必须
    # 把两道一起抽掉，才是「产品真会开两个面板」的那个世界。
    @{ N = 'M2 单实例（互斥体+兜底窗口都抽）'; Find = 'if (g_once && GetLastError() == ERROR_ALREADY_EXISTS) {'; Rep = 'if (0) {' ; Find2 = 'if (WakeExistingInstance()) return 0;'; Rep2 = ';' }
    # 原子替换退化成「替换永不成功」→ 所有保存都失败
    @{ N = 'M3 原子替换'; Find = 'MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH'; Rep = '0' }
)
$bad = 0
$done = 0
foreach ($m in $muts) {
    if ($Only -and $Only -notcontains $m.N) { continue }
    $n = ([regex]::Match($src, [regex]::Escape($m.Find))).Count
    if ($n -ne 1) { Write-Host "SKIP $($m.N)：锚点命中 $n 处（要恰好 1 处）"; continue }
    if ($m.ContainsKey('Find2') -and ([regex]::Match($src, [regex]::Escape($m.Find2))).Count -ne 1) {
        Write-Host "SKIP $($m.N)：第二锚点没命中"; continue
    }
    $new = $src.Replace($m.Find, $m.Rep)
    if ($m.ContainsKey('Find2')) { $new = $new.Replace($m.Find2, $m.Rep2) }
    $done++
    Write-Host "== $($m.N) =="
    try {
        [IO.File]::WriteAllText((Join-Path $root $c), $new, $utf8)
        $b = & pwsh -NoProfile -File (Join-Path $root 'build.ps1') 2>&1 | Out-String
        if ($LASTEXITCODE) { Write-Host "SKIP $($m.N)：变异后编译不过（改坏的不是行为）"; continue }
        $o = & pwsh -NoProfile -File (Join-Path $PSScriptRoot 'e2e.ps1') 2>&1 | Out-String
        $rc = $LASTEXITCODE
        $hits = @([regex]::Matches($o, '(?m)^FAIL: .*') | ForEach-Object { $_.Value })
        if ($rc -eq 0) {
            if ($m.ContainsKey('Why')) {
                Write-Host "ok   $($m.N)：产品不受影响（$($m.Why)）"
            } else {
                $bad++
                Write-Host "FAIL $($m.N)：产品被改坏了，测试还是绿的——这条行为没有断言"
            }
        } else {
            Write-Host "ok   $($m.N)：e2e 红了（$(($hits | Select-Object -First 3) -join ' / ')）"
        }
    } finally {
        [IO.File]::WriteAllText((Join-Path $root $c), $src, $utf8)
        & pwsh -NoProfile -File (Join-Path $root 'build.ps1') *> $null
    }
}
if (-not $done) { Write-Host '没有一颗变异被执行（-Only 写法不对？）'; exit 1 }
Write-Host $(if ($bad) { "mutate FAILED: $bad 颗变异没被 e2e 抓住" } else { "mutate: $done 颗变异全部被 e2e 抓住" })
exit $(if ($bad) { 1 } else { 0 })
