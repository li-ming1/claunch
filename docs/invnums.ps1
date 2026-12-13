# 不变量编号的唯一解析处。dot-source 后用 `Get-InvariantNumbers -Path <file>`。
#
# R102 的教训：`docs/invariants.ps1`（双向同步）与 `docs/canary.ps1`（每条不变量都得有雷）
# 各写了一条正则。我加了 59/60 之后，两份解析器一起看不见它们——实现了、文档没写、也没人问
# 有没有雷，而两个工具都报绿。同一个知识写两遍，漏掉的那一遍不会出声。
#
# 现在只认一种规范写法：行首 `# NN 标题`（NN 可带小写后缀，如 `62a`）。
# 另外附带一条“第二种写法”的守卫：头部若写成 `# ---- 不变量 NN：…`，报 fail 而不是默默接受——
# 接受两种写法就等于两份口径，而这正是要治的病。
function Get-InvariantNumbers {
    param([Parameter(Mandatory)][string]$Path)
    $t = Get-Content $Path -Raw
    $nums = @([regex]::Matches($t, '(?m)^\s*#\s*(\d{1,2}[a-z]?)\s') |
              ForEach-Object { $_.Groups[1].Value } |
              Sort-Object -Unique)
    # 只认“头部”形态：`不变量` 后面紧跟编号和冒号/破折号。散文里的「不变量 17 曾被追加…」
    # 编号后是空格加汉字，不算——否则整份文件都是误报，守卫会被关掉，那才是真的没人看。
    $aliens = @([regex]::Matches($t, '(?m)^\s*#[^\r\n]{0,40}?不变量\s*\d{1,2}[a-z]?\s*[：:]') |
                ForEach-Object { $_.Value.Trim() } |
                Sort-Object -Unique)
    [pscustomobject]@{ Nums = $nums; Aliens = $aliens }
}

# 「什么算一个函数」的唯一解析处。R112：覆盖图（tools/covermap.ps1）与不变量 12 各自
# 写一条正则就会重演 R102 的两份口径——覆盖图说“这个函数没人测”、不变量说“这个函数的
# 容量参数没检查”，两边却认的是不同的集合。一条正则，两个用户，存这里。
# 只收 `static` 定义（`^static …(` ）：非 static 的只有 wWinMain 与 DllGetClassObject 类入口。
function Get-SourceFunctions {
    param([Parameter(Mandatory)][string]$Src)
    foreach ($m in [regex]::Matches($Src, '(?m)^static\s+[^;{(]*?\b(\w+)\s*\(([^)]*)\)\s*\{')) {
        [pscustomobject]@{
            Name   = $m.Groups[1].Value
            Params = $m.Groups[2].Value
            Index  = $m.Index
            Line   = ($Src.Substring(0, $m.Index) -split "`n").Count
        }
    }
}
