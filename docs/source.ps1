# 单编译单元的源码索引。匹配本项目顶格定义的 C 函数，保留原始偏移和行号。
# 同时包含 CRT 探针和无 CRT 入口。只统计直接调用，不展开宏和函数指针。
function Get-SourceIndex([string]$Src) {
    $sections = [regex]::Matches($Src, '(?m)^// -{4,} (.+?)\s*$')
    # 先识别完整字面量，避免把路径里的 // 当注释、把字符串里的括号当代码。
    $literal = '"(?:\\.|[^"\\])*"|''(?:\\.|[^''\\])*'''
    $clean = [regex]::Replace($Src, "$literal|//[^`r`n]*|/\*(?s:.*?)\*/", {
        param($match)
        if ($match.Value[0] -eq '/') { return $match.Value -replace '[^\r\n]', ' ' }
        return $match.Value
    })
    $code = [regex]::Replace($clean, $literal, { param($match) ' ' * $match.Length })
    $pattern = '(?m)^(?!typedef\b)(?:__declspec\(\w+\)[ \t]+)?(?:\w+[ \t*]+)+?(\w+)\s*\(([^;{}()]*)\)\s*\{'
    $functions = [Collections.Generic.Dictionary[string,object]]::new([StringComparer]::Ordinal)
    $segment = -1
    $line = 1
    $previous = 0
    $braces = [regex]'[{}]'
    foreach ($match in [regex]::Matches($code, $pattern)) {
        $name = $match.Groups[1].Value
        while ($segment + 1 -lt $sections.Count -and $sections[$segment + 1].Index -lt $match.Index) {
            $segment++
        }
        $line += [regex]::Matches($code.Substring($previous, $match.Index - $previous), "`n").Count
        $previous = $match.Index
        $start = $match.Index + $match.Length
        $depth = 1
        $brace = $braces.Match($code, $start)
        while ($brace.Success) {
            if ($brace.Value -eq '{') { $depth++ } else { $depth-- }
            if (!$depth) { break }
            $brace = $brace.NextMatch()
        }
        if ($depth) { throw "L$line 函数 $name 缺少闭合括号" }
        $length = $brace.Index - $start
        $functions.Add($name, [pscustomobject]@{
            Name = $name
            Params = $match.Groups[2].Value
            Index = $match.Index
            End = $brace.Index + 1
            Line = $line
            Lines = 1 + [regex]::Matches($code.Substring($match.Index, $brace.Index - $match.Index), "`n").Count
            Seg = if ($segment -ge 0) { $sections[$segment].Groups[1].Value } else { '' }
            Body = $clean.Substring($start, $length)
            Code = $code.Substring($start, $length)
            Calls = [Collections.Generic.List[string]]::new()
        })
    }
    # 函数级保留每个调用点，段级按目标去重。同段边只参与函数级检查。
    $dependencies = [ordered]@{}
    foreach ($section in $sections) {
        $dependencies[$section.Groups[1].Value] = [pscustomobject]@{
            Calls = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
        }
    }
    foreach ($fn in $functions.Values) {
        foreach ($call in [regex]::Matches($fn.Code, '\b(\w+)\s*\(')) {
            $target = $call.Groups[1].Value
            if (!$functions.ContainsKey($target)) { continue }
            $fn.Calls.Add($target)
            $callee = $functions[$target]
            if ($fn.Seg -and $callee.Seg -and $fn.Seg -ne $callee.Seg) {
                [void]$dependencies[$fn.Seg].Calls.Add($callee.Seg)
            }
        }
    }
    [pscustomobject]@{ Functions = $functions; Sections = $sections; Dependencies = $dependencies; Code = $code }
}

function Get-CallCycles($Functions) {
    $visited = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
    # 只有指向当前递归路径的边才闭环。兄弟分支可以共享同一被调函数。
    function Visit-Function([string]$name, [string[]]$path) {
        if (!$visited.Add($name)) {
            $first = [Array]::IndexOf($path, $name)
            if ($first -ge 0) { ($path[$first..($path.Count - 1)] + $name) -join ' -> ' }
            return
        }
        $next = $path + $name
        foreach ($callee in $Functions[$name].Calls) { Visit-Function $callee $next }
    }
    foreach ($name in $Functions.Keys) { Visit-Function $name @() }
}
