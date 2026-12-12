// seqtest.c — 随机**操作序列**下的派生状态自洽性。
//
// proptest 测的是单次调用的属性（"这个函数对这种情况永远不该错"），本探针测的是
// **一串操作之后**的全局一致性：这个代码库反复栽在同一类缺陷上——一份状态、多处
// 派生，某一条写路径忘了刷新派生：
//   R62 拖动排序没搬滚位备忘 · R63 五个视图变更点只刷卡片不刷标题 ·
//   R64 三处只落盘不收尾 · R68 删组只钳一个滚动区 · R69 第六个改分组的写点漏了
//   ViewDirty · R77 换屏不钳滚位。
// 这些都不是"某个输入算错"，而是"某种操作顺序下派生停在旧值"。单点断言抓不到，
// 人肉读 7000 行也抓不全——所以把操作随机化，每步之后核一遍所有派生。
//
// 每个不变量都对应一次真实修复（见括号），改坏了会红：
//   A 滚位在 [0, ScrollMax]（R68/R77：钳制漏点）
//   B 滚位是行距的整数倍（RowPitch 是滚动单位，半行位＝首行被切）
//   C 侧栏滚位在 [0, 侧栏上限]（R68）
//   D g_curGroup 与每个条目的组号都在 [0, g_nGroups)（删组/换组编号平移）
//   E 视图表恰好等于"当前组内的条目，按配置顺序"（R69：缓存作废漏点）
//   F g_viewEnd 指向最后一个非空条目之后（R44/R63：滚动与键盘末界都读它）
//   G 撤销一步之后派生全部回到旧世界（R69：UndoRestore 的作废点）
//
// 用法：seqtest.exe [seed ...]   不给种子则跑固定四个（可复现）。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static int g_checked;
static BOOL g_quiet;                  // 自检故意制造错误时别刷屏
static int g_op = -1, g_step = -1;    // 出问题时能指出是哪个操作（复现靠 seed+step+op）

static void Chk(BOOL c, const char *what, int a, int b)
{
    if (c) return;
    g_fail++;                        // 计数不受 quiet 影响：自检靠它判断“有没有牙齿”
    if (!g_quiet && g_fail <= 12) {  // 逐条刷屏没意义：前 12 条足够定位
        printf("FAIL  %s  op=%d step=%d items=%d groups=%d cur=%d  (%d, %d)\n",
               what, g_op, g_step, g_nItems, g_nGroups, g_curGroup, a, b);
        fflush(stdout);
    }
}

// ---------------------------------------------------------------- 随机数
static unsigned g_seed;
static unsigned Rnd(void)               // xorshift32：定种子可复现
{
    g_seed ^= g_seed << 13; g_seed ^= g_seed >> 17; g_seed ^= g_seed << 5;
    return g_seed;
}
static int RndInt(int n) { return n <= 1 ? 0 : (int)(Rnd() % (unsigned)n); }

// ---------------------------------------------------------------- 派生状态全量核对
// 只在无过滤词时跑：那时视图 = 当前组条目按序，模型一眼可核对，不需要复制
// MatchScore 的排序规则（复制一份等于把被测逻辑换个地方再写一遍）
static void CheckAll(void)
{
    g_checked++;
    g_quiet = TRUE;

    // D：编号有效
    Chk(g_curGroup >= 0 && g_curGroup < g_nGroups, "curGroup 越界", g_curGroup, g_nGroups);
    Chk(g_nItems >= 0 && g_nItems <= MAX_ITEMS, "条目数越界", g_nItems, MAX_ITEMS);
    Chk(g_nGroups >= 1 && g_nGroups <= MAX_GROUPS, "分组数越界", g_nGroups, MAX_GROUPS);
    for (int i = 0; i < g_nItems; i++)
        if (g_items[i].group < 0 || g_items[i].group >= g_nGroups) {
            Chk(FALSE, "条目组号越界", i, g_items[i].group);
            break;
        }

    // A/B：滚位
    int maxS = ScrollMax();
    Chk(g_scroll >= 0 && g_scroll <= maxS, "滚位越界", g_scroll, maxS);
    Chk(maxS % RowPitch() == 0, "滚动上限不是行距整数倍", maxS, RowPitch());
    Chk(g_scroll % RowPitch() == 0, "滚位不在行边界上", g_scroll, RowPitch());

    // C：侧栏滚位
    int listH = SidebarContentH(), viewH = g_ch - g_titleH;
    int maxG = listH > viewH ? listH - viewH : 0;
    Chk(g_grpScroll >= 0 && g_grpScroll <= maxG, "侧栏滚位越界", g_grpScroll, maxG);

    // E：视图表 == 当前组条目按序
    if (!g_viewValid) ViewRebuild();
    int n = 0, end = 0;
    for (int i = 0; i < g_nItems; i++) {
        if (g_items[i].group != g_curGroup) continue;
        if (n >= g_viewN || g_viewIdx[n] != i) {
            Chk(FALSE, "视图表与当前组条目不一致", n, i);
            return;                    // 后面按 n 索引：错位了就别再查
        }
        n++;
        if (g_items[i].path[0]) end = n;
    }
    Chk(g_viewN == n, "视图条目数不对（缓存停在旧成员表）", g_viewN, n);

    // F：g_viewEnd
    Chk(g_viewEnd == end, "g_viewEnd 没跟着内容走（滚动/键盘末界会算错）", g_viewEnd, end);
}

// ---------------------------------------------------------------- 操作
static const WCHAR *NAME_POOL[] = { L"cmd", L"记事本", L"term", L"a", L"zzz", L"Q" };
#define NNAME ((int)(sizeof NAME_POOL / sizeof NAME_POOL[0]))
static const WCHAR *PATH_POOL[] = { L"C:\\Windows\\notepad.exe", L"C:\\x.exe", L"", L"D:\\工具\\b.exe" };
#define NPATH ((int)(sizeof PATH_POOL / sizeof PATH_POOL[0]))

static void DoOp(int op)
{
    // 进每个操作前先把视图缓存刷成“有效”：否则上一个操作留下的“已作废”会把这次
    // 写点漏刷的痕迹盖掉（CheckAll 一重建就看不出来了）。这样每个写点都得自己
    // 负责作废——雷丢掉了立刻红
    if (!g_viewValid) ViewRebuild();
    int i = g_nItems ? RndInt(g_nItems) : 0;
    int vi = ViewCount() ? RndInt(ViewCount()) : 0;
    switch (op) {
    case 0: case 1: case 2:                 // 加条目（多半都在当前组，让视图非空）
        AddItemRaw(NAME_POOL[RndInt(NNAME)], PATH_POOL[RndInt(NPATH)],
                   RndInt(4) ? g_curGroup : RndInt(g_nGroups), NULL, NULL);
        break;
    case 3:                                 // 改组号（R69 的写入口）
        if (g_nItems) ItemSetGroup(i, RndInt(g_nGroups));
        break;
    case 4:                                 // 改文本（名字/路径影响 g_viewEnd）
        // 按产品协议成对用：名字/路径/提示一改就得重算视图（R73 的 dialog 路径、
        // 粘贴路径、AddItemRaw 都是这么配的）。只调 ItemSetText 不刷视图不是
        // 产品会做的事，测试也不该要求它自己会刷
        if (g_nItems) {
            ItemSetText(&g_items[i], NAME_POOL[RndInt(NNAME)], PATH_POOL[RndInt(NPATH)], NULL, NULL);
            ViewDirty();
            ClampScroll();
        }
        break;
    case 5: if (ViewCount()) InsertSlotAt(vi); break;      // R64/R76 的槽位三兄弟
    case 6: if (ViewCount()) ClearSlotAt(vi); break;
    case 7: if (ViewCount()) DeleteSlotAt(vi); break;
    case 8:                                 // 切组（R62：滚位备忘）
        SelectGroup(RndInt(g_nGroups));
        break;
    case 9:                                 // 建组（与 NewGroup 弹框后同一套动作）
        if (g_nGroups < MAX_GROUPS) {
            UndoPush();
            int ni = AddGroup(L"新组");
            if (ni >= 0) SelectGroup(ni);
        }
        break;
    case 10: if (g_nGroups > 1) DeleteGroup(RndInt(g_nGroups)); break;
    case 11: if (g_nGroups > 1) MoveGroup(RndInt(g_nGroups), RndInt(g_nGroups)); break;
    case 12: case 13:                       // 滚轮（步长必须整行，R44）
        g_scroll += RndInt(3) ? RowPitch() * (1 + RndInt(3)) : -RowPitch() * (1 + RndInt(3));
        ClampScroll();
        break;
    case 14:                                // 侧栏滚轮
        g_grpScroll += RndInt(3) ? g_grpH : -g_grpH;
        ClampGrpScroll();
        break;
    case 15:                                // 改窗口尺寸（R63/R68 的钳制路径）
        g_cw = 300 + RndInt(700); g_ch = 200 + RndInt(400);
        UpdateCell(); ClampScroll(); ClampGrpScroll();
        break;
    case 16: case 17: {                     // 撤销一步：派生必须整体回到旧世界
        UndoPush();
        if (g_nItems) ClearSlotAt(i);
        if (UndoPop()) { ClearFilter(); ViewDirty(); ClampScroll(); ClampGrpScroll(); }
        break;
    }
    default: break;
    }
}

static void Reset(void)
{
    g_nItems = 0; g_nGroups = 1; g_curGroup = 0;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"组");
    g_scroll = g_scrollTo = 0; g_grpScroll = 0;
    g_dpi = 96; g_cw = 800; g_ch = 600;
    g_sideW = 110; g_gap = 6; g_cellBase = 96; g_titleH = 30;
    g_grpH = 34; g_grpPadY = 6;
    g_filter[0] = 0;
    UpdateCell(); ViewDirty(); ClampScroll(); ClampGrpScroll();
    while (g_undoN) UndoPop();
    // 开门就三组：只剩一组时“改组号”全是空操作，漏刷视图的写点测不出来。
    // 用 AddGroup 而不是 NewGroup：后者先弹命名框（RunDialog），无窗口时直接
    // return——探针里调它等于什么都没做，而测试会静静地只跑一个组（踩过一次）
    AddGroup(L"组2"); AddGroup(L"组3");
    g_curGroup = 0; ViewDirty(); ClampScroll();
}

// 自检：属性必须真能看见“缓存停在旧值”这种错。做法是直接在 g_items 上写字、
// 故意不调 ViewDirty，然后要求 CheckAll 必须报错。这一步不用改产品代码、也不用
// 外部埋雷，每次跑都在自证有没有牙齿（曾经偷偷没牙：DoOp 开头重建缓存把痕迹盖掉了）
static void SelfTest(void)
{
    int saved = g_fail;
    Reset();
    AddItemRaw(L"A", L"C:\\a.exe", 0, NULL, NULL);
    AddItemRaw(L"B", L"C:\\b.exe", 0, NULL, NULL);
    ViewRebuild();
    g_items[0].group = 1;        // 挪出当前组，故意不作废视图
    CheckAll();
    BOOL teeth = (g_fail > saved);
    if (!teeth) {
        printf("自检诊断: valid=%d viewN=%d viewIdx0=%d items=%d groups=%d\n",
               (int)g_viewValid, g_viewN, g_viewIdx[0], g_nItems, g_nGroups);
    }
    g_fail = saved;
    if (!teeth) { printf("FAIL  自检：视图缓存的陈旧值没被抓住（属性没牙齿）\n"); g_fail++; }
}

int main(int argc, char **argv)
{
    static const unsigned seeds[] = { 1u, 0x1234567u, 0xC0FFEEu, 0xBADF00D0u };
    int nseeds = (int)(sizeof seeds / sizeof seeds[0]);
    SelfTest();
    for (int s = 0; s < nseeds; s++) {
        unsigned seed = (argc > s + 1) ? (unsigned)strtoul(argv[s + 1], NULL, 0) : seeds[s];
        g_seed = seed ? seed : 1u;
        Reset();
        for (int step = 0; step < 3000; step++) {
            if (g_nItems > 40 || g_nGroups > 6) Reset();   // 别让它无限长大
            g_op = RndInt(18); g_step = step;
            DoOp(g_op);
            CheckAll();        }
    }
    printf("%s  seqtest checked %d 步\n", g_fail ? "FAIL" : "PASS", g_checked);
    return g_fail ? 1 : 0;
}
