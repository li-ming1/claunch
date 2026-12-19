# build.ps1 — claunch.exe 的唯一构建入口。CI（.github/workflows/build.yml）跑的就是
# 这一份：本地与 CI 共享同一组编译/链接开关，避免「CI 绿、本地悄悄编出另一个二进制」。
#
#   pwsh -File build.ps1
#
# 产物：claunch.exe（无 CRT 依赖）、claunch.map（RVA→符号，claunch_crash.txt 靠它）、
# claunch.pdb（崩溃栈用）。后两个只给本地调试，CI 只上传 exe。
#
param([switch]$Quiet, [switch]$Analyze)
$ErrorActionPreference = 'Stop'
Set-Location $PSScriptRoot

# 构建前先确认输入完整。只看最后的 exe 是否存在会把缺源文件时留下的旧产物
# 当成新构建，尤其危险的是 ml64 失败后旧的 chkstk 对象仍可能让链接继续。
$requiredSources = @('claunch.c', 'claunch.asm', 'claunch.manifest')
foreach ($source in $requiredSources) {
    $sourcePath = Join-Path $PSScriptRoot $source
    if (!(Test-Path -LiteralPath $sourcePath -PathType Leaf)) {
        throw "build.ps1: 缺少构建输入 $source"
    }
}

& (Join-Path $PSScriptRoot 'tools/msvc.ps1') -Tool cl.exe,ml64.exe

# ml64 的 /Fo: 拼法可能返回 0 却不产出文件；链接失败时磁盘上也可能还有旧 exe。
function Invoke-BuildStep([string]$tool, [string[]]$options, [string[]]$outputs) {
    foreach ($outputPath in $outputs) {
        if (Test-Path -LiteralPath $outputPath -PathType Leaf) { Remove-Item -LiteralPath $outputPath }
    }
    if (!$Quiet) { Write-Host "$tool $options" }
    $log = & $tool @options 2>&1 | Out-String
    if ($LASTEXITCODE -ne 0) {
        Write-Host $log.Trim()
        throw "build.ps1: $tool 失败 (exit=$LASTEXITCODE)"
    }
    foreach ($outputPath in $outputs) {
        if (!(Test-Path -LiteralPath $outputPath -PathType Leaf)) { throw "$tool 未生成 $outputPath" }
    }
    return $log
}

# claunch.asm 提供只有 ucrt/vcruntime 才会提供的符号，因此 /NODEFAULTLIB 能成立：
#   __chkstk        栈探测（大小在 RAX），让保护页安全增长
#   __GSHandlerCheck  /GS 异常路径引用
#   memcpy/memmove/memset/memcmp  仅有的四个 VCRUNTIME140 导入（dumpbin /imports 查到的）
# 不加 /D CLAUNCH_NOCRT 就会拉回 CRT 启动链，exe 从约 72KB 涨到约 174KB；
# 不 lazy-load comdlg32 就会多一条导入（代码里手工 GetOpenFileNameW）。
#
# /Fo 对 ml64 必须是单独空格参数：写成 "/Fo: x.obj" 会静默不汇编但仍返回 0，
# 链接用旧对象，错过这个错误只会在换 CRT 时才暴露。
$asmLog = Invoke-BuildStep ml64.exe @('/nologo', '/c', '/Fo', 'claunch_chkstk.obj', 'claunch.asm') 'claunch_chkstk.obj'
$compile = @('/nologo', '/std:c11', '/W4', '/O1', '/utf-8', '/D', 'CLAUNCH_NOCRT')
$link = @(
    '/GS', '/GL', '/Zi', 'claunch.c', '/link', '/NODEFAULTLIB', '/ENTRY:wWinMainCRTStartup', '/SUBSYSTEM:WINDOWS',
    '/LTCG', '/OPT:REF', '/OPT:ICF', '/NOCOFFGRPINFO', '/EMITVOLATILEMETADATA:NO', '/PDBALTPATH:claunch.pdb', '/MAP', '/OUT:claunch.exe', '/MANIFEST:EMBED', '/MANIFESTINPUT:claunch.manifest',
    'claunch_chkstk.obj', 'kernel32.lib', 'user32.lib', 'shell32.lib', 'gdi32.lib', 'imm32.lib', 'advapi32.lib', 'ole32.lib'
)
$log = Invoke-BuildStep cl.exe ($compile + $link) @('claunch.exe', 'claunch.map', 'claunch.pdb')
if (($asmLog + $log) -match '(?im)^\S+\.(c|asm)\(\d+\)\s*:\s*(error|warning)') {
    Write-Host ($asmLog + $log)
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
    New-Item -ItemType Directory -Force -Path tmp\an | Out-Null
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $analysis = @('/c', '/analyze', '/Fotmp\an\claunch.obj', 'claunch.c')
    $alog = Invoke-BuildStep cl.exe ($compile + $analysis) 'tmp\an\claunch.obj'
    $sw.Stop()
    $warns = @($alog -split "`r?`n" |
               Where-Object { $_ -match 'claunch\.c\(\d+\)\s*:\s*warning C6\d+' -and $_ -notmatch 'C28251' })
    if ($warns.Count) {
        Write-Host ($warns -join "`n")
        throw "build.ps1: /analyze 报了 $($warns.Count) 条告警（$([int]$sw.Elapsed.TotalSeconds)s）——这不是风格问题，是它认为有越界/未初始化"
    }
    if (!$Quiet) { Write-Host "/analyze 零告警（$([int]$sw.Elapsed.TotalSeconds)s）" }
}
