# tests/smoke.ps1 — 启动冒烟：单实例判定 + 转唤醒（AppMain 是唯一没被探针覆盖的可执行路径）
#
#   pwsh -File tests/smoke.ps1
#
# 为什么不进门禁也不进 CI：需要能建窗口的桌面会话（CI 不保证有），而且单实例互斥体
# 是每会话一个——机器上已有实例时就测不了。它属于「本机/agent 手动跑的第三层」：
# 门禁（tests/run.ps1）查纯函数行为，这一层查「两个进程真的只有一个活下来」。
#
# 配置写在 exe 同目录（IniPath），所以这里把 exe 复制到临时目录再跑，绝不碰仓库里
# 的开发用 claunch.ini。
param([string]$Exe = (Join-Path $PSScriptRoot '..\claunch.exe'))
$ErrorActionPreference = 'Stop'
if (-not (Test-Path $Exe)) { throw "找不到 $Exe：先跑 pwsh -File build.ps1" }

# 已有实例就用它的权威判据（同名互斥体）而不是猜进程名：机器上可能有别的程序也叫
# claunch.exe（例如老版的 CLaunch）。这里只探一下名字是否已被占用，随即释放
$created = $false
$probe = [System.Threading.Mutex]::new($false, 'claunch_single_instance', [ref]$created)
$probe.Dispose()
if (-not $created) { throw '同会话已有 claunch 在跑（同名互斥体已被占用），先退出它再测' }

$dir = Join-Path ([IO.Path]::GetTempPath()) ('claunch-smoke-' + [guid]::NewGuid().ToString('N').Substring(0, 8))
New-Item -ItemType Directory $dir | Out-Null
$dst = Join-Path $dir 'claunch.exe'
Copy-Item $Exe $dst

$fail = @()
try {
    $a = Start-Process $dst -PassThru
    Start-Sleep -Seconds 2
    if ($a.HasExited) {
        $fail += "首个实例启动后退出（rc=$($a.ExitCode)）"
    } else {
        $b = Start-Process $dst -PassThru
        if (-not $b.WaitForExit(8000)) {
            $fail += '第二个实例没退出：单实例判定失效'
            $b.Kill()
        } elseif ($b.ExitCode -ne 0) {
            $fail += "第二个实例 rc=$($b.ExitCode)（应为 0：转唤醒后静默退出）"
        }
        $n = @(Get-Process claunch -ErrorAction SilentlyContinue |
               Where-Object { $_.Path -eq $dst }).Count
        if ($n -ne 1) { $fail += "并存实例数 $n（应为 1）" }
    }
} finally {
    Get-Process claunch -ErrorAction SilentlyContinue |
        Where-Object { $_.Path -eq $dst } | ForEach-Object { $_.Kill(); [void]$_.WaitForExit(3000) }
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
}

if ($fail) { $fail | ForEach-Object { Write-Host "FAIL: $_" }; exit 1 }
Write-Host 'smoke green: 单实例 / 转唤醒'
