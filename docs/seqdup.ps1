# 3 语句序列重复检测：找出「同一小段逻辑复制到多处」的地方。
# 用法：pwsh -File tmp/seqdup.ps1   （在仓库根跑）
# 重复逻辑探测器（给重构/并行 agent 用的发现工具，不是门禁）
#
#   pwsh -File docs\seqdup.ps1        # 在仓库根跑
#
# 把每个函数体归一（去注释、压空白）后切成语句序列，报出「同一 3 语句序列出现在
# >=3 个不同函数里」的地方。这些东西小到编译器不会报、大到值得归一，光看 diff
# 发现不了——本工具找到的四例（MONITORINFO 填法、ASCII 折叠、DropIcon 循环、
# 小窗建窗）已全部归一。
#
# 它只找「候选」：每个命中都要用 Deletion Test 再过一遍——抽出来的东西是不是真
# 在封装复杂性。判据在 docs/ARCHITECTURE.md 与 docs/DECISIONS.md。
$ErrorActionPreference = 'Stop'
$src = Get-Content claunch.c -Raw

# 1) 抽函数体（顶层 static 函数，花括号配平）
$fns = [regex]::Matches($src, '(?m)^static\s+[A-Za-z_][\w\s\*]*?\b(\w+)\s*\([^;]*?\)\s*\{')
$bodies = @()
foreach ($m in $fns) {
    $i = $m.Index + $m.Length - 1; $d = 0
    for ($j = $i; $j -lt $src.Length; $j++) {
        if ($src[$j] -eq '{') { $d++ }
        elseif ($src[$j] -eq '}') { $d--; if ($d -eq 0) { break } }
    }
    $bodies += [pscustomobject]@{ name = $m.Groups[1].Value; body = $src.Substring($i, $j - $i + 1) }
}

# 2) 归一：去注释、压空白；然后按 ; { } 切成语句序列
$seq = @{}
foreach ($b in $bodies) {
    $t = $b.body -replace '(?s)/\*.*?\*/', '' -replace '//[^\r\n]*', '' -replace '\s+', ' '
    $stmts = @([regex]::Split($t, '(?<=[;{}])') | ForEach-Object { $_.Trim() } | Where-Object { $_.Length -gt 3 })
    for ($k = 0; $k + 3 -le $stmts.Count; $k++) {
        $key = ($stmts[$k..($k + 2)] -join ' ')
        if ($key.Length -lt 40) { continue }           # 太短的序列没有信息量
        if ($key -match '^\{\s*\}') { continue }
        if (!$seq.ContainsKey($key)) { $seq[$key] = @() }
        if ($seq[$key] -notcontains $b.name) { $seq[$key] += $b.name }
    }
}

# 3) 只报出现在 >=3 个不同函数里的序列
$hits = $seq.GetEnumerator() | Where-Object { $_.Value.Count -ge 3 } |
        Sort-Object { -$_.Value.Count }, { -$_.Key.Length }
Write-Host "3-语句序列在 >=3 个函数里重复出现：$($hits.Count) 处"
$n = 0
foreach ($h in $hits) {
    if ($n++ -ge 12) { break }
    Write-Host ''
    Write-Host ("[{0} x] {1}" -f $h.Value.Count, ($h.Value -join ', '))
    Write-Host ("        {0}" -f $h.Key.Substring(0, [Math]::Min(300, $h.Key.Length)))
}
