# 大函数探测器（给重构/并行 agent 用的发现工具，不是门禁）
#
#   pwsh -File docs\fnsizes.ps1           # 按行数从大到小列前 20
#   pwsh -File docs\fnsizes.ps1 -N 40     # 列前 40
#
# 「大盘函数」是复杂度的聚集地：一个 300 行的 switch 里塞着业务规则、布局和持久化，
# 谁也不敢动。本工具只报尺寸与所属段，供人判断哪块值得拆；拆分本身要过
# Deletion Test——行数少不等于深模块，见 docs/DECISIONS.md。
#
# 与 docs/callmap.ps1 分工：那边看「谁调谁」（依赖方向），这边看「谁太大」（内聚）。
param([int]$N = 20)
$ErrorActionPreference = 'Stop'
Set-Location (Split-Path $PSScriptRoot -Parent)
$src = [IO.File]::ReadAllLines('claunch.c')

$segs = @()
for ($i = 0; $i -lt $src.Count; $i++) {
    if ($src[$i] -match '^// -{4,} (.+?)\s*$') { $segs += [pscustomobject]@{ Name = $Matches[1]; Line = $i + 1 } }
}

$fn = @()
for ($i = 0; $i -lt $src.Count; $i++) {
    $l = $src[$i]
    if ($l -match '^\s*//' -or $l -match ';\s*(//.*)?$') { continue }
    if ($l -match '^\s*typedef\b') { continue }   # 函数类型定义不是函数（否则会被认成 'int' 这类名字）
    if ($l -notmatch '^(?:static\s+)?(?:LRESULT\s+CALLBACK|[\w\*]+)\s+(?:\w+\s+)?(\w+)\s*\(') { continue }
    if ($Matches[1] -in @('if', 'for', 'while', 'switch', 'return')) { continue }
    $name = $Matches[1]
    $end = -1
    if ($l -match '\{.*\}') { $end = $i } else { for ($j = $i; $j -lt $src.Count; $j++) { if ($src[$j] -eq '}') { $end = $j; break } } }
    if ($end -lt 0) { continue }
    $seg = ($segs | Where-Object { $_.Line -le $i + 1 } | Select-Object -Last 1)
    $fn += [pscustomobject]@{
        Lines = $end - $i + 1; Name = $name; Line = $i + 1; Seg = if ($seg) { $seg.Name } else { '(首段前)' }
    }
    $i = $end
}

$total = ($fn | Measure-Object Lines -Sum).Sum
"函数 $($fn.Count) 个，计 $total 行（全文件 $($src.Count) 行）"
''
"{0,6}  {1,-7} {2,-18} {3}" -f '行数', '起始行', '段', '函数'
$fn | Sort-Object Lines -Descending | Select-Object -First $N | ForEach-Object {
    '{0,6}  {1,-7} {2,-18} {3}' -f $_.Lines, ('L' + $_.Line), $_.Seg, $_.Name
}
