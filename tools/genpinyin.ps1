<#
.SYNOPSIS
    生成/校验 claunch.c 里的 PINYIN_PACKED 压缩表（拼音首字母表）。

.DESCRIPTION
    可读源表放在 PINYIN_PACKED 上方的 /* 可读源表 ... */ 注释里，不参与编译。
    编码：组内按码点升序存增量 d（0 表示换下一组），每符号 Rice(k=7)：d>>7 个 1、
    一个 0，再 7 位小端余数；比特从字节最低位起装入。末尾补 1 字节 0，
    供 C 解码器跨字节一次读到 16 位。

    -Write  按可读表重写 claunch.c 里的 PINYIN_PACKED
    -Check  只校验两者一致，不一致退出码 1（不变量 75 用）
    -Migrate 把旧的可读 WCHAR 表整段换成压缩表 + 注释（一次性）

.EXAMPLE
    pwsh -NoProfile -File tools/genpinyin.ps1 -Check
#>
param(
    [string]$File = (Join-Path $PSScriptRoot '..\claunch.c'),
    [switch]$Write,
    [switch]$Check,
    [switch]$Migrate
)

$ErrorActionPreference = 'Stop'
$File = (Resolve-Path $File).Path
$enc = New-Object System.Text.UTF8Encoding($false)
$txt = [IO.File]::ReadAllText($File)

function Read-Readable([string]$text) {
    $m = [regex]::Match($text, '/\* 可读源表[^\r\n]*\r?\n(.*?)\r?\n\*/', 'Singleline')
    if (!$m.Success) { throw '找不到 /* 可读源表 ... */ 注释块' }
    $sb = New-Object System.Text.StringBuilder
    foreach ($lit in [regex]::Matches($m.Groups[1].Value, 'L"([^"]*)"')) { [void]$sb.Append($lit.Groups[1].Value) }
    return $sb.ToString()
}

# 可读文本 -> (码点, 首字母序号) 列表，重复字沿用首次读音
function Get-Pairs([string]$s) {
    $map = [System.Collections.Generic.Dictionary[int,int]]::new()
    $cur = -1
    foreach ($ch in $s.ToCharArray()) {
        $c = [int][char]$ch
        if ($c -ge 0x61 -and $c -le 0x7A) { $cur = $c - 0x61 }
        elseif ($c -ge 0x4E00 -and $c -le 0x9FA5 -and $cur -ge 0) {
            if (!$map.ContainsKey($c)) { $map[$c] = $cur }
        }
    }
    return , $map
}

# 码点表 -> 压缩字节（Rice k=7 比特流，换组码 d=0）
function Add-Rice($bits, [int]$d) {
    for ($j = 0; $j -lt ($d -shr 7); $j++) { $bits.Add(1) }
    $bits.Add(0)
    for ($j = 0; $j -lt 7; $j++) { $bits.Add(($d -shr $j) -band 1) }
}

function Encode-Bytes($map) {
    $bits = [System.Collections.Generic.List[int]]::new()
    for ($g = 0; $g -lt 26; $g++) {
        $cps = [System.Collections.Generic.List[int]]::new()
        foreach ($kv in $map.GetEnumerator()) { if ($kv.Value -eq $g) { $cps.Add($kv.Key) } }
        $cps.Sort()
        $prev = 0x4DFF
        foreach ($cp in $cps) {
            Add-Rice $bits ($cp - $prev)
            $prev = $cp
        }
        Add-Rice $bits 0
    }
    $out = [System.Collections.Generic.List[byte]]::new()
    for ($i = 0; $i -lt $bits.Count; $i += 8) {
        $v = 0
        for ($j = 0; $j -lt 8 -and $i + $j -lt $bits.Count; $j++) { $v = $v -bor ($bits[$i + $j] -shl $j) }
        $out.Add([byte]$v)
    }
    $out.Add(0)   # C 侧跨字节读取 16 位时的尾部保护字节
    return , $out.ToArray()
}

# 压缩字节 -> 码点表（与 C 侧 PyMapInit 同一算法）
function Decode-Bytes([byte[]]$b) {
    $map = [System.Collections.Generic.Dictionary[int,int]]::new()
    $initial = 0
    $prev = 0x4DFF
    $bit = 0
    $nb = $b.Length * 8
    while ($bit -lt $nb) {
        $q = 0
        while ($bit -lt $nb) {
            $x = ($b[$bit -shr 3] -shr ($bit -band 7)) -band 1
            $bit++
            if ($x) { $q++ } else { break }
        }
        $r = 0
        for ($k = 0; $k -lt 7 -and $bit -lt $nb; $k++) {
            $x = ($b[$bit -shr 3] -shr ($bit -band 7)) -band 1
            $r = $r -bor ($x -shl $k)
            $bit++
        }
        $d = ($q -shl 7) + $r
        if ($d -eq 0) { $initial++; $prev = 0x4DFF; continue }
        $prev += $d
        if ($prev -le 0x9FA5 -and !$map.ContainsKey($prev)) { $map[$prev] = $initial }
    }
    return , $map
}

function Format-Blob([byte[]]$b) {
    $sb = New-Object System.Text.StringBuilder
    [void]$sb.Append("static const unsigned char PINYIN_PACKED[] = {`r`n")
    for ($i = 0; $i -lt $b.Length; $i += 24) {
        $n = [Math]::Min(24, $b.Length - $i)
        $row = for ($j = 0; $j -lt $n; $j++) { ('0x{0:X2}' -f $b[$i + $j]) }
        [void]$sb.Append('    ' + ($row -join ', '))
        [void]$sb.Append($(if ($i + 24 -lt $b.Length) { ",`r`n" } else { "`r`n" }))
    }
    [void]$sb.Append("};")
    return $sb.ToString()
}

# 只被 dot-source 时（共享函数）到此为止
if ($MyInvocation.InvocationName -eq '.') { return }

# 迁移：旧的 WCHAR 表整段替换为 压缩表 + 注释
if ($Migrate) {
    $m = [regex]::Match($txt, 'static const WCHAR PINYIN_GROUPS\[\]\s*=\r?\n(.*?);\r?\n', 'Singleline')
    if (!$m.Success) { throw '找不到旧的 PINYIN_GROUPS 定义' }
    $body = $m.Groups[1].Value
    $sb = New-Object System.Text.StringBuilder
    foreach ($lit in [regex]::Matches($body, 'L"[^"]*"')) { [void]$sb.Append($lit.Value + "`r`n") }
    $readable = $sb.ToString().TrimEnd()
    $oldsb = New-Object System.Text.StringBuilder
    foreach ($lit in [regex]::Matches($body, 'L"([^"]*)"')) { [void]$oldsb.Append($lit.Groups[1].Value) }
    $map = Get-Pairs $oldsb.ToString()
    $blob = Encode-Bytes $map
    $head = "// 汉字表按拼音首字母分组，组内按码点升序存增量（0=换组），Rice(k=7) 比特流：`r`n" +
            "// 每符号 d>>7 个 1 后跟 0，再 7 位小端余数，低位先装字节。可读源表见下方注释，`r`n" +
            "// 两者由 tools/genpinyin.ps1 生成和校验（tests 会跑 -Check）。`r`n"
    $new = $head + (Format-Blob $blob) + "`r`n/* 可读源表（不参与编译，改表后跑 tools/genpinyin.ps1 -Write）：`r`n" + $readable + "`r`n*/`r`n"
    $txt = $txt.Substring(0, $m.Index) + $new + $txt.Substring($m.Index + $m.Length)
    [IO.File]::WriteAllText($File, $txt, $enc)
    "migrated: blob=$($blob.Length) bytes, entries=$($map.Count)"
    return
}

$readable = Read-Readable $txt
$pairs = Get-Pairs $readable
$want = Encode-Bytes $pairs

$bm = [regex]::Match($txt, 'static const unsigned char PINYIN_PACKED\[\]\s*=\s*\{(.*?)\};', 'Singleline')
if (!$bm.Success) { throw '找不到 PINYIN_PACKED 定义' }
$have = @([regex]::Matches($bm.Groups[1].Value, '0x[0-9A-Fa-f]{2}') | ForEach-Object { [byte][Convert]::ToInt32($_.Value, 16) })

$same = ($have.Length -eq $want.Length)
if ($same) { for ($i = 0; $i -lt $have.Length; $i++) { if ($have[$i] -ne $want[$i]) { $same = $false; break } } }

if ($Check) {
    if ($same) {
        $dec = Decode-Bytes $have
        foreach ($kv in $pairs.GetEnumerator()) {
            if (!$dec.ContainsKey($kv.Key) -or $dec[$kv.Key] -ne $kv.Value) { $same = $false; break }
        }
        if ($same -and $dec.Count -ne $pairs.Count) { $same = $false }
    }
    if ($same) { "PINYIN_PACKED ok: $($want.Length) bytes, $($pairs.Count) chars"; exit 0 }
    "PINYIN_PACKED 与可读表不一致或解码不符（表 $($have.Length) 字节 / 应为 $($want.Length) 字节）" | Write-Error
    exit 1
}

if ($Write) {
    if ($same) { "PINYIN_PACKED 已是最新（$($want.Length) 字节）"; exit 0 }
    $txt = $txt.Substring(0, $bm.Index) + (Format-Blob $want) + $txt.Substring($bm.Index + $bm.Length)
    [IO.File]::WriteAllText($File, $txt, $enc)
    "written: $($want.Length) bytes, $($pairs.Count) chars"
    exit 0
}

"blob=$($want.Length) bytes, chars=$($pairs.Count), consistent=$same"
