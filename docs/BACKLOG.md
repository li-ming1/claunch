# 治理任务池与进度

工作方式：每轮一个闭环 = 扫描 → 定方案 → 行为基线 → 迁移全部调用方 → 删旧实现
→ 复审 → 验证（build + `docs/invariants.ps1` + `tests/run.ps1`）→ 加防回归约束 →
记进度。**禁止只建新抽象不迁调用方**。

并行 agent 的两条纪律（都是踩过的）：

1. **先 commit 再委派**。只读角色（researcher/reviewer）也有 shell，`git checkout`
   一类命令会把工作树里未提交的修改直接冲掉（发生过一次，改了一轮的 claunch.c 被
   还原）。开工时要么干净，要么先把当前批次提交。
2. **委派只读「扫描」**。写代码、迁调用方、删旧实现留在同一个上下文里做：这些步
   需要同时看见全部调用点与不变量，拆给两个 agent 就变成两个互相不知情的版本。

验证三件套（每轮结束前必须全绿）：

```bat
pwsh -File tests\gate.ps1                  :: 一轮完整门禁：九道门串起来跑，逐项计时 + 总账（推荐）
pwsh -File tests\gate.ps1 -NoReal          :: 只跑到 19 个探针（不需要桌面会话，CI 能跑）
pwsh -File build.ps1                       :: 单跑：唯一构建入口；体积红线 ≤ 100000（当前值看构建输出）
pwsh -File docs\invariants.ps1             :: 单跑：架构不变量（编号清单以 ARCHITECTURE.md 第 4 节为准）
pwsh -File docs\canary.ps1                 :: 单跑：门禁自检，每颗雷必须让对应不变量变红（默认分 4 片）
pwsh -File docs\canary.ps1 -Shards 1 -Only 8,22  :: 只跑几条、不分片，调试用
pwsh -File tests\run.ps1                   :: 单跑：19 个纯函数探针（CI 同命令）
```

三种结局（exit code 约定，全仓遵守）：**0 = 绿**、**1 = 红（有问题）**、**2 = 没量到**
（人在用电脑 / 断言无法测量）。`gate.ps1` 对 2 既不报绿也不报红——报绿就是假绿，
报红就教人以后忽视红。

> 计数不写死在文档里：这里曾写着「不变量 1–28」「当前 96256」，两处都漂过好几轮。
> 想知道现在有几条、多大，看 `invariants.ps1` 的第一行输出与 `ARCHITECTURE.md` 第 4 节。

进门禁的两件是「形状」和「纯函数行为」。还有三层不进 CI，按需手动跑：

```bat
pwsh -File tests\smoke.ps1                  :: 启动冒烟（单实例 + 转唤醒）；需可建窗口的桌面会话
pwsh -File tests\journey.ps1                :: 用户旅程（真拖入三个文件 → 重启 → 顺序还在）；同上
pwsh -File tests\cellpix.ps1                :: 画面与条目一一对应（内容量线性/每格自己的图标/顺序）；同上
pwsh -File tests\soak.ps1                   :: 乱序压力（300+ 发真实消息序列）；同上，按需手动跑
pwsh -File tests\pixels.ps1                 :: 画面差分（悬停/主题/清理后重绘）；同上，要独占桌面
pwsh -File docs\seqdup.ps1                  :: 找重复逻辑（发现工具，不是门禁）
pwsh -File docs\fnsizes.ps1                  :: 找大盘函数（同上）
pwsh -File docs\callmap.ps1                  :: 看跨段调用图 / 反向依赖（同上）
```

四个发现工具都在库里（`docs/*.ps1`），换机器/换 agent 都能跑；它们只报候选，
命中后要过 Deletion Test 再动代码。

`smoke.ps1` 不进门禁的原因和它的两个坑写在脚本头：「已有实例」不靠进程名猜，
因为机器上可能装着同名旧程序（`CLaunch.exe`），而旧版本进程不持互斥体；
真正权威的判据是同名互斥体 `claunch_single_instance`，脚本也是用它探的。

`tests/` 分成两类：**纯函数探针**（`run.ps1` 跑的那 18 个，CI 同命令，不碰窗口键鼠）
和**真机脚本**（`smoke.ps1` / `soak.ps1` / `pixels.ps1`：要独占一个能建窗口的桌面会话，
不在 CI 名单上）。临时实验仍写在被 .gitignore 的 `tmp/` 里，跑完删掉。

找「重复逻辑」用 `pwsh -File docs\seqdup.ps1`（发现工具，不是门禁）：报 3 语句序列
在 ≥3 个函数里重现的地方，命中后每个都要过 Deletion Test 再决定是否归一。

## 进行中

- [x] **R83 不变量 56：摘取式必须命中**（已落）——门禁自己的自卫措施也需要一颗雷，
      而且它第一次写出来就是个空转（详见文末 R83 条目）。
- [ ] **R84 将扫描的参数实到编译期**：`GetCellRect` 两个超参数在两处被各扫两遍
      （32+32 LOC）；再加参数就是 48+48。想法：`tests/paramtest.c` 把参数化函数体摸成宏，
      让“全部组合”一次编译跑完，**新增参数不增测试代码**。风险：宏展开后告警变多、行号对不上，待评估。

## R83 不变量 56：摘取式必须命中（门禁门禁的门禁）

- 49 条不变量都靠 `Match($src, '(?s)static F(…)\r?\n\{(.*?)\r?\n\}').Groups[1].Value` 拿函数体
  再断言。函数一改名（或前缀被改长），组是空字符串：
  - 「函数体必须含 X」（`-notmatch`）→ 空串不含 X → 偶然报红（能发现，但报的是别的错）；
  - 「函数体不得含 Y」（`-match`）→ 空串不含 Y → **静默通过**。
- 解法：`docs/invariants.ps1` 开头拿它自己审一遍——文件里每个以 `(?s)` 开头的字面量都必须
  在 `claunch.c` 里命中，否则立刻报红（不等汇总：空字符串继续往下跑可能提前抛异常、把汇总吞掉）。
- **这条自审第一次写成了一个空转**：`$selfPat` 少了括号 → `Groups[1]` 是空串 → `Match($src, '')`
  永远命中 → 整段自审什么也没检查却全绿。是 56 号的雷把它抓出来的（雷期待「摘取式没命中」，
  实际只红了别的，于是 canary 报“红了，但不是因为期望的那条”）。现在监三条：捕获组非空、
  以 `(?s)` 开头、扫出条数 ≥ 30。

## R84 canary 分片并行（13 分钟 → 6.7 分钟）+ 分片漏片有牙

- **起因（自家的反例）**：上一轮为了快，四次只跑单颗雷（`-Only 56`），并在报告里写下
  “这就是在用不全绿换迭代速度”。一门要 13 分钟的自检，必然会被挑着跑；该改的是耗时，
  不是纪律。
- **做法**：`canary.ps1` 加 `-Shard/-Shards`；不给 `-Shards` 时默认 4 片。父进程用
  `Start-Process` **先把 4 个子进程全拉起来再等**，每片拷自己的树（副本名带 PID，天然隔离），
  输出按片分组。父进程只验一件事：各片 `#DONE` 之和 == `#TOTAL`（总雷数），否则报“漏片/重片”
  ——因为“雷被静默跳过”和“门禁存在”在日志里长得一模一样。
- **做的时候自己踩的三个坑**（都写进了注释）：
  1. 先用 `& pwsh @child` 起子进程——它是**同步**的，四个分片排队跑，一点没快，
     而日志里已经写着“并行”。改 `Start-Process`。
  2. `-Only 2,3` 经 `-File` 传进来是**一个字符串**，`[string[]]` 不按逗号切 → 一条也
     match 不上 → “一条都没选中”。历史上我据此认定“多编号 -Only 不可用”而绕开了它，
     其实是参数没拆。现在脚本自己拆。
  3. 跑着的时候改了脚本 → 后起的子进程拿到改了一半的文件 → **守卫当场报“共跑了 45 颗，
     应有 89 颗”**。这是意外的牙齿，但它正是“某个分片死了”的真实形态。
- **验证**：89 颗雷、0 FAIL、exit 0，耗时 6.7 分钟（原来 13 分钟）；
  `-Shards 1` 直跑路径同样绿；重片（把取模写反，每颗雷被两片同时跑）→
  `FAIL: 分片漏了或重了——各片共跑了 2 颗，应有 1 颗`。
- **没验证到的**：构造“漏片 + `-Only`”这个组合时没能干净复现（多次尝试的失败形态都
  靠别的原因先红了），所以这条守卫对“漏”的牙只由上面那次意外事故支撑。

## R85 一轮门禁一个命令（`tests/gate.ps1`）+ 三种结局 + 四项测试设施缺陷

- **起因**：R84 把 canary 分片了，但“一轮门禁多久”仍然没人知道——它是六七个各自独立的
  脚本，只能跑一次再肉眼加时间。R83 我自己就因为“太贵”四次只跑单颗雷。
- **做法**：`tests/gate.ps1` 把九道门串起来，逐项计时、末尾给总账；红了就停（同一个缺陷上
  多跑三分钟只会增加噪音）；`exit 2` 的项记作“未测量”，既不报绿也不报红。

实测（本机 4 核，全程 9 项）：

```
  build            7.3s  PASS
  invariants       1.9s  PASS
  canary         173.6s  PASS     <- R84 前 485s（未分片时 ~780s）
  probes         119.7s  PASS     <- 19 个探针，一探针一次 cl
  e2e             22.4s  PASS
  journey          7.8s  PASS
  smoke            3.9s  PASS
  pixels          20.9s  PASS
  cellpix         12.0s  PASS
  合计 9 项，369.7 秒（6.2 分钟）
```

- **改法产出的四项缺陷（全是“沿用旧假设”）**：
  1. `Wait-UserIdle` 人正用电脑时 `throw` → 调用方以 **rc=1** 结束，和“真缺陷”长得
     一模一样：gate.ps1 会报红、会停。改 `exit 2`（约定：0 绿 / 1 红 / 2 没量到），
     并实测 `exit` 会把调用方的 `finally` 跑完（临时目录不漏）。
  2. canary 的副本过滤只挡 `.git|obj|bin`，而注释还写着“仓库不到 1MB”。实际 `tmp/`
     里攒了 **115MB** 探针垃圾，89 颗雷每颗都在拷：**485s**。按 .gitignore 补齐过滤
     后 **174s**，另加副本体积自检（>8MB 或 >400 文件就提醒），牙：造 12MB 垃圾并撤掉
     `\tmp\` 规则 → `注意：副本有 13.2 MB / 58 个文件`。
  3. **干净 clone 上 fmtfmt 与 libtest 会红**：它们写 `tmp\*.txt`，而 `tmp/` 在 .gitignore
     里，fresh clone 没这个目录；探针只报“请从仓库根目录运行”，两件事叠在一起。
     `run.ps1` 改为自己 `Set-Location` 到仓库根并建 `tmp/`。实测：删掉 tmp + 从 `D:\`
     调用 → `PASS fmtfmt / PASS libtest`。
  4. `run.ps1 -Only a,b` 与 canary 同一个坑：`-File` 传进来是一个字符串，不拆逗号就
     “一个探针也没匹配上”。两个脚本都改成先 `-split ','`。
  5. 顺手：canary 分片子进程带 `-WindowStyle Hidden` 时没有控制台，Write-Host 写进重定向
     文件的字节是 **ANSI（936/GBK）**，父进程按 UTF-8 读 → 中文全乱码。判定只看 ASCII，
     所以乱码不报红，只是人看 FAIL 理由时全是问号。修法：子进程用 `-Command` 包一层
     `[Console]::OutputEncoding = UTF8`。
- **没验证到的**：4 核以上能不能再把 canary 压到 1 分钟（8 片未测）；CI 的 2 核机器上
  分片会不会反而更慢。

## R86 canary 的时间不在检查上，在“起进程”上（173.6s → 81.7s）

- **起因**：R85 把门禁串成一条命令后，canary 仍占 47%（173.6s）。`gate.ps1` 逐项计时解决了
  “不知道多久”，但没回答“这 173.6s 花在哪”。
- **测量**（同一棵码树、同一版 pwsh）：

```
  直接跑不变量（-SkipBinary）              1.3 - 1.7s
  & pwsh -NoProfile -File … | Out-String   3.1 - 3.5s
  canary 里每颗雷实际花掉                   5.3 - 5.7s   （其中不变量本身仍是 ~1.5s）
```

  也就是说：**约 70% 的时间花在“起一个 pwsh 并把它的输出收回来”上，不是花在 56 条检查上。**
  裸 pwsh 启动才 0.65s，但带上重定向和 4 片并行后续开销就变成了 3-4s。
- **改法**：每片只起一个子进程，里面的每颗雷用 `& { . $inv -SkipBinary 6>$null }` 在同一进程里
  重跑不变量（`$fail` 数组就是回执，不再靠解析 stdout）。进程启动次数 89 → 4。
- **三个坑（都是同一个根因：dot-source 是同一个作用域）**：
  1. 不变量脚本里的 `$bad` / `$out` / `$f` 会直接踩掉 canary 的同名变量，下一句 `$bad++` 报
     `The '++' operator works only on numbers. The operand is a 'System.String'`。包进一层
     script block 隔开作用域。
  2. `,@(...)` 包一层会把一个数组变成一个*元素*：`$red[0].GetType()` = `Object[]`，
     `$red -join "`n"` 得到字符串 `System.Object[]`（长度 15），于是 `.Contains($c.E)` 永远 False，
     **7 颗雷全报“红错了”**。这类错看着像不变量失效，实际是门禁自己的类型错误。
  3. 被 source 的脚本每颗雷都 `Write-Host "FAIL: …"`，那是回执但已经走 `$fail` 拿到，得 `6>$null`。
- **牙**：把 `& $invoke` 换成“什么也不跑” → 两颗雷都报“种了雷却还是绿的——这条不变量已经失效”，
  不是静默变绿。
- **数字**：canary 173.6s → **81.7s**；一轮 369.7s → **271.8s（4.5 分钟）**。
- **教训**：“门禁太贵”通常不是检查贵，是脚手架贵（进程启动 × 条数）。量一下再改，改的是脚手架。

## R87 探针：19 次编译 = 19 次白付 vsdevcmd（101.5s → 36.4s）

- **起因**：R85 的逐项计时把 probes 排到第二（101.5s），R86 把 canary 压下去后它就成了第一大项。
- **测量**：单次“vsdevcmd + cl”**11.9 秒**，而 cl 本身只占 1-2 秒；19 个探针就是 19 次把同一份
  vsdevcmd64 重跑一遍。8 个 cl 并发：19.1 秒跑完 8 个 —— 也就是说并发只把“重复付”摊薄，
  没有消掉它。
- **改法**：`tests/run.ps1` 开头跑一次 `call vsdevcmd.bat && set`，把输出的 KEY=VALUE 灌进本进程
  `Env:`，之后直接调 cl（不再 `cmd /c` 前缀）。顺带把编译改成 8 路并发（编译之间无共享状态），
  跑探针仍串行——`fmtfmt.c:125` 和 `libtest.c:44` 会往同一个 tmp\ 里写。
- **牙**（并发也不能丢归属）：把一棵副本的 nametest.c 加一条 /W4 告警 → `FAIL nametest（编译有告警）`
  且 `PASS undotest`；再加语法错 → `FAIL nametest（编译失败）` + 列出 error C 行。
  未改前那个语法错被归到“编译有告警”，标签错得会把人往错的地方带——已改成先判 `error C\d+`。
- **数字**：probes 101.5s → **36.4s**（其中 parsefuzz 独吞 11 秒）。

```
  parsefuzz 20000 轮  11.07s     5000 轮  3.40s     1000 轮  1.24s   （~0.9s 固定 + 0.5ms/轮）
```

- **没动的**：default 轮数保持 20000。它现在的“覆盖”指标是成功次数（随轮数单调长），
  证明不了饱和；砍到 3000 能省 8 秒，代价是掏掉长尾抽样的机会。省下的 8 秒不值这个赌。
- **顺带观测（不修）**：真机门禁对外界负载很敏感。同一套代码在有两个 runaway find.exe
  吃满 CPU 时，pixels 24.1s→99.0s、canary 81.7s→120.9s。这也解释为何“跑不起”会变成“不想跑”：
  门禁的数字只在相对意义下可信，且必须记录当时机器状态。
- **顺带观测（设计正确）**：那一轮 gate 里 e2e 报“未测量（rc=2）”——真因是 `tests/uiquiet.ps1:46`
  的“用户正在打字就先不动屏幕”守卫在 e2e 中途触发了 `exit 2`（dot-source，退的是调用方进程）。
  这正是 R82 设计的行为：**不抢用户的机器，气量上宁可不测**。

## 待办（按价值排序，均已核实存在）

- [x] R37 回执通道按可见性自动选择（ADR-030，不变量 25）

- [x] R38 钩子线程：左键镜像兜底 + 先建队列后装钩（不变量 26）

- [ ] **R36 扫描里看过但未修的判定（均已核实，按严重度降序）**：
      1. ~~`s_lbtnDown` 卡死~~ → R38 已修（`LBtnHeld()`）
      2. ~~`SafeField` 把 `|` 改写成 `_`~~ → **R39 的转义已经把它修了（R71 复核）**：
         `SafeField` 这个函数在源码里已经不存在；`kEsc` 表里 `|`→`%7C`，写侧 `EscField`、
         读侧 `UnescField`（先按 `|` 切字段再解码，顺序也对）。证据：`tests/cfgtest.c:167`
         第 7 组、`tests/e2e.ps1:116` 场景 1（真二进制磁盘往返）。
         这条在清单上挂了三十来轮，R71 差点照着它再"修"一遍——**待办项也会过期，开工前先复核**。
      3. ~~`HookThread` 顺序与注释相反~~ → R38 已修（不变量 26b）
      4. `SnapStep` 失败路径（低）：`SnapSave` 的 `HeapAlloc` 失败时旧状态已应用、
         新状态丢失，Ctrl+Y 静默无效；`UndoPush` 同理（破坏性操作照做但不压栈，
         Ctrl+Z 会跳过一次）。二者都是有意的降级，只差一条回执。

- [ ] R8 设置页四件套：**已评估，结论是不做表驱动**（ADR-008）——七个控件异构，
      表只会把 `switch` 变「表 + 解释器 + 函数指针」。已落地可执行的那半：不变量 10
      双向卡「建了没行为 / 行为没控件」，漏 `case` 当场红。剩`DrawSettingsItem`
      与 `RefreshSettings` 的人工对齐（无非同构关系可推，参见 ADR-008）

- [x] ~~两个对话框的标签列宽 `S_(100)`/`S_(96)` 差 4px~~ → R66 已合：`DLG_LABEL_W S_(100)`
      两处共用（ADR-053）。实测设置页最长标签「格子大小:」在 125% 下约 65px，96 的
      列宽本来就余 31px 以上——本来就没有「哪个对」可争，合掉比记理由干净。
- [x] ~~模态框行首内边距 `S_(10)` 与设置页 `S_(16)` 差 6px~~ → R66 已定案：**不统一，
      但各自有名字**。模态框 1–2 行要紧凑（`DLG_PAD_TOP`），设置页 8 行要呼吸
      （`SET_PAD_TOP`），差 6px 是可辨的疏密差；顺手把设置页那个孤立的按钮间距
      `S_(10)` 并回 `DLG_GAP_BTN`（那 2px 才是真没理由的）。真机截图对比过：
      125% 下设置页 675x536，标签右缘 x≈122→126、控件列 x≈136→140，无剪字、无顶栏。

## 已核实并关闭（不形成重构）

- **输入法（R71 实测，未形成改动）**：`WndProc` 里 `case WM_IME_SETCONTEXT: return 0;` 看起来
  像是「把输入法挡在门外」（很多全屏游戏就是这么禁 IME 的），怀疑会让中文输入法下**搜索框
  什么都打不进去**。用真二进制实测（`tmp/ime.ps1`、`tmp/ime2.ps1`，都不入库）：
  线程 HKL=0x08040804（简体中文）、面板确实前台、`SendInput` 打 `zu`，**改前改后都是
  标题区 8.33% / 格子区 10.53% 的差异**（= 字进了过滤框、视图跟着缩），改前改后逐项相同。
  漏判的教训：`ImmGetContext` 跨线程调用**恒返回 0**，不能拿它当"没有输入法上下文"的证据；
  一度据此写成"中文输入法下完全打不进字"，A/B 一验就翻案（中途的 0.00% 是 IME 处于
  组字态、候选窗不可见导致的，与 `return 0` 无关）。
  结论：这个 `return 0` 只挡 IME 自己的候选/组字窗，不挡按键；按"没坏就不动"留下，
  并在源码那行注明实测数字，免得下一轮再照着"像是 bug"改一遍。
  人工复核（30 秒）：切微软拼音 → 唤出面板 → 打 `weixin`，看候选窗是否出现、空格上屏后
  过滤框里是「微信」还是 `weixin`。

- 键盘翻页步长：`int page = g_slots / g_cols * g_cols;` 加一道 `if (page < g_cols)`
  兜底——但 `g_slots` 恒等于 `g_cols * Rows()` 且 `Rows()` 保底为 1，这条式子
  永远返回 `g_slots`，兜底也永不触发。已直接写成 `page = g_slots` 并去掉兜底
  （不是行为变更，是把一条永远成立的重算换成语义名字）。

- R9 图标解析链：`IconFor` 是决策树（虚拟项/网络/目录/lnk/普通文件），
  `IconFromDefaultKey` 是供 `AssocIcon`/`FolderIcon` 复用的注册表取图子程序，
  两者是上下层调用不是平行实现——没有可删的重复逻辑
- R10 仓库卫生：`tmp_build.log` 已删；README 的体积/行数声明已核对——写「约 6500 行、
  约 95 KB」，实测 6510 行 / 96256 B（94 KB），无需改
- `g_*` 写侧归属：Ponytail 视角下没有对应缺陷。真实缺口是「谁写它/改它去哪改」，
  已由 `ARCHITECTURE.md` 3.1 节 + 不变量 8 覆盖；写入方逐条建表只有审计价值，
  改动成本与漂移风险大于收益
- `s_*` 段私有的机器校验：需要逐函数解析作用域，成本高且与 3.1 节重叠，不做

## 待确认（需产品决策，先记录不动）

- [ ] **合并前清理历史**：`kbdump1.bmp` / `kbdump2.bmp`（各 1.3MB）/ `parsefuzz.ini`
      在 `19b6d00` 被 `git add -A` 扫进仓库，已用 `git rm` 从 HEAD 移除并加进 `.gitignore`，
      但 blobs 还在本分支历史里。分支未推送过，合并前用一次 `git filter-branch
      --index-filter 'git rm -rc --cached --ignore-unmatch kbdump1.bmp kbdump2.bmp parsefuzz.ini'`
      抹掉更干净（代价：所有 commit 哈希会变，文档里引用的短哈希要同步改）。净赚 2.7MB。
      不做也不影响功能，只是仓库永久胖 2.7MB。

- [ ] 自定义主题只暴露 7 个核心色，其余 9 色按基色派生。是否要暴露全部 16 色？
- [ ] 是否对外提供「导出/导入配置」？（会引入新的文件契约与校验面）

## 已完成

- [x] **R18 配置行长度上限归一 + 最长字段往返门**。`LINE_MAX=1200` /
      `LINE_BYTES=LINE_MAX*3+1`：写包行缓冲、冲盘余量 3600、读包行缓冲 4096、
      LoadConfig 行缓冲 1200 是同一规则的四个副本（只靠注释约束，调大字段上限
      就静默截断字段 = 数据丢失）。cfgtest 新增第 6 项：四字段全填到结构体上限
      且全中文的往返；变异验证（LINE_MAX→400 立刻红）。
- [x] **`LazyProc`**：comdlg32 延迟加载（LoadLibrary+GetProcAddress+缓存）
      两份逐字相同合并为一处，含「为何不用 /DELAYLOAD」的注释也只留一份。
- [x] **R17 纵向几何四个入口**。`RowPitch()` / `RowTop(row)` / `RowAt(y)` /
      `HitCol(p)`：行距（`g_cell+g_gap`，原 12 处裸算式）、行顶（原 4 处）、
      行号反函数、`SlotAt`/`CellAt` 共用的命中开头（区域判断 + 列估计 + 余数
      摊平校正，原两份逐字相同）。`WHEEL_ROWS=3` 替掉滚轮里的裸 3。体积不变。
- [x] **P8 网格几何属性**（`tests/proptest.c`）：列缘递增/末列冲齐、ColSnap 不错列、
      可见格中心 ↔ CellAt/SlotAt 同答、空隙不命中、任意点两者一致、ScrollMax 是
      行距整数倍。1840 组参数；变异验证过（给 ColX 加 1px 漂移立刻变红）。
- [x] **R16 界面设计 token 归一 + 四角描边修复**（ADR-016）。`TITLEBAR_H` /
      `WIN_RADIUS` / `HEARTBEAT_MS` 三个宏，替换主窗与两个对话框各写一份的
      `S_(34)`、描边 14 / 裁剪区 10 的分叉（四角 1px 描边被裁）、五处 `120`；
      网格标签带改成 `lblH + lblBot` 单处派生。反例（`S_(2)/S_(3)/S_(4)/S_(20)`
      同值不同义）写进 ADR，一律不归并。
- [x] **发现工具入库**：`docs/fnsizes.ps1`（276 函数 5161 行，最大 119 行）、
      `docs/callmap.ps1`（814 条调用边、47 条经前置声明的反向依赖）。原先
      `fnsizes` 只在 `tmp/` 里且已被删，`callmap` 在 `tmp/` 里不入库。
- [x] **R15 反向依赖收口：新增「跨段契约」段 + 不变量 13**（ADR-014）。前置声明
      原先散在状态段尾与 `CommitSettings` 上方两处；现集中为新第 5 段（L0，43 段），
      不变量 13 只允许 `static ...(...);` 出现在那里（负向实测：在别处插一行即
      `FAIL ... L2419 static void Stray(void);`）。顺带查了一遍真实依赖：用
      `docs/callmap.ps1` 抽 276 个函数 / 814 条调用边，除了这些前置声明，没有一条
      「前面的段调后面的段」的隐式边——代码顺序即依赖顺序的说法现在是结构上成立的。
- [x] **R14 域归一：每个域一个钳制函数/合法域谓词**（ADR-013）。不透明度 `30..100`
      原先五处各写一遍比较式（ini 读取、设置页步进、两个按钮可用态、外观对话框校验
      连提示文案），现全部走 `ClampOpacity()` + `OPACITY_MIN/MAX`；唤醒快捷键的合法性
      原先在 `LoadConfig` 与 `CapProc` 各写一遍且口径不同（捕获框挡 Win/CapsLock，
      ini 不挡——能被读进来却注册必失败，表现为按了唤不醒），现统一为
      `HotkeyOk(mods, vk)`。新增行为门禁 `tests/hotkeytest.c`：钉住四个拒绝分支
      （无 Ctrl/Alt、混入其它修饰位、键本身是修饰键、越界 vk），负向实测——把
      掩码改成只剩 `MOD_CONTROL` 即 `FAIL hotkeytest (rc=1)`。体积 96256 B
      （+512，两个小函数 + 一个探针）；不变量 1–11 与 12 个探针全绿。

- [x] **注册表 Run 值：信任边界上解析成纯函数 `RegValueToPath()`**（ADR-011）。
      `QueryAutostart` 原先直接信任 `RegQueryValueExW`：类型不看、长度不看、
      没带结尾 0 也不看，只看 `pathOut[0]` 非零。Run 键是任何程序都能写的
      外来输入，于是一个 `REG_DWORD` 或半截 `REG_SZ` 会变成「读到了路径」，
      被拿去跟自身 exe 比对、甚至进命令行。
      改法：把「不可信字节 → 已校验路径」抽成纯函数（认 `REG_SZ`/`REG_EXPAND_SZ`、
      认整数字节、缺 NUL 就补、装不下就不猜），注册表管道只剩六行；
      边界全部可测——`tests/regpathtest.c` 十个案例（含同一缓冲柱、偶字节、
      完整不带 0、越界不猜）。负向实测：抹掉类型检查即红。

- [x] **自身 exe 路径：`SelfPath()` 归一 + 不变量 3b**。四处各写一遍
      `GetModuleFileNameW`（`IniPath`、`SetAutostart`、`CheckAutostart`、`CrashFilter`），
      而且只有两处记得它的坑：超长时 API **不写结尾 0**（另两处置信了）。
      现归一到 `SelfPath(WCHAR out[MAX_PATH])`，查询 + 封口一处做。
      防回归：不变量 3b 要求 `GetModuleFileNameW` 全库只出现 1 次（实测再手写一处即红）。
      这是不变量 3「禁用原语」的同一机制：不仅禁清单里的名字，还禁重复实现一个已有符号。

- [x] **撤销快照：宽度派生 + 不变量 11 + `tests/undotest.c`**（ADR-010）。
      真正的问题不在「重复」而在 SSOT：`UndoPush` 的算长、`UndoPush` 的写、
      `UndoPop` 的读三处各自写死 `96 / MAX_PATH*2 / 192*2 / 96*2`（byte 数），
      而字宽的真源头是 `Item`/`Group` 的字段声明。谁改一次字段尺寸，三处不报错、
      静静错位；而且 `UndoSnap.size` 写了从来没人读（死状态）。
      改法：`SZ_ITEM_NAME/PATH/ARGS/TIP`、`SZ_GROUP_NAME` 全部 `(int)sizeof(...)`
      派生，三处共用；删掉死字段。
      防回归分两层：不变量 11 静态比对两侧的宽度名序列（含算长表达式是否覆盖每种
      宽度——分配短一截就是堆越界）；`tests/undotest.c` 管字段级往返保真（满宽文本、
      空槽 `has=0` 分支、LIFO 两层、深度上限）。四个负向测试实测：读侧宽度错位→不变量红，
      算长漏字段→不变量红，读侧写错槽→探针红并报「参数没还原 / 提示没还原」。
      已知拓不到的一类：单侧宽度写**小**时 UndoPop 的 `ZeroMemory` 会把尾巴补 0，
      往返仍然正确——真正危险的是写大（堆越界），靠不变量 11 卡。已写进探针头。
      顺带修 `tests/cfgtest.c` 两处 `wcpy(name, 96, ...)`：`name` 是 `WCHAR[48]`，
      cch 应为 48。现在是短文本才没出事，而探针是 agent 拄的模板，错模板会被照拄。

- [x] **启动冒烟入库**（`tests/smoke.ps1`）。`AppMain` 是唯一没有探针覆盖的可执行路径，
      而它刚被 `WakeExistingInstance` 合并改过。脚本把 exe 复制到临时目录再跑（配置写在
      exe 同目录，不能碰仓库里的开发用 ini），断言：首个实例活着、第二个 8 秒内以 rc=0
      退出、并存实例数恰为 1。本机实测绿。CI 不跑（需要能建窗口的会话，且桌面会话里的
      互斥体是每会话一个）。
- [x] **小段重复四归一**（本轮，`f8eb3af`/`3986370`/`0a4d6ee`）。用新工具
      `docs/seqdup.ps1`（3 语句序列在 >=3 个函数里重现）扫全文件，四例全部收掉：
      - `CreateCenteredPopup`：模态小窗（`RunModal`）与常驻设置页各写一遍「宿主居中
        建窗 + 14px 圆角裁剪」，现在只写一遍，两处只差建完做什么；
      - `WakeExistingInstance`：启动路径两处「找旧窗 + 转前台权 + 发唤醒」；
        顺带把「为何两道单实例判定」写清（互斥体权威，窗口搜索兜底旧版本进程）；
      - `WorkAreaAt`：五处手填 `MONITORINFO` + `GetMonitorInfoW` + 取 `rcWork`
        （含 LL 鼠标钩子里的触边唤出）；
      - `LowW`：三处 ASCII 大小写折叠拷贝（`SameTextI`/`FindTextI`/`MakeRelative`）；
      - `DropAllIcons`：四处「遍历丢图标缓存」。体积 96256 → 95744 B。
      两例看过但**不归一**（Deletion Test 不通过）：
      `wr.right = wr.left + w; wr.bottom = wr.top + h; FitRectToWorkArea(...)` 三处——
      当时判定为「只是重命名两行赋值」，带着缺陷在用：SettleDocked 得写一行
      「宽度归一」解释为什么先摆 right/bottom。**R32 推翻了该结论**——要改的是
      `FitRectToWorkArea` 的契约（in/out 矩形 → 返回唯一矩形），不是那两行赋值；
      `g_dragging=FALSE; g_dropCell=-1; g_dropIn=FALSE` 两处——两处的 `g_pressCell`
      处置不同（一处在 `UndoPop` 前后须保存/恢复），合一个入口反而遮住差异；
      键盘导航的 Home/End/Page 分支与方向键分支共享末尾三行「置悬停」——但两者的越界
      语义不同（翻页夹到边界，方向键越界直接返回不重绘），合并要把差异写进条件式，
      比三行重复更难读。
- [x] **R8 评估 + 不变量 10**（ADR-008）。扫描设置页四条路径的 13 个自绘控件：
      建/画/行为/读数各一套，但七行语义各异（预设重绘、模态取色、系统状态、
      ±5 钳制、±4 与滚轮同路径、五选一、热键回滚），表驱动不减少总复杂度 →
      不抽表，改为机器校验：`CreateSettingsPage` 的 `SettingsBtn` id 集 ==
      `HandleSettingsCommand` 的 `case` 集（双向，`IDS_DOCK_OFF + i` 展开五个，
      `DLG_CANCEL` 是对话框自己的关闭不算设置项）。负向测试：删一行
      `case IDS_GRIDLINES:`，立即报「建了但没行为」。
- [x] **ADR 断链修复**：BACKLOG 引用了 ADR-007，而 `DECISIONS.md` 只有 001–006。
      补齐 ADR-007（绘制/悬停/撤销归一，从 `ead4e37` 回推）、ADR-008（本轮）、
      ADR-009（行为门禁入库）。决策记录被引用却不存在 = SSOT 漏洞。
- [x] **托盘提示行为门禁：`tests/traytiptest.c`**。R11 把 `BuildTrayTip` 收成纯函数
      后它仍只靠真鼠标悬停截图覆盖（`tmp/traytip4.exe`），CI 跑不了。新探针直接摆
      `g_groups/g_curGroup/g_pinned/g_autostart` 四个输入，断言无组名、组名嵌括号、
      置顶在前自启在后的固定顺序、越界组下标当空、以及 `cch` 很小时的截断安全
      （cch 内必留 NUL、cch 外哨兵不动）。负向测试：把分隔符改成 ` — 置顶X`，
      门禁如期 `FAIL traytiptest (rc=1)`。
- [x] **行为门禁入库：`tests/` + `tests/run.ps1`，CI 同名调用**。此前 8 个纯函数
      探针（`nametest searchtest cfgtest rdlinetest libtest fmtfmt parsefuzz proptest`）
      只存在本机 `tmp/`（不入库），换机器/换 agent 就拿不到门禁——「Enforceable
      Architecture」因此只剩 CI 那半截。现在探针入库，`tests/run.ps1` 负责找 MSVC
      （PATH 上的 cl → 各盘 `Program Files` 下的 vcvars64/vsdevcmd）并逐个编译跑，
      失败打印探针输出并 `exit 1`；CI 在 invariants 之后调同一条命令。负向测试：
      故意把 `nametest` 的比较改成恒 0，门禁如期 `FAIL nametest (rc=1)`。
- [x] **R11 `SyncAndSave()` 协议：8 处调用点逐个核对**。结论：视图侧
      （`ViewDirty`/`ClampScroll`）无遗漏（粘贴、槽位操作、格子属性、撤销、
      分组重排都先置脏再收尾）。但发现真 bug：**托盘提示是派生视图却没进收尾**——
      `MoveGroup`、分组改名/删组/新建都会改 `g_curGroup` 或组名，悬停提示却
      还写着旧组名。修法：`UpdateTrayTip()` 并入 `SyncAndSave()`（删掉
      `UndoPop` 里那行显式调用），并在 `UpdateTrayTip` 里文本未变就提前返回，
      免得每次粘贴都去敲 shell。`ARCHITECTURE.md` 状态所有权表新增
      `g_nid.szTip` 行说明它是派生视图。体积 96256B 不变。
- [x] **R3+R6+R7 绘制/悬停/撤销回执归一**（ADR-007）。悬停刷新收敛到
      `RefreshHoverSpots()`；绘制与菜单各自留下单一入口；`UndoCmd()` 收掉
      格子菜单/标题菜单/Ctrl+Z 三处内联的「UndoPop + FlashMsg」序列。
      体积 96256B 不变；invariants 1–9 全绿。
- [x] **状态清单与契约名入机器校验**（本轮）。`ARCHITECTURE.md` 3.1 节列出
      全部 116 个跨段 `g_*` 及其声明段；不变量 8 双向比对代码与表（未登记 /
      已删名字都会红），不变量 9 校验 §2 契约列里每个名字真实存在。两条均已
      用改坏副本实测能报出具体名字。同时收口声明段：`g_once` 移入状态段、
      删 `TrayBalloon` 重复前置声明、`SyncAndSave` 去掉会腐烂的「六处」计数。
- [x] **R1+R2 调色板/主题 SSOT**（ADR-002/003）。删掉的平行实现：`PaletteField()`
      的 16 支 if 链、`SaveConfig()` 的 16 行 `FmtLine`、`DlgResetColors()` 的 7 色
      数组、`ShowAppearanceDialog()` 的 8 个 `DlgField`+8 支解析链+9 行派生色赋值、
      `SetThemePreset()` 与 `DlgResetColors()` 两份预设硬编码。新增 `kPalKeys[]`、
      `PresetPalette()`、`PaletteDerive()`、`CommitSettings()`。防回归：不变量 7
      （`Palette` 字段集 == `kPalKeys` 键集）。验证：体积 94720B 不变；
      `cfgtest/parsefuzz/proptest/searchtest/nametest/libtest/fmtfmt/rdlinetest` 全绿。
- [x] **R4+R5 分段表与不变量脚本化**（ADR-006）。42 个段名归一（去括号噪音、
      拆分同名段、补 `程序入口`/`无 CRT 入口`），`docs/ARCHITECTURE.md` 第 2 节成为
      唯一分段事实源；`docs/invariants.ps1` 含 1–7 条不变量（含新的分段表检查 6 与
      调色板检查 7），CI 只调用它。防回归：不变量 6 已实测（改一个段名即红，且报出
      第几段、两边各叫什么）。

## 收敛结论（2026-02，当轮收尾时的稳态）

下一步想接着做，只能从这三个口进：

1. **待确认的两条**（自定义主题是否暴露全 16 色、是否做配置导出/导入）——需产品
   决策，不是重构能定的；
2. **设置页 `DrawSettingsItem`/`RefreshSettings` 的人工对齐**——没有机器可推的同构
   关系（ADR-008 已说明为何不表驱动），只能改的时候看；
3. **新扫描的口子**：本轮扫了「落盘点（22 处，ADR-005 已定为立即写）」「用户可见
   字面量重复（≥ 3 次的全是 Win32 类名/格式串，无重复文案）」「错误提示通道
   （`MessageBoxW` 0 处，全部走 `FlashMsg`）」——这三个方向已见底，不必重扫。

还值得盯的只剩随时间变质的量：体积红线（当前 96256/100000）、`g_*` 总数（116）、
`tests/` 探针覆盖到哪个函数。这三个都被不变量或清单锁住，漂了会红。

## 已知风险

- 单文件：两人同时改同一段必冲突。缓解 = 分段边界 + 段内聚 + 不变量脚本。
- `tests/`（入库，纯函数探针）与 `tmp/`（不入库，真机键鼠/截图探针）是两层，
  不要混：CI 只能跑前者；后者换机器需从主工作树同步，它验证的是交互，不靠 CI 守。

## R20 · 拖放落点判定归一（ADR-020）

- 区域判据收进 \InSidebar\/\InGridArea\/\DropGroupAt\（布局段），落点刷新收进
  \SetDropCell\/\SetDropGroup\（失效段），落组目标 \g_dragToGrp\+\g_oleGrp\ 合并为 \g_dropGrp\。
- 删掉 \OleUpdateOver\ 里的 \if (ng < 0) ng = -1;\（对 \GroupAt\ 返回值再钳一次的废话）。
- 不变量 15：布局段外禁止手写 \p.x ? g_sideW\（合成串自测过）。体积 95232 B 不变。
## R21-R22 · 定时器/钩子回调按职责拆分；.lnk 字符串截取归一

- `OnTimer` 的 TIMER_HIDE 分支（45 行隐藏策略）搬成 `StepHeartbeat(h, setOpen)`，落在
  显示/隐藏段（`StepFade` 旁）；`MouseProc` 的四个动作拆成 `HookButtonDown` / `HookDragWake`
  / `HookEdgeWake` / `HookWheel`，回调本体只剩分发。两者都是 100+ 行的多职责函数，
  改一个特性得在一堆别的特性里找位置。
- `ParseLnkBuf` 里「把缓冲里的一段字符串截进定长字段」原本有六份手写实现（StringData
  的 U/A 两份、LocalBasePath 的 U/A、CommonPathSuffix 的 U/A），钳制与收尾 NUL 的写法
  各不相同；收进 `LnkPutW`/`LnkPutA`（遇 NUL 即停 → 规范含尾 NUL 与 WScript 不含两种
  写法通吃）。函数从 119 行降到 88 行。
- 顺带被不变量 11 抓了一次：新函数容量实参写成 `MAX_PATH` 字面量 → 红，改
  `ACNT(li->target)`（容量必须从数组派生）。体积 95232 B 不变，12 探针（含 parsefuzz /
  proptest 的 .lnk 页保护模糊）全绿。
## R23 · "'|' 切一刀"成为工具段唯一实现（ADR-022）

- 设置页有个 `SplitHint`（"Ctrl+Alt+F|点击修改" 拆主文案与提示），配置段 LoadConfig
  为了拆 `名|路径|组|参数|提示` 又手写了一遍 8 行字段游走。同一语义两处实现，且配置
  那份不能复用设置页那份——后者定义在更后面的段。
- 收成工具段的 `SplitField`（NUL 掉分隔符、返回后半段），配置段改成三行游走
  （`while (nf < 5 && (f[nf] = SplitField(f[nf - 1]))) nf++`），设置页两处调用换名。
  工具段在 L1，配置段/设置页都在其下，不需要跨段前置声明。
- LoadConfig 107→101 行，12 探针 + 不变量全绿，体积 95232 B 不变。
## R24 · 单行文字绘制收成 DrawText1 + 不变量 15（ADR-023）

- 「选字体 + 透明底 + DT_VCENTER|DT_SINGLELINE|DT_NOPREFIX + 文字色」这四件套在
  12 处各写一遍：绘制（DrawCard）、标题栏按钮图形（DrawGearGlyph）、侧栏分组行、
  标题栏文案（三路分支各一份）、设置页四种自绘项、对话框标题与按钮、热键捕获框
  （三行）。漏一件就是白底方块或文字换行，而且字体靠「上一段选好了没」的隐式约定。
- 收成绘制段的 `DrawText1(dc, font, r, txt, col, flags)`（恒定透明 + 垂直居中 +
  单行 + 不改 & 前缀，调用方只补对齐与省略号），同时删掉设置页的 `DrawCenteredText`
  （它就是这一个特例）。带「量宽再画」与「每格一次 SelectObject 不值得」的两处保留
  手写，并就近标注「例外：」。
- 新增不变量 15：`SetBkMode(dc, TRANSPARENT)` / `DT_VCENTER` 只许出现在 `DrawText1`
  里，或出现在含「例外：」注释的 15 行内；`DrawCenteredText` 重现即红（禁止新旧并存）。
- 体积 95232 → 94720 B（−512，删的是重复样板），12 探针全绿。
## R25 · 不变量清单的编号与实现对齐（SSOT 收敛）

- `docs/ARCHITECTURE.md` 第 4 节的编号清单与 `docs/invariants.ps1` 里的 `# N` 注释
  早已错位：脚本里「容量参数」（文档 12）编号写着 3c、「前置声明」（文档 13）写着 12、
  「单行文字」（文档 15）写着 16；而脚本的「区域判据」在文档里根本没有条目。
  清单是给人读的 SSOT，实现是给机器跑的 SSOT，两份编号对不上时，看到红字的人得
  先翻译一遍才知道说的是哪条。
- 逐条对齐：脚本 3c→12、12→13（含 12b→13b）、16→15、15→16；文档补上第 16 条
  「区域判据单一来源」（这条从 R20 起就在跑，只是没写进清单）。
## R26 · 窗口不透明度收成 ApplyAlpha + 拖放解锁单出口（不变量 17）

- `SetLayeredWindowAttributes` 原来有六处手写：淡入步进、淡出步进、起淡、主题落地、
  建窗、拖放稳住面板。其中两处各自算一遍 `AlphaMax()`，于是 `OnCreate` 把窗口写成
  满不透明、而状态 `g_alpha` 还是 0 —— 这种「两个所有者」的不一致一直没人发现。
- 收成显示段的 `ApplyAlpha()`（`g_alpha` 是唯一所有者），六处改调它；`OnCreate`
  顺带把状态也对齐成 `AlphaMax()`。
- `HandleShellIdList` 的两个 `GlobalUnlock` 合成一处：锁/解一对，新增分支时不会
  漏解（漏解就是整块 HGLOBAL 泄漏）。
- 新增不变量 17：`SetLayeredWindowAttributes` 只许出现在 `ApplyAlpha` 里。
### R27-R28 · 菜单命令与错误处理收敛（2026-02-xx）

- **R27 `RunCommand`**：托盘/标题栏菜单与外发 `WM_COMMAND` 两条消费路径合并成一张
  `IDM_* → 动作` 表（五位与 IDM_EXIT 同源）。此前托盘菜单与窗口消息各写一遍开关，
  改一处漏一处就会让"菜单点了没反应"。体积持平。
- **R28 错误处理巡检（无改动，留档）**：`StringCch*`/`wcscpy`/`sprintf` 已全部退场
  （只剩注释提到它们）；15 处 `memcpy` 全部按派生尺寸调用（快照段由 `SZ_*` 算长、
  PIDL 两段拼接有对齐处理）；`WriteFile`/`ReadFile`/`MoveFileEx`/`RegSetValueEx` 的
  返回值全部检查，INI 走"临时文件 + 原子换名"。**结论：错误处理面没有待收敛项。**

### R29 · 撤销/重做 + Win11 边框 + 失效项体检（2026-02-xx）

- **撤销加重做（ADR-024，`13b6a4e`）**：`SnapStep` 一个函数服务两个方向；
  `Ctrl+Y` / 菜单「重做」只在真撤销过之后出现。
- **Win11 边框（`a02a2b3`）**：暗色标题栏 + 圆角走 `DwmSetWindowAttribute`，
  未导出符号靠 `GetProcAddress` 兜底（Win10 上不崩）。
- **失效项体检（`cd8ab57`）**：托盘菜单「清理失效项」直接调
  `PruneInvalidItems`——与启动修剪同一套判定（U 盘/网络路径跳过），回执用托盘
  气球（面板隐藏时 `FlashMsg` 看不见）。删除可撤销，不弹确认框。

## R27 · 决策记录断链收口 + ADR 引用检查（不变量 19）

- **发现**：`BACKLOG.md` 引用了 ADR-023（DrawText1）与 ADR-024（撤销/重做），
  `docs/DECISIONS.md` 只到 ADR-022——第二轮踩同一个坑（上一次是 ADR-007）。
  决策记录被引用却不存在 = 后来者读不到「为什么」，只能重新猜。
- **补齐**：ADR-023 / ADR-024 / ADR-025（失效项体检复用启动清理），每条都写
  背景、决策、代价、拒绝的替代方案。
- **防回归（不变量 19）**：`BACKLOG.md` / `ARCHITECTURE.md` / README 里出现的每个
  `ADR-NNN` 必须在 `DECISIONS.md` 有 `## ADR-NNN` 定义，否则 CI 红并指出文件行号。
- **顺带结构修复**：`ARCHITECTURE.md` 的不变量 17 之前被追加到文件末尾（落在
  第 5 节扩展手册之后），列表 1..16 断了——已归位成 1..18，并补上 19。
  这类「列表中间缺一条、尾巴多一条」肉眼很难发现，值得警觉。

## R28 · 唤醒收尾归一 `ShowPanel` + 不变量 20

- **发现**：面板有 4 条唤醒路径（热键 `ShowLauncher`、贴边 `ShowDocked`、拖放兜底
  `DragSteadyShow`、钩子 `WM_APP_DRAGWAKE`），每条末尾都手写同一串
  `ShowWindow + StartFadeIn + SetTimer(TIMER_HIDE, HEARTBEAT_MS)`，只差 show 命令
  （SW_SHOW / SW_SHOWNOACTIVATE / SW_SHOWNA，三种差异都有理由）。少写一处就是
  「面板弹出来了，但隐藏心跳没重启，三秒后自己消失」——最难复现的那种。
- **归一**：`ShowPanel(cmd, activate)` 收下全部收尾；`activate` 取代热键路径里显式的
  `ForceForeground`。四条路径各剩一行，show 命令的差异留在调用处就近注明。
- **防回归（不变量 20）**：带显示命令的 `ShowWindow(g_hwnd, …)` 与 `StartFadeIn()`
  只许出现在 `ShowPanel` 体内；`SW_HIDE` 例外（隐藏另有出口）。
  反向验证过：注入一行直呼即红并报行号，恢复即绿。
- **顺带**：`ForceForeground` 的调用点从 4 处降到 1 处（`ShowPanel` 内），
  前台抢占策略从此只有一处可改。

## R29 · 删掉 CI 里与不变量 1 重复的 dumpbin 步骤；README 补齐三道门

- **重复**：`.github/workflows/build.yml` 的 `Assert no CRT dll in the import table`
  跑 `dumpbin /dependents` 再正则匹配 CRT——紧跟其后的 `docs/invariants.ps1`
  不变量 1 已经用 dumpbin 严格比对「导入表恰好 7 个系统 DLL」，是前者的超集。
  两道门重叠的坏处不止是慢：它让「CI 有本地没有的检查」成为可能，而这套门禁的
  前提恰恰是「本地跑的 == CI 跑的」（ADR-006/ADR-009/ADR-015 一脉）。
- **删除**：整段 CI 步骤 + 其内联脚本；不变量 1 是唯一判据。
- **补文档**：README 只有 `pwsh -File build.ps1` 一行，没提两个门禁脚本——新来的
  agent 读完 README 不知道本地该跑到哪算绿。现在「构建」节直接列出三道门，并写明
  CI 跑的就是这三条、没有 CI 专有检查。

## R30 · 不变量 21：清单与实现必须同步

- **背景**：不变量 17 曾被追加到 `ARCHITECTURE.md` 末尾（落在第 5 节之后），文档
  列表停在 1..16，而脚本里照样有这条检查——读者读文档永远看不到它。这类漂移
  靠人眼几乎不可能发现。
- **做法**：不变量 21 双向比对 `ARCHITECTURE.md` 第 4 节的编号列表与本文件里
  `# <n>` 形式的检查编号；任一边多出来就红，并说明是「实现了没写文档」还是
  「写了文档没实现」。反向验证过（临时加一条 `# 99` 即红）。
- **边界**：只比编号集合，不比措辞——措辞对齐仍靠评审，硬比会变成维护两份文案。

- **盘符可检查性的两套规则是刻意的**：`PathCheckable` 允许 `FIXED/REMOVABLE/CDROM`
  （判断「这个卷当前挂着吗」——图标加载用它，U 盘插着就该取图），而
  `PruneInvalidItems` 再收紧到 `DRIVE_FIXED`（判断「删掉这条能不能找回」——
  U 盘/光盘没插时盘符还在、文件"不存在"，按失效删掉就是数据丢失）。
  两者意图不同，不合并成一个带 flag 的函数；两处各有一段注释写明理由。

## R26 · 命名 SSOT：术语表 + Py/Pin 消歧 + 不变量 22（ADR-026）

- **病灶**：`Pin*` 同时指两件事——`PinInitial`/`PinMapInit`/`g_pinMap` 是拼音首字母，
  `g_pinned`/`BTN_PIN`/`DrawPinGlyph` 是置顶。同一前缀两个语义，读代码得靠猜，
  Agent 更容易顺着错的那一套再写一个新函数（平行实现的入口）。另外全仓 300 个函数
  没有一个「概念 → 标识符」的对照，新人/新 Agent 每遇到一个概念都要重新命名一次。
- **做法**：拼音三件套改为 `PyInitial`/`PyMapInit`/`g_pyMap`（`PINYIN_GROUPS` 本来
  就写全了，缩写只有这三处），并同步 ARCHITECTURE 第 2/3.1 节（不变量 8/9 会逼你）；
  新建 `docs/GLOSSARY.md` 作为命名 SSOT：概念 → 权威标识符 → 住哪段 → 禁用同义词，
  收录 24 个易撞名的核心概念（空位 vs 槽位数、卡片 vs 托盘 tip、面板 vs Palette.panel、
  唤醒 vs 显示、修剪 vs 体检…），并单独记下两处「跨域同名不算冲突」。
- **防回归**：不变量 22 要求术语表反引号里的标识符必须在代码里存在——术语表写成
  幻觉就会引着后来者造平行实现。反向验证过（塞一个 `NoSuchIdentifierXYZ` 即红）。
  文档侧同步：ARCHITECTURE 开头与第 5 节扩展手册各指一次术语表。
- **边界**：不检查「调用方是否用了权威词」——同义词出现在注释/局部变量里无法可靠
  判定，硬查误报会把门禁变成噪音源。术语表靠评审引用，只把「幻觉」做成硬约束。

## R31 · 门禁自检（canary）+ 不变量 11/12/19 收紧（ADR-027）

- **病灶**：22 条不变量全是正则。它们会因一次完全无关的改动静默失效（段名改词、
  函数改签名、表格微调），而失效的样子和通过一模一样：`all hold`。本仓已吃过两次：
  不变量 17 被追加到文件末尾、`Pin*` 双语义靠人眼从没发现。另外三处「门禁看起来在
  防、实际防不住」：不变量 11 两端同时改写成字面量 `4` 仍然「同构」（尺寸真源头从
  `sizeof` 退化）；不变量 12 只管 `wcpy/wfmt` 一类，`memcpy` 的字节数位裸写 `48` 不红；
  不变量 19 只查引用存在，同号两条 ADR 也算绿（ADR-021/024 就是这么并存到现在的）。
- **做法**：新增 `docs/canary.ps1`：把仓拷到临时目录，对每条不变量只向副本种一颗
  必炸的雷（换 `SZ_*`、传字面量容量、给 `memcpy` 裸字面量、重复 ADR 号…），跑
  `invariants.ps1 -Root 副本`，**必须**对应编号变红且理由是期望的那条；当前 24 颗雷。
  雷永不落在工作区（早先「改完再还原」的写法，一个 `| Select -First 1` 就能把进程
  杀掉，工作区带着假话继续演化）。`-Only` 一条都没选中时自己也报红（同一个假绿陷阱
  换了地方）。CI 在 invariants 之后立刻跑同一命令。`invariants.ps1` 新增 `-Root`。
- **收口**：ADR-021 并进 ADR-024（同一个决策的两份记录，旧那份还停在四参 `SnapStep`）
  留墓碑不重编，引用不断；`BACKLOG` R21-R22 标题上的 `（ADR-021）` 指向错了话题，去掉。
  不变量 19 加「一号一条」，ARCHITECTURE 对应条目写清墓碑规矩。
- **验证**：build 96256 B；invariants all hold；13 个探针绿；canary 24/24。负向自测：
  `-Only zzz` 红、重复 ADR 号红、裸 `memcpy` 尺寸红。

## R32 · 定位路径的矩形只有一个来源（`FitRectToWorkArea` 改契约）

- **病灶**：`FitRectToWorkArea(RECT *wr, const RECT *wa)` 是 in/out，于是**每个**调用方
  都得先把 `wr.right/wr.bottom` 自己摆好（`wr.right = wr.left + w; wr.bottom = wr.top + h;`），
  函数体开头再把宽高读回来。这个形状让「矩形字段」在调用方与函数之间双份维护：
  `SettleDocked` 得写一行「宽度归一：下面只挪 left/top」解释为何先摆，贴完边又得
  「重算右边/下边：FitRect 按 right-left 取宽高」。更实际的是 `MoveToPoint` 的
  `SetWindowPos(..., w, h, ...)` 传的是钳制**前**的尺寸——面板大于工作区时被 FitRect
  缩小，位置按新矩形走了、尺寸没跟着走。
- **做法**：改成 `static RECT FitRectToWorkArea(RECT wa, int x, int y, int w, int h)`——
  调用方只回答「想放哪、多大」，返回唯一矩形，宽高由函数算。四条定位路径
  （`ShowDocked` / `MoveToPoint` / `ClampToWorkArea` / `SettleDocked`）全部改成
  「取当前尺寸 → 算 x/y → 一次调用 → SetWindowPos 用返回的矩形」。
- **收益**：三处 4 行「先摆 right/bottom / 后重算」连同两条解释性注释消失（净 −8 行），
  `MoveToPoint` 的尺寸漏同步一并修掉；四处调用点不再需要知道 `FitRectToWorkArea`
  内部怎么算宽高。
- **验证**：build 96256 B 不变；invariants 23 条 all hold；13 探针绿；canary 27/27。
- **防回归**：新增不变量 23（`FitRectToWorkArea` 必须是 `(RECT wa, x, y, w, h)`、
  不得出现 `&` 实参）+ canary 雷；`canary.ps1` 新增**覆盖率断言**：比对
  `invariants.ps1` 的编号集合与雷的编号集合，有检查无雷就红，除非显式写进
  `$noCanary`（当前仅二进制级的 1 与 5）。负向自测：向副本的 `invariants.ps1`
  追加一条假不变量 `# 99`，canary 当场红并点名 99。

## R33 · 唤醒前置收进 `ShowPanel`（不变量 20b）

- **病灶**：唤醒的「收尾」（显示 + 淡入 + 重启心跳）早就在 `ShowPanel` 里收口了，但唤醒
  **前置**仍是每个调用方自带：`HotkeyRetry(); WakePrune(); InitOleDrop(g_hwnd);` 在
  `ShowLauncher` / `ShowDocked` 各抄一遍，拖放兜底只抄了两条，钩子唤醒一条都没有。
  后果不是浪费，而是**某条路径漏写**：首次唤醒若由钩子或拖放触发，`InitOleDrop` 从未跑过，
  面板在可被命中时还没注册 OLE 目标——第一下发起的拖放会落在空处。
- **做法**：三条幂等前置移进 `ShowPanel`，顺序写死并注释理由（热键自愈 → 注册拖放目标 →
  失效清理最后，因为清理可能 `SaveConfig`）。五处调用点删除（`ShowLauncher` 3、
  `ShowDocked` 3、拖放兜底 2）。`ShowDocked` 里 `WorkAreaAt` 失败时 `return` 在原来的位置，
  前置已随 `ShowPanel` 后移，不会出现「算完位置才发现没注册拖放」。
- **收益**：一处漏写就 bug 的一类问题消失；四条唤醒路径的差异只剩「命令 + 是否抢前台」。
- **验证**：build 96256 B 不变；invariants 24 条 all hold；13 探针绿；canary 28/28。
- **防回归**：新增不变量 20b（`HotkeyRetry()` / `WakePrune()` / `InitOleDrop(g_hwnd)`
  只许出现在 `ShowPanel` 里）+ canary 雷；ARCHITECTURE 第 20 条同步写清前置归属。

## R34 · 「跨段契约」只放声明（不变量 13c）

- **病灶**：第 2 节自己的段头写着「前向声明：只保留使用点早于定义的函数」，但里面住着
  三段实现：`SyncAndSave`（数据收尾）、`CloseToTray`（关主窗）、`ExitApp`（退出）。
  它不是编译问题，而是**读者被误导**：想查「谁提前用上了后面的段」的人会先读到业务
  代码，然后再也不相信这一段只装契约；找「数据变更收尾在哪」的人也想不到去契约段找。
- **做法**：三处实现搬回各自归属的段——`SyncAndSave` → 条目与分组（所有调用点 L1817+
  都在它之后，连声明都不用留）、`CloseToTray` → 显示/隐藏（紧跟 `BeginHide`，调用点
  L5605/L6445 在后）、`ExitApp` → 程序入口（唯一调用方是菜单 L4947，声明留在契约段）。
  契约段因此只剩声明，`SyncAndSave`/`ExitApp` 两条声明带一行说明指向实现所在段。
- **收益**：段的承诺与内容一致；「一个概念住哪一段」的答案从「它恰好在哪儿定义」变成
  「它属于哪一段」。跨段反向依赖仍是 50 条边，没有变化（只有位置变了）。
- **验证**：build 96256 B 不变；invariants 25 条 all hold；13 探针绿；canary 29/29。
- **防回归**：不变量 13c——契约段内出现行首 `{`（函数体）即红；canary 雷在段内种一个
  `CanaryBody`；ARCHITECTURE 第 13 条写清「只装声明，不装实现」。

## R35 · 命令行容量单一来源 + `CmdLine` 唯一构造点（不变量 24）

- **病灶**：命令行容量是四个手算副本——`CreateRun` 的 `MAX_PATH + 208`、
  `OpenLocation` 的 `+16`、`SetAutostart` 的 `+4`、两处 `QueryAutostart` 的 `+8`。
  每一个都是「`Item.args` 字段宽 192」这条知识的复制品，而且四个值互不相同、没有
  一处写出推导过程。真正的危险不是浪费：`wfmt` 写满即**静默截断**（返回实际写入
  长度，没人看），而截断后的命令行会去**启动另一个程序**——比启动失败更难发现。
  今天没炸只因为余量 208 > 192；谁把 `args` 调宽（比如给命令行加个开关），
  这四处就会以四种不同的方式各错一次。
- **做法**：`#define CMD_MAX (ACNT(((Item *)0)->path) + ACNT(((Item *)0)->args) + 8)`
  从字段声明派生（与不变量 12 同源：容量不手抄）；五处缓冲全部改成 `CMD_MAX` /
  `ACNT(缓冲)`。拼装点收成 `CmdLine(dst, cch, exe, args)`（exe 恒加引号、`args`
  非空才接在后面），`CreateRun` 与 `SetAutostart` 共用；写满即返回失败——
  `wfmt` 的返回值分不清「刚好写满」与「截断」，取保守侧（宁可启动失败）。
  顺带：`SaveConfig` 那行四个 ini 写侧缓冲（`nm[96]`/`pa[MAX_PATH+8]`/
  `ag[MAX_PATH+8]`/`tp[128]`）也是字段宽的手抄副本，一并改成 `ACNT(字段)`
  （`SafeField` 只就地换 `|`，不拉长，所以收窄是安全的；`cfgtest` 的全宽往返
  当场证明）。
- **收益**：`Item.args` 从此只有一处宽度声明；「静默截断」这一类失败模式在
  启动路径上消失（写满 = 明确失败 = `FlashLaunch` 报「启动失败」）。
- **验证**：build 96256 B 不变（`CMD_MAX` 与旧值同量级，缓冲在栈上）；
  invariants 31 条标签（含 24a 等子检查）all hold；14 探针绿；canary 31/31。
- **防回归**：不变量 24 双向——`CMD_MAX` 必须从 `Item.path`/`Item.args` 派生
  （改成字面量即红）、`WCHAR x[MAX_PATH + n]` 形式的手算容量出现即红；
  `tests/cmdtest.c` 钉行为四条（最坏输入原样装下 / 空参数不留尾空格 /
  参数原样接上 / 截断返回失败且越界哨兵不动 + 边界保守侧）。负向自测两个：
  余量 `+8`→`+2` 报「满宽路径装不下」，`<`→`<=` 报「写满必须报失败」。
  已知拓不到的一类：`CmdLine` 只保证**自己**不截断，`/select,"%s"` 那层
  仍靠 `wfmt` 返回值（在 `OpenLocation` 里没检查）——但它的容量是 `CMD_MAX`、
  输入是 `MAX_PATH` 的绝对路径，差 199 字符，已写进注释。

## R36 · 四处「静默错结果」修复（拖错条目 / 假回执 / 整数溢出 / 空剪贴板）

这一轮来自一次只读缺陷扫描（并行 agent，回 8 条；4 条在本轮修，4 条进「待办」）。
四条的共同形状不是崩溃，而是**操作看起来成功、结果却不对**——比崩溃更难发现。

- **过滤视图里拖动 → 换掉另一个条目（高，数据损坏）**。`OnMouseMove` 过拖动阈值
  时先 `int ii = ItemAtView(g_pressCell)` 记住按的是谁，`ClearFilter()`，再把
  `g_pressCell` 重锚到 `ii` 在全量视图里的序号。但搜索是**跨分组**的（`ViewRebuild`
  遍历整个 `g_nItems`），被按住的命中项可能根本不在当前组的视图里：重锚循环空转，
  `g_pressCell` 留着**过滤子集**的序号，而 `g_dragging` 无条件置 TRUE。抬起时
  拿这个数字算 `fi/ti` 互换两个无关条目并 `SaveConfig()`——用户看到的是"拖了一下
  没动别的格"，配置里已经换过人了。改法：重锚失败即取消拖动（`g_pressCell = -1`
  + `ReleaseCapture()` 配对，`OnLButtonUp` 的 `g_pressCell < 0` 早退把它变成空操作）。
- **拖放报「收下了」但一件没落（高，可能删源文件）**。`DropApply` 返回 void，
  `HandleDroppedFiles` / `HandleShellIdList` 无条件 `applied++`。条目表满（128）时
  `AddItemRaw` 返回 -1，`applied` 照记；OLE 侧拿这个计数决定回报
  `DROPEFFECT_COPY` 还是 `DROPEFFECT_NONE`——**报 COPY 就是告诉源端"文件我收下了"**，
  Shift 拖（MOVE）的源端据此删原文件。改法：`DropApply` 返回「这条真落位了」，
  两个调用方只数成功。行为由新探针 `tests/droptest.c` 钉住（6 组：追加/换格/
  表满/越界落点/越界+表满/满宽路径）。
- **`wScanI4` 不饱和（中，UB）**。`wToI` 早就加了 `if (v > (0x7FFFFFFF - d) / 10)`
  并写了注释说回绕是 UB；同族的 `wScanU2` 用无符号（回绕有定义）；只有 `wScanI4`
  裸算 `v = v * 10 + dig`，而它正是 `Rect=` 的解析器，读回后只校验
  `cx > 200 && cy > 160`——溢出值很容易落进这个区间，窗口按垃圾坐标还原。
  改法与 `wToI` 同款；`parsefuzz` 新增两条定向断言（超大正/负数）与一条
  `Rect=99999999999` 用例。
- **`ClipSet` 谎报成功（中，毁掉用户剪贴板）**。流程是 `OpenClipboard` →
  **`EmptyClipboard()`** → 两份格式各试一次 → `CloseClipboard(); return TRUE;`，
  两个 `GlobalAlloc` 失败分支只 `GlobalFree` 不改返回值。后果：原有剪贴板已被清空、
  新内容一个都没放进去，界面照弹"已复制"。改法：记「至少一份格式真进去了」
  （`put`），全失败返回 FALSE（调用方本来就有 `if (ClipSet(...))` 才报回执）。
- **验证**：build 96256 B 不变；invariants 31 条 all hold；15 探针绿；canary 31/31。
  负向自测两个：`return placed` → `return TRUE` 报「越界落点 + 表满：必须返回失败」；
  `wScanI4` 去掉饱和报「饱和（超大正数）/（超大负数）」。
- **未加门禁的部分**：过滤重锚的取消与 `ClipSet` 的真假都靠真实鼠标/剪贴板状态，
  纯函数探针盖不住（同 `smoke.ps1` 的边界），只做了代码审查两轮。

## R37 · 回执通道由面板可见性决定（`Notify` 唯一入口，不变量 25）

R36 记过一条「未加门禁」：失败回执要靠人眼在窗口里看见。可实际上**回执本身**
有一半根本看不见——设置页从托盘菜单打开时面板是隐藏的，而那里的回执全闪在标题栏上。

- **「操作成功」在界面等于「没反应」（中，反馈丢失）**。设置页/外观对话框里改开机
  自启动、应用主题、改颜色格式错误提示，共 5 处直调 `FlashMsg`/`FlashFmt`；面板不
  可见时这些字落在看不见的窗口上，用户只能自己猜有没有生效。同一屏的热键冲突提示
  却走 `TrayBalloon`——同一块界面上两种通道，全凭调用点记得写哪句。
- **改法**：新增 `Notify(text)` + `NotifyFmt(fmt, ...)`，也是唯一回执入口，判据只有
  一句 `IsWindowVisible(g_hwnd)`：可见就地闪标题栏，隐藏走托盘气球。`FlashMsg` 退成
  绘制原语，`FlashFmt` 删除（其格式化体并入 `NotifyFmt`）；11 个调用点的通道选择
  全部变成 `Notify` 一件事，包括原先各自写死气球的：热键被占、热键恢复、首次驻留
  提示、钩子安装失败、清理失效项。
- **行为上唯一的变化是收紧**：托盘菜单里的「清理失效项」在面板可见时改为就地闪现
  （之前无条件弹气球，理由就是「面板隐藏时看不见」——现在这个理由由单一判据承担）。
- **验证**：build 96256 B 不变；invariants 33 条 all hold；15 探针绿；canary 34/34
  （新增雷：调用点直呼 `FlashMsg` → 红；`Notify` 里删掉可见性判据 → 红）。
- **仍未覆盖**：`IsWindowVisible` 的真实语义（淡出中、最小化、被其他窗口遮住）
  只有 `smoke.ps1` 能碰，纯函数探针盖不住；`Notify` 自身 3 行，无分支可测。

## R38 · 钩子线程的两处「状态靠外部事件」修正（不变量 26）

这一轮修的是 R36 扫描里两条被标为「需真机验证」的：都在钩子线程，都不崩，
但会让一整条唤醒链**永久**停摆。

- **左键镜像卡死（中）**。`s_lbtnDown` 只在 `WH_MOUSE_LL` 的 `WM_LBUTTONUP` 里被清；
  而 `WH_MOUSE_LL` 在 UAC 安全桌面收不到任何事件，本程序自己就有 `runas` 启动路径。
  一旦漏掉一次抬起，`HookEdgeWake` 首行的 `s_lbtnDown` 判断就永久短路——贴边掀出与
  拖放掀出整条链失灵，直到下一次真实点击（甚至永远，如果用户从此不再左键）。
  改法：新增 `LBtnHeld()`，镜像 FALSE 时不查（系统里最频繁的就是无键移动，省掉
  内核查询）；镜像说「按着」时用 `GetAsyncKeyState(VK_LBUTTON)` 核对，对不上就把
  镜像清掉——与 `TIMER_DRAGDWELL` 已有的真状态兜底同一种写法。两处呼唤点
  （`HookDragWake` / `HookEdgeWake`）改调它。
- **`HookThread` 先装钩后建队列（低）**。注释要求「先建线程消息队列」，代码却是
  `SetWindowsHookExW` 在前、`PeekMessageW` 在后。后果两段：`WM_QUIT` 落在没有队列
  的窗口里时 `PostThreadMessage` 静默失败，线程退不出（只能等满 1s 超时）；而退出
  路径上的 `UnhookWindowsHookEx` 也就跟着不执行。改法就是把两行调个序——注释里的
  理由一直都在，只是代码没照做。
- **验证**：build 96256 B 不变；invariants 35 条 all hold；15 探针绿；canary 36/36
  （新增雷：外部直接读 `s_lbtnDown` → 红；把两行调回原序 → 红）。
- **仍未覆盖**：UAC 安全桌面上的真实丢事件、`GetMessageW` 的退出时序都需真机；
  `LBtnHeld` 自身是「镜像→核一次」两分支，纯函数探针接不上（`GetAsyncKeyState`
  无注入点，为它加参数会把 3 行函数变成一张表）。→ 已登记为 `docs/MANUAL.md` 第 1、2 条（R40）。

---

## R39 · 配置字段转义往返（不变量 27）

开头是 R38 剩下的一条「低-中」级：写配置时 `SafeField` 把字段里的 `|` 就地改成
`_`。它不是崩溃也不是显示问题，是**把用户的参数篡改后存回盘**：`cmd /c "a|b"`
存下去就是 `cmd /c "a_b"`，下次启动跑的是另一条命令，而回钐只说「启动失败」。

- **改法**：`SafeField` 删掉，换成成对的两个函数——`EscField` 按转义表 `kEsc`
  把 `|`→`%7C`、`%`→`%25` 编进缓冲，`UnescField` 按**同一张表**就地解码。
  读侧在 `LoadConfig` 切完五字段后对名/路径/参数/提示解码（组号不解）。表的
  存在就是为了让编码/解码不会再各写一遍。
- **顺带修掉一个真坑**：`LINE_MAX` 原先是手写的 1200，而转义会把一行拉长到三倍
  （`name`48 + `path`260 + `args`192 + `tip`96，每个字都可能是 `%XX`）。不改就是
  「最长那个参数被静默截断」——另一种数据丢失。现在 `LINE_MAX` 从字段声明派生
  （`ESC_MAX(n)=3n`，`_Static_assert` 盯着它容得下最宽的一行），两个行缓冲随之
  改成 `static`（新行长下再放栈里会拉 `__chkstk`）。
- **兼容**：旧配置里的裸 `%`（表外写法）解码时原样保留；`G%d=` 是整行值、没有分隔
  符，组名不做转义（也就不会再被改写成 `_`）。
- **验证**：build 96256 B 不变；invariants 36 条（含 27b）all hold；15 探针绿
  （`cfgtest` 新增两段：`|`/`%` 四字段往返 + 手写裸 `%` 的旧 ini 读回）；canary 38/38
  （新增雷：表少一项 → 红；解码改成写死字面量 → 红）。
- **已知边界**：手写 ini 里恰好写着字符串 `%7C` / `%25` 的，读回会变成 `|` / `%`。
  真实的 Windows 路径与命令行里不会出现这两个序列；真要消除得加版本号或第二层
  转义，而那会把格式往「兼容」那条路上推，不值。→ 实机往返步骤见 `docs/MANUAL.md` 第 5 条。

---

## R40 · 把「只能人手验」的断言登记成清单（不变量 28）

R36–R39 修的四批里，每批末尾都留着同一句话：「这几条需真机」。写在 BACKLOG 的
段落里不等于有人会验，而**未覆盖的断言与已验过的断言在仓库里长得一模一样**——
同样的道理让 canary 把「门禁自己会不会红」也变成了断言（`$noCanary` 显式登记
两条看编译产物的）。这一轮把散在四处的「需真机」收成一份可照做的清单。

- **`docs/MANUAL.md`**：五条，每条写前置 / 步骤 / 期望 / 不符时看哪段代码——
  ① UAC 安全桌面丢事件后左键镜像自愈；② 退出时钩子线程不残留（不是等满 1s 超时）；
  ③ 首次由贴边/热键唤醒时也能接住拖放（`InitOleDrop` 前置）；④ 设置页（面板隐藏）
  操作的 `Notify` 回执真看得见；⑤ 参数含 `|` 的条目实机往返。
- **不变量 28**：`MANUAL.md` 反引号里的标识符必须真存在且清单不空。理由与不变量 22
  同型：清单是「失败时去哪查」的索引，写个不存在的函数名等于把人指到空处。
- **验证**：build 96256 B 不变（无代码改动）；invariants 37 条 all hold；15 探针绿；
  canary 39/39（新增雷：清单里写 `NoSuchFnQ` → 红）。
- **不做**：把这几条写成自动化——UAC 安全桌面、Explorer 的实际拖放、托盘气球
  高度，都得有真会话与人工节奇；用模拟去盖只会得到一条「我们测过了」的假保证。

---

## R41 · 真二进制端到端 + 读不懂的配置留底（不变量 29）

R40 把「需真机」的断言登记成清单后，立刻显出两件事：清单里的第 ⑤ 条其实**不用
人眼**（参数往返只看落盘），而清单里没写的一条却真的在丢数据。

- **`tests/e2e.ps1`（新增）**：真 exe + 真退出路径。起进程 → 按类名找到窗口 →
  `PostMessage(WM_COMMAND, 1010=IDM_EXIT)` → 等退出一尺 → 读回 `claunch.ini`。两个场景：
  ① 夹具里的 `%7C`/`%25` 过一遍盘仍原样（证明 `EscField`/`UnescField` 在真 exe 的
  读→存链路上也不篡改）；退出耗时 < 1.5s（顺带把 MANUAL 第 ② 条的机器可测部分卡住）；
  不留 `claunch.tmp`（原子写真的换了名）。② 读不懂的配置（UTF-16 存错）不得被裸覆盖。
- **发现并修的真问题（不变量 29 / ADR-033）**：配置是 UTF-8+BOM，存成 UTF-16 后
  `RdLine` 一行都解不出 → 零分组零条目 → 退出时默认值整体覆盖原文件，几十条条目一次性
  消失且无任何提示（实测：276 B 的手写配置被换成 528 B 的默认配置）。现在先 `CopyFileW`
  成 `claunch.bak`（不覆盖旧备份）再走默认值；换尾名抽成 `IniSibling`，`SaveConfig`
  的 `.tmp` 与备份的 `.bak` 共用它（少写了 4 行，长度校验只一份）。
- **验证**：build 96768 B（+512，红线 100000）；invariants 38 条 all hold；15 探针绿；
  canary 40/40（新雷：`BAKNAME` 改成不等长的 `claunch.backup` → 红）；e2e 两场景绿。
- **顺带排掉**：`SaveConfig` 已是 tmp+`MoveFileEx(WRITE_THROUGH)` 原子写，失败保留
  dirty 让心跳重试；单实例互斥体、崩溃日志、图标无磁盘缓存均无泄漏点。
- **仍未覆盖**：场景 2 只验了「留底且主流程继续」，没验「用户把 .bak 改回 .ini 能否
  恢复」（等价于普通的正常读入，已在探针里）；GUI 交互（双击启动、拖放落位、
  贴边唤醒时序）仍归 `docs/MANUAL.md`。

## R42 · 唤出路径实测：没有可优化项（只留一条预算门禁）

R37–R41 五轮都在修「静默错结果」，没量过用户真能感觉到的东西。这一轮先量，再决定
要不要改。结论是**不改代码**——把数字和「为什么不改」留下来，比再改一处更值。

实测（本地 SSD + Win10，真 exe，`min/3`，窗口就绪/可见都由 `EnumWindows` 轮询判定）：

| 场景 | 冷启动到窗口 | 唤出到可见 |
|---|---|---|
| 空配置 | 32–57 ms | 14–43 ms |
| 96 条同路径条目 | 37–40 ms | 47–49 ms |
| 96 条不同 exe（图标缓存里没有） | 39–55 ms（首次 286 ms＝磁盘/AV 冷缓存） | 27–30 ms |
| 2 个虚拟项（此电脑/回收站，每次唤醒都要 `SHGetFileInfo`） | 31–58 ms | 29–46 ms |
| **删掉 `WM_APP_PRELOAD` 后重编**，96 条 | 49–51 ms | **46 ms** |

- **图标预热不是救命稻草**：删掉它，96 条的唤出仍是 46 ms。`PrivateExtractIconsW`
  每条一两毫秒，96 条也就一二十毫秒，落在噪声里。它留着（`AppMain` 末尾
  `PostMessageW(g_hwnd, WM_APP_PRELOAD, 0, 0)`），但别指望它遮住什么大开销。
- **`ShowPanel` 里的三件前置都不贵**：`HotkeyRetry`（`g_hotOk` 为真时两条 `if`）、
  `InitOleDrop`（幂等，`g_oleReady` 一次）、`WakePrune`（只修剪本地固定盘，
  96 条 `GetFileAttributesW` ≈ 0.3 ms）。把 prune 挪到 `ShowWindow` 之后没必要，
  反而会「先画一帧、再挪条目」——视觉上更糟。
- **体积已经贴着下限**：`/O1 /GS /GL /LTCG /OPT:REF /OPT:ICF` 全开，源码里重复的
  宽字符串字面量总计只有 542 B 理论浪费（27 组，最大一组 5×`"BUTTON"`），
  且 `.rdata` 折叠已经吃掉一部分——为几百字节去抽常量不值得。
- **代码形状没有热点**：`docs/seqdup.ps1` 报「3-语句序列在 ≥3 个函数里重复」0 处；
  `docs/fnsizes.ps1` 最长函数是 `LoadConfig` 111 行（R39 刚拆过）。
- **留下的东西**：`tests/e2e.ps1` 场景 3。它**不**证明预热有效（上面那行删预热
  的实验已经说明它证明不了）；它只守「唤出路径上不许再塞进随条目数增长的同步重活」，
  阈值是「96 条 ≤ 0 条 + 250 ms」，配 2 s 的绝对上限。注释里写清了它证明不了什么。
- **没做的两件事**：① 没有为「慢盘上的首次 prune」加异步——`WakePrune` 只碰本地
  固定盘，最坏情况是一次盘片唤醒（秒级，且那时用户本来就在等首帧）；
  ② 没做请求级别的延迟埋点（`QueryPerformanceCounter` + 日志），因为量出来都在
  几十毫秒内，埋点本身要占体积、还要写解析工具。

## R43 · 方向键能把高亮推出可视区（`navtest` 先红后绿）

R42 只量了首帧延迟，这一轮改从「键盘状态机」入手——Home/End/翻页会跟随滚动，
方向键不会。满表 128 条、13 列 × 7 行（91 格）时连按 ↓，高亮依次落到
91 / 104 / 117 格，全在可视带（390px）之外：看上去「按键没反应」，回车却启动
一个看不见的条目。根因不是没写，而是只写了四个键——源码注释里那句
「键盘导航没有『光标带着视图走』就等于跳丢」当时只落到了 Home/End/PageUp/PageDown。

- **探针先行**：新增 `tests/navtest.c`（第 16 个）。不建窗口，直接摆好
  `g_cw/g_ch/g_sideW/g_gap/g_cellBase/g_titleH` 调 `UpdateCell()`，装 128 条，
  然后按 ↓×12 / ↑×14 / →← / End / PageUp / PageDown / Home，每一步断言
  「高亮格的行顶落在 `g_scrollTo` 展开的可视带里」（动画未落定时按终点判断——
  那正是用户接下来看到的）。修之前红 8 项（91/104/117），修之后全绿；
  对照组的四个键从头到尾都是绿的，证明探针只咬这一处。
- **修法 4 行**：方向键分支补 `BOOL moved = ScrollCellIntoView(nc);`，与 Home
  那句同款；`RefreshHoverSpots()` 之后按 `moved` 决定整窗重绘（滚动量没变就不重绘）。
  没有抽 `NavMove()`：抽了以后新加一个方向键又会漏，而重复只有一行。
- **顺手补的同族边界**：`UpdateHoverText()` 取 `g_groups[g_hoverGroup]` 只判了
  `>= 0`；删掉正被悬停的组后下标可能越界（组数组定长 16，所以是「标题栏显示
  一个已删掉组名」这种读旧值，不是崩溃）。同一语义在 `UpdateCard` 里早就写着
  「删组后下标可能已失效」——两处不一致，补齐 `< g_nGroups`。
- **验证**：16 探针全绿（`navtest` 修复前红、修复后绿）；invariants 38 条 all hold；
  canary 40/40；e2e 三场景；smoke。体积 96768 B 不变——改动落在既有对齐空隙里。
- **仍未管的相邻语义**（有意为之）：滚轮滚动时鼠标悬停的格会滚出可视区，此时
  回车启动的是那个滚出去的条目——滚轮是鼠标动作，光标位置才是用户意图，
  这与键盘（没有独立光标）是两回事，不为它加跟随滚动。

## R44 · 滚动后整个格子区消失（`gridtest` + 不变量 30）

这一轮从「可视带」入手：`g_scrollTo` 与 `g_slots` 在两个坐标系里。满表 128 条、
13 列 × 7 行（91 格）时把滚轮往下滚到底，格子区**一行都画不出来**；滚到半途，
屏幕末行映射出的内容下标超过 `g_slots`，整行既画不出也点不中（点下去变成拖窗口）。
根因是同一个变量被当成两个东西用：`g_slots` 是「一屏能装多少格」（屏幕容量），
`SlotAt(vi)` 要的是「内容坐标里第几格」。绘制行上界、`CellAt`/`SlotAt` 的命中上界、
键盘悬停末界三处都写了 `g_slots`，于是滚动一浅就开始错，滚过 `Rows()` 拍后
`RowAt(g_ch-1)*g_cols` 已大于 `g_slots`，循环条件从一开始就不成立。

- **探针先行**：新增 `tests/gridtest.c`（第 17 个）。不建窗口，直接摆好 `g_cw/g_ch/
g_sideW/g_gap/g_cellBase/g_titleH` 调 `UpdateCell()`，装 128 条，然后逐滚动位断言
  两件事：① 每一格几何中心 `CellAt()` 必须命中回自己；② `g_ch` 行里至少一半的
  格子中心要落在可视窗口矩形内（「能看见」不等于「画出来了」，得真画）。修之前
  红一大片，修之后全绿。
- **修法**：新增 `SlotLimit()`（= `RowAt(g_ch-1)*g_cols + g_cols`，可视带在内容
  坐标里的唯一上界），三处改读它；`g_slots` 只剩 `UpdateCell`（算）与 `ScrollMax`/
  翻页步长（一屏几格）在用。
- **同族边界**：拖动中按 Esc 原先不取消拖动，只启动淡出——松手照样把格子换位，
  用户以为已放弃。`Esc` 分支补 `if (g_pressCell >= 0 || g_pressGroup >= 0) {
  OnCaptureLost(); ... }`，与「捕获丢失」走同一套收尾。
- **不变量 30**（可视带只有一个内容坐标上界）+ canary 两颗雷（把上界改回 `g_slots`、
  把 Esc 守卫改成 `if (0)`）——两颗都必须炸红。
- **验证**：18 探针全绿（`gridtest` 修复前红、修复后绿，`keytest` 的 Esc 两项同）；
  invariants 30 条 all hold；canary 41 颗雷全炸响；e2e 三场景；smoke。体积
  96768 B 不变。
- **顺手补的假绿孔**：`tests/run.ps1` 的 `-Only` 参数一个探针也没匹配上时，原先
  直接打出 `gates green: 0 个探针` 并退出 0。

## R45 · 键盘滚动停在半行上（`gridtest` 第 ⑥ 组，28px→40px 截断）

R44 把可视带的上界统一成 `SlotLimit()` 之后，同一处的「高度」算式还留着一个坑：
`ScrollCellIntoView` 用 `view = g_ch - g_titleH` 算「一格能装多高」，而真正可见的
高度是 `Rows() * RowPitch() - g_gap`——`Rows()` 向下取整，两者差着不足一行距的零头。
窗口高不是行距整数倍时（用户拉边改高，几乎是常态），终点 `top + g_cell - view`
就落在半行上：首行被横向切成一条、目标格底部被窗口边截掉。

- **探针先行**：`tests/gridtest.c` 加第 ⑥ 组（窗口高从 300 以 7px 步长扫到 700，
  逐格调 `ScrollCellIntoView`），两条断言：① 终点必须是 `RowPitch()` 的整数倍；
  ② 动画落定后目标格必须整格落在可视带内。修之前红 884 项（`ch=300` 时目标格
  底部超出可视带 40px），修之后全绿。
- **修法 1 行**：`int view = Rows() * RowPitch() - g_gap;`。不变量 30 加一条正则
  卡「可见带高必须是整行」，canary 第三颗雷把它改回 `g_ch - g_titleH` 必须炸红。
- **顺手堵的第二个假绿孔**：`tests/run.ps1` 的 `-File` 调用只把**第一个**位置参数
  绑到 `[string[]]$Only`，其余进 `$args` —— 于是 `run.ps1 gridtest navtest` 只跑了
  gridtest，看着"两个都跑了"。改为把 `$args` 合并进 `$Only`。
- **验证**：18 探针全绿；invariants all hold；canary 42 颗雷全炸响；e2e 五场景；
  smoke。体积 96768 B 不变。

## R46 · 门禁自己在说谎（陈旧 exe 报绿）+ 装不下的配置没留底

这一轮从「撤销/滚动位的十字路口」查起，最后落在两处**门禁失效**和一处**数据丢失**上——
它们都不是界面上的 bug，而是「以为验过、其实没验」和「以为存着、其实被削掉」。

- **陈旧 exe 报假绿**（最先撞上，因为新加的探针断言一直不红）：`tests/run.ps1`
  编译后只判 `Test-Path $exe`。编译报错时上一次的二进制还在，于是坏源码照样打
  `PASS`——这一轮 `cfgtest` 的 `Chk` 调用写错（2 参函数传了 5 参）和 `claunch.c`
  一处括号错，都被它当成绿跑过去了。修法一行：编译前 `Remove-Item $exe`。
  不变量 31 + canary 雷（把那行换成 `# noop` 必须炸红）。
- **装不下的配置静默削掉一半**：`MAX_GROUPS`(16)/`MAX_ITEMS` 满时 `AddGroup`/
  `AddItemRaw` 返回 -1 被直接忽略。手写或迁移来的 ini 有 20 个分组时，读进 16 个、
  其余分组名消失、它们的条目被折进默认组，下一次保存就永久写没了——而 R41 建立的
  `.bak` 留底只看「零分组零条目」。修法：`dropped` 计数（`if (AddGroup(val) < 0)
  dropped++`、`AddItemRaw(...) < 0`），留底条件改成「读不懂 **或** 装不下」。
  不变量 29 判据同步更新 + 雷一颗。
- **探针**：`tests/cfgtest.c` 第 9 组写一份 20 分组 + 2 条目的 ini，断言①分组停在
  `MAX_GROUPS` ②条目照读 ③`claunch.bak` 存在且含 `G19=g19`（原文留底，不是空文件）。
  修之前红在第三条，修之后全绿。
- **验证**：18 探针全绿；invariants 31 条 all hold；canary 44 颗雷全炸响；e2e 五场景；
  smoke。体积 96768 B 不变。

## R45 之后仍开着的小口（未做，先记下）

- 撤销/重做回退分组时 `g_scrollMemo` 不跟着回退（删组会把备忘录顺移，撤销不逆回来）：
  表现是撤销后切组停在上一个组的滚动位。纯视角问题，且被 `ClampScroll` 钳住不越界。
- 新建分组继承被删分组的陈旧滚动位（`AddGroup` 不初始化 `g_scrollMemo[i]`）。

## R47 · 撤销回不去的「分组滚动位」（`cfgtest` 第 10 组）

R45 末尾留下的两条小口子合成一轮：`g_scrollMemo` 是「每个分组各自停在格子区哪个位置」
的备忘录，删组时 `memmove` 把它整体顺移（否则剩下的组全继承邻组的位置）。但撤销快照
只存条目/分组/当前组，不存这个数组——删组 → Ctrl+Z 之后，分组回来了、备忘录却停在
顺移后的版本：切到某组会打开在另一个组的滚动位。新建分组同理，`AddGroup` 不清零就
继承顺移留下的尾巴。

- **探针先行**：`tests/cfgtest.c` 第 10 组直接走真入口 `UndoCmd()`/`RedoCmd()`：
  摆好 `g_scrollMemo[1]=111 / [3]=333` → `UndoPush()` → 清零模拟顺移 → 撤销要求
  111/333 回来 → 重做要求回到 0。修之前红 2 项，修之后全绿。
- **修法 3 处**：`SnapSave` 长度 `12 + MAX_GROUPS * 4 + ...`、写入 `g_scrollMemo`；
  `SnapLoad` 读回；`AddGroup` 清零新组。不变量 32 + canary 雷（把读回那行改成
  `r += 4;` 必须炸红）。
- **验证**：18 探针全绿；invariants 32 条 all hold；canary 45 颗雷全炸响；e2e 五场景；
  smoke。体积 96768 B 不变（快照是堆上的，不进 exe 体积）。

## R48 · 内部拖动没有边缘自动滚动（`gridtest` 第 ⑦ 组）

`TIMER_DRAGSCROLL` 一直只服务外部 OLE 拖放（`g_extDrag` 分支第一句就是
`if (!g_extDrag || !g_oleAutoDir) { KillTimer; return; }`），而两条内部拖动路径
——格子排序（`g_dragging`）与侧栏分组重排（`g_dragGroup`）——根本没有自动滚动：
`SetDropCell`/`SetDropGroup` 只改高亮，从不移动视图。侧栏 13 列 × 7 行只装得下 7 个
分组时，第 8 个之后的分组在拖动中永远到不了可见区，也就永远挪不到顶上——只能
「拖到能看见的位置 → 松手 → 再拖一次」，而分组越多越拖不动。格子区同理。

- **探针先行**：`tests/gridtest.c` 第 ⑦ 组测纯函数 `EdgeScrollDir(p, rc, band)`：
  带内返 0、上下边带返 ∓1、**横向越界必须返 0**（拖出面板左右是取消手势，不该带着
  视图跑）。这一组锁定的是判定语义——一旦有人把横向判据删掉，拖到窗口外松手的
  条目就会「掉进某一组」。
- **实现**：新增 `EdgeScrollDir`（纯函数）+ `DragAutoScroll`（`OnMouseMove` 末尾一句：
  方向或目标区变了才重发表）+ `InternalDragScroll`（`TIMER_DRAGSCROLL` 的内部拖动
  分支：侧栏一次一行 `g_grpH`、格子区一次 `S_(28)`，`ClampGrpScroll`/`ClampScroll`
  钳住，**滚不动就停表**；滚完按最后光标位置复算落点，高亮跟得上内容位移）。
  拖条目到侧栏时滚的是分组列表，拖在格子列时滚的是格子区——由 `InGridColumn`
  （新增，只看横向）判，拖到标题栏里仍然滚格子。
- **收尾**：`DropClear()`（内部拖动/落组/OLE 三路共用的那一个收尾点）里清
  `g_dragAutoDir`，与既有的「拖动态字段只有三个收尾入口」同一条纪律；滞后的那拍
  自己停表。
- **验证**：18 探针全绿；invariants all hold；canary 45 颗雷全炸响；e2e 五场景；
  smoke。体积 96768 → 97280 B（红线 ≤ 100000）。
- **门禁顺手抓到两处**：新全局 `g_dragAutoDir/g_dragAutoSide/g_dragAutoPt` 未登记到
  ARCHITECTURE §3.1（"全局状态未登记"），以及 `p.x >= g_sideW` 手写区域判据——两条
  都是不变量先红、我改代码而不是放宽门禁。`InGridColumn` 因此落在布局段里，与
  `InSidebar`/`InGridArea` 做邻居。

## R49 · 直启没有工作目录（不变量 33）

外部 OLE 拖放、.lnk 的「起始位置」都吃到了工作目录，唯独**用户直接指一个 exe/bat**
这条最常见路径没有：`Launch` 非 .lnk 分支调 `CreateRun(path, args, L"")`，
`lpCurrentDirectory` 就是 NULL——子进程继承 claunch 自己的 CWD。自启（注册表 Run /
启动文件夹）时那个 CWD 是 `C:\Windows\System32`，于是便携程序在 System32 里找自己
旁边的配置、`cmd /c tool.bat` 里的相对路径落到别处去。这属于「静默错结果」：程序起来
了、行为不对，没有任何提示。

线索其实早在仓里：`BrowseForFile` 为了同一件事加了 `OFN_NOCHANGEDIR`
（注释写着「不拦这一下，浏览过一次之后所有启动的 CWD 都漂了」）——防线只修了对话框
那一侧，真正启动的那一侧没修。

- **实现**：新增 `DirOf(path, out, cch)`——目标自己的目录（Explorer 的惯例）。
  `CreateRun` 里 `if (!work[0]) work = DirOf(exe, dir, ACNT(dir));`——调用方给的
  （.lnk 的「起始位置」）优先，没给才回退；`.lnk` 分支回退到**目标 exe** 的目录，
  与 Explorer 一致。`ShellExecuteW` 兜底（文件夹/文档/协议）带同一个目录。
- **刻意留空的两类**：裸命令名（`explorer.exe` 这种靠 PATH 找的，推不出目录）与
  装不下的路径——返回空串即继承，不拿截断后不存在的路径去当 CWD（那会直接启动失败，
  比继承更糟）。
- **验证**：`tests/cmdtest.c` 第 6 组（普通路径 / 盘根要补 `\` 而不能是 `C:` / UNC /
  裸命令名 / 装不下）；不变量 33 + canary 雷；真机实验台（`tmp/`，不入库）让
  `cmd.exe /c cd` 把子进程启动时的 CWD 写进文件：改前是 harness 的目录，改后是
  `C:\Windows\System32`，与目标目录一致。
- 18 探针 / invariants / canary 全绿；e2e 五场景、smoke 绿。体积 97280 → 97792 B。
- **顺带修了一条腐掉的 canary**：不变量 24 的锚点是 `WCHAR cmd[CMD_MAX];`，我把同一
  行写成 `WCHAR cmd[CMD_MAX], dir[MAX_PATH];` 后锚点消失——canary 自己报了
  「锚点找不到」。锚点改成 `cmd[CMD_MAX]` → `cmd[MAX_PATH + 208]`，以后再加声明也不受
  影响。这条正是 canary 存在的理由：不是代码坏了，是**门禁**坏了。

## R50 · 撤销栈降级的两处「静默」+ 驻留资源实测（不变量 34/35）

BACKLOG 里 R36-4 那条「`SnapStep`/`UndoPush` 失败只差一条回执」翻出来做时，发现它
其实是**两个**问题，且第二个比原记录严重：

1. **`UndoPush` 分配失败时仍然返回，但重做栈没断。** 新开的破坏性操作本该让前进方向
   的历史失效；失败分支提前 return 就没断，于是 `Ctrl+Y` 会把**刚做的这次操作整个
   弹掉**——一条「已重做」的回执，结果是刚才那步白做了。撤销方向可逆，重做方向不可逆，
   所以这一半必须修。改法是把 `SnapDropAll(g_redo, ...)` 提到失败返回**之前**（一行
   位置调整，不是新逻辑）。
2. **失败时不给回执。** 不进撤销栈意味着 `Ctrl+Z` 静默跳过一层、回到更早的状态，用户
   看到的是「撤销一次撤了两步」。补一条 `Notify`。

两条都只在 OOM 下发生，探针里稳定复现不了（快照是几十 KB 起，要真把堆榨干），所以
按本仓惯例交给**源码级不变量 34** 守：它盯的不是行为，是「失败分支里必须先断重做、
且必须出声」这两句的存在与顺序。顺序也能被盯住——这是它比行为测试更合适的地方。

## 第二件事：驻留资源从来没量过

「几百次唤出后画不出帧、图标变空白」这类泄漏不会报错，也不会被任何现有门禁看见。
新增 `tests/e2e.ps1` 场景 4：真进程上跑 40 轮「换主题 → 显示 → Esc 隐藏」，用
`GetGuiResources` 量 GDI/USER 对象数，先 10 轮预热再取基线，增长超过 4/2 判红。
这一路正好覆盖三处删除/重建纪律：`MakeBrushes`/`MakeGdiObjects`（整套笔刷换色）、
惰性双缓冲的建与 `ReleaseMemBuffer` 的释放。

- 实测：40 轮 GDI 107→107、USER 35→35，完全持平；一次性实验台 120 轮也只有 +2
  且之后不再变（+2 来自首次换主题，已在预热里吃掉）。
- 不变量 35 盯的不是这个数字，而是**断言本身还在**：只打印不断言、或把场景删掉，
  门禁依旧是绿的——那正是「绿字面下藏着没人看着的约束」。
- **附带教训（门禁自己的）**：`cmd /c '... >nul 2>&1 && cl ...'` 在 PowerShell 单引号里
  被原样交给 cmd，`>nul` 造出了一个名为 `nul` 的真文件，直到 canary 的整仓拷贝
  报「Cannot find path ...\nul」才暴露。已删。
- 全门禁：invariants 35 条 / canary 全绿 / 18 探针 / e2e 四场景 / smoke。体积 97792 B。

## R51 · 换行能钻进配置字段（一张表少两行）

做 R50 时顺手翻剪贴板那条路径，发现一个**数据损坏**而不是显示问题：`kEsc` 只转义
`|` 和 `%`，**CR/LF 原样写进 ini**。而「一个字段占一行」是这个格式唯一的硬约束——
写侧不守，条目就会被拆成两截：前半截读回成一条路径被截断的坏条目，后半截是孤儿行，
下次落盘（`SaveConfig` 整份重写）**永久消失**。

触发路径很日常：从编辑器/终端里复制一列路径（`C:\a.exe` 换行 `C:\b.exe`）再 Ctrl+V。
`ClipGet` 只砍了首尾的空白，中间那个换行跟着进了 `path`。`NameFromPath` 还会把它
拉进名字，于是格子上出现一个跨行、永远启动不了的条目。

- **探针先行**：`tests/cfgtest.c` 第 7b 组把 CR/LF 塞进四个字段，断言 (a) ini 里不许
  出现原样的 `C:\a.exe\r\nC:\b.exe`，(b) 四个字段读回一字不差。修之前红 5 项
  （已实测：撤掉那两行表项 → 5 条全红），修之后全绿。
- **修法两处**：
  1. `kEsc` 补 `{ L'\r', L"%0D" }`、`{ L'\n', L"%0A" }`——格式自己守硬约束。表是
     编码/解码的唯一来源，补两行就两头都对上，`ESC_MAX`=3× 与 `LINE_MAX` 的派生不变。
  2. 边界也清一道：`ClipGet` 收到多行文本**只收第一行**（新纯函数 `CutAtCtrl`，在第一个
     `< 0x20` 处截断；空格不算控制符）。这与下面 `CF_HDROP` 分支「多文件只取第一个」
     本来就是同一口径，这次只是补齐。`tests/cfgtest.c` 第 7c 组验空格不被切、制表符要切。
- 不变量 27 扩了一条：`kEsc` 必须同时含 `%7C/%25/%0D/%0A`；canary 加雷（删掉 `%0A`
  那行必须炸红）。**两半都要**：只转义不清洗，会留下一个跨行、永远启动不了的条目；
  只清洗不转义，任何未来的字段来源（手工编辑、将来的导入功能）都能再把文件写坏。
- **考虑过没做**：分组名那一行（`G%d=%s`）仍不转义。它没有任何粘贴入口（只能从
  单行对话框敲进来，`EDIT` 控件本身就把 CR/LF 吃掉），而给它加转义会让读侧不对称
  ——正好是本轮要防的那类问题。写在这里免得下一个读者“顺手统一”出一半。
- 全门禁：invariants 全绿 / canary 全炸 / 18 探针 / e2e 四场景 / smoke。体积 97792 B 不变。

## R52 · 能把 Ctrl+C 注册成全局热键（"注册得上"≠"能给用户注"）

`HotkeyOk` 只判「这组键能不能注册」：Ctrl/Alt 至少一个、修饰位没杂项、键本身不是修饰键。
于是捕获框里按 Ctrl+C —— 这是所有人的复制肌肉记忆 —— 会被当场录用，`RegisterHotKey`
成功，然后**系统把 Ctrl+C 从所有程序手里抽走**：复制突然没反应、粘贴出来还是旧内容，
而 claunch 面板还藏在托盘里。用户遇到的第一个症状是"复制坏了"，最后一个怀疑对象是
一个他刚配过快捷键的启动器。

同类还有：Ctrl+V/X/Z/Y/A/S/W/T/1..9（撤销、剪切、全选、保存、关标签、切标签页）、
Alt+空格/回车/F4（窗口菜单、属性、关闭窗口——注册成热键后连"关闭窗口"都会弹出面板）。

- **两条规则分开**：`HotkeyOk` 管「注册得上」，新增 `HotkeyRisky` 管「该不该给用户注」。
  只收「单一修饰键 + 单键」这一档（双修饰组合撞不上应用里的单修饰惯例，默认的
  Ctrl+Alt+K 照收）。
- **两个入口都要问**：捕获框（拦手误）与 `LoadConfig`（拦已经写进 ini 的：旧版本写的、
  手改的）。少一个，Ctrl+C 照样能被注成全局热键。ini 里读到这类组合时静默回落到默认
  键并随下次落盘自愈——宁可换掉用户写错的键，也不能让全系统的复制失灵。
- **捕获框要出声**：不录用、不关窗，提示行转红字「这个组合各程序常用（复制/粘贴/关闭）：
  换一个」。沉默的"按了没反应"比拒绝本身更难懂。松修饰键后提示行自己恢复。
- 门禁：`tests/hotkeytest.c` 补 13 条（7 条危险组合必须拒、5 条双修饰/冷门键必须放行、
  1 条「风险集合仍在合法域内」——否则拦截分支是死代码）；不变量 36 盯两个入口的调用点
  都在（canary 对应加雷）+ 全局状态表登记 `g_capWarn`。
- 顺带：`g_capWarn` 要登记进 ARCHITECTURE 3.1 的全局状态表，否则不变量当场红。
- 全门禁：invariants / canary / 18 探针 / e2e 四场景 / smoke。体积 98304 → 98304 B
  （读 ini 多一个条件、捕获分支多三行，被 512 字节对齐吃掉）。

## R52 · 模态框只遮一扇窗：外观框会把它期间的改动整片盖回（不变量 36）

对着「设置页与两个模态对话框」做了一轮只读审查（reviewer 代理），三条里两条成立：

1. **【高】`RunModal` 只 `EnableWindow(owner, FALSE)`。** 设置页是非模态的，模态框开
   着时它照样能点。真实路径：设置页 →「外观…」→ 外观框起来 → 回头在设置页选亮色主题
   → 回到外观框点「确定」→ `g_pal = np` 写的是**开框那一刻**拷贝的 17 个颜色，主题
   当场跳回去，没有任何提示。修法是在 `RunModal` 里成对禁/放「另一扇窗」：owner 是主
   面板就禁设置页，反之禁主面板（后者顺带堵住「捕获热键时点格子把程序启动了」）。
2. **【中】设置页入口重读注册表后不刷托盘提示。** 设置页打开时会 `QueryAutostart`
   一次（别处用注册表改过要当场反映），但托盘提示里的「— 自启」标记是缓存的，于是
   「胶囊灭着、提示写着自启」两套说法，直到下次切组/改置顶才自愈。一行补
   `UpdateTrayTip()`。
3. 评审报的第三条（`ToggleAutostart` 后不刷托盘）**不成立**：R37 之后那条路径已经带
   了 `UpdateTrayTip()`。第 2 条才是同一个坑漏掉的那一半。

## 门禁

- 不变量 36 两条断言：① `CreateCenteredPopup` 调用点恒为 2（新模态框绕开 `RunModal`
  就没有互斥——这比只盯一句 `EnableWindow` 覆盖面大得多）；② 禁/放成对存在。
- canary 雷：删掉 `EnableWindow(other, FALSE)` 那一行必须炸红。
- 全门禁：invariants 36 / canary / 18 探针 / e2e 四场景 / smoke。体积 98304 B。

## R53 · 撤销把当前组换回来时不重投视图（探针 undotest 第 6 组）

**症状**：删掉当前组后 `Ctrl+Z`，组回来了，但**看的地方不对**——侧栏没把这一组滚进
视野（当前组的高亮在屏外），格子沿用的是上一组的滚位（钳在边界上，看着像"滚到了
最底"），悬停提示/托盘提示还写着别的组名，小卡片描述的还是旧格子的条目。

**根因**：`SnapLoad` 恢复的是**数据**（条目/组名/`g_curGroup`/逐组滚位备忘），而
`SelectGroup` 切组时做的是一整套**投影**：`g_scroll = g_scrollMemo[gi]`、`g_scrollTo`
同步、`EnsureGroupVisible`、`UpdateHoverText`、`RefreshCard`、`UpdateTrayTip`。撤销
换组走的是另一条路，这六步一步都没做。R47 只给快照补了**备忘**（跨组切回来不再站错
位置），没补"当场重投"这一步——备忘拿到了，却没人用它。

**修法**：`SnapLoad` 收尾按 `SelectGroup` 的那一套补齐（滚位取当前组备忘 + 缓动目标
同步 + 侧栏滚进视野 + 悬停/卡片/托盘重算）。这是把两条"换了当前组"的路径对齐，不是
新逻辑。

**验证**：`tests/undotest.c` 第 6 组按真实场景造——6 组、30 条挤在组 5、格子停在底、
`UndoPush` 后把当前组挪到 0（删组顺移的样子）再 `UndoPop`，四条断言：当前组回来了、
格子滚位等于组 5 的备忘、缓动目标同步、侧栏把组 5 滚进视野。
负控：把 `g_scroll = g_scrollMemo[g_curGroup];` 换回 `g_scroll = g_scroll;` → 立刻红
两条（滚位 + 缓动目标），恢复即绿——这条探针是真盯着的，不是摆设。

全门禁：invariants 36 / canary / 18 探针 / e2e 四场景 / smoke。体积 98304 B（不变）。

## R54 · 拖面板贴边后「贴边唤出」胶囊停在旧选中（不变量 37）

`SettleDocked`（claunch.c:3184）在松手贴边后把 `g_dock`/`g_dockPos` 写进全局并落盘，
但只调了 `SaveConfig()`。设置页是非模态的，拖标题栏时它一直开着也能看见——于是磁盘上
`Dock=1`、页上五枚胶囊还在「不贴边」上亮着，两套说法一直拖到下次打开设置页。胶囊的
选中态是绘制出来的（`PillOn`），不跟变量走，所以这属于「改状态要顺带刷投影」那一类，
不是绘制 bug。

**修法**：改 `g_dock` 的那个分支里补 `RefreshSettings()`（它自带 `g_set.hwnd` 空页
守卫，没开页时零成本）。同一分支只在真有变化时进，位置变了但贴边没变的情形也一并
刷到。

**为什么必须靠源码不变量守**：`PillOn` 是纯绘制函数，探针能验的只是「给定 `g_dock=1`
时哪枚亮」（已正确），验不到「SettleDocked 有没有让页重画」。不变量 37 切出该函数体
要求含 `RefreshSettings()`；canary 雷删掉那行注释标记的刷新必须炸红。

顺带记一笔：这轮把 ADR 号写重了（042 已存在），是 invariants 里那条「一个决策一个号」
的检查当场抓出来的——**门禁抓的第二次是文档，不是代码**。

## R55 · 面板贴边时模态框（属性/设置/热键捕获）掉到工作区外面（不变量 38）

`CreateCenteredPopup`（claunch.c:4654）按 **owner 居中**摆框，从不收边。面板贴边停靠
又很短时（贴下沿、只有几条），owner 的中心就落在屏幕下三分之一：算出来的框底压到
任务栏下面、右边出屏。底部那排按钮（确定/关闭/关于）点不到，也**没有任何提示**——
用户只会觉得"设置页点不动"。

**实测（1536x816 工作区，tmp/dlgpos.ps1 实验台）**：面板贴下沿 320x240 时设置页
`1090,466 540x429` → 右出界 94px、下出界 79px；收边后 `996,387`，右下各 0px。

**修法**：居中算完再过 `FitRectToWorkArea(wa, ...)`——面板自己摆位一直就是这么收的
（`ClampToWorkArea`/`ShowDocked`/`SettleDocked` 三处），对话框只是漏了这一步。
工作区比框还小时只能收窄：那种分辨率下整页本来就装不下（设置页是固定行高、没有滚动），
但至少不会有一整块落在屏幕外。

**为什么只能靠源码不变量守**：行为断言写成 e2e 场景没成功——夹具里要让面板"短"，而
`Rect=` 的尺寸在启动路径上并没有照原样落地（见下），面板最终是默认尺寸，居中算出来
反而是装得下的，那条场景永远绿。一个不可能红的门禁比没有更坏，所以撤掉，换成不变量 38
（切 `CreateCenteredPopup` 函数体要求出现 `FitRectToWorkArea(`），canary 雷把收边那行
换回原始矩形必须炸红。

**顺带挖出下一条候选（未修）**：启动时 ini 里的 `Rect=` 尺寸没照原样落地。实验台里
`Rect=1500 700 400 300` 的面板起来是 `1200,560 320x240`——既不是存档值也不是
`SetDefaultRect()` 的 680x520，看着像贴边/内容撑开之后又吃了一层最小尺寸。`Rect=` 唯一
的落地路径是首次 `WM_DPICHANGED`（claunch.c:5705），100% DPI 下这条路径依赖"创建期
会不会来一次 DPICHANGED"，值得单独一轮查清（R56）。

### R56 复查：`Rect=` 落地是好的，R55 那条候选撤回

用实验台（tmp/rect.ps1，不入库）走了一遍真实往返，**不是缺陷**：

- 全新启动 `428,148 680x520`（= `SetDefaultRect`）→ 程序内 `SetWindowPos` 搬到
  `700,300 500x400` → 退出时 ini 里写 `Rect=875 375 625 500` → 重启后窗口正好回到
  `700,300 500x400`。存档尺寸按原样落地，±0。
- ini 里的数比窗口大 1.25 倍，是因为这条虚拟显示上报的 DPI 在"窗口被移动"那一刻变了
  一次（`WM_DPICHANGED` 带着 120），处理器按新比例换算了矩形；下次启动同一比例换回来，
  往返闭合。R55 里那个 `Rect=1500 700 400 300` 起来变成 `1200,560 320x240` 同理——
  是**贴边停靠**接管了摆位与尺寸（停靠=收成一条），不是存档被丢。

所以存档路径不动。教训记一笔：**实验台里看到"值不对"先怀疑环境（DPI/停靠/虚拟显示），
别急着当缺陷改代码**——这一轮差点为一个不存在的 bug 动持久化代码。

## R57 · 标题栏菜单的「重做」借了「撤销」的条件门（不变量 39）

ShowTitleMenu（claunch.c:5277）把重做那一行写在 if (g_undoN) { ... } 里，缩进还留在
外层——读起来像两行同级，实际是嵌套。**撤销到底**（把栈里能撤的全撤完）之后
g_undoN == 0 而 g_redoN == 1（重做栈非空、只是撤销指针到头），于是标题栏右键菜单里
「重做」整项消失；同一时刻格子弹出的菜单里它还在（那里两行是各自独立的 if）。用户刚
撤完一步想重做，最顺手的入口没有这一项，只能去格子菜单或按 Ctrl+Y。

**修法**：两行各自独立判断，分隔线按"任一存在"画。顺带把同一张菜单里撞车的助记符拆开：
格子属性(&R) 与 重做(&R) 抢 R，弹菜单时后者永远选不到——改 (&P)。

**为什么只能靠源码不变量守**：菜单构建走 PopupAt（TrackPopupMenu）是模态阻塞，
没有窗口就没有可断言的返回值；行为断言只能真机点。不变量 39 切 ShowTitleMenu 函数体，
要求两行各自独立且**同级缩进**（^ {4}if），并扫 ShowCellMenu 的 IDM_* 标签助记符
不许重复。canary 两颗雷：把重做行缩进回 8 空格、把 (&P) 改回 (&R)，各自炸红。

**教训**：缩进在这里不是风格问题——它是“这段代码到底属于哪个 if”的唯一载体，而错的那一
版**编译通过、运行也正常**（撤销栈非空时行为完全一致），只有“撤销到空再右键标题栏”这条
边缘路径才露出来。

## R58 · 配置读入把键里的序号当成了位置契约（断号即连读带丢）

LoadConfig（claunch.c:2513）读 [Items]/[Groups] 时要求键里的号与本轮已收条数**逐行相
等**：`int idx = wToI(key + 1); if (idx != g_nItems) continue;`、`wToI(key + 1) == g_nGroups`。
序号一旦出现缺口（手改多一个号、外部工具重排、存盘残行），从缺口起的**所有**条目/分组全被
丢掉，而这两个号本来就是 SaveConfig 写的时候顺手套上的（`I%d`/`G%d` 的 i 是循环变量），
不是任何契约。

最阴的是它**不入账**：丢的是尾部行，g_nItems 仍 > 0、g_nGroups > 0，于是“全没读懂”的
留底条件不成立；不经过 AddItemRaw/AddGroup 的失败分支，dropped 也是 0——既没提示、也
**不留 .bak**，下次心跳落盘就把丢掉的行彻底烧掉。这是 R46/不变量 29 “读不懂/装不下都要
留底”的同一个洞的第三种写法：**读得懂但断了号，照样等于删**。

**修法**：键里的号只用来认“这是条目行/分组行”（首字符 + 次字符数字），不再与
已收条数对齐；按出场顺序收。坏行仍占一个位（保住用户排好的格子位置，与号无关）。
副作用是好的：带缺口的文件重开后会被**修成连续号**写回去（修而非删）。

**验证（行为，非源码断言）**：`tests/e2e.ps1` 新增场景 2b：写 `G0,G2 / I0,I2,I3` 的
UTF-8 配置 → 启动 → 退出 → 数写回的 `I\d+=` / `G\d+=` 行必须是 3 条 / 2 组，且五段
文字都得在。修前实测 **1 条 + 1 组**（红：三号/四号/乙全丢），修后 3 条 + 2 组。
不新增源码不变量：这一条的行为面可以直接断言，比钉源码文本可靠。

**副产物**：改完后 exe 反而小了 512 B（98816 → 98304）——删掉的就是那两个比较。
## R59 · 键盘不能从零起步 + 连按回车把同一格开两遍（不变量 40/41）

热键唤出面板时鼠标常常在别处——键盘用户的第一动作就是方向键。两个缺陷都在这条路上：

**① 无悬停时方向键按了没反应。** `OnKeyDown`（claunch.c:6093）把 `g_hoverCell == -1`
归一成 `c = 0`，然后立刻算 `nc = c - 1 = -1`，撞上 `if (nc < 0 || nc > navMax) return;`
直接返回——左/上白按；右/下从 0 再走一格，跳过第 0 格。回车只启动悬停格，于是
"唤出 → 键盘 → 回车"完全不通。同一段里的 Home/End/翻页本来就是建立悬停的，所以这是
不一致而非设计。**修法**：`BOOL fresh = (oh < 0 || oh >= n)`，无悬停时 `nc = 0`（本次
按键只建立高亮、不多走一格），旧悬停 `oh` 单独存一份给 `RefreshHoverSpots` 撤高亮。

**② 按住回车把同一格开了 4 次。** 键盘自动重复约 30ms 一发，而面板要等新进程抢焦点
（或鼠标移出触发自动隐藏）才收起，中间能发好几发。`tmp/repeat.ps1`（真 exe，10 发带
`0x40000000` 重复位、间隔 40ms）实测 **4 次**。**修法**：`LaunchView` 里对"同一格 +
600ms"去抖；换格不去抖，否则"方向键选下一个再回车"这种正常连操会被误杀。

**调试过程（顺手记下，省下次的弯路）**：`PostMessage(WM_KEYDOWN)` 能进 `OnKeyDown`
（先发 VK_ESCAPE 看面板淡出即可确认）；但一旦怀疑"消息没到"，最省事的是临时在
`OnKeyDown` 开头往 `tmp/kd.log` 追一行 `w/hover/vn/items`，跑一遍读完 `git checkout
claunch.c`——这次就是它一眼证明"箭头进了、hover 还是 -1"。

**门禁**：不变量 40（"落点写在越界返回之前"的顺序即断言）、41（`LaunchView` 的去抖三句
必须都在）+ 两颗 canary 雷；`tests/e2e.ps1` 新场景 2c 用"启动一次就往标记文件写一行"的
`.bat` 当真二进制观测点：唤出 → VK_LEFT → 10 发自动重复回车 → 标记必须**正好一行**
（修前：0 行；去掉去抖：4 行）。体积 98816 B 不变（两处改动都在既有行内）。

## R60 · 盘根/尾随斜杠拖进来，格子没有名字（不变量 42）

`NameFromPath`（claunch.c:1816）取的是"最后一个 `\` 之后、最后一个真扩展名之前"那一段。
盘根 `C:\` 与带尾斜杠的目录 `C:\a\` 剥完是空串，于是条目 `name` 为空：图标照画（图标
走路径），格子标签一个字都没有，悬停文字 ` · 常用`，属性对话框里名字空着。拖一个盘符
进面板、或手输一个以斜杠结尾的目录，就撞上——四条取名路径（拖放 / 粘贴 / 清空名字回落 /
新建）都过这个函数。

**修法**：结果为空时整条路径拷进来，再把尾斜杠剥掉（`C:\a\` → `C:\a`，`C:\` → `C:`）。
`\`、`\\` 这种只有根分隔符的仍为空——没有可当地名的段，且这种条目本来就启动不了。

**门禁**：不变量 42（兜底必须在 `NameFromPath` 内，不许分叉到调用方）+ canary 雷
（`if (!out[0]) {` 改成 `if (0) {` 必须炸）。`tests/nametest.c` 顺带换了形态：原来是
"新旧实现逐例对拍"，要求新实现和旧实现逐字相同——旧实现对 `C:\a\` 就给空名字，那等于
把上一版的 bug 钉成契约，谁修谁红门禁。改成 20 条期望值表，修行为就同步改期望值。

**未跟进**：手改配置里 `N=` 留空仍会读成无名条目（`LoadConfig` 不补名字）。要不要在
读入侧也做一次同名兜底，等有真实抱怨再说——那会多一处"取名逻辑"，得先想好放哪。
→ 已在 R61 处理，兜底放在 `ItemSetText`（条目文字唯一入口），不是读入侧。

## R61 · 配置里留空的字段变成"看不见的东西"（不变量 43）

R60 修了"名字剥完为空"，但配置是纯文本，`G0=` / `N=` 都能被手改成空——**R60 的兜底
摸不到那类条目**：路径是好的、名字空，依然是没字的砖。分组更糟：`G0=` 空一个，页签
上什么都不写，点上去也不知道在哪页。

**修法**：兜底落在 `ItemSetText`（`claunch.c:1788`）——条目文字的**唯一入口**（新建 /
换目标 / 粘贴 / ini 读入四处都过它）：拷完名字与路径后，`if (!it->name[0] &&
it->path[0]) NameFromPath(...)`。名字为空从此只该发生在"路径也为空"的空位占位上。
`AddGroup` 同理：`(name && name[0]) ? name : L"未命名"`（与右键重命名那份兜底同一判据）。
`NameFromPath` 自己的兜底保留——它是"从路径取名"那一层的独立契约（不变量 42）。

**门禁**：不变量 43（两处，`ItemSetText` 的调用 + `AddGroup` 的空名兜底）+ 两颗 canary 雷 +
`tests/e2e.ps1` 场景 **2d**（写一份 `G0=` 空、`I0=|cmd.exe路径|` 空的配置 → 启动 → 退出 →
读回配置：组名不能空、`I0=cmd|`）。**反向验证过**：把两行兜底去掉重编，2d 两条断言都红。

**顺带修的测试陷阱**：加了 `NameFromPath` 的前向声明后，不变量 42 的正文正则
`\(...\)\s*(.*?)\r?\n\}` 先匹到**声明**（结尾是 `;`），捕获到的是别处代码——门禁当场
报"缺兜底"。正则里必须要求 `\s*\{` 才能只匹定义。凡是"按函数名抠函数体"的断言都有
这个形状。

## R62 · 拖动排序分组，滚位备忘录没跟着走（不变量 44）

`g_scrollMemo`（claunch.c:380，`static int g_scrollMemo[MAX_GROUPS]`）按下标记「每组上次
看到哪」。删组那条路（`DeleteGroup`）早就搬了它，注释里写得清楚——「否则剩下的组全继承
邻组的滚动位置」。**拖动排序 `MoveGroup` 只搬 `g_groups`**：排完序两组互换滚动位置，切组
时跳到别人上次停的地方。同一个坑的另一半，前一半很早以前就修了。

**修法**：`MoveGroup` 里 group 与 memo 一起搬——先 `int memo = g_scrollMemo[from]`，两个
方向各多一句 `memmove`，末尾 `g_scrollMemo[to] = memo`。

**真机验证**（临时加在 `LoadConfig` 调用后的自检，读完即删）：设 `memo={11,22}` 再
`MoveGroup(0,1)`——改前 `memo0=11 memo1=22`（没跟着走），改后 `memo0=22 memo1=11`。
这类「谁跟着谁搬」的逻辑只看代码很容易把 `g_scrollMemo[to] = memo` 当成多余的一句。

**门禁**：不变量 44（三句都在）+ canary 雷（删掉 `g_scrollMemo[to] = memo;` 即红）。

## R63 · 视图变了，悬停文字停在旧条目名上（不变量 45）

悬停托管两样东西：标题栏文字 `g_hoverText` 和悬停卡片。它们回答的都是同一个问题——
「当前这个下标里现在是谁」。**四处视图变化只刷了卡片**：滚动缓动一拍、`Ctrl+滚轮`
缩放（`ApplyCellBase`）、窗口改尺寸（`WM_SIZE`）、删组（`DeleteGroup`）、以及点当前组
回顶。内容已经换人，标题栏还写着上一个条目的名字；此时回车启动的是**新**条目——文字
与目标不是同一个东西，这就是最糟的一类不一致（用户只能相信其中一个）。

判据是构造性的，不靠肉眼：`g_hoverText` 全文件只有一处写入——`SetHover`
（claunch.c:3389），而 `SetHover` 只被 `UpdateHoverText` 调用。所以**不调用它就一定
不会变**，缺的那句没有别的补偿路径。

**修法**：收敛成一个入口 `RefreshHoverView()`（`UpdateHoverText()` 变了才
`InvalidateTitle()`，再 `RefreshCard()`），四处视图变更点全部改走它。`ApplyFilter`
本来就是「先建视图、再刷文字、再刷卡片」的顺序，这次是把它变成唯一形状。

**门禁**：不变量 45 两段断言——① 助手函数体内两样都在；② `ApplyCellBase` /
`DeleteGroup` / `TIMER_SCROLL` / 回顶分支四处都必须调 `RefreshHoverView()`。canary 雷
把 `ApplyCellBase` 那句换回 `RefreshCard()` 即红。

**没做真机验证**：这四处的失效需要「光标停在格子上 + 触发布局变化」才能观测，自动化
要先把窗口摆好、再把光标钉在某一格，成本远高于一个一行修复；上文的「唯一写入点」已经把
推理钉死。若将来怀疑 UI 层的悬停一致性，这条是第一个该补 e2e 的地方。

## R64–R65 · "只落了盘"与"越过一层"（不变量 45 扩、46 新）

同一条线追到底：内容变了，派生视图或退路没跟上。两轮共七处，全部是**同一个动作被手搓
成两个半个**：

| 位置 | 只做了 | 结果 |
|---|---|---|
| `SweepCmd`（清理失效项） | `SaveConfig` | 屏幕留着死条目、标题写着被删的程序名 |
| `OnLButtonUp` 拖到当前组行 | `SaveConfig` | 同上（`SelectGroup` 早退，收尾没人做） |
| `OnLButtonUp` 拖拽互换 | `RefreshCard` | 卡片换了、标题停在旧条目名 |
| `DropFinish`（拖入文件） | 手搓"卡片+重绘+落盘" | 标题不跟，等于第二节那个写法再来一遍 |
| `MoveGroup`（分组重排） | 搬数据 | Ctrl+Z 越过它去撤上一次操作 |
| `NewGroup` / `DeleteGroup` | 改了快照里的状态 | 同上：一次改动作废了退路 |
| `HandleDroppedFiles`（批量拖入） | 逐条落盘 | 同上：一批文件再也收不回来 |

**规则落成两句话**（ADR-051 / ADR-052）：

- 换内容 → `SyncAndSave()`；换视图 → `RefreshHoverView()`。"只 `SaveConfig()`"是漏收尾的信号。
- 撤销栈是整份状态的快照，不是操作日志：改了快照里的任何东西就得压栈，否则 Ctrl+Z 会
  越过它。模态框改副本、确认才落地——压在改动之后，不是之前。

门禁：不变量 45 的 `$viewSites` 表新增 `OnLButtonUp` / `DropFinish` + `$undoSites` 点名
11 个入口；canary 新增 6 颗雷（含一颗"删组"的雷种错了——把锚点行删掉却没删 `UndoPush`，
结果显示"种了雷还是绿的"，正好证明这颗雷没在空转）。探针新增 cfgtest 第 11 组：走真
`MoveGroup` —— `UndoCmd` —— 断言组名顺序回来；**反向验证过**：抽掉 `UndoPush()` 重编，
`FAIL 分组重排撤销不回来（MoveGroup 没压撤销栈）`。

**没做真机验证**：这一类要靠读标题栏像素（OCR）或"按下回车看启的是谁"才能观测，成本远
高于修复本身；钉住它的是 `SyncAndSave` 的书面契约 + 逐个调用点分类 + 静态门禁。

## R67 · 浸泡：1500 发乱序消息 —— 没崩没卡没漏，以及两次「测试自己错了」

静态那头已经翻不出东西了（R66 把钩子/捕获/显示器/关机/模态标志/配置写侧全过了一遍，
R64–R65 把收尾与退路收成两句话）。剩下的风险是**组合**：拖到一半按方向键、滚轮在拖拽中
进来、启动中按 ESC、连续几百次布局变化。这类只能发消息看它活不活，于是有了
`tests/soak.ps1`（不入 CI：要真桌面会话，和 smoke 同类）。

**它发什么**：方向键/翻页、回车（真起进程）、ESC/Ctrl+Z/Ctrl+Y、左键按下-3 发移动-抬起
（拖动排序/互换那条链）、滚轮（含钩子转发的 `WM_APP_WHEEL`）、菜单命令（主题/清理/撤销/
重做/插格/删格/清格）、`SetWindowPos` 改尺寸、`WM_APP_PRELOAD`（**故意带越界下标**）、
`WM_APP_WAKE`、`WM_APP_DRAGWAKE/EDGEEWAKE/HOOKFAIL`（**故意带垃圾坐标**）。

**它断言什么**：每 10 发一次 `SendMessageTimeout(WM_NULL)` 不能在 1.5 秒内不响应；进程不能
消失；压力之后「唤出 → 方向键 → 回车」必须还能启动（证明没被打进卡死态）；正常退出要在
6 秒内完成；GDI/USER/内核句柄不回涨；写出来的配置仍是完整一份（BOM + 每条五字段 +
末行 CRLF），且能再起一次读回来。

| 种子 | 发数 | 启动 | GDI | USER | 内核句柄 | 结果 |
|---|---|---|---|---|---|---|
| 1 / 7 / 99 / 424242 / 55555 | 各 300 | 2–5 | 62→64~67 | 16→21~22 | 158→158 | 全绿 |
| 31337 | 800 | 14 | 62→68 | 16→22 | 158→158 | 全绿 |

合计 1500 发、约 40 次真实启动：无卡死、无崩溃、句柄零回涨、配置每轮都能读回。

**两次假红，两次都是测试自己的错**（记下来省下次）：

1. `0x8001`（`WM_APP_WAKE`）是**toggle**，不是显示。压力里发了二十来次，末尾面板是隐是现
   全看运气，于是「唤出后回车」时隐时现。真正幂等的是 `WM_COMMAND 1101`（`IDM_TRAY_SHOW`），
   e2e 2c 用的也是它。
2. `PostMessage` 造不出真的 Ctrl：`GetAsyncKeyState(VK_CONTROL)` 读的是物理键。所以压力里
   发 `'Z'`/`'Y'` 会走到「键入搜索词」那一支，`g_filter` 里留下一串字母；而**带过滤词时回车
   与方向键是另一套语义**，末态检查因此必然失败。修法：末态检查前先 ESC 三发清搜索框。
   这条同时说明：想压 Ctrl 快捷键，必须真按键（`SendInput`）或干脆不压。

**被顺带验证的几条鲁棒性**（此前只有"读代码觉得有守卫"）：`WM_APP_PRELOAD` 带越界下标不
崩（-3 与 14 都试过）；`DRAGWAKE/EDGEEWAKE` 带 0 与 ±4000 坐标不崩；300 次随机 `SetWindowPos`
后布局自洽、键盘仍可用；拖拽互换与撤销重做混打不会把条目吃光（12 条进出）。

**能力边界**（写在脚本头）：不合成 `WM_DROPFILES`（伪造 HDROP 会崩在 `DragQueryFile` 上，
崩的是测试不真实）；不开模态（消息会进菜单窗口，压力就变成在测 Win32 菜单）；不断言画面。

## R68 · 两个滚动区，只有一处钳了 —— 删组把侧栏整排画到窗上方

R62（拖动排序没搬滚位备忘录）当时把「分组顺序变了，滚动位要跟着变」写成了不变量 44。
这轮顺着同一条线看**另一个滚动区**：侧栏的 `g_grpScroll`。

**缺陷。** `OnSize` 里 `ClampScroll(); ClampGrpScroll();` 成对出现，而 `DeleteGroup` 只有
`ClampScroll()`。于是：16 个分组、侧栏滚到底（274px）、删到只剩两组（内容 68px）——
侧栏每一行都画在 `titleH - 274`，也就是窗口上方，**看着像分组全没了**；`GroupAt` 用同一
个偏移反算下标，点在空白处会命中一个看不见的组（接下来拖进去的文件就落进那个组）。

**为什么活到现在。** 要同时满足：分组多到需要滚、真的滚过、然后大量删组。三件事凑齐
才会遇到，而 `DeleteGroup` 看上去是"收过尾"的——它确实收了，收的是格子区。

**修。** `DeleteGroup` 里紧挨着 `ClampScroll()` 加一行 `ClampGrpScroll()`。

**门禁。** 不变量 47：(a) `DeleteGroup` 必须钳侧栏；(b) `OnSize` 必须两个都钳；
(c) `g_grpScroll` 写入点白名单（6 行：钳制 4 + 滚轮 + 拖动自动滚），白名单外的新写入点
直接打印。`tests/gridtest.c` 第 ⑧ 组走真入口 `DeleteGroup` 删到两组、断言偏移归零；
**反向验证过**（撤掉那一行 → `FAIL 删组后侧栏仍停在越界位` 274 vs 0）。三颗 canary。

**顺带确认没问题的**（省下次重查）：格子区那一对 `g_scroll`/`g_scrollTo` 的 8 处写入
**全部成对**（钳制/切组/载入/隐藏收尾/回顶/拖滚/缓动每拍）；`ClampScroll` 的 18 个调用点
覆盖了所有"内容变少"的路径（删条目/删组/剪枝/载入）；`OnDpiChanged` 靠 `SetWindowPos` →
`WM_SIZE → OnSize` 间接收钳。也就是说这一轮漏的**只有侧栏这一处**，不是一片。

## R69 · 成员表缓存的第二个写入口 —— 同类第五块，代价十行

R68 收尾时我把"一份状态、两处派生"的配对列了张表（滚位备忘 / 视图刷新 / 撤销栈 /
侧栏滚动）。这轮顺着看第四种派生：**视图成员表 `g_view`** —— 它的形状输入是"条目挂在
哪个组"，而改 `g_items[i].group` 的语句有六处。

**缺口。** 五处随后自己 `ViewDirty()`，第六处在 `OnLButtonUp` 的"拖到侧栏分组行"分支：
它指望 `SelectGroup(toGrp)` 顺手重建视图，而 `SelectGroup` 在「拖进的正是当前组」时
早退（不换组就不收尾——R64 加的 `SyncAndSave()` 兜的是收尾，不兜缓存）。

**可达性与严重度（说实话）。** 只在过滤模式下可达：不带过滤词时别组条目不在视野里，
拖不到。而过滤模式下视图的**集合**与被拖条目移动后的正确集合几乎总是一样（它本来就
因为命中过滤词而在表里），差异最多落在排序上——**我没找到用户可见的症状**。所以这条
不是"抓到一个 bug"，是"把第六个写点也堵上"。

**修。** `ItemSetGroup(ii, g)`：体内 `g_items[ii].group = g; ViewDirty();`。六处调用点
全换过去（`UndoRestore` 的组号平移那三行也在内——它同样在改已有条目的归属）。

**门禁。** 不变量 48：裸写恰好一处 + `ItemSetGroup` 体内必须含 `ViewDirty()`。
`tests/gridtest.c` 第 ⑨ 组直接对写入口断言：换组后 `g_viewValid` 必须为假、
`ViewRebuild()` 后 `ViewCount()` 必须从 1 长到 2。**反向验证过**（删掉那行 `ViewDirty()`
→ `FAIL ItemSetGroup 没作废视图缓存（视图停在旧成员表上）`）。两颗 canary。

### R70 · 画面门禁：四条差分断言（tests/pixels.ps1）

**为什么要它。** 到这轮为止，门禁要么读代码形状（不变量/canary），要么读消息结果
（e2e 的标记文件、soak 的存活）。R63/R64/R68 那一族的症状是**某块区域该变却没变**，
外部程序看不见。R66 时临时写过截图脚本，这轮把它做成入库门禁。

**做法。** 拷 exe + 种子配置到临时目录 → 起真进程 → 按 pid 认窗 → 每次动作前后
`PrintWindow(PW_RENDERFULLCONTENT)` → 断言「这块区域必须变多少」：静止≈0、悬停换格
标题必变、换主题整窗大改且切回后逐像素复原、清理失效项后标题换人。

**关键教训：墨占比不行，差分才行。** 第一版按「每区非底色像素百分比」写，一次合法的
布局变化就让格子区从 13.2% 掉到 4.0%——阈值无法定。差分把断言变成「发这个消息，这块
必须变」，阈值才有意义。

**牙齿（各验一次，种雷必红）：**

| 断言 | 埋的雷 | 结果 |
|---|---|---|
| 1 悬停换格 | `RefreshHoverSpots(oh, og, FALSE)` | 红 0.00% |
| 2 换主题 | `if (preset != THEME_CUSTOM) return;` | 红 0% |
| 3 清理失效项 | `if (removed) SaveConfig();`（**R64 的真缺陷**） | 红 0% |

**盲区（写进脚本头和 ADR-056）：** `PrintWindow` 强制整窗重画，所以「状态对、只是
没发脏区」的缺陷在这里是绿的——删掉 `RefreshHoverSpots` 里的 `InvalidateTitle()` 仍
全绿（实测）。要抓那一半得从屏幕 DC 直接 BitBlt（会吃遮挡），不做。

**这一轮真正抓到的三个坑都在脚本自己身上**（都是「假红指向错误方向」）：
1. 面板「鼠标移出即隐藏」——脚本跑时人动一下鼠标面板就收走，抓到的旧帧让所有差异变 0%。
   修法：每步截图前 `Show-Panel` + `Park-Cursor`。修前 3 次里红 1 次，修后连跑 5 次全绿。
2. 单实例互斥体是全局名——上一轮没死透的进程让新进程直接退出，然后脚本去截别人的窗口。
   修法：上来清掉本脚本临时目录里的残留进程；进程起来就退 → 直接抛错。
3. 单色帧（窗口不可见时 `PrintWindow` 给一张空图）会让几条断言全部「没变」。修法：
   <8 种色值就报错。

**结论。** 本轮没抓到产品缺陷——这是好消息（前几轮修的都站得住），也是这类门禁的常态：
它的价值是**把能力补上**，下次真出画面问题时有东西会红。


### R74 · 画面门禁的“一模一样”假红：先分清「没变」与「没测到」

断言 1 连跑 6 次：4 次绿（标题 2.03% / 格子 2.81% / 全窗 2.47%，逐次相同），
2 次三个数**全是 0.00%**，且 `fg=True vis=True`；其中一次连后面的主题切换与清理也全 0%。

“每次都一模一样的红”比“没规律的红”更危险：它会说服你去改产品。实际做法：

1. 阈值从 0.2% 收到 **0.02%**。信号 2.03%、静止两帧实测 0.00%，百倍余量，不再靠拍脑袋。
2. 某一步为 0 不立即定性：原样重跑那一步最多两次，仍为 0 才判红。
3. 新增 `App-Alive`（`SendMessageTimeout(WM_NULL, SMTO_ABORTIFHUNG, 400ms)`）：窗不回
   `WM_NULL` 则记“没测到”（退出码 2），**不报绿也不报红**。

**没定案的部分（留仪器不留结论）。** 本轮没能现场拿到一次“全零且 alive=False” 的样本，
所以那两次到底是不是进程真卡住了还不清楚；现在仪器在（`-Verbose` 会打 `alive=`），
下次再遇到能一眼分清。不把它写成结论，是因为它还没被量到。

### R73 · “最需要优化的地方”先量后说：一道覆盖审计 + 修掉静默截断

**先量。** 写了个一次性脚本（`tmp/cover.ps1`，不入库）把 `claunch.c` 里所有 `case WM_*` 与
`case IDM_*` 抽出来，逐条问“有没有任何门禁文本提到这个名字”。结果：

| | 总数 | 没有任何门禁提到 |
|---|---|---|
| 消息分支 | 47 | **37**（`WM_ENDSESSION`、`WM_DISPLAYCHANGE`、`WM_DPICHANGED`、`WM_MOVING`、`WM_CHAR`、`WM_IME_SETCONTEXT`…）|
| 命令 ID | 16 | **8**（`IDM_PROPS`、`IDM_LAUNCH`、`IDM_ADMIN`、`IDM_LOC`、`IDM_INS/DEL/CLR_SLOT`、`IDM_SETTINGS`）|

">提到“只是必要条件：`IDM_LAUNCH` 没被提到，但 e2e 用标记文件验过它。这张表是**盲区地图**，不是缺陷清单。"

按“能不能静默毁掉用户数据”排序，前两名是：

1. **属性框的文本框（已修）**——见下。
2. `WM_ENDSESSION`（关机落盘）——只有代码审查，没有任何执行的断言。

**找到的缺陷：对话框文本框静默截断。** `Item` 的字段容量是 48/260/192/96 字，而 `OnDlgCreate`
建 `EDIT` 时不设 `EM_SETLIMITTEXT`，Win32 默认让用户打 32767 字；按“确定”时
`GetWindowTextW(…, c->f[i].cch)` 把超长部分**静默丢掉**。屏幕上看到的是 200 字参数，
存下去的是 191 字——而命令行被截在引号中间时，程序照旧启动、只是行为变了。

修：建框时按字段容量设上限（`EM_SETLIMITTEXT cch - 1`），超了当场就不接受输入。
代价一行；行为上只多了一声 system beep，少了一种静默错结果。
不变量 50 + 两颗雷（删掉那行 / 把上限写成 255）。

**没改的地方（顺带确认）。** `CMD_MAX` 恰好等于 `path + args + 8`，启动拼接不会二次截断；
字段容量与 `ITEM_LINE_MAX`/`LINE_MAX` 的 `_Static_assert` 也已经把写侧算进来了。

### R72 · 模态框的键盘闭环：先证对照，再证观察


| 假设 | 验证手段 | 结果 |
|---|---|---|
| `DlgProc` 不处理 `DM_GETDEFID` ⇒ 回车不确认 | 真二进制开外观框，静止 800ms(对照) → 发 `VK_RETURN` | **推翻**：窗口关掉了，回车本来就生效 |
| 同上，Esc 取消 | 同上，发 `VK_ESCAPE` | 生效（`IsDialogMessage` → `WM_COMMAND(IDCANCEL)`） |
| 热键捕获框没有退路 | 读 `CapProc` | 有：`vk == VK_ESCAPE && !mods`（`tabNav=FALSE`，自己吃键） |

结论：**没有缺陷，不改代码**。但这条路径此前没有任何门禁，而它只对键盘用户可见
（鼠标用户永远发现不了回车失效）。所以：

- `tests/pixels.ps1` 新增第 4 条断言：静止 800ms 仍在（对照）→ 回车关窗 → 再开一次 Esc 关窗。
  种雷验证：`if (TRUE || !IsDialogMessageW(...))` → 红「回车没确认」。
- 不变量 49 + 两颗雷：`RunModal` 必须接 `IsDialogMessage`；`CapProc` 必须有 Esc 分支。
- `docs/DECISIONS.md` ADR-057 记录为什么"系统送的键盘行为"也值得立一条不变量。

工具：`tmp/appear.ps1`（不入库），能在外部打开唯一可编程打开的模态框并按键——它靠
`WM_COMMAND 1122`（`IDM_THEME_CUSTOM`）；属性框不行，它只在格子右键菜单里，而
`TrackPopupMenu` 的模态循环不派发外部 `WM_COMMAND`。
**顺带：门禁自己那次「24 条全红」（无法复现，但留下了两样东西）**

跑完整链路时出现过一次 `canary FAILED: 24 条`，其后同样条件下连跑 4 次（含同一条
链）全绿，复现不了。当时的错误在于**取证**：输出只用一个 `Select-Object -Last 1`
看了末行，24 条的名字和原因一起丢了（另有一次 `Select-Object -First` 提前掐死
进程、输出为空）。查不到的失败等于没查到，所以：

- `docs/canary.ps1` 现在把每条失败的原因（锚点找不到 / 种了雷还是绿 / 红错了）
  写进 `tmp/canary-last.log`（绿了自动删），红了就不用再靠翻终端回滚历史。
- 多了一条**分级**断言：一轮红过一半（`$bad * 2 > $canaries.Count`）时额外报
  「先查副本与编译，别当成 55 条不变量同时失效」。这两种红的处置方向完全相反，
  混在一起就会用一句「反正红了」糊过去。
- `tests/run.ps1` 同样把每个探针的**编译日志与运行输出**写进 `tests/build/run.log`
  （产物目录，不入库）。缘由同上：一次 `!!! gates FAILED: parsefuzz` 因为只看末行而
  分不清是「编译失败」还是「rc≠0」。随后单独复跑：parsefuzz 的 RNG 是固定种子
  （`g_rng = 0x9E3779B97F4A7C15`），连跑三次输出**逐字节相同**（同 hash、rc=0），
  所以那一次是产物被短暂占用一类的环境抖动，不是解析器缺陷；现在红的时候会明确
  提示"可能只是产物被杀软/托管进程短期占用，重跑一次即可定性"，并给出完整日志路径。
- `tests/pixels.ps1` 两处硬化：① 开局清的是**所有临时目录下的测试实例**，不只自己
  那个（e2e/smoke 会留一个驻留实例，它既占全局单实例互斥体，又会自己抢前台）；
  ② 每条断言先确认面板在屏，捕捉时发现面板已隐藏就**重试**（最多三次），仍红则
  在失败信息里注明"面板被外部窗口顶掉，可能是假红"——本机同时跑着另一个叫 CLaunch
  的启动器，它会抢前台。这两点合起来解释了本轮那次 `断言 1、3 全 0%` 的假红。

**但真正的病因不是它（本轮后续追到底）**：`Park-Cursor` 每次拍图都把光标 `SetCursorPos`
回面板中心，而一次 `WM_MOUSEMOVE` 就会按光标所在格重算悬停——键盘刚建立的悬停被它清掉，
拍回来的帧和动作前逐像素相同。所以：

- “动作之后”那一拍改用 `Capture-Stable -NoPark`（不再碰光标，拍前仍 `Show-Panel` 续命）。
- 主题断言的基准换成“停好光标、无悬停”的同一状态（之前拿的是上一段结束、第 1 格还悬停着的帧，
  切回来差 2.47%，看着像主题没还原）。
- `PixelDiff` 收到空帧时除法返回 `$null`，而调用处是 `-ge 0`——`[double]$null` 是 0，于是
  “测量坏了”永远表现成“画面没变”。现在收到空帧直接 `throw`。
- **分辨“真没变”和“没量到”**：每拍前后记光标位置指纹（`Mouse-Tag`），鼠标被外部动了就把那一条
  记成“未测量”，以退出码 2 输出 `INCONCLUSIVE`——不报绿，也不报红。真桌面上人是活的，
  跑门禁的时候鼠标随时会被动，把“没测到”当“通过”是自欺。

实测：连跑 8 次，干净的 5 次全绿（悬停 2.03%、主题 96.0%/回原样 0.00%、清理 0.45%+3.2%），
被鼠标搅的 3 次是 `INCONCLUSIVE`。

**还有一个跨工具的坑：编码。** `edit` 写回的 UTF-8 没有 BOM，而 `powershell.exe`（5.1）
按 ANSI 读无 BOM 脚本 → 中文注释变乱码、引号被吃掉 → 报的是“字符串没结尾”这类看不懂的
语法错。而仓库里那些 `pwsh -File` 跑的脚本恰好一直是 UTF-8 无 BOM。规范：
**带中文的真机脚本一律存成带 BOM 的 UTF-8；门禁一律用 `pwsh` 跑。**（`tests/pixels.ps1` 已补 BOM。）

## R75–R76 · 静默失败收口：落盘失败与容量到顶都不再装作没事（不变量 51/52）

**落盘失败。** `SaveConfig` 两条失败路径原来只有 `g_cfgDirty = TRUE; return;`——磁盘满、
目录只读、安全软件锁住时，用户改名换主题调格子，界面一切正常，重启后**全变回去**，
而且没有一个字提示。这是 75 轮里第一次碰到「真丢用户东西」的一类（前面都是「结果错了
但看起来没事」）。

改：`CfgSaveFailed()` 成为唯一出口——置脏重试 + **每段失败只解释一次**（`g_cfgWarned`，
写成功复位）。通道复用 `Notify`：面板可见闪标题栏、静默态走托盘气球。

**从没验过的重试通路。** 加 e2e 场景「只读配置」时才发现「置脏让心跳重试」一直只是
注释里的一句话：`attrib +R` 钉住 ini → 换主题 → 文件一字节没变、进程还活着 → 解除
只读 → **2 秒内改动自己落盘**。反向验证：把 `CfgSaveFailed` 里的置脏改成 `FALSE`
（等于不重试）→ 该断言红。

**这条场景头三次红，红的都不是产品。** ①进程是静默启动的，面板隐藏时心跳定时器
根本不跑（设计如此：进托盘零轮询）→ 必须先发 `IDM_TRAY_SHOW`；②把光标钉进面板
还是红——写了个诊断脚本（`tmp/whyhide.ps1`）逐 250ms 打印 `IsWindowVisible` 与
`GetCursorPos`，看到光标自己从 `768,154` 漂到 `1118,314`，面板按「移出即隐藏」正确
收走：**是测试机上人的鼠标在动**。改成种子里写 `Pinned=1`（固定面板，不再自动隐藏），
彻底不依赖光标位置。

**顺手根治了 2c 的老假红。** R66 时把它归因成「标记文件等 4 秒不够」并把等待放宽到
10 秒，其实根因就是同一个：面板被移走的鼠标收走后，后发的按键打在收起的面板上。
现在 2c 也种 `Pinned=1`，连跑 3 次全绿。

**容量到顶。** `InsertSlotAt`（插入格子）、`PasteItemNew`（Ctrl+V 追加）、`NewGroup`
（新建分组）三处到顶都是纯 `return`；更要紧的是 Ctrl+V 那条**无条件回一句「已粘贴」**
——给没发生的事盖章（与 R35 的空剪贴板、假 COPY 回执同源）。改：三处都解释原因；
`PasteItemNew` 返回是否真落地，调用方 `if (ok)` 才回执。

**门禁。** 不变量 51（两条失败路径都走 `CfgSaveFailed`、`SaveConfig` 里不许再出现裸
`g_cfgDirty = TRUE`）、不变量 52（三处必须 `Notify*`、回执必须看返回值）；四颗 canary；
e2e 第十条场景。**没做的**：容量三条路径在 e2e 里够不着（要菜单/过滤态配合），所以
52 只有形状门禁；托盘气球是否真弹出也没有像素证据。

**结果。** build 99328 B / 不变量 1–52 hold / canary 59 颗全炸 / 18 探针 / e2e 十场景
连跑 3 次全绿 / smoke / pixels 四断言 / 驻留 GDI 107→107。

## R77 · 换屏（DPI）这条路径一个字都没被门禁提过 —— 以及它把我另一条门禁照出了原形

**起手。** 找"最需要优化的地方"时我把 47 个 `case WM_*` 的覆盖情况又过了一遍：
`WM_DPICHANGED` 有完整实现（`OnDpiChanged`：重算度量、重建字体画刷、重算栅格、丢图标缓存、
重建托盘图标、按建议矩形 `SetWindowPos`），而 `docs/invariants.ps1` 里**一次都没提过
DPI**。一个要在一条消息里换掉四套东西的处理器，零覆盖。

**缺陷。** `OnDpiChanged` 调了 `UpdateCell()` 重算栅格——`g_slots` 与 `RowPitch()` 都随
DPI 变了——但**没有收钳滚位**。平时收钳是 `OnSize` 的活，而它自己的注释就写着：
"跨屏后像素尺寸不变的 DPI 切换不会发 WM_SIZE"。那条路径上 `OnSize` 根本不跑，于是：
16 行内容滚到底 → 挪到 DPI 更低的显示器（行变矮、能装更多）→ `g_scroll` 仍是旧值，
**超过新的 ScrollMax**，格子整排画到标题栏上方、尾部露一片空白，点击还会命中错位的格子。
与 R68（删组只钳了一个滚动区）是同一个病的第三次发作。

**修。** `OnDpiChanged` 在 `UpdateCell()` 之后补 `ClampScroll(); ClampGrpScroll();`。

**测。** 这条路径在这台机器上**没法从外面测**：只有一块 96dpi 屏（枚举确认），而
`WM_DPICHANGED` 的 `lParam` 是进程内 `RECT*`，跨进程塞进去就是野指针。所以分两层：
`tests/gridtest.c` 第 ⑩ 组直接把机制钉死——`g_cellBase` 160→96 模拟降 DPI，先断言
`ScrollMax()` 确实变小，再断言 `ClampScroll()` 之后 `g_scroll == ScrollMax()`
（**反向验证**：删掉那行 `ClampScroll()` → `FAIL 降 DPI 后滚位没收到新上限 (416, 2184, 0)`，
即旧滚位 2184 超过新上限 416）；`docs/invariants.ps1` 不变量 53 锁形状——五个动作一个不许少。

**顺手抓到的门禁缺陷（这轮最值钱的一条）。** 不变量 47 里 OnSize 那条检查写的是

    (?s)static void OnSize\(HWND h, LPARAM l\).*?ClampScroll\(\);\s*\r?\n\s*ClampGrpScroll\(\);

`.*?` 没有封在函数体内，于是它一直往后猬。以前 OnSize 自己就是第一个命中处，看不出问题；
**我给 `OnDpiChanged` 加上同一对之后，它猬到了后面那个函数上**——canary 立刻报
`47 OnSize 成对钳制: 种了雷却还是绿的`：把 OnSize 的收钳删掉，不变量 47 依然绿。

这正是 canary 存在的理由：它抓的不是产品缺陷，是**门禁自己悄悄失效**。改法是把检查按函数体
取（`OnSize` 的 `{...}` 闭区间），和 53 同一个形状。

**门禁。** build 99328 B / 不变量 1–53 hold / canary 61 颗全炸 / 18 探针（gridtest ⑩ 新增）
/ e2e 十场景 / smoke / pixels 四断言 / 驻留 GDI 107→107。

**没做的。** 真机跨屏验证——本机没有第二块不同 DPI 的显示器，`SendInput` 也造不出 DPI 变化。
这条只能靠 gridtest 的机制断言 + 形状门禁，实机证据缺一块。

## R78 · 随机操作序列探针：两处派生量漏重算

不再"读代码找症状"，改成让程序自己按随机顺序做 18 类状态操作（加/删/移动条目、
换组、滚动、过滤、改几何、粘贴、撤销…），每步之后核对两条恒等式：

- 视图表必须等于「当前组条目按序」（g_viewIdx / g_viewN vs 手算模型）
- 滚位必须在 `[0, ScrollMax()]` 内，且是 `RowPitch()` 的整数倍（换栅格后尤其）

12001 步 x 4 个固定种子。**开局就挂了两条**：

| 症状 | 根因 | 用户看到什么 |
|---|---|---|
| 滚位不是行高整数倍 | `UpdateCell` 只钳上下界、不对齐 | 改格子大小 / 拉窗 / 换 DPI 后顶行半截，鼠标往下指永远错位一行 |
| 滚位越过上限 | `ItemSetGroup` 不作废… 写了 `ViewDirty` 但不收钳 | 条目被拖走或删组重编号后整屏空白，得自己滚回去 |

两处都按「派生量挂在输入的唯一写点」修（不变量 54 + 两颗雷）。探针自带自检：故意
制造陈旧视图，若 CheckAll 不报错就判定「属性没牙齿」并失败——否则探针绿了也可能
什么都没查。

**盲区（写在探针头注释里）**：只调状态函数，不起窗口；绘制、消息处理、热键、托盘
一概不覆盖，与 pixels.ps1 互补。
**门禁自身也修了两处（ADR-061）。** pixels.ps1 本轮报红，查下去不是产品缺陷，是门禁的
两个毛病：最小化的窗口 IsWindowVisible 仍回 true，而 PrintWindow 只给一张纯背景图——
空帧与"没变化"在差异比较里长得一样（等于零的断言会假绿、非零的断言会假红）；键盘那两步
在 HOME（真的会把悬停拉回 0）之后只发一次 RIGHT，所以从第 2 步起永远停在同第 1 格，
以前"绿"是靠 7 次里 1 次的旧帧。修法：Frame-Blank() 空帧判据 + IsIconic/SW_RESTORE
恢复，以及 Move-Hover(, ) = HOME + n 次 RIGHT。

**全门禁。** build 99328 B / 不变量 1–54 hold / canary 63 颗全炸 / 19 探针 / e2e 十场景 /
smoke / pixels 五断言 / 驻留 GDI 107→107。
**又一处门禁空洞（本轮自己的教训）。** 对齐滚位那行调用了定义在后面的 `RowPitch()`，
`build.ps1` 立刻红（C4013 隐式声明 + C4211），而 `tests/run.ps1` 的 19 个探针、e2e、smoke
**全绿**——它只看“exe 出没出来”，编译告警一律不看。已给 `run.ps1` 补上“编译输出里出现
`warning C` 即失败”（实测：撤掉前向声明 → `FAIL cfgtest（编译有告警）`）。
教训与 R76 同形：**校验器只证明它检查过的那一项**。
## R80 — 第一份用户旅程门禁（tests/journey.ps1）

十类探针都停在机制级：直接调 `ItemAdd`/`ItemSetGroup`、直接喂 ini 文本、直接改全局变量。
没一条回答过「装好、拖进三个程序、关掉、再打开，那三个还在吗」。

- **做法**：真 exe + 真用户动作。`WM_DROPFILES`（资源管理器拖进来的就是它，wParam 是
  进程间共享的 `HDROP`，PowerShell 里 `GlobalAlloc` 一个 `DROPFILES` 块就能造）＋
  `IDM_EXIT`（只有这条路径会 `SaveConfig`）。只信两样东西：`claunch.ini` 的字节，
  和 `claunch.bak` 有没有出现（程序读不懂自己写的东西时唯一的自报信号）。
- **五步**：首次建配置（新装是空格子，不塞默认条目）→ 原地重启**字节不动**（读→写是不动点）
  → 拖入三个 → 重启后条目与顺序完全一致 → 再拖同一个文件得 4 条（**不静默去重**：同路径
  不同参数是正当用法，这条现在是文档化契约）。
- **自己先坏两次**（都是「测量通道坏掉的样子恰好是通过」）：
  ① `Assert` 里写 `\ += \`——PowerShell 的赋值永远写当前作用域，于是失败全被
  追加到一个局部变量，脚本级 `\` 一直是空的。**门禁红了也是绿的。** 改成 `\`。
  ② `Invoke-Run([string[]]`\)` 把 `@(,\)` 摊平成一个空格拼起来的假路径，
  拖入静默失效；而 J4 拿两个空数组 `'' -eq ''` 比出真，**空对空也能绿**。
- **牙齿**：故意把期望名字改成 zzz → `FAIL: 第 1 条顺序正确：cmd 应为 zzz`，exit 1。
## R81 — 画面的对应关系：tests/cellpix.ps1

journey.ps1 证明磁盘上对，但它闭着眼睛——画错一个字也能全绿。pixels.ps1 的五条断言
全是「某块区域变了/没变」，没一条问过「第 k 格画的是不是第 k 个条目」。

- **手法**：一律拿「零条目」当基线做差，于是标题、侧栏、网格线自动消掉，**不需要知道
  格子在哪、多大**。`d(k) = PixelDiff(场景 k 条, 基线)` 应当近似 `k : 1` 一条直线。
- **实测**（960x650 物理像素采样）：1 条 2.869% / 2 条 5.462% / 3 条 8.054%，比例
  1 : 1.90 : 2.81。**同配置重跑噪底 0.000%**——抓图完全可复现，这几个百分比才是数据。
- **三条断言**：① 每多一条多出的内容量相同（只画第一格 → `d(2)==d(1)` 立刻红）；
  ② 三格同一文件 vs 三格不同文件画面必须不同（共用同一个图标 → 红）；
  ③ 三条倒序 vs 正序画面必须不同（画的时候不看顺序 → 红）。
- **牙齿**：同时把三条期望改坏 → 三条各自报 FAIL 且 exit 1。
- 需要独占桌面的「真机层」，和 `pixels.ps1` / `journey.ps1` 同一层，不进 CI。

## R82 — 门禁不许抢用户的桌面（tests/uiquiet.ps1）

真机门禁测的都是对的，代价是抢了正在用电脑的人：`SetCursorPos` 把物理鼠标拽到窗外再
挪回来、`IDM_TRAY_SHOW` 抢前台，人在打字就跳出一个 850x650 的面板。这是工具的缺陷，
不是使用者的容忍度问题。

- **规矩**（`tests/uiquiet.ps1`，被 `cellpix` / `pixels` / `e2e` 共用）：
  `Wait-UserIdle`（`GetLastInputInfo` 等 1.5 秒没输入才动屏幕，最多 30 秒，等不到就报
  「不碰屏幕」退出）、`Show-Quiet` / `Show-PanelQuiet`（先 `SW_SHOWNOACTIVATE`：只显示、
  不激活、不改 Z 序；面板靠前台活着，不行才回落到命令 ID）。
- **`cellpix.ps1` 改成零鼠标**：悬停高亮在所有场景同一位置，在差分里本来就抵消，
  根本不需要把鼠标钉到窗外。六张图的百分比与旧版**逐字相同**
  （2.869 / 5.462 / 8.054 / 0.000 / 0.759 / 0.670 / 31.388）。
- **不变量 55 + 一颗雷**：`extern bool SetCursorPos` 出现在 `tests/*.ps1` 里却不等
  用户空闲 → 红（只认 P/Invoke 声明，不认注释）。`Show-PanelQuiet` 的回落
  由返回值说清「这轮抢了一次前台」。
- **没做到的**：`pixels.ps1` 仍然要前台（它测的就是悬停/主题这些靠前台活着的行为），
  只能做到「等你空闲 + 拍完还原」。隐藏桌面隔离试过两条路都不通：`CreateDesktop` +
  `CreateProcessW(lpDesktop=…)` 里进程活着但**一个窗口都没建**；不移动光标只发
  `WM_MOUSEMOVE` 时，四个位置的画面与空白**全部 0%**（这个面板的悬停不认合成消息）。
## R88 — 随机序列再撞一次：滚位有三份副本，54 只对齐了其中一份

- **探针先行**：给 `tests/seqtest.c` 加不变量 H「落盘→读回不动点」：每步写 ini 再读回，
  逐字比条目 name/path/args/tip/组号、组名、当前组、格子大小、钉住、主题、透明、网格线、
  窗口位置。理由是配置是用户唯一能丢的东西，而 e2e 只用 3 个固定条目来回跑，
  撞不到带 `|` 或首尾空格的名字。比较器自带一颗牙（快照后改一个字符必须报）。
- **H 一上来就红**：`落盘再读回，状态变了`，3000 步 × 4 种子共 **216 次**，全部落在
  `items=0` 的步子上——也就是跟条目内容无关，是**滚位那一路**。
- **真因**：`RowPitch() = g_cell + g_gap`，而 `g_cell` 由列数反推——每拉一下窗宽行距就变。
  于是「滚位是行距的整数倍」这个口径同时过期在**三份**副本上：当前值 `g_scroll`、
  缓动目标 `g_scrollTo`、切组备忘 `g_scrollMemo[]`（撤销快照里存的也是备忘）。
  R78 只对齐了当前值，所以「拉宽窗口 → 切到另一组 / Ctrl+Z」把旧行距的滚位原样恢复回来：
  首行被切一截，而且滚轮步长也是行距的整数倍，怎么滚都平移不掉（只有滚回 0 才消失）。
- **改法**：口径只留一个实现 `AlignScrolls()`（覆盖三份），`UpdateCell`（行距变）与
  `SnapLoad`（备忘恢复）两个入口都走它。**不变量 57** 盯三件事：它自己覆盖三份、
  两个入口都调它。seqtest 侧再加不变量 I：备忘里的值也必须是行距的整数倍。
- **连锁（都是门禁先报，不是我发现的）**：54 号雷的锚点没了（它替换的正是被删掉的那行）
  → canary 报「锚点找不到」；`cfgtest` 的旧夹具把备忘写成 111/333 这种非整行倍数，
  被对齐后断言失败 → 夹具改用 `RowPitch()` 的倍数（测的仍是“跨组恢复没串位”）。
- **验证**：build 99328 B / 零告警 / 不变量 1–57 / canary 90 颗 0 FAIL / 探针 / e2e /
  journey / smoke 全绿；`pixels`、`cellpix` 这轮 **未测量**（用户正在用电脑，
  R82 的 `Wait-UserIdle` 拒绝碰屏幕——如实报“没量到”，不当通过）。