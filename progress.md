# Progress Log

## Session: 2026-12-16

### Current Status
- **Phase:** 3 - Implementation
- **Started:** 2026-12-16

### Actions Taken
- 从干净的 master（a1cfa67）开始，核对 README、构建入口、CI 和 ADR-001 至 ADR-063 的范围。已登记初步偏差。
- R115 将 MSVC 初始化集中到 tools/msvc.ps1，三个调用方单独运行时可自行载入，整套门禁只载入一次。CI 和 README 使用 gate -NoReal。复审时去掉对命令清单书写顺序的检查，改验真实失败和各步产物。

- R116 复现并修复最早备份被替换、临时路径失败丢失重试状态。将四个全局写入字段收进写入上下文，分离序列化、文件提交和重试决策。复查唯一清脏点、配置输出以及旧行长约束。

- R117 统一设置值的按小节读取，重启验证临时文件确实被改写，修复隔离目录读取并删除全部 canary 豁免。热键未测量时按 gate 约定返回 2。

- R118 迁移四个工具和架构检查到一个索引，删除重复函数体解析、自审正则与阈值。复查 347 个函数、1070 处直接调用、60 处跨到后段的调用。识别出 8 处契约归属漂移和 6 条过期前置声明。

### Test Results
| Test | Expected | Actual | Status |
|------|----------|--------|--------|
| a1cfa67 基线 gate -NoReal | 4 项 | 99328 B，97 项 canary、23 个探针，163.3 s | 通过 |
| R115 隔离目录负例 | 旧 exe 无法掩盖失败 | 缺汇编源从 0 变为 1，错误汇编返回 1，混有拼错名称的探针子集被拒绝 | 通过 |
| R115 gate -NoReal | 4 项 | 99328 B，静态分析清零，101 项 canary、23 个探针，111.7 s | 通过 |
| R116 配置 | 连续坏配置和路径故障先红后绿 | 3 个失败复现，修后 cfgtest、parsefuzz、rdlinetest、seqtest 和 7 项相关 canary 通过，静态分析零告警，99328 B | 通过 |
| R117 键名与隔离 | 变异命中对应检查，桌面实测 | 原先 5 项漏报，修后 8 项相关 canary 通过。e2e 通过，40 轮 GDI 107→107、USER 35→35，根配置 SHA256 前后一致 | 通过 |
| R118 源码定位和环检测 | 四个工具、门禁同源 | 4 项环路变异先红后绿，全量 113 项 canary 通过，callmap、fnsizes、seqdup、covermap 均已运行 | 通过 |

### Errors
| Error | Resolution |
|-------|------------|
| CRLF 文件在默认 git diff --check 中被误判整行有尾空格 | 用 git -c core.whitespace=cr-at-eol diff --check 核对，保留原行尾 |
| 临时目录清理操作被拒 | 原目录复用，另用独立目录复现汇编错误 |
