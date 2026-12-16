# Findings & Decisions

## Requirements
- 沿现有架构地图和术语表定位业务概念，按真实调用方完成整批迁移；保留配置、交互、外部契约。批次证据见 progress.md。

## Research Findings
- 基点 a1cfa67。Windows x64 单文件格子启动器，MSVC C11 + MASM，CI 通过 PowerShell 执行构建、架构约束、canary 和行为探针。真机门禁另含五个桌面脚本。
- 两套 MSVC 发现路径，编译结果有只查文件与日志的分支。函数定位分散于 invnums、callmap、fnsizes、seqdup、covermap。先核对可复现的差异。
- 扫描基线：7285 行，43 段。原 callmap 报 328 个函数、969 处调用、58 处前向调用，漏掉单行定义内的调用；原 seqdup 的 ≥3 函数阈值无命中。fnsizes 将 PaintGrid 归为标题栏按钮图形，将 OnTimer 归为 OLE。covermap 统计测试文本引用，不能代替运行覆盖。

## 领域与技术盘点

| 领域 | 入口、存储和依赖 | 发现与验证口 |
|---|---|---|
| 格子 / 分组 / 搜索 | Item、Group → 视图索引与滚位 → 布局、导航、绘制 | SelectGroup 和 SnapLoad 各自恢复投影，换组与同步重复收尾。gridtest、navtest、undotest、seqtest |
| UI / 设计 | 自绘 GDI、DPI、kPalKeys、模态窗口和独立设置页 | 控件边界与步长经设置页和滚轮进入。e2e、journey、pixels、cellpix |
| 数据 / 缓存 | UTF-8 INI、撤销快照、图标、剪贴板、OLE、.lnk | 配置检查把两个 Cell 混为一键，输出缓冲状态散在文件级。cfgtest、parsefuzz、cliptest、oleprobe |
| 配置 / 失败恢复 | LoadConfig、SaveConfig、心跳与隐藏时重试 | CopyFileW 的末参数与 ADR-033 相反；BOM 单写、尾名失败、脏位提前清理都绕过写入结果。检查真实文件字节与旧文件留存 |
| 平台 / 权限 / 反馈 | asInvoker、uiAccess=false、HKCU Run、用户主动选择管理员启动；Notify、崩溃文件与 map | 本地进程，无服务端身份系统；热键占用、启动失败和写失败各有重试语义。hotkeytest、cmdtest、traytiptest、MANUAL |
| 线程与集成 | UI 消息循环、钩子线程、跨线程消息、热键、拖放 | s_lastMoveAt 在钩子段外直接读取，违反段私有约定。按线程核对读写点 |
| 工具 / 目录 | 根构建、docs 架构约束、tests 探针与真机、tools 报告、workflow 发布 | MSVC 与 dumpbin 三套定位。缺汇编仍能返回 0，CI 少跑 -Analyze。以进程退出码、产物和变异回执交叉验证 |

- 备份规则由 ADR-033 明确。原有不变量 29 锁定了相反的布尔值。R116 已校正，覆盖策略由 cfgtest 比较两次不同坏配置后的备份字节。
- `SZ_ITEM_*` 表示字节，历史剪贴板将它用作 WCHAR 数量，外部私有格式依赖这个布局。读行也有手写超长数据的回归测试。保持既有载荷和读取上限，各自明确单位。

- R117 发现两个隔离问题。外观重启直接启动原 exe 且程序忽略 -cfg；59/60 在临时副本读了外部工作目录。另有 tests/mutate.ps1 直接改主树、重建主 exe，需改用独立工作副本。

- R118 的索引覆盖带注释签名、宽字符原语、指针返回、单行定义及条件编译入口。R117 上原索引 329 个函数，新索引 347 个；调用图无直接函数环，按段汇总仍存在双向协作。检查命令为 `pwsh -File docs/callmap.ps1 -All` 和 `-Edges`。
- 分段归属偏差集中在图标、整窗绘制、模态框、热键、消息处理。`s_lastMoveAt` 的消费点在 UI 线程；`g_searchHit` 可改为 EnumWindows 调用的输出参数。内部拖动跨空格先补位后拍快照，撤销可能遗留空位，排入领域治理。

- R120 旧路径在快照前补位或创建默认组，PIDL 另行累计成功数，满库时仍会向源回报成功。复核发现整批拒收的搜索词、OLE 空允许集、相对目录命名也需单独验证。

- R121 原测试把实时滚位和上次离组的备忘赋同一个值，漏掉离组前的撤销。真实重排与删组会逐项钳制，导致临时空组回顶。复审另发现不变量 11 的短变量在 31 被复用，已改用具名输入。

- R122 旧行为变异脚本在编译失败及未知编号混入时均返回 0。像素脚本会结束整个临时目录下的同名进程，旧分片成功路径还会删除其他分片的日志。并发复核采用两个独立进程，比较主树源码、exe 和配置哈希。

- R123 第 36 项同时标记热键和模态互斥，脚本第 45、46 项的说明写成两次标题。原有脚本和文档在比对前各自去重，未核实登记章节。20 项相关变异已覆盖修正后的行为。

- R124 原生滚轮忽略消息携带的 Ctrl 标志，队列延迟时动作可能改变。修后按段汇总有 225 条相异的跨段边和 11 对直接双向依赖，函数直接调用图无环。段级依赖需要独立检查。

- R125 原有 27 段相互可达，按 DFS 得到 69 条闭环路径。调整所有权后直接函数环与分段环归零，补齐 71 个遗漏的跨段入口。通过 `docs/callmap.ps1 -All` 查看依赖，窗口回调、OLE 接口表与跨线程消息的边界见架构地图第 1 节。

- R126 模态期间主窗口销毁会让内层循环消费主窗的退出消息，外层继续等待。先在隔离副本看见未转发的退出码，再在旧版真机程序复现退出卡住。修正消息返回值处理并统一三处捕获框打开操作。

- R127 在临时副本同时运行两个探针子集，两个都报错，根目录同名哨兵被删除，日志互相覆盖。改后两进程都返回 0，哨兵完整，两份日志分别包含两项运行结果。编译故障仍能留存完整回执。

## Technical Decisions
| Decision | Rationale |
|----------|-----------|
| 沿用 CI 的 PowerShell 工具和已有 C 探针 | 测试边界为 build、run、invariants、LoadConfig/SaveConfig、消息及真实窗口。编译失败测进程退出码，数据保全测字节，交互测落盘与像素 |

## Issues Encountered
| Issue | Resolution |
|-------|------------|
| `rg tests/*.c` 在 PowerShell 下未展开 | 用 `rg -g '*.c' tests` 核对所有探针 |

## Resources
- [架构地图](docs/ARCHITECTURE.md) · [命名](docs/GLOSSARY.md) · [ADR](docs/DECISIONS.md) · [任务池](docs/BACKLOG.md) · [人工验证](docs/MANUAL.md)
