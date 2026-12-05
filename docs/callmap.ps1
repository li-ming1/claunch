# 跨段调用图（给重构/并行 agent 用的发现工具，不是门禁）
#
#   pwsh -File docs\callmap.ps1         # 列出「调用了后面段」的位置
#
# 单编译单元里，代码顺序即依赖顺序（docs/ARCHITECTURE.md 第 1 节）。本工具抽函数
# 边界与调用边，报出「前面的段调用定义在后面的段的函数」——那只能靠前置声明，而
# 前置声明按不变量 13 全部集中在「跨段契约」段。工具与不变量互补：不变量卡「声明
# 住哪」，工具报「谁提前使上了谁」，用于判断依赖方向是否在漂移。
#
# 输出为空（除了统计行）就是好消息：没有跨到后面段的边。
# 与 docs/fnsizes.ps1 分工：那边看「谁太大」（内聚），这边看「谁调谁」（耦合）。
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$src = [IO.File]::ReadAllLines('claunch.c')
$n = $src.Count

$segs = @()
for ($i = 0; $i -lt $n; $i++) {
    if ($src[$i] -match '^// -{4,} (.+?)\s*$') { $segs += [pscustomobject]@{ Name = $Matches[1]; Line = $i + 1 } }
}
function SegOf([int]$line) { $s = $segs | Where-Object { $_.Line -le $line } | Select-Object -Last 1; $s }

$fn = @()
for ($i = 0; $i -lt $n; $i++) {
    $l = $src[$i]
    if ($l -match '^\s*//' -or $l -match ';\s*(//.*)?$') { continue }
    if ($l -match '^\s*typedef\b') { continue }   # 函数类型定义不是函数（否则会被认成 'int' 这类名字）
    if ($l -match '^(?:static\s+)?(?:[\w\*]+)\s+(?:\w+\s+)?(\w+)\s*\(' -or $l -match '^LRESULT\s+CALLBACK\s+(\w+)\s*\(') {
        $name = $Matches[1]
        if ($name -in @('if','for','while','switch','return')) { continue }
        $end = -1
        if ($l -match '\{.*\}') { $end = $i }   # 单行函数
        else { for ($j = $i; $j -lt $n; $j++) { if ($src[$j] -eq '}') { $end = $j; break } } }
        if ($end -lt 0) { continue }
        $s = SegOf ($i + 1)
        $fn += [pscustomobject]@{ Name = $name; Line = $i + 1; End = $end + 1; Seg = $s.Name; SegLine = $s.Line }
        $i = $end
    }
}
$byName = @{}
foreach ($f in $fn) { if (-not $byName.ContainsKey($f.Name)) { $byName[$f.Name] = $f } }

$edges = @()
foreach ($f in $fn) {
    for ($i = $f.Line; $i -lt $f.End; $i++) {
        $t = ($src[$i - 1] -replace '//.*$', '')
        foreach ($m in [regex]::Matches($t, '\b(\w+)\s*\(')) {
            $c = $m.Groups[1].Value
            if ($c -eq $f.Name -or -not $byName.ContainsKey($c)) { continue }
            $edges += [pscustomobject]@{ Caller = $f.Name; CallerSeg = $f.Seg; Line = $i; Callee = $c; CalleeSeg = $byName[$c].Seg; CallerSegLine = $f.SegLine; CalleeSegLine = $byName[$c].SegLine }
        }
    }
}

$fwd = $edges | Where-Object { $_.CalleeSegLine -gt $_.CallerSegLine }
"函数数: $($fn.Count)  段数: $($segs.Count)  调用边: $($edges.Count)  跨到后面段的边: $($fwd.Count)"
''
$fwd | Group-Object Caller | Sort-Object Count -Descending | ForEach-Object {
    $x = $_.Group[0]
    ('{0,-24} [{1}] -> {2}' -f $x.Caller, $x.CallerSeg, (($_.Group | ForEach-Object { $_.Callee + '[' + $_.CalleeSeg + ']' } | Sort-Object -Unique) -join ', '))
}
