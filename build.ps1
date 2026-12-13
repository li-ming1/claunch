# build.ps1 — claunch.exe 的唯一构建入口。CI（.github/workflows/build.yml）跑的就是
# 这一份：本地与 CI 共享同一组编译/链接开关，避免「CI 绿、本地悄悄编出另一个二进制」。
#
#   pwsh -File build.ps1
#
# 产物：claunch.exe（无 CRT 依赖）、claunch.map（RVA→符号，claunch_crash.txt 靠它）、
# claunch.pdb（崩溃栈用）。后两个只给本地调试，CI 只上传 exe。
#
# 环境：已在 VS 开发者命令行里（CI 的 msvc-dev-cmd 也一样）就直接用 PATH 上的 cl；
# 否则依次尝试 vswhere 报告的安装与几个常见路径。仓库故意不写死某台机器的路径。
param([switch]$Quiet, [switch]$Analyze)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

function Resolve-Msvc {
    if (Get-Command cl.exe -ErrorAction SilentlyContinue) { return $null }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $inst = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($inst) {
            $c = Join-Path $inst 'Common7\Tools\vsdevcmd.bat'
            if (Test-Path $c) { return $c }
        }
    }
    $roots = @($env:ProgramFiles, ${env:ProgramFiles(x86)}) +
             (Get-PSDrive -PSProvider FileSystem | ForEach-Object { Join-Path $_.Root 'Program Files' })
    foreach ($r in ($roots | Where-Object { $_ })) {
        foreach ($p in @('Microsoft Visual Studio\2022\Community\Common7\Tools\vsdevcmd.bat',
                         'Microsoft Visual Studio\2022\BuildTools\Common7\Tools\vsdevcmd.bat',
                         'Microsoft Visual Studio\2022\Professional\Common7\Tools\vsdevcmd.bat',
                         'Common7\Tools\vsdevcmd.bat')) {
            $c = Join-Path $r $p
            if (Test-Path $c) { return $c }
        }
    }
    throw 'build.ps1: 找不到 cl.exe / vsdevcmd.bat（装 VS 2022 的 C++ 工具集，或在开发者命令行里跑）'
}

$devcmd = Resolve-Msvc
$prefix = ''
if ($devcmd) { $prefix = "call `"$devcmd`" -arch=x64 -no_logo >nul 2>&1 && " }

# claunch.asm 提供只有 ucrt/vcruntime 才会提供的符号，因此 /NODEFAULTLIB 能成立：
#   __chkstk        栈探测（大小在 RAX），让保护页安全增长
#   __GSHandlerCheck  /GS 异常路径引用
#   memcpy/memmove/memset/memcmp  仅有的四个 VCRUNTIME140 导入（dumpbin /imports 查到的）
# 不加 /D CLAUNCH_NOCRT 就会拉回 CRT 启动链，exe 从约 72KB 涨到约 174KB；
# 不 lazy-load comdlg32 就会多一条导入（代码里手工 GetOpenFileNameW）。
#
# /Fo 对 ml64 必须是单独空格参数：写成 "/Fo: x.obj" 会静默不汇编但仍返回 0，
# 链接用旧对象，错过这个错误只会在换 CRT 时才暴露。
$cmd = $prefix + 'ml64 /nologo /c /Fo claunch_chkstk.obj claunch.asm' +
       ' && cl /nologo /std:c11 /W4 /O1 /GS /GL /Zi /utf-8 /D CLAUNCH_NOCRT claunch.c' +
       ' /link /NODEFAULTLIB /ENTRY:wWinMainCRTStartup /SUBSYSTEM:WINDOWS' +
       ' /LTCG /OPT:REF /OPT:ICF /MAP /OUT:claunch.exe' +
       ' /MANIFEST:EMBED /MANIFESTINPUT:claunch.manifest' +
       ' claunch_chkstk.obj kernel32.lib user32.lib shell32.lib gdi32.lib imm32.lib advapi32.lib ole32.lib'

if (!$Quiet) { Write-Host $cmd }
$log = cmd /c $cmd 2>&1 | Out-String
if (!(Test-Path claunch.exe)) {
    Write-Host (($log.Trim() -split "`n" | Select-Object -Last 20) -join "`n")
    throw 'build.ps1: 编译或链接失败（完整输出见上）'
}
if ($log -match '(?m)^\S+\.(c|asm)\(\d+\)\s*:\s*(error|warning)') {
    Write-Host (($log.Trim() -split "`n" | Select-String -Pattern ':\s*(error|warning)' | ForEach-Object { $_.Line }) -join "`n")
    throw 'build.ps1: 编译器报了诊断，按 /W4 的约定必须清零'
}
$size = (Get-Item claunch.exe).Length
if (!$Quiet) { Write-Host "claunch.exe = $size bytes" }

# /analyze：编译器自带的静态分析器。R111 才第一次跑它——跑前我以为它只会喷噪声，
# 结果 5 条告警里有 1 条是真隐患（对话框的 n 只夹了拷贝循环、没夹计数）。花 6 秒就能
# 换一个第二意见，没理由不跑。
#
# 只认本文件（`claunch.c(N)`）的 C6xxx：SDK 头里的 C6553（winreg.h 的批注不适用）
# 与本仓库无关；C28251（__security_check_cookie 批注不一致）来自 claunch.asm + /GS，
# 也不是代码缺陷。这两条不是白名单里的“已知问题”，是“不属于本文件”。
if ($Analyze) {
    # 不用 /link：只做编译期的分析，不需要入口点（否则 LNK1561 会把分析结果挡住）
    $acmd = $prefix + 'cl /nologo /c /std:c11 /W4 /O1 /utf-8 /D CLAUNCH_NOCRT /analyze' +
            ' /Fo:tmp\an\ claunch.c'
    New-Item -ItemType Directory -Force -Path tmp\an | Out-Null
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $alog = cmd /c $acmd 2>&1 | Out-String
    $sw.Stop()
    if ($alog -match 'error C\d+') {
        Write-Host (($alog -split "`n" | Select-String -Pattern 'error C' | ForEach-Object { $_.Line }) -join "`n")
        throw 'build.ps1: /analyze 编译失败'
    }
    $warns = @($alog -split "`r?`n" |
               Where-Object { $_ -match 'claunch\.c\(\d+\)\s*:\s*warning C6\d+' -and $_ -notmatch 'C28251' })
    if ($warns.Count) {
        Write-Host ($warns -join "`n")
        throw "build.ps1: /analyze 报了 $($warns.Count) 条告警（$(\[int]$sw.Elapsed.TotalSeconds)s）——这不是风格问题，是它认为有越界/未初始化"
    }
    if (!$Quiet) { Write-Host "/analyze 零告警（$([int]$sw.Elapsed.TotalSeconds)s）" }
}
