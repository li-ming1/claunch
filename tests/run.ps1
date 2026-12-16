# tests/run.ps1 — 行为门禁：编译并逐个跑 tests/ 下的探针，全绿才退出 0。
#
# 探针都是 `#include "../claunch.c"` 的纯函数/纯数据模型断言：不建窗口、不碰
# 键鼠，所以能在 CI 和任何装了 MSVC 的机器上跑。真机脚本（要能建窗口的桌面会话）不进这个门禁：
# 同目录的 smoke.ps1 / soak.ps1 / pixels.ps1 就是这一类，它们不在下面的 $probes
# 名单上，CI 不会跑到。
#
#   pwsh -File tests/run.ps1              # 全部
#   pwsh -File tests/run.ps1 nametest     # 单个
#
param([string[]]$Only)
if ($args) { $Only = @($Only) + $args }   # -File 只绑第一个位置参数，其余在 $args（不合并就静默少跑）
# `-Only a,b` 经 -File 传进来是**一个字符串** "a,b"，[string[]] 不会按逗号切；
# 不切的话 $Only -contains 一条也匹配不上，于是“一个探针也没匹配上”。
# canary.ps1 踩过同一个坑（那里当时被误判成“多编号不可用”而绕开了）。
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ -ne '' })
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'build'
if (!(Test-Path $out)) { New-Item -ItemType Directory $out | Out-Null }

$probes = @('cfgtest','cliptest','cmdtest','dropprobe','fmtfmt','gridtest','hotkeytest','keytest','latprobe','libtest','nametest','navtest','oleprobe','parsefuzz','pathtest','proptest','rdlinetest','regpathtest','searchtest','seqtest','traytiptest','undotest','wmsgtest')
if ($Only) {
    $unknown = @($Only | Where-Object { $_ -notin $probes })
    if ($unknown) { throw "-Only 未知探针: $($unknown -join ',')" }
    $probes = @($probes | Where-Object { $Only -contains $_ })
}

& (Join-Path (Split-Path $PSScriptRoot -Parent) 'tools/msvc.ps1') -Tool cl.exe
$libs = 'user32.lib kernel32.lib gdi32.lib shell32.lib ole32.lib psapi.lib advapi32.lib winmm.lib'
# 探针把临时文件写到 <仓库根>\tmp\（fmtfmt.c:125、libtest.c:44）。tmp/ 在 .gitignore 里，
# 干净 clone 上根本没有这个目录，两个探针就报「请从仓库根目录运行」——而且从别的目录
# 调 run.ps1 也一样（探针的 cwd 是调用者的 cwd）。所以这里自己定 cwd、自己建目录。
Set-Location (Split-Path $PSScriptRoot -Parent)
New-Item -ItemType Directory -Force -Path (Join-Path (Get-Location) 'tmp') | Out-Null

$failed = @()
# 全量输出落盘：历史上有两次只看了末行就丢了证据（canary 一次「24 条全红」、
# run.ps1 一次 parsefuzz 红），事后完全无法复盘。落到 tests/build/run.log（产物目录，不入库）
$logPath = Join-Path $out 'run.log'
[IO.File]::WriteAllText($logPath, "run.ps1 $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))`r`n")

# 编译是这里唯一的开销：19 次 cl.exe × ~5 秒 ≈ 19 个探针的全部墙钟（跑探针本身各 ~0.3 秒，
# 19 个加起来才 6 秒）。原来串行逐条编，实测 101 秒——和 canary 一样，钱花在脚手架不在检查。
# 编译之间没有共享状态（各自一个 .obj、一个 .exe、一份编译日志），所以并发发出去；
# 跑探针仍然串行：fmtfmt.c:125 和 libtest.c:44 会往同一个 tmp\ 里写文件，并发会互相踩。
$ncpu = [Math]::Min(8, [Environment]::ProcessorCount)
$compilers = @{}
$clog = @{}
$queue = [Collections.Generic.Queue[string]]::new()
foreach ($p in $probes) { $queue.Enqueue($p) }
$running = @()
while ($queue.Count -or $running.Count) {
    while ($queue.Count -and $running.Count -lt $ncpu) {
        $p = $queue.Dequeue()
        $src = Join-Path $PSScriptRoot "$p.c"
        $exe = Join-Path $out "$p.exe"
        $obj = Join-Path $out "$p.obj"
        if (Test-Path -LiteralPath $exe -PathType Leaf) { Remove-Item -LiteralPath $exe }
        $clog[$p] = Join-Path $out "$p.compile.log"
        $options = "/nologo /std:c11 /W4 /O1 /MT /utf-8 `"$src`" /Fe:`"$exe`" /Fo`"$obj`" $libs"
        $compilers[$p] = Start-Process -FilePath cl.exe -ArgumentList $options -WindowStyle Hidden -PassThru `
            -RedirectStandardOutput $clog[$p] -RedirectStandardError ($clog[$p] + '.err')
        $running += $compilers[$p]
    }
    Start-Sleep -Milliseconds 100
    $running = @($running | Where-Object { !$_.HasExited })
}

foreach ($p in $probes) {
    $exe = Join-Path $out "$p.exe"
    $compilers[$p].WaitForExit()
    $log = [IO.File]::ReadAllText($clog[$p]) + [IO.File]::ReadAllText($clog[$p] + '.err')
    [IO.File]::AppendAllText($logPath, "=== $p (compile) `r`n$log`r`n")
    # build.ps1 把 /W4 的告警当错，而这里以前只看“exe 出没出来”：源码能让真构建报告警时报针却全绿
    # （R78 就出过：隐式声明 RowPitch 让 build.ps1 红，19 个探针照样绿）。编译告警在这里也算红。
    $warn = ($log -split "`r?`n") | Where-Object { $_ -match 'warning C\d+' }
    if ($compilers[$p].ExitCode -ne 0 -or !(Test-Path -LiteralPath $exe -PathType Leaf)) {
        Write-Host "FAIL $p （编译失败，exit=$($compilers[$p].ExitCode)）"
        Write-Host (($log.Trim() -split "`n" | Select-Object -Last 15) -join "`n")
        Write-Host "（完整日志 $logPath）"
        $failed += $p
        continue
    }
    if ($warn) {
        Write-Host "FAIL $p （编译有告警，/W4 约定必须清零）"
        $warn | Select-Object -First 5 | ForEach-Object { Write-Host "  $($_.Trim())" }
        $failed += $p
        continue
    }
    $runLog = & $exe 2>&1 | Out-String
    [IO.File]::AppendAllText($logPath, "=== $p (run rc=$LASTEXITCODE) `r`n$runLog`r`n")
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $p (rc=$LASTEXITCODE)"
        Write-Host (($runLog.Trim() -split "`n" | Select-Object -Last 30) -join "`n")
        Write-Host "（完整日志 $logPath）"
        $failed += $p
    } else {
        Write-Host "PASS $p"
    }
}

if ($failed) {
    Write-Host ("!!! gates FAILED: " + ($failed -join ' '))
    exit 1
}
Write-Host ("gates green: " + $probes.Count + " 个探针")
