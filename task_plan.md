# claunch 架构治理

## Goal
保持现有契约和发布预算，在单编译单元内明确领域、状态和依赖边界，让多位开发者可独立修改并验证。架构、决策和待办分别归 docs/ARCHITECTURE.md、docs/DECISIONS.md、docs/BACKLOG.md。

## Next Step
R137–R141 可靠性与新手体验。从拖放、托盘、显示器、搜索和首次使用流程入手，最后在交付版上执行变异与门禁。

## Current Phase
Phase 10

## Phases

### Phase 1: Requirements & Discovery
- [x] 核实源码、历史决策与生产约束
- [x] 实测门禁、依赖、状态所有权和重复实现
- **Status:** complete

### Phase 2: Planning & Structure
- [x] 按调用方和影响列任务池，比较替代方案，列出待确认决策
- **Status:** complete

### Phase 3: Implementation
- [x] 统一构建、验证和源代码分析口径，接入已有门禁
- [x] 沿依赖图分批收敛业务状态、数据和 UI 所有权，删除旧路径
- [x] 每批复审、验证、独立提交并更新进度
- **Status:** complete

### Phase 4: Testing & Verification
- [x] 复扫全库，核实防回归断言与完整门禁，记录证据和未验证项
- **Status:** complete

### Phase 5: Delivery
- [x] 对照目标复核提交、工作树及剩余待决项
- **Status:** complete

### Phase 6: R137 拖放
- 用 IDropTarget 入口验证文件和虚拟项的来源允许集及落放结果。
- **Status:** complete

### Phase 7: R138 托盘恢复
- 通过窗口消息和可控的 Shell 回执复现任务栏重建及重试。
- **Status:** complete

### Phase 8: R139 显示器与 DPI
- 验证真实可用工作区和模拟跨屏的窗口边界、缩放。
- **Status:** complete

### Phase 9: R140 搜索与上手体验
- 用键盘、分组和拖放入口验证退出搜索的滚位，减少首次添加和查找的步骤。
- **Status:** complete

### Phase 10: R141 交付
- 执行 26 项行为变异、完整门禁，记录实测范围与提交结果。
- **Status:** complete

## Decisions Made
| Decision | Rationale |
|----------|-----------|
| 沿用 ADR-001，R125 明确 48 段 | 保持零 CRT、7 个系统 DLL 和 100000 字节预算 |

## Errors Encountered
| Error | Resolution |
|-------|------------|
| R139 窗口夹具括号多写、决策追加至文件末尾 | 修正夹具并复现真实越界，将 ADR 移到文档首部，核对差异 |
| 变异整轮的 M1 首次遇到桌面忙碌返回 rc=2 | 其他 25 项继续完成，随后单独空闲重跑 M1，等价变异通过 |
| PowerShell 未展开 rg 文件通配符 | 以目录和 -g 过滤 |
| 复核时路径和正则的转义丢失，Markdown 反引号误写为控制字符 | 路径使用正斜杠，按字面量核对并修复文本，检查 UTF-8 与差异 |
| 连续损坏覆盖首份备份，临时路径错误丢失重试标记 | R116 在文件提交成功后清脏、备份使用独占创建 |
| 5 个变异漏检，外观重启走错 exe；批改脚本引号冲突 | 分步修改，按小节和副本绝对路径检查，重启验证重写 |
| 4 项环路变异原先被放过 | R118 在直接调用图上检测环路 |
| 18 项声明与所有权偏差 | R119 调整真实实现与文档映射，基线清零 |
| 无汇编源、保留旧 exe 时 build 返回 0 | R115 以退出码与新产物两项约束修复 |
| 首轮构建检查未识别列表循环，空目录缺少旧产物 | 核验每一步的结果，清理前判断文件存在 |
| PowerShell 不支持 Bash heredoc，CRLF 触发默认空白检查，临时目录清理被拒 | 改用 here-string、按 CRLF 检查并复用临时目录 |
