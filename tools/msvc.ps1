# 在当前进程准备 x64 工具链。gate 的子进程会继承，单跑脚本同样有效。
param([string[]]$Tool = @('cl.exe', 'ml64.exe', 'dumpbin.exe'))
$ErrorActionPreference = 'Stop'

function Find-DevCommand {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path -LiteralPath $vswhere) {
        $install = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if ($install) {
            $candidate = Join-Path $install 'Common7\Tools\VsDevCmd.bat'
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }
    # 保留无 Installer 的工具集与安装在其他盘根的 VS。
    $roots = @($env:ProgramFiles, ${env:ProgramFiles(x86)}) +
             (Get-PSDrive -PSProvider FileSystem | ForEach-Object { Join-Path $_.Root 'Program Files' })
    $paths = @('Common7\Tools\VsDevCmd.bat', 'VC\Auxiliary\Build\vcvars64.bat')
    foreach ($edition in 'Community', 'BuildTools', 'Professional', 'Enterprise') {
        $paths += "Microsoft Visual Studio\2022\$edition\Common7\Tools\VsDevCmd.bat"
    }
    foreach ($root in ($roots | Where-Object { $_ } | Select-Object -Unique)) {
        foreach ($path in $paths) {
            $candidate = Join-Path $root $path
            if (Test-Path -LiteralPath $candidate) { return $candidate }
        }
    }
    throw '找不到 x64 MSVC 工具集，请在 VS 开发者命令行运行或安装 C++ 工具集。'
}

$missing = @($Tool | Where-Object { !(Get-Command $_ -CommandType Application -ErrorAction SilentlyContinue) })
if (!$missing -and (!$env:VSCMD_ARG_TGT_ARCH -or $env:VSCMD_ARG_TGT_ARCH -eq 'x64')) { return }
$devcmd = Find-DevCommand
$options = if ($devcmd -like '*VsDevCmd.bat') { '-arch=x64 -no_logo' } else { '' }
# 批处理在子进程中运行，只导入成功初始化后的环境，值中可能有等号。
$lines = cmd.exe /d /c "call `"$devcmd`" $options >nul && set"
if ($LASTEXITCODE -ne 0) { throw "MSVC 初始化失败 ($LASTEXITCODE) $devcmd" }
foreach ($line in $lines) {
    $i = $line.IndexOf('=')
    if ($i -gt 0) { [Environment]::SetEnvironmentVariable($line.Substring(0, $i), $line.Substring($i + 1)) }
}
foreach ($name in $Tool) { Get-Command $name -CommandType Application | Out-Null }
