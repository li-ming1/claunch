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
    // I：切组备忘里存的也是滚位，会被原样恢复成 g_scroll——它也得是行距整数倍。
    // 只查当前及之前的组：新组的 0 天然合法
    for (int i = 0; i < g_nGroups && i < MAX_GROUPS; i++)
        if (g_groups[i].scroll % RowPitch()) {
            Chk(FALSE, "切组备忘里的滚位不在行边界上", i, g_groups[i].scroll);
            break;
        }
    if (g_scroll % RowPitch())
        printf("      诊断 scroll=%d pitch=%d cell=%d gap=%d cellBase=%d dpi=%d\n",
               g_scroll, RowPitch(), g_cell, g_gap, g_cellBase, g_dpi);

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
static const WCHAR *NAME_POOL[] = { L"cmd", L"记事本", L"term", L"a", L"zzz", L"Q",
                                    L"a|b", L" 空格 ", L"100%", L"%7C" };   // 后三个专治转义
#define NNAME ((int)(sizeof NAME_POOL / sizeof NAME_POOL[0]))
static const WCHAR *PATH_POOL[] = { L"C:\\Windows\\notepad.exe", L"C:\\x.exe", L"", L"D:\\工具\\b.exe" };
#define NPATH ((int)(sizeof PATH_POOL / sizeof PATH_POOL[0]))
static const WCHAR *ARGS_POOL[] = { NULL, L"--flag=1", L" \"带空格 的参数\" ", L"a|b" };
#define NARGS ((int)(sizeof ARGS_POOL / sizeof ARGS_POOL[0]))

// ---------------------------------------------------------------- H：落盘→读回不动点
// 配置是用户唯一能丢的东西。这里把「随机走到的状态」写盘再读回来，逐字比：
// 名字/路径/参数/提示/组号、组名、当前组、格子大小、钉住、主题、透明、网格线、
// 窗口位置。少一样就是「改了配置、重启后变样」——数据损坏里最常见的一种，
// 而 e2e 只拿 3 个固定条目来回跑，撞不到带 '|' 或首尾空格的名字。
#define SQ_DIR L"sqt"
typedef struct { WCHAR n[48], p[MAX_PATH], a[96], t[96]; int g; } RtSnap;
static RtSnap sSnap[MAX_ITEMS];
static WCHAR sGrp[MAX_GROUPS][48];
static int sNi, sNg, sCur, sCell, sPinned, sDock, sDockPos, sHotM, sHotV;
static int sOpac, sTheme, sLines, sRect[4];

static void RtSnapTake(void)
{
    sNi = g_nItems; sNg = g_nGroups; sCur = g_curGroup; sCell = g_cellBase;
    sPinned = g_pinned; sDock = g_dock; sDockPos = g_dockPos;
    sHotM = (int)g_hotMods; sHotV = (int)g_hotVk;
    sOpac = g_opacity; sTheme = (int)g_theme; sLines = g_gridLines;
    // Rect 的真相是窗口：SaveConfig 写的就是 GetWindowRect，读回后落在 g_saved*
    RECT wr = { 0, 0, 0, 0 };
    GetWindowRect(g_hwnd, &wr);
    sRect[0] = wr.left; sRect[1] = wr.top; sRect[2] = wr.right - wr.left; sRect[3] = wr.bottom - wr.top;
    for (int i = 0; i < g_nItems; i++) {
        wcpy(sSnap[i].n, ACNT(sSnap[i].n), g_items[i].name);
        wcpy(sSnap[i].p, ACNT(sSnap[i].p), g_items[i].path);
        wcpy(sSnap[i].a, ACNT(sSnap[i].a), g_items[i].args);
        wcpy(sSnap[i].t, ACNT(sSnap[i].t), g_items[i].tip);
        sSnap[i].g = g_items[i].group;
    }
    for (int g = 0; g < g_nGroups; g++) wcpy(sGrp[g], ACNT(sGrp[g]), g_groups[g].name);
}

static BOOL SameW(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static void RtSnapDiff(const char *when)
{
    Chk(g_nItems == sNi, when, g_nItems, sNi);
    Chk(g_nGroups == sNg, when, g_nGroups, sNg);
    if (g_nItems == sNi && g_nGroups == sNg) {
        Chk(g_curGroup == sCur, when, g_curGroup, sCur);
        Chk(g_cellBase == sCell, when, g_cellBase, sCell);
        Chk((int)g_pinned == sPinned, when, (int)g_pinned, sPinned);
        Chk(g_dock == sDock && g_dockPos == sDockPos, when, g_dock, sDock);
        Chk((int)g_hotMods == sHotM && (int)g_hotVk == sHotV, when, (int)g_hotVk, sHotV);
        Chk(g_opacity == sOpac && (int)g_theme == sTheme && g_gridLines == sLines,
            when, g_opacity, sOpac);
        Chk(g_savedX == sRect[0] && g_savedY == sRect[1] &&
            g_savedW == sRect[2] && g_savedH == sRect[3], when, g_savedW, sRect[2]);
        for (int i = 0; i < g_nItems; i++) {
            if (!SameW(g_items[i].name, sSnap[i].n) || !SameW(g_items[i].path, sSnap[i].p) ||
                !SameW(g_items[i].args, sSnap[i].a) || !SameW(g_items[i].tip, sSnap[i].t) ||
                g_items[i].group != sSnap[i].g) {
                if (g_fail <= 12) {           // 哪个字段、读回来是什么：不然只能靠猜
                    printf("FAIL  %s 条目%d name[%ls→%ls] path[%ls→%ls] args[%ls→%ls] tip[%ls→%ls] grp%d→%d\n",
                           when, i, sSnap[i].n, g_items[i].name, sSnap[i].p, g_items[i].path,
                           sSnap[i].a, g_items[i].args, sSnap[i].t, g_items[i].tip,
                           sSnap[i].g, g_items[i].group);
                    fflush(stdout);
                }
                Chk(FALSE, when, i, g_items[i].group);
                break;
            }
        }
        for (int g = 0; g < g_nGroups; g++)
            if (!SameW(g_groups[g].name, sGrp[g])) {
                if (g_fail <= 12) {
                    printf("FAIL  %s 组%d 名[%ls→%ls]\n", when, g, sGrp[g], g_groups[g].name);
                    fflush(stdout);
                }
                Chk(FALSE, when, g, 0);
                break;
            }
    }
}

// 写盘 → 读回 → 逐字比。返回值是真落盘了（失败时别把“没写成”当成“读回来一样”）
static BOOL RoundTrip(const char *when)
{
    static BOOL dirMade;
    if (!dirMade) {
        CreateDirectoryW(SQ_DIR, NULL);
        wcpy(g_ini, MAX_PATH, SQ_DIR L"\\claunch.ini");
        DeleteFileW(g_ini);
        dirMade = TRUE;
    }
    RtSnapTake();
    g_cfgDirty = FALSE;
    SaveConfig();
    if (g_cfgDirty) { Chk(FALSE, "落盘失败（本轮不动点没测到）", 0, 0); return FALSE; }
    LoadConfig();
    RtSnapDiff(when);
    return TRUE;
}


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
                   RndInt(4) ? g_curGroup : RndInt(g_nGroups),
                   ARGS_POOL[RndInt(NARGS)], ARGS_POOL[RndInt(NARGS)]);
        break;
    case 3:                                 // 改组号（R69 的写入口）
        if (g_nItems) MoveItemToGroup(i, RndInt(g_nGroups));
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
    g_quiet = TRUE;              // 这条错是故意造的
    CheckAll();
    g_quiet = FALSE;
    BOOL teeth = (g_fail > saved);
    if (!teeth) {
        printf("自检诊断: valid=%d viewN=%d viewIdx0=%d items=%d groups=%d\n",
               (int)g_viewValid, g_viewN, g_viewIdx[0], g_nItems, g_nGroups);
    }
    g_fail = saved;
    if (!teeth) { printf("FAIL  自检：视图缓存的陈旧值没被抓住（属性没牙齿）\n"); g_fail++; }
}

// 敌意配置：把一份好配置弄坏再 LoadConfig。查的是 hostile input → 派生状态 这层：
// 前面的随机序列只喂它自己产生的正常输入，坏文件只有 e2e 里三板（gap/blank/lsb）。
// 契约（LoadConfig 末尾）：至少一组、当前组在界内、视图/滚位自洽；而「一条都没读
// 出来」不等于「删干净」——原文必须原样落在 .bak 里。
static BOOL RdAll(const WCHAR *p, BYTE **out, DWORD *n)
{
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    LARGE_INTEGER sz;
    if (!GetFileSizeEx(f, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 1 << 20) { CloseHandle(f); return FALSE; }
    BYTE *b = (BYTE *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)sz.QuadPart + 1);
    DWORD got = 0;
    BOOL ok = b && ReadFile(f, b, (DWORD)sz.QuadPart, &got, NULL) && got == (DWORD)sz.QuadPart;
    CloseHandle(f);
    if (!ok) { if (b) HeapFree(GetProcessHeap(), 0, b); return FALSE; }
    *out = b; *n = got;
    return TRUE;
}

static BOOL WrAll(const WCHAR *p, const BYTE *b, DWORD n)
{
    HANDLE f = CreateFileW(p, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    DWORD put = 0;
    BOOL ok = WriteFile(f, b, n, &put, NULL) && put == n;
    CloseHandle(f);
    return ok;
}

static void FuzzIni(void)
{
    WCHAR bak[MAX_PATH];
    if (!IniSibling(bak, ACNT(bak), BAKNAME)) { printf("FAIL  敌意配置：算不出 .bak 路径\n"); g_fail++; return; }
    for (int r = 0; r < 40; r++) {
        SaveConfig();                       // 每轮都从一份好配置出发
        BYTE *b = NULL; DWORD n = 0;
        if (!RdAll(g_ini, &b, &n) || n < 32) { printf("FAIL  敌意配置：读不回刚写的配置\n"); g_fail++; return; }
        int kind = r % 5;
        DWORD len = n;
        switch (kind) {
        case 0: len = n / 2; break;                         // 从中间截断
        case 1: for (DWORD i = 0; i < 8; i++) b[i] = 0; break;   // 头部（BOM/首行）清零
        case 2: b[Rnd() % n] ^= 0x5A; break;                // 随机翻一位（可能仍然合法）
        case 3: {                                            // 撑爆：追加 400 行条目
            static const char pad[] = "I200=|C:\\x.exe|0||\r\n";
            DWORD extra = 400 * (DWORD)(sizeof pad - 1);
            BYTE *big = (BYTE *)HeapAlloc(GetProcessHeap(), 0, n + extra);
            if (!big) { HeapFree(GetProcessHeap(), 0, b); printf("FAIL  敌意配置：分配不出追加缓冲\n"); g_fail++; return; }
            memcpy(big, b, n);
            for (int k = 0; k < 400; k++) memcpy(big + n + k * (sizeof pad - 1), pad, sizeof pad - 1);
            HeapFree(GetProcessHeap(), 0, b);
            b = big; len = n + extra;
            break;
        }
        case 4: len = 200; if (len > n) len = n;
                for (DWORD i = 0; i < len; i++) b[i] = 0xFF; break;   // 纯垃圾
        }
        if (!WrAll(g_ini, b, len)) { HeapFree(GetProcessHeap(), 0, b); printf("FAIL  敌意配置：写不进坏配置\n"); g_fail++; return; }
        DeleteFileW(bak);                    // 每轮清一次，验证「坏文件会留底」不是上一轮残留
        g_op = -1; g_step = -1;
        LoadConfig();
        CheckAll();
        Chk(g_nGroups >= 1, "敌意配置后没有兜底分组", g_nGroups, 1);
        Chk(g_curGroup >= 0 && g_curGroup < g_nGroups, "敌意配置后当前组越界", g_curGroup, g_nGroups);
        if (kind == 3 || kind == 4) {       // 装不下 / 一条也读不懂 = 产品自己丢了东西
            Chk(GetFileAttributesW(bak) != INVALID_FILE_ATTRIBUTES,
                "配置读不懂/装不下，却没留 .bak", kind, 0);
            BYTE *bb = NULL; DWORD bn = 0;
            if (RdAll(bak, &bb, &bn)) {
                Chk(bn == len && (bn == 0 || memcmp(bb, b, bn) == 0), "留底的不是原文", (int)bn, (int)len);
                HeapFree(GetProcessHeap(), 0, bb);
            }
        }
        HeapFree(GetProcessHeap(), 0, b);
    }
    Reset();                                 // 立刻回到干净状态
}

// DPI 变化这条路（字体/笔刷/栅格/滚钳/图标缓存重建）在门禁里从没被走过：真机上要走它得
// 换显示器或改缩放。探针里直接调处理器，只量「量得出来」的四样：dpi 生效、字高跟着变、
// 滚位在新行高下仍合法、反复切换不漏 GDI。托盘图标重建在无桌面会话里跳过（g_trayIcon 为 0）。
static void DpiTest(void)
{
    Reset();
    for (int i = 0; i < 60; i++)
        AddItemRaw(L"n", L"C:\\w.exe", 0, NULL, NULL);
    g_scroll = ScrollMax() / 2;          // 滚到中段：行高变了不重钳就会滚过尾部
    if (g_scroll <= 0) { printf("skip  dpi：内容一屏装下了，测不到滚钳\n"); return; }
    RECT r;
    r.left = 100; r.top = 100; r.right = 1200; r.bottom = 900;
    g_applySavedRect = FALSE;
    OnDpiChanged(g_hwnd, MAKELONG(144, 144), (LPARAM)&r);
    if (g_dpi != 144) { printf("FAIL  dpi：处理器没把 g_dpi 改成 144（实得 %d）\n", g_dpi); g_fail++; }
    if (g_titleH != (34 * 144 + 48) / 96) {
        printf("FAIL  dpi：标题栏高没跟 DPI 重算（%d，应为 51）\n", g_titleH); g_fail++; }
    // 字体必须换成新 DPI 的：旧字体在 144 下画出来是「小一号但不模糊」，最容易被当成正常
    {
        LOGFONTW lf;
        ZeroMemory(&lf, sizeof lf);
        if (!g_font || !GetObjectW(g_font, sizeof lf, &lf) || lf.lfHeight != -MulDiv(9, 144, 72)) {
            printf("FAIL  dpi：正文字体没按新 DPI 重建（lfHeight=%d，应为 %d）\n",
                   g_font ? lf.lfHeight : 0, -MulDiv(9, 144, 72));
            g_fail++;
        }
    }
    CheckAll();                            // 视图/滚位在新几何下仍自洽
    g_scroll = ScrollMax();
    g_applySavedRect = FALSE;
    OnDpiChanged(g_hwnd, MAKELONG(144, 144), (LPARAM)&r);
    g_applySavedRect = FALSE;
    OnDpiChanged(g_hwnd, MAKELONG(96, 96), (LPARAM)&r);
    // 相反方向：从高 DPI 掉回低 DPI，行高变小、行数不变→上限变小。
    // 不重钳就从远处掉出界（R68 同型：画到标题栏上方/尾部露白）
    {
        int sm = ScrollMax();
        if (g_scroll > sm || g_scroll < 0) {
            printf("FAIL  dpi：降回 96 后滚位 %d 超出上限 %d（没有重新钳制）\n", g_scroll, sm);
            g_fail++;
        }
    }
    // 反复切换：字体/笔刷/GDI 对象每次重建，漏一个就是几十个句柄。
    // 前三次切换各多出 1 个对象、之后恒定——那不是泄漏，是首次用到才建的惰性对象，
    // 所以先跑四次预热再量平稳态：每次漏一个的话 20 次就是 +20，预热呑不下。
    {
        for (int i = 0; i < 4; i++) {
            g_applySavedRect = FALSE;
            OnDpiChanged(g_hwnd, MAKELONG((i & 1) ? 96 : 144, (i & 1) ? 96 : 144), (LPARAM)&r);
        }
        DWORD a = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        for (int i = 0; i < 20; i++) {
            g_applySavedRect = FALSE;
            OnDpiChanged(g_hwnd, MAKELONG((i & 1) ? 96 : 144, (i & 1) ? 96 : 144), (LPARAM)&r);
        }
        DWORD b = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        if (b > a + 2) {
            printf("FAIL  dpi：20 次切换 GDI 对象 %lu→%lu（重建路径上有没删的）\n", a, b);
            g_fail++;
        }
    }
    g_dpi = 96; ScaleMetrics(); MakeFontsAndBrushes();
}

int main(int argc, char **argv)
{
    static const unsigned seeds[] = { 1u, 0x1234567u, 0xC0FFEEu, 0xBADF00D0u };
    int nseeds = (int)(sizeof seeds / sizeof seeds[0]);
    // 落盘要一个窗口（SaveConfig 开头 if (!g_hwnd) return;，Rect 也取自 GetWindowRect）。
    // 这里给一个 DefWindowProc 的素窗口：真实的矩形、零初始化、没有 OnCreate 的副作用
    // （不去抢全局热键、不挂钩子、不进托盘）。无桌面会话就报“未测量”而不是报绿。
    {
        WNDCLASSW wc;
        ZeroMemory(&wc, sizeof wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = GetModuleHandleW(NULL);
        wc.lpszClassName = L"seqprobe";
        RegisterClassW(&wc);
        g_hwnd = CreateWindowExW(0, L"seqprobe", L"p", WS_POPUP,
                                 100, 100, 800, 600, NULL, NULL, wc.hInstance, NULL);
    }
    if (!g_hwnd) { printf("skip  seqtest：无窗口（无桌面会话），落盘不动点未测\n"); return 2; }
    SelfTest();
    // 不动点比较器自己也得有牙：快照后改一个字符，SnapDiff 必须报
    {
        int saved = g_fail;
        Reset();
        AddItemRaw(L"A", L"C:\\a.exe", 0, L"--x", NULL);
        RtSnapTake();
        g_items[0].name[0] = L'Z';
        g_quiet = TRUE;                     // 故意制造的不一致：只为量牙口
        RtSnapDiff("不动点比较器看不见字串差异");
        g_quiet = FALSE;
        BOOL teeth = (g_fail > saved);
        g_fail = saved;
        if (!teeth) { printf("FAIL  自检：不动点比较器没牙齿（写盘对比全绿也是假的）\n"); g_fail++; }
    }
    for (int s = 0; s < nseeds; s++) {
        unsigned seed = (argc > s + 1) ? (unsigned)strtoul(argv[s + 1], NULL, 0) : seeds[s];
        g_seed = seed ? seed : 1u;
        Reset();
        for (int step = 0; step < 3000; step++) {
            if (g_nItems > 40 || g_nGroups > 6) Reset();   // 别让它无限长大
            g_op = RndInt(18); g_step = step;
            DoOp(g_op);
            CheckAll();
            // 每 97 步（质数，和 18 个操作错开相位）把当前状态写盘再读回来
            if (step % 97 == 96) RoundTrip("落盘再读回，状态变了");
        }
    }
    FuzzIni();
    DpiTest();
    printf("%s  seqtest checked %d 步, fail=%d\n", g_fail ? "FAIL" : "PASS", g_checked, g_fail);
    return g_fail ? 1 : 0;
}
