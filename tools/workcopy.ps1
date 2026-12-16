# 用当前工作树生成隔离副本。只选项目输入，排除产物、用户配置与临时数据。
function Get-ProjectInputs([string]$Root) {
    foreach ($file in Get-ChildItem -LiteralPath $Root -Recurse -File) {
        $relative = $file.FullName.Substring($Root.Length + 1)
        if ($relative -match '^(?:\.git|\.vs|\.vscode|\.workbuddy|tmp|bin|obj|tests[\\/]build)[\\/]') { continue }
        if ($file.Extension -in '.c', '.h', '.asm', '.manifest', '.ps1', '.md', '.yml', '.yaml' -or $file.Name -eq 'LICENSE') {
            $file
        }
    }
}

function Remove-TestCopy([string]$Work) {
    $path = [IO.Path]::GetFullPath($Work)
    $temp = [IO.Path]::GetTempPath().TrimEnd('\', '/')
    if ((Split-Path -Parent $path) -ne $temp -or (Split-Path -Leaf $path) -notmatch '^claunch-test-[0-9a-f]{32}$') {
        throw "测试副本目录不合法 $path"
    }
    Remove-Item -LiteralPath $path -Recurse -Force
}

function New-TestCopy([string]$Root, [switch]$IncludeExe) {
    $work = Join-Path ([IO.Path]::GetTempPath()) ('claunch-test-' + [guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $work | Out-Null
    try {
        $files = @(Get-ProjectInputs $Root)
        foreach ($file in $files) {
            $dst = Join-Path $work $file.FullName.Substring($Root.Length + 1)
            [void][IO.Directory]::CreateDirectory((Split-Path -Parent $dst))
            Copy-Item -LiteralPath $file.FullName -Destination $dst
        }
        $exe = Join-Path $Root 'claunch.exe'
        if ($IncludeExe -and (Test-Path -LiteralPath $exe)) { Copy-Item -LiteralPath $exe -Destination $work }
        if ($files.Count -gt 400 -or ($files | Measure-Object Length -Sum).Sum -gt 8MB) {
            Write-Warning '测试副本超过 400 个文件或 8 MB，请核对输入范围'
        }
        return $work
    } catch {
        Remove-TestCopy $work
        throw
    }
}
