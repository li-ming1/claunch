# 默认列出向后面段发出的调用。-All 输出全部跨段依赖，-Edges 返回每次直接调用。
param([switch]$All, [switch]$Edges)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'source.ps1')
$src = Get-Content -LiteralPath (Join-Path $PSScriptRoot '../claunch.c') -Raw
$index = Get-SourceIndex $src
$functions = $index.Functions
$calls = foreach ($fn in $functions.Values) {
    foreach ($name in $fn.Calls) {
        $callee = $functions[$name]
        [pscustomobject]@{
            Caller = $fn.Name
            CallerSeg = $fn.Seg
            Callee = $name
            CalleeSeg = $callee.Seg
            Forward = $fn.Seg -ne $callee.Seg -and $fn.Index -lt $callee.Index
        }
    }
}
if ($Edges) { return $calls }
$forward = @($calls | Where-Object Forward)
$cycles = @(Get-CallCycles $functions)
$sectionCycles = @(Get-CallCycles $index.Dependencies)
"函数数: $($functions.Count)  段数: $($index.Sections.Count)  调用边: $($calls.Count)  跨到后面段的边: $($forward.Count)  直接调用环: $($cycles.Count)  分段依赖环: $($sectionCycles.Count)"
foreach ($cycle in $cycles) { "调用环 $cycle" }
foreach ($cycle in $sectionCycles) { "分段依赖环 $cycle" }
if ($All) {
    foreach ($name in $index.Dependencies.Keys) {
        $targets = $index.Dependencies[$name].Calls
        if ($targets.Count) { '{0} -> {1}' -f $name, (($targets | Sort-Object) -join ', ') }
    }
} else {
    $forward | Group-Object Caller | Sort-Object Count -Descending | ForEach-Object {
        $targets = $_.Group | ForEach-Object { $_.Callee + '[' + $_.CalleeSeg + ']' } | Sort-Object -Unique
        '{0,-24} [{1}] -> {2}' -f $_.Name, $_.Group[0].CallerSeg, ($targets -join ', ')
    }
}
