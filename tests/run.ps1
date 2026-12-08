# tests/run.ps1 — 行为门禁：编译并逐个跑 tests/ 下的探针，全绿才退出 0。
#
# 探针都是 `#include "../claunch.c"` 的纯函数/纯数据模型断言：不建窗口、不碰
# 键鼠，所以能在 CI 和任何装了 MSVC 的机器上跑。真机 UI 探针（键鼠驱动、截图
# 差分）留在 tmp/ 实验台，不进这个门禁——同目录的 smoke.ps1 / soak.ps1 就是这
# 两类（要真桌面会话），它们不在下面的 $probes 名单上，CI 不会跑到。
#
#   pwsh -File tests/run.ps1              # 全部
#   pwsh -File tests/run.ps1 nametest     # 单个
#
# 编译环境：已在 VS 开发者命令行（或 CI 的 msvc-dev-cmd）里时直接用 PATH 上的
# cl；否则按下面几个位置找 vcvars64.bat。仓库不 shipping 硬编码路径的构建脚本，
# 所以这里只做查找，找不到就明确报错。
param([string[]]$Only)
if ($args) { $Only = @($Only) + $args }   # -File 只绑第一个位置参数，其余在 $args（不合并就静默少跑）
$ErrorActionPreference = 'Stop'
$out = Join-Path $PSScriptRoot 'build'
if (!(Test-Path $out)) { New-Item -ItemType Directory $out | Out-Null }

$probes = @('cfgtest','cmdtest','droptest','fmtfmt','gridtest','hotkeytest','keytest','libtest','nametest','navtest','parsefuzz','pathtest','proptest','rdlinetest','regpathtest','searchtest','traytiptest','undotest')
if ($Only) {
    $probes = @($probes | Where-Object { $Only -contains $_ })
    if (!$probes.Count) { throw "-Only 一个探针也没匹配上（名字拼错？）: $($Only -join ',')" }
}

$libs = 'user32.lib kernel32.lib gdi32.lib shell32.lib ole32.lib psapi.lib advapi32.lib winmm.lib'
$prefix = ''
if (!(Get-Command cl.exe -ErrorAction SilentlyContinue)) {
    $roots = @($env:ProgramFiles, ${env:ProgramFiles(x86)}) +
             (Get-PSDrive -PSProvider FileSystem | ForEach-Object { Join-Path $_.Root 'Program Files' })
    $rel = @('Common7\Tools\vsdevcmd.bat',
             'VC\Auxiliary\Build\vcvars64.bat',
             'Microsoft Visual Studio\2022\Community\Common7\Tools\vsdevcmd.bat',
             'Microsoft Visual Studio\2022\BuildTools\Common7\Tools\vsdevcmd.bat')
    $found = $null
    foreach ($r in ($roots | Where-Object { $_ })) {
        foreach ($p in $rel) {
            $c = Join-Path $r $p
            if (Test-Path $c) { $found = $c; break }
        }
        if ($found) { break }
    }
    if (!$found) { throw "没有找到 vcvars64.bat / cl.exe：请在 VS 开发者命令行里跑，或把 VC 工具集装到 Program Files 下" }
    $prefix = "call `"$found`" -arch=x64 -no_logo >nul 2>&1 && "
}

$failed = @()
foreach ($p in $probes) {
    $src = Join-Path $PSScriptRoot "$p.c"
    $exe = Join-Path $out "$p.exe"
    Remove-Item $exe -ErrorAction SilentlyContinue   # 先删旧 exe：编译失败但旧 exe 还在时，下面会把陈旧二进制当"通过"
    $cmd = $prefix + "cl /nologo /std:c11 /W4 /O1 /MT /utf-8 `"$src`" /Fe:`"$exe`" /Fo:`"$out\\`" $libs"
    $log = cmd /c $cmd 2>&1 | Out-String
    if (!(Test-Path $exe)) {
        Write-Host "FAIL $p （编译失败）"
        Write-Host (($log.Trim() -split "`n" | Select-Object -Last 15) -join "`n")
        $failed += $p
        continue
    }
    $runLog = & $exe 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) {
        Write-Host "FAIL $p (rc=$LASTEXITCODE)"
        Write-Host (($runLog.Trim() -split "`n" | Select-Object -Last 30) -join "`n")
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
