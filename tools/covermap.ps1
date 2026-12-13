# tools/covermap.ps1 — 覆盖图：哪些函数在测试语料里从来没被提过，按体积排序。
#
#   pwsh -File tools/covermap.ps1            # 全部零引用函数按体积倒序
#   pwsh -File tools/covermap.ps1 -Top 10    # 只看前 10
#
# 为什么要有它：每轮我都是「读代码找感觉」挑下一个目标，而 327 个函数里有几个从来没被
# 任何测试提过，没人知道。这份图把「最需要优化的地方」变成可排序的名单，而不是我的直觉。
#
# 它不撒谎的方式：
#   · 零引用 = 测试语料（tests/*.c、tests/*.ps1）里没有 `名字(` 这种出现。
#     这不是「没测」——消息处理器只能经 PostMessage 走到，名字不在探针里出现照样被 e2e 覆盖。
#   · 零引用 = 这个窗口从来没有一条断言提过它。和不变量 59 对窗口类的判断同一个口径。
#   · 体积用花括号计数近似（不解析字符串/字符字面量里的花括号），只用来排序，不做门槛。
param([int]$Top = 0)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
. (Join-Path $PSScriptRoot '..\docs\invnums.ps1')

$src = Get-Content claunch.c -Raw
$fns = @(Get-SourceFunctions -Src $src)

# 花括号计数取函数体长度（近似）：从定义处往后数，回到 0 深度即函数尾
function Get-BodyLines($s, $start) {
    $depth = 0; $i = $start
    while ($i -lt $s.Length) {
        $c = $s[$i]
        if ($c -eq '{') { $depth++ }
        elseif ($c -eq '}') { $depth--; if ($depth -eq 0) { break } }
        $i++
    }
    (($s.Substring($start, [Math]::Min($i - $start, $s.Length - $start)) -split "`n").Count)
}

$corpus = @()
foreach ($f in @(Get-ChildItem tests -File -Filter *.c) + @(Get-ChildItem tests -File -Filter *.ps1)) {
    $corpus += Get-Content $f.FullName -Raw
}
$corpusText = $corpus -join "`n"
# 形状门禁（docs/*.ps1）也会点名函数——那是“被读代码的检查看过”，不是“被跑过”。
# 两个口径分开数，否则一份不变量就能让函数在图上装成“有人管”。
$shapeText = (Get-Content docs/invariants.ps1 -Raw) + (Get-Content docs/canary.ps1 -Raw)

$rows = foreach ($f in $fns) {
    # 名字只在「定义处」出现不算被提到：数整个语料里 `名字(` 的次数
    $n = ([regex]::Matches($corpusText, '\b' + [regex]::Escape($f.Name) + '\s*\(')).Count
    $s = ([regex]::Matches($shapeText, '\b' + [regex]::Escape($f.Name) + '\b')).Count
    [pscustomobject]@{ Fn = $f.Name; Line = $f.Line; Refs = $n; Shape = $s; Lines = (Get-BodyLines $src $f.Index) }
}

$zero = @($rows | Where-Object { $_.Refs -eq 0 } | Sort-Object Lines -Descending)
$blind = @($zero | Where-Object { $_.Shape -eq 0 })
$sorted = if ($Top -gt 0) { @($zero | Select-Object -First $Top) } else { $zero }

Write-Host ("函数 {0} 个，测试语料从未提过 {1} 个（{2:P0}），其中连形状门禁也不认的 {3} 个" -f
    $rows.Count, $zero.Count, ($zero.Count / [Math]::Max($rows.Count, 1)), $blind.Count)
Write-Host ''
Write-Host ("{0,6}  {1,5}  {2,5}  {3}" -f '行数', '行号', '形状', '函数（零引用，按体积倒序）')
foreach ($r in $sorted) {
    Write-Host ("{0,6}  {1,5}  {2,5}  {3}" -f $r.Lines, $r.Line, $r.Shape, $r.Fn)
}
Write-Host ''
Write-Host '零引用 ≠ 没测：消息处理器只能经 PostMessage 走到。零引用 = 没有一条断言提过它。'
Write-Host '形状 >0 = 有不变量/雷点过它的名，但那只证明有人读过，不证明它被跑过。'
Write-Host ''
Write-Host '零引用 ≠ 没测：消息处理器只能经 PostMessage 走到。零引用 = 没有一条断言提过它。'
