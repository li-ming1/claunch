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
param([switch]$Quiet)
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
