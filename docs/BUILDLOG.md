R148 壁纸与「背景透出」滑杆：体积 100,864 → 99,328 字节（拼音表改成生成物）

- 设置页新增三个控件：`IDS_WALL`（选图，`PickPath` 后 GDI+ 解码并按不超过 1600 px 缓存）、
  `IDS_WALL_SHOW`（自绘滑杆 0~100 调「背景透出」）、`IDS_WALL_CLEAR`（回到纯色）。落盘
  `[Theme] Wall=` / `WallShow=`，默认无图 / 45。整窗绘制先 `StretchBlt` 切边铺底，再 `AlphaBlend`
  盖一层主题色沙罩（msimg32 惰性加载，不进 IAT）。壁纸不可用时只填纯色，不算失败。
- 文档：README 中英文补壁纸特性、`Wall`/`WallShow` 键与壁纸位图/`gdiplus` 的内存说明；
  新增 `docs/screenshot.webp`（923×665，25 KB q82 WebP，原图 291 KB PNG）作为 README 截图。
- 仓库瘦身：删 `docs/canary.ps1`、`tests/soak.ps1`、`docs/{fnsizes,seqdup}.ps1`、`tools/covermap.ps1`
  共 60 KB / 5 个文件，门禁回到 build / invariants / probes 三步；理由与代价见 ADR-098。
- 「高级设置」展开/收起的频闪：旧实现逐个 `ShowWindow` 后让系统自己重画整页。改成先 `WM_SETREDRAW`
  暂停、再一次性 `RedrawWindow(RDW_INVALIDATE | RDW_ALLCHILDREN)`。
- 体积：本轮功能净增 4,096 B（96,768 → 100,864），越过 100,000。最大的只读数据不是代码而是
  2,155 条拼音首字母表的 `static const` 字面量（4,362 B）。改成「可读表 + 生成器」：源码注释里的
  可读表仍是唯一真源，`PINYIN_PACKED` 由 `tools/genpinyin.ps1 -Write` 产出（2,918 B，每个汉字
  1~2 字节：高 4 位存 GBK 序号 - 0xC0，低 4 位存低字节 - 0x40；序号 0x100 的汉字单独一张 ASCII 表），
  `PyMapInit` 运行时解包。等价性靠 `-Check` 逐条比对（2,155 条、0 差异）。→ 99,328 B。
- 门禁连带（都是新代码踩出来的，一并修）：
  1. 不变量 10 把 `IDS_WALL_SHOW` 报成死按钮——它自绘，自己在自己的 `WM_LBUTTONDOWN` 里取值，
     父窗永远收不到 `BN_CLICKED`。加自收鼠标豁免，但豁免必须自带证据：该 id 必须真在
     `SettingsBtnProc` 的按下分支里，证据一消失就按漏 `case` 报（ADR-097）。
  2. 新不变量 75：拼音表只能由生成器产出；配一颗雷（改 `PINYIN_PACKED` 首字节 → 报与可读表不一致）。
  3. 子编号「10b」改成注释体「（10 续）」——canary 的编号解析只认行首 `# NN `，而「（10 续）」
     本身就是豁免的自证，不用再配雷（ADR-098 之后 canary 已删除）。
- 探针连带（改重画方式踩出来的）：
  4. `WM_SETREDRAW(TRUE)` 与 `RDW_UPDATENOW` 都会把隐藏窗口置上 `WS_VISIBLE`（实测
     `0x86000000 → 0x96000000`）：`ToggleAdvanced` 现在先看窗在不在屏上，隐藏页只摆布局不重画。
  5. `wmsgtest` 的「高缩放末行可点击」下限从 24 逻辑像素改成 18、并要求与相邻行等高：
     8 行常用 + 3 行高级在 320 逻辑像素高的屏上每行只剩 21.6，24 在数学上装不下。
- 门禁：`docs/invariants.ps1` 0 失败；`tests/gate.ps1 -NoReal` 3/3 通过（build / invariants /
  probes 23 个全绿，53 秒），程序 99,328 字节。

R109 拖放的"预先数条数"整条删掉。`DropBegin` 原来收一个 nf（''这批里能落几条''），由调用方
先数一遍：CF_HDROP 数能取到长度的、SHELLIDLIST 数结构完整的——R106 和 R107 各在这个预判上
错了一次（漏了 >= MAX_PATH 的会把空格撑出来吃光预算，坏了 CIDA 的把它当成能收）。第三处内部
拖动直接传 1。同一个概念三处各算一次，且只有落位那一刻才知道真相。

改成落位时补：`DropApply` 里 `EnsureSlot(s)` 紧接着压撤销栈一起做。于是——

- `DropBegin` 不再收 nf，也不必预先补空格
- 两个调用方各删掉一段计数循环（连带一处 DropBegin(&c, p, (int)cand)）
- 撤销栈从''整批预先压一次''变成''第一次真落位时压''（`c->pushed`），整批一条都收不下
  就一层也不占；`DropFinish` 也由它决定跑不跑——坏 CIDA 不再写配置、不再整窗重绘

不变量 12 的撤销站点对账跟着改成''调 UndoPush 或调 DropApply 之一''，另加一句对账要求
`DropApply` 自己的函数体里必须真有 `UndoPush()`，否则前者就成了空转。

同时补上一件更靠外的事：**入库的 .ps1 全部改成带 BOM 的 UTF-8**。README 写的是
`pwsh -File build.ps1`，而 Windows 自带的 `powershell.exe`（5.1）按 ANSI 代码页读无 BOM
文件——中文注释的 UTF-8 尾字节在 GBK 下当引导字节，把下一个字符连同换行一起吞了，于是
`powershell -File build.ps1` 直接报 `Unexpected token 'ml64'`，全仓 17 个脚本一起哑。
`pwsh` 是额外装的，默认机器上只有 5.1，BOM 不是可选项。新不变量 68 扫全仓 .ps1（纯
ASCII 免检、tmp/ 不计），canary 68 用 M=create 造一颗无 BOM 雷。`*.c/*.asm/*.md` 仍无 BOM。

与此无关但顺手修掉：`docs/canary.ps1` 里''46 批量拖入压撤销栈''的锚点指向被删掉的那行，
两处压栈合成一处后它又能命中了。
R108 IDropTarget 状态机第一次被调用。四个入口（`DtDragEnter`/`DtDragOver`/`DtDragLeave`/
`DtDrop`）此前只有形状断言，`g_oleOk`/`g_oleAllow`/`g_extDrag` 的进出全靠读代码。
`tests/oleprobe.c` 扩出八段状态机断言（Enter 认格式并清过滤 / DragOver 效果必须与
Enter 一致 / Leave 清干净 / 无可收格式报 NONE 且不点高亮 / 源允许集决定 MOVE·LINK·空集 /
零文件 Drop 与超长路径 Drop 都不许报成功）。第一次跑就抓到真缺陷：**拖到一半改变主意
（Esc / 拖出窗口）会把用户的搜索词永久吃掉**——`DtDragEnter` 清过滤是为了让高亮格位
与落点对齐，但取消时没人还回去。修：拖入时暂存、`DtDragLeave` 还原，`DtDrop` 落位后
不再还原。四条变异（不还过滤 / 无条件报成功 / 不可收也报效果 / PickEffect 只会 COPY）
全部转红。
R107 CFSTR_SHELLIDLIST 落放：这条路的覆盖此前是**零**——proptest 的 P2 只是把
`HandleShellIdList` 里那几行校验表达式**抄了一遍**在本地跑（R104 同款病），既没走
`PidlJoin` 也没走 `PidlTermIn`。上游是任意第三方程序，PidlLen 一步能跳 64KB。
新探针 `tests/oleprobe.c` 自造 `IDataObject`（真 vtbl、12 个槽位）与真 HGLOBAL
CIDA，喂产品的 `HandleShellIdList`：父目录+末项拼回原路径 / 空父桌面级 / 回收站虚拟项
（须落 ::{CLSID} 且显示名非空）/ 断链 / 偏移越界 / 4 字节 CIDA / cidl=0xFFFFFFFF /
两条合法项依次落位。第一次跑就抓到真缺陷：**整批都收不下时仍把落点前的空格补齐**
（`DropBegin` 拿的是 `cidl` 而不是“循环真会走的条数”），与 R106 那条 CF_HDROP
的缺陷同源。改成先数一遍结构合法的条数（连续前缀，与循环自己的 break 条件一致），
一条都没有就不 `UndoPush`/`DropBegin`/`DropFinish`。
R106 拖放的落点语义：此前只有 journey 走过“拖到窗口左上角”的追加分支，落在**已占用的格**
（覆盖）与落在**空格**（补占位）两条路零门禁。新探针 `tests/dropprobe.c` 自己造 DROPFILES
块喂 `HandleDroppedFiles`（合成 HDROP 的 pt 过不了 `DragQueryPoint`，位置语义只能直喂
落位核心），八条断言：覆盖 / 撤销还原 / 多文件顺序 / 空格落位 / 一次 200 个封顶 / 超长路径
不收 / 混批不多补空格 / 清过滤。
同时修掉一个真实缺陷：`HandleDroppedFiles` 按**总条数**给 `DropBegin` 补空格，而
`DropApply` 会跳过 ≥MAX_PATH 的路径——整批都不能收时照样把落点前的空格补出来
（空路径占位条目，白吃 128 条预算）。改成先数一遍“真能收的条数”。三条变异（补空格用 nf /
去掉空批早退 / 不清过滤）全部转红。
R105 窗口过程的状态机：`WndProc` 认 47 种消息，34 种从没被任何测试提到。挑五种**静默**
类的喂进去断言派生状态（悬停 / 拖动态 / 最小尺寸 / 尺寸变化后的滚位对齐 / 擦背景），
新探针 `tests/wmsgtest.c`；同时 `cfgtest` 补 `WM_ENDSESSION` 落盘（带控制组排掉心跳的
白绿）。抽掉两处分发 → wmsgtest 五条全红；抽掉 `SaveConfig();` → cfgtest 红。
本轮发现的两处**测量**问题：控制组不成立时断言其实是白绿、以及"消息名在测试里出现过"
根本不能当覆盖证据（`WM_LBUTTONDOWN` 就是这么漏的）。探针 19→20，门禁 264.5 秒全绿。
## R104 — 探针测的是副本（并因此漏掉一个真缺陷）
- 量：19 个探针里 **4 个**自带产品实现——`libtest.c` 抄 `wcpy/wcat/S_`、`rdlinetest.c` 抄
  `RdRefill/RdLine`、`nametest.c` 抄 `wcpy/NameFromPath`、`fmtfmt.c` 抄 7 个格式化原语。
  四个都改成 `#include "../claunch.c"`（顺序放在 CRT 头之前，否则 `IDataObject_*` 出 C4013）。
- **找到一处真缺陷**（`RdLine`，claunch.c:2475 起）：行缓冲被填满且截断处正切在半个 UTF-8
  字上时，`MB_ERR_INVALID_CHARS` 拒绝整行 → 退 `CP_ACP` → 宽化后超 `out` 容量返回 0 →
  `out` 被写成空串，**整条条目凭空消失**。实测：喂 10889 字节（上限 10825）读回 **0 个字符**。
  修法：退到 UTF-8 字符边界、按需要的比例缩短后重试严格解码（一次长度查询 + 一次解码），
  再退 ANSI，最后兜底「只解前 cch-1 字节」。修后读回 3605 个汉字 + `I0` 前缀。
- 另修 `wcpy`/`wcat` 的代理对截断：截断落在 U+10000 以上的字中间时会留下**孤立高代理**，
  经 `WideCharToMultiByte` 变成 `'?'`——存盘后名字静默变样。现在装不下整对就退一格。
  `OnChar` 的过滤词上限（20 字）同样不再收半个字。`keytest` 补两条断言，`libtest` 补 5 条。
- 不变量 **67**：没有 include 产品文件的探针不得定义与产品同名的 static 函数。雷：把
  `tests/nametest.c` 的 include 换回一份 `NameFromPath` 副本 → `测的是副本`。
- `libtest` 的 S_ 对拍从 24 例扩到 24012 例（12 个 DPI 档位 × 0..2000）。
- 门禁：9/9 绿 286.2 秒（canary 147.5s）；build 99328 B / 零告警；不变量 1–67。## R101 — 场景 15（设置页控件真的改状态）+ mutate 开工体检

- `tests/e2e.ps1`：场景 15，GETDlgItem + BM_CLICK 点主题胶囊，两个方向各一次，
  核「当场落盘 / 退出重写 / 重启后仍是」。
- `tests/mutate.ps1`：开工先比 `git hash-object` 与 HEAD，不一致就退出（防半途被杀的脏源）。
  新增 S3（不落盘）、S4（读回失效）两颗，各 ~35s。
- 门禁 9/9 绿，244.8 秒；build 99328 B。
## R100 — 像素探针改从产品几何派生区域边界

- `tests/pixels.ps1`：`$sx`/`$ty` 从 `g_sideW`/`TITLEBAR_H` 按 DPI 派生（原为 10%/5.5%，差 20%）。
  悬停两步差异 2.03%/0.38% → 1.79%/1.81%。
- `docs/invariants.ps1`：不变量 60（这两个数必须与 claunch.c 一致）。
- 门禁 9/9 绿，217.8 秒；build 99328 B。
## R99 — 全局热键场景 + 探针的覆盖自检

- `tests/e2e.ps1`：场景 14（WM_HOTKEY 四个分支：唤出 / 收起 / 模态吞掉 / 模态后恢复）。
- `tests/cellpix.ps1` / `tests/pixels.ps1`：`Capture()` 洋红打底，没盖满位图 >2% 就抛。
- `tests/mutate.ps1`：H2/H3，共 17 颗。
- 结论修正：设置页是非模态，热键在它开着时就该唤出面板（我第一版断言写反了）。
- 门禁 9/9 绿，246.1 秒；build 99328 B。
## R98 — 不变量 59 + 像素探针的位图尺寸

- `docs/invariants.ps1`：不变量 59（每个 RegClass 的类名在 tests/ 里至少出现一次）。
- `tests/cellpix.ps1` / `tests/pixels.ps1`：位图改按真像素建（GetWindowRect 虚拟化 + PrintWindow 不缩放
  = 以前右/下各 20% 被截掉）。cellpix 的“12 条隐含画了 9 格”→“10.94 格”。
- `tests/mutate.ps1`：finally 里扫掉临时目录残留的 claunch（卡死变异留孤儿 + 握着单实例互斥体）。
- 门禁 9/9 绿，249.0 秒；build 99328 B。
## R97 — 热键捕获框 + 坐标系陷阱

- `tests/e2e.ps1`：场景 13（`ClaunchCapWnd` 能开、只能一页、尺寸对 DPI、ESC 必关、取消不写配置、
  之后 owner 可用）+ 新增 `Phys()` 把虚拟化的窗口矩形换回真像素；设置页/捕获框各一条真尺寸断言。
- `tests/mutate.ps1`：H1（ESC 不销窗 → 模态泵卡死）、D4（`S_` 失效），共 15 颗。
- `tests/uiquiet.ps1`：`UIQ_WAIT_SEC` 可调等待上限。
- 结论修正：产品 DPI 缩放本来就对（面板 800x600 @120dpi），错的只有测量坐标系；产品改动
  全部回滚，build 仍 99328 B。门禁 9/9 绿，242.1 秒。
## R96 — 设置页的端到端覆盖（场景 12）

- `tests/e2e.ps1`：新增场景 12（开关设置页 / 不许开两页 / 尺寸与屏内 / WM_CLOSE 生效 /
  开关四轮 GDI 平稳，带一次预热）。
- `tests/mutate.ps1`：新增 S1/S2（设置页关不掉、可以开两页），共 13 颗。
- 首次打开一次性 +90 个 GDI 对象、之后恒定——记为待归因，不当作泄漏。
- 门禁 9/9 绿，302.2 秒。
## R95 — DPI 变化路径的首次覆盖

- `tests/seqtest.c`：`DpiTest()` 四条断言（dpi 生效 / 标题栏高重算 / 字体按新 DPI 重建 / 滚位重钳）
  + 互切 20 次量 GDI 平稳（带 4 次预热，区分惰性创建与泄漏）。
- `tests/mutate.ps1`：`-Test probes` 支持；`-Only` 改前缀匹配（原来永远选不中任何一条）；
  新增 D1/D2/D3，共 11 颗。
- 门禁 9/9 绿，348.1 秒。
## R94 — 变异测试要求「红在该红的那条」

- `tests/mutate.ps1`：新增 `E` 字段（期望命中的 FAIL 文本），红错断言算失败；新增 G1/G2/G3。
- `tests/e2e.ps1` 场景 1：夹具本身就是规范形态，所以“没落盘”也能骗绿 → 补 `LastWriteTimeUtc`
  必须变新的断言。
- 已知缺口（留 BACKLOG）：DPI 变化的字体重建路径（`MakeFonts`/`DelFonts`）无任何门禁覆盖。
- 8 颗变异全部被抓住；门禁 9/9 绿，328.2s。
## R93 — 变异测试扩到 pixels/journey；修掉工具自己的假红

- `tests/mutate.ps1`：新增 `-Test` 选择、按文件行尾统一锚点、`Matches(...).Count`、
  「没改动任何字节就 SKIP」；新增 P1（标题栏悬停文字，→ pixels）与 J1（拖入去重，→ journey）。
- 5 颗变异：M1 不可达（`ESC_MAX(n)=3n` → 转义输出最长 `cch-3`）、M2/M3/P1/J1 全部被对应门禁抓住。
- 遗留：P1 红在「清理悬停格后标题区没变」，与「方向键换格后标题区没变」重叠，后者仍未单独证明。
- 门禁：9/9 绿，build 99328 B 零告警。
## R92 — 变异测试工具；e2e 补「第二个实例不该起来」

- 新增 `tests/mutate.ps1`：改源码→重建→跑 e2e→期望红→还原；三档判定（有牙 / 空操作 /
  失明），空操作必须写 `Why`。
- `tests/e2e.ps1` 场景 11：起两个实例，断言第二个一刻也没立自己的窗口。变异实测：
  只抽互斥体 → e2e 绿（兜底接住，行为未变）；互斥体+兜底一起抽 → e2e 红。
- 门禁：9/9 绿，build 99328 B 零告警。
## R91 — 不变量 1/5 有了雷（改副本 exe 字节）；导入表检查的崩溃修成诊断

- canary：副本带真 exe；新增 `M='grow'`（+4KB）与 `M='garble'`（头 1KB 写 0xCC），
  只有这两颗带 `-Exe <副本>` 跑全量不变量；`$noCanary` 清空并对非空状态报警。
- `docs/invariants.ps1`：导入表管道用 `@()` 包住——读不出时原来是 `Compare-Object` 抛
  `DifferenceObject is null`，现在是 `import table drift: …`。
- 门禁：build 99328 B 零告警 / 不变量 1–58 / canary 93 颗 0 FAIL / 探针 / e2e / journey /
  smoke / cellpix 绿；pixels 本轮「未测量」（你在用机器，R82 的守卫按设计拦下它）。
## R90 — 敌意配置探针（seqtest FuzzIni）；不变量 58 当天抓到清单谎名

- `tests/seqtest.c` 新增 `FuzzIni()`：40 轮 × 5 种破坏（截断/头部清零/翻位/撑爆/纯垃圾），
  每轮 `LoadConfig()` 后跑 `CheckAll()` + 兜底组/当前组/`.bak` 逐字节契约。
  牙：把 `CopyFileW(g_ini, bak, FALSE)` 短路成 `if (0 && …)`，两颗雷当场炸。
- 不变量 58 报 `PillOn`（清单第 37 条）在代码里不存在 → 真实实现是
  `DrawSettingsItem` 里 `on = g_dock - IDS_DOCK_OFF` 现算，已改。
- 58 号雷原来种的是 `FindDumpbin2`，与 BUILDLOG 里的反例撞成两次 → 「种雷还是绿」，
  换成一个仓库里不存在的名字才炸（连注释里都不能写它）。规则洞（语料含散文）记在 BACKLOG。
- 门禁：9/9 绿，build 99328 B 零告警。
## R89 — 不变量 58（清单与代码同步）；另修两处门禁自身缺陷

- 逐行取 `docs/ARCHITECTURE.md` 的反引号标识符（399 个；整文件正则会取到 428 个，
  多出来的是散文里落单反引号吞掉的正文），核文件存在/行号存在/符号出现 ≥2 次。
- canary：`.NET` 相对路径在副本里读的是原仓库（改用 `Get-Content`）；
  `$e` 被 dot-source 踩成数字 → 改名 `$canaryEx` + 「回执必须全是字符串」的硬检查。
- 上一轮报告里的 `91d19be` 与 `rdlineTest` 均为虚构，本轮据实重做。
## R88 — 滚位三份副本只对齐了一份（seqtest 的落盘往返不动点撞出来的）

- `tests/seqtest.c` 新增不变量 H（落盘→读回逐字比）+ I（备忘值也得是行距整数倍）：
  216 次 `落盘再读回，状态变了`，全在 items=0 的步子上 → 根因是滚位的三份副本
  （当前值/缓动目标/切组备忘）只有一份跟着行距走。
- 统一到 `AlignScrolls()`：`UpdateCell`（行距变）与 `SnapLoad`（备忘恢复）都走它，
  不变量 57 + 一颗雷；R78 的 54 号雷锚点随之失效（canary 先报），`cfgtest` 夹具改用
  `RowPitch()` 的倍数。
- 体积不变 99328 B；`pixels`/`cellpix` 因用户正在用电脑记“未测量”。

## R102 — 不许移动物理鼠标从规矩变成不变量（61）；同时挖出 59/60 从未被文档核过

- 全仓真调 `SetCursorPos` 还剩 3 处：`tests/cellpix.ps1` 1、`tests/e2e.ps1` 2、`tests/pixels.ps1`。
- `tests/e2e.ps1` 场景 14：删掉两处搬光标（A 段 `SetCursorPos` + B 段 `Move-Hover` 的
  `SetCursorPos`），B 段改成把**自己的窗口**挪到光标底下（`SetWindowPos` + NOSIZE|NOZORDER|
  NOACTIVATE，测完挪回），于是"光标占着面板"这个前置条件变确定，不再靠用户鼠标恰好在里面。
- **不变量 61**：`::SetCursorPos(` 只许出现在 `tests/pixels.ps1`。牙：给 `tests/e2e.ps1` 加一行
  立刻红。`tests/pixels.ps1` 保持（自动移出收起必须真光标在框内）。
- **59/60 的缺档**：文档同步（不变量 21）只认 `# <n> ` 写法，而 59/60 写的是
  `# ---- 不变量 59：…`，于是从未被核过、`docs/ARCHITECTURE.md` §4 里也没有。解析器改成
  两种写法都认 → 59/60/61 三条一起红 → 三条全部补进 §4。
- 过程事故：用正则替换改 `docs/invariants.ps1` 把文件写坏（`[int]` 后接注释），`git checkout`
  重做并改用逐块替换。改 `.ps1` 必须过 `[Parser]::ParseFile`，这是第二次同类事故。
- 工具自身：`tests/mutate.ps1` 新增 H4（可见时热键不收）验证场景 14 断言有牙，实测红在
  「面板可见时再按一下没收起来」那条。
- 门禁：9/9 绿；build 99328 B 零告警。

## R103 — 不变量编号解析收成一处（docs/invnums.ps1），并禁止第二种头部写法

- 新增 `docs/invnums.ps1`：`Get-InvariantNumbers -Path <file>` 返回 `Nums`（行首 `# NN 标题`）
  与 `Aliens`（`不变量 NN：` 这种非规范头部）。`docs/invariants.ps1` 与 `docs/canary.ps1`
  删掉各自内联的正则，改为 dot-source。
- 59/60 的头部 `# ---- 不变量 59：…` 改成 `# 59 …`。第二种写法现在是硬失败（两个工具都红）。
- 解析器边界：`Aliens` 只匹配“编号后紧跟冒号”的头部形态，散文引用（「不变量 17 曾被追加到
  文件末尾」）不误报——否则守卫会被关掉，那才是真的没人看。
- 牙：`# ---- 不变量 62：故意用第二种写法` → `invariants` 报 `不变量头部用了第二种写法`；
  `canary` 同样报（且在分片里各报一次，父进程还多一句“分片自己报错退出”）。
- 门禁：9/9 绿 262.4s；build 99328 B 零告警。
