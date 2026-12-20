# tests/run.ps1 — 行为门禁：编译并逐个跑 tests/ 下的探针，全绿才退出 0。
#
# C 探针用自己的文件、内存模型和隐藏窗口。需交互桌面的脚本由 gate.ps1 单独运行。
# 每次调用独占源码快照、编译产物和工作目录，完整日志留在 tests/build 下。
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

$probes = @('cfgtest','clipcachetest','cliptest','cmdtest','dropprobe','fmtfmt','gridtest','hotkeytest','hoverinvaltest','iconprobe','keytest','labeltest','latprobe','libtest','nametest','navtest','oleprobe','parsefuzz','pathtest','proptest','rdlinetest','regpathtest','searchtest','seqtest','textprobe','traytiptest','undotest','wmsgtest')
if ($Only) {
    $unknown = @($Only | Where-Object { $_ -notin $probes })
    if ($unknown) { throw "-Only 未知探针: $($unknown -join ',')" }
    $probes = @($probes | Where-Object { $Only -contains $_ })
}

$root = Split-Path $PSScriptRoot -Parent
& (Join-Path $root 'tools/msvc.ps1') -Tool cl.exe
. (Join-Path $root 'tools/workcopy.ps1')
$logs = Join-Path $PSScriptRoot 'build'
New-Item -ItemType Directory -Path $logs -Force | Out-Null
$work = New-TestCopy $root
$logPath = Join-Path $logs ((Split-Path -Leaf $work) + '.log')
$previous = Get-Location
$running = @()
try {
    Set-Location -LiteralPath $work
    New-Item -ItemType Directory -Path (Join-Path $work 'tmp') | Out-Null
    $out = Join-Path $work 'tests/build'
    New-Item -ItemType Directory -Path $out | Out-Null
    [IO.File]::WriteAllText($logPath, "run.ps1 $((Get-Date).ToString('yyyy-MM-dd HH:mm:ss'))`r`n")
    $failed = @()
    $libs = 'user32.lib kernel32.lib gdi32.lib shell32.lib ole32.lib psapi.lib advapi32.lib winmm.lib'

    # 每个探针单独编译。运行时按顺序复用本轮的工作目录。
    $ncpu = [Math]::Min(8, [Environment]::ProcessorCount)
    $compilers = @{}
    $clog = @{}
    $queue = [Collections.Generic.Queue[string]]::new()
    foreach ($p in $probes) { $queue.Enqueue($p) }
    while ($queue.Count -or $running.Count) {
        while ($queue.Count -and $running.Count -lt $ncpu) {
            $p = $queue.Dequeue()
            $src = Join-Path $work "tests/$p.c"
            $exe = Join-Path $out "$p.exe"
            $obj = Join-Path $out "$p.obj"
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
            $failed += $p
        } else {
            Write-Host "PASS $p"
        }
    }
} finally {
    # 部分编译器启动失败时，先等已启动的进程释放副本里的文件。
    foreach ($process in $running) { $process.WaitForExit() }
    Set-Location -LiteralPath $previous
    Remove-TestCopy $work
    Write-Host "完整日志 $logPath"
}

if ($failed) {
    Write-Host ("!!! gates FAILED: " + ($failed -join ' '))
    exit 1
}
Write-Host ("gates green: " + $probes.Count + " 个探针")
