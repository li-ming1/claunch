# tests/gate.ps1 — 一轮完整门禁：把七道门顺序跑一遍，逐项计时，末尾给总账。
#
#   pwsh -File tests/gate.ps1            # 全量（含需要桌面会话的真机门禁）
#   pwsh -File tests/gate.ps1 -NoReal    # 只跑到 19 个探针（CI 能跑的那部分）
#
# 为什么要有这个文件：门禁本来是六七个各自独立的脚本，没人知道“一轮”到底多久。
# 于是为了快就挑着跑（R83 我自己干过四次），而挑着跑和全绿在日志里长得一样。
# 耗时必须是个被印出来的数，不是一种感觉。
#
# 不上 CI：e2e/journey/pixels/cellpix/smoke 要能建窗口的桌面会话，还会真去点鼠标
# （它们已经把光标位置存回来、跑完 SW_SHOWNA，不抢前台）。
param([switch]$NoReal)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
if (!(Test-Path (Join-Path $root 'claunch.c'))) { throw "找不到 claunch.c，$root 不像仓库根" }

$steps = @(
    # build 带 -Analyze：编译 + /analyze 静态分析（5~6 秒）。它不只看“能不能编过”，
    # 还会指出越界/未初始化的嫌疑——R111 头一次跑就抓到对话框的计数没夹住
    @{ n = 'build';      f = 'build.ps1';           a = @('-Analyze') }
    @{ n = 'invariants'; f = 'docs/invariants.ps1' }
    @{ n = 'canary';     f = 'docs/canary.ps1' }
    @{ n = 'probes';     f = 'tests/run.ps1' }
)
if (!$NoReal) {
    $steps += @(
        @{ n = 'e2e';     f = 'tests/e2e.ps1' }
        @{ n = 'journey'; f = 'tests/journey.ps1' }
        @{ n = 'smoke';   f = 'tests/smoke.ps1' }
        @{ n = 'pixels';  f = 'tests/pixels.ps1' }
        @{ n = 'cellpix'; f = 'tests/cellpix.ps1' }
    )
}

$rows = @()
foreach ($s in $steps) {
    $path = Join-Path $root $s.f
    if (!(Test-Path $path)) { $rows += [pscustomobject]@{ name = $s.n; rc = -2; sec = 0.0 }; Write-Host "!!! 缺脚本 $($s.f)"; break }
    Write-Host ''
    Write-Host ("=== {0}  ({1}) ===" -f $s.n, $s.f) -ForegroundColor Cyan
    $sw = [Diagnostics.Stopwatch]::StartNew()
    if ($s.a) { & pwsh -NoProfile -File $path @($s.a) } else { & pwsh -NoProfile -File $path }
    $rc = $LASTEXITCODE
    $sw.Stop()
    $rows += [pscustomobject]@{ name = $s.n; rc = $rc; sec = $sw.Elapsed.TotalSeconds }
    if ($rc -eq 2) {
        # 2 = 没量到（人正用电脑 / 断言没量到）。不是通过，也不是失败：不停、不计入红
        Write-Host ("~~~ {0} 没量到（rc=2），继续" -f $s.n) -ForegroundColor Yellow
        continue
    }
    if ($rc -ne 0) {
        # 红了就停：后面的门禁在同一个缺陷上只会给出更多噪音，也会把总耗时拖长到没人愿意跑
        Write-Host ("!!! {0} 红了（rc={1}），后面的门不跑了" -f $s.n, $rc) -ForegroundColor Red
        break
    }
}

$total = ($rows | Measure-Object sec -Sum).Sum
Write-Host ''
Write-Host '=== 一轮门禁 ===' -ForegroundColor Cyan
foreach ($r in $rows) {
    $mark = if ($r.rc -eq 0) { 'PASS' } elseif ($r.rc -eq 2) { '未测量' } else { "FAIL(rc=$($r.rc))" }
    Write-Host ("  {0,-12} {1,7:N1}s  {2}" -f $r.name, $r.sec, $mark)
}
$ran = $rows.Count
$want = $steps.Count
$bad = ($rows | Where-Object { $_.rc -ne 0 -and $_.rc -ne 2 }).Count
$skip = ($rows | Where-Object rc -eq 2).Count
Write-Host ("  合计 {0} 项 / 应跑 {1} 项，{2:N1} 秒（{3:N1} 分钟）" -f $ran, $want, $total, ($total / 60)) -ForegroundColor Cyan
if ($bad -or $ran -ne $want) {
    Write-Host "!!! gate FAILED" -ForegroundColor Red
    exit 1
}
if ($skip) {
    # 不能报绿：有门没量到。也不能报红：没有任何证据证明代码坏了
    Write-Host "gate 没跑全（$skip 项未测量）：别把这当成通过" -ForegroundColor Yellow
    exit 2
}
Write-Host "gate green" -ForegroundColor Green
