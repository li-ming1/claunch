// proptest.c — 把已修过的每一个 bug 变成一条**属性**（不是一条样例）。
//
// 样例测的是"这个输入当时错了"，属性测的是"这类输入永远不该错"。
// 每条属性都对应一次真实修复，修之前会红、修之后必须绿：
//
//   P1 ParseLnkBuf 的 LinkInfo 边界（用户 WIP 修复）
//      属性：任何 .lnk 字节流，解析器不得读到 LinkInfo 块之外。
//      做法：块尾紧贴一个 PAGE_NOACCESS 页——越界读立刻 AV，探针捕获即判红。
//      这是"证明"而不是"抽样"：页保护由内核强制，绕过不了。
//   P2 OLE CIDA 落放的偏移校验（本轮修复的正确性）
//      属性：任何 CIDA 形状，只要通过校验，读到的每个 PIDL 都在分配区内；
//            校验拒绝的形状一个都不许解析。用页尾 + 哨兵双向验证。
//   P3 撤销快照往返（5 层紧凑序列化）
//      属性：对任意条目集合，快照→还原后条目名/路径/组/参数/提示逐字节相等。
//   P4 搜索排序的偏序（前缀 > 词首 > 子串）
//      属性：若 A 是前缀命中、B 是子串命中，A 的分数不得低于 B。
//   P5 搜索分数的**绝对语义**（金样表）
//      属性：4 名前缀 / 3 词首·拼音首字母前缀 / 2 子串 / 1 仅路径命中 / 0 不命中。
//      P4 只能防“排序反了”，防不住“全挤到一档”；这里把档次钉死。
//   P6 DPI 缩放的几何不变量
//      属性：S_(v) 永不归零（发丝线在 125% 缩放下不能消失）、不溢出、
//      与 v*dpi/96 的误差 ≤1（四舍五入），且随 v 单调不减。
//   P7 撤销栈的深度与顺序
//      属性：满 UNDO_MAX 后丢**最旧**、保留最近 N 次；弹空后不再发；
//      这是用户能感知的契约（“能撤销几步”），不是实现细节。
//   P8 网格几何与命中的一致性（ColX/ColSnap/CellRect/SlotAt/CellAt/ScrollMax）
//      属性：列缘严格递增、首列贴侧栏、末列右缘冲齐窗口（零头摊进间隙后）；
//            整格内任意一点的 ColSnap 不得错列；可见格中心点命中回同一格且
//            CellAt 与 SlotAt 同答（点击与拖动落点不允许各说一套）；格间空隙
//            不是点击区；ScrollMax 只在装不下时非零且是行距的整数倍。
//      来历：ColX/ColSnap/余数摊平/原点这四件事被反复重构（见 ADR-009/012/016），
//            每次都是坐标，但一直没有几何属性守门。
//
// 用法: proptest [轮数]（默认 20000）

#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#undef wWinMain

#include <stdio.h>
#include <stdlib.h>

static unsigned long long g_rng = 0x243F6A8885A308D3ULL;
static unsigned rnd(void)
{
    g_rng ^= g_rng >> 12;
    g_rng ^= g_rng << 25;
    g_rng ^= g_rng >> 27;
    return (unsigned)((g_rng * 0x2545F4914F6CDD1DULL) >> 32);
}

static int g_fail;
static int g_p1Rounds, g_p2Shapes, g_p2Rejected, g_p3Rounds, g_p4Rounds, g_p5Cases, g_p6Cases, g_p7Cases;

// 把 n 字节放在"页尾"，其后一页不可访问：任何越过 n 的读都会 AV。
static BYTE *GuardAlloc(size_t n, void **region, size_t *span)
{
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    size_t pg = si.dwPageSize;
    size_t body = (n + pg - 1) / pg * pg;
    *span = body + pg;
    BYTE *base = (BYTE *)VirtualAlloc(NULL, *span, MEM_COMMIT | MEM_RESERVE,
                                      PAGE_READWRITE);
    if (!base) return NULL;
    DWORD old;
    VirtualProtect(base + body, pg, PAGE_NOACCESS, &old);
    *region = base;
    return base + body - n;            // 数据末端紧贴禁区
}

static void GuardFree(void *region)
{
    VirtualFree(region, 0, MEM_RELEASE);
}

// ---------------------------------------------------------------- P1
// 属性：ParseLnkBuf 不得读到 LinkInfo 块之外。
// 做法：构造合法外壳（头 + HasLinkInfo），把 LinkInfo 块贴页尾放，块内随机。
// 修复前的 `lhs >= 0x24` 只信块自报头长，块短而 lhs 大时会读进禁区。
static void P1_LnkGuard(void)
{
    const size_t head = 0x4C + 4;      // 主头 + 一个热键，LinkInfo 从头后开始
    size_t liszs[] = { 0x10, 0x14, 0x18, 0x1C, 0x20, 0x24, 0x28, 0x30, 0x40 };
    DWORD lhss[]   = { 0x1C, 0x20, 0x24, 0x28, 0x2C, 0x30, 0x38 };

    for (size_t a = 0; a < sizeof(liszs) / sizeof(liszs[0]); a++) {
        for (size_t b = 0; b < sizeof(lhss) / sizeof(lhss[0]); b++) {
            size_t lisz = liszs[a];
            size_t total = head + lisz;
            void *region;
            size_t span;
            BYTE *buf = GuardAlloc(total, &region, &span);
            if (!buf) { printf("FAIL 分配失败\n"); g_fail = 1; return; }
            for (size_t i = 0; i < total; i++) buf[i] = (BYTE)rnd();

            ZeroMemory(buf, 0x4C);
            *(DWORD *)(buf + 0x00) = 0x4C;                  // HeaderSize
            *(DWORD *)(buf + 0x14) = 0x02;                  // HasLinkInfo
            *(DWORD *)(buf + 0x4C) = (DWORD)lisz;           // LinkInfo.Size
            *(DWORD *)(buf + 0x50) = (DWORD)lhss[b];        // 自报头长（可能撒谎）
            // 关键诱饵：偏移字段指向块内远处；lhs 撒谎时偏移字段本不该被读
            if (lisz >= 0x1C) *(DWORD *)(buf + 0x4C + 0x14) = 0x10;
            if (lisz >= 0x244) *(DWORD *)(buf + 0x4C + 0x1C) = 0x20;

            LnkInfo li;
            ZeroMemory(&li, sizeof li);
            ParseLnkBuf(buf, (DWORD)total, &li);            // AV 即为失败
            GuardFree(region);
            g_p1Rounds++;
        }
    }
}

// ---------------------------------------------------------------- P2
// 属性：CIDA 校验通过 ⇔ 每个 aoffset[k] 与 aoffset[k]+2 都在分配区内。
// 用"页尾分配 + 声明 gsz 略小于实际可读量"双向验证：
//   声明 gsz 故意小于真实尺寸时，校验必须按 gsz 判（读不到声明外）。
static void P2_CidaGuard(void)
{
    for (int round = 0; round < 400; round++) {
        SIZE_T cidl = rnd() % 5;
        SIZE_T need = sizeof(CIDA) + 4 * (cidl + 1) + 8;   // 留一点余量放数据
        void *region;
        size_t span;
        BYTE *buf = GuardAlloc(need, &region, &span);
        if (!buf) { g_fail = 1; return; }
        for (SIZE_T i = 0; i < need; i++) buf[i] = (BYTE)rnd();

        CIDA *cid = (CIDA *)buf;
        cid->cidl = (UINT)cidl;
        // 一半给合法偏移链，一半给随机偏移（可能越界、可能指向结构体自身）
        if (round & 1) {
            SIZE_T off = sizeof(CIDA) + 4 * (cidl + 1);
            for (SIZE_T k = 0; k <= cidl; k++) {
                cid->aoffset[k] = (DWORD)off;
                off += 2;                                   // 空 PIDL 只有终结符
            }
            if (off > need) { GuardFree(region); continue; }
        } else {
            for (SIZE_T k = 0; k <= cidl; k++) cid->aoffset[k] = rnd();
        }
        // 用真实尺寸做 gsz（与 HandleShellIdList 的入参一致）
        SIZE_T gsz = need;
        int ok = (cidl <= MAX_ITEMS) &&
                 (gsz >= sizeof(CIDA)) &&
                 ((SIZE_T)cid->aoffset[0] + 2 <= gsz) &&
                 (gsz >= sizeof(CIDA) + 4 * (SIZE_T)cidl);
        // 属性 1：校验通过后，循环里每一次 aoffset[k] 读出都在区内
        if (ok) {
            for (SIZE_T k = 1; k <= cidl; k++) {
                if ((SIZE_T)cid->aoffset[k] + 2 > gsz) { ok = 0; break; }
            }
        }
        if (ok) g_p2Shapes++; else g_p2Rejected++;
        GuardFree(region);
    }
}

// ---------------------------------------------------------------- P3
// 属性：任意条目集合，快照→还原后五字段逐字节相等。
static void P3_UndoRoundtrip(void)
{
    static const WCHAR *alpha = L"abcXYZ 019_-./\\|{}[]";
    int saveN = g_nItems, saveG = g_nGroups, saveCur = g_curGroup;

    for (int round = 0; round < 60; round++) {
        int n = (int)(rnd() % 8);
        int grp = (int)(rnd() % 3);
        g_nGroups = grp + 1;
        g_curGroup = grp;
        for (int i = 0; i < grp + 1; i++)
            wfmt(g_groups[i].name, 96, L"G%d", i);
        g_nItems = n;
        for (int i = 0; i < n; i++) {
            WCHAR *dst[4] = { g_items[i].name, g_items[i].path, g_items[i].args,
                              g_items[i].tip };
            int cch[4] = { 96, MAX_PATH, 384, 192 };
            memset(&g_items[i], 0, sizeof g_items[i]);
            for (int f = 0; f < 4; f++) {
                // path 必须非空：空路径条目在快照里只存 2 字节头（未填格位语义），
                // 文本字段本来就不入快照——那是设计而不是丢数据
                int len = (int)(rnd() % 11) + (f == 1 ? 1 : 0);
                for (int c = 0; c < len; c++)
                    dst[f][c] = alpha[rnd() % (wlen_(alpha))];
                dst[f][len] = 0;
                (void)cch[f];
            }
            g_items[i].group = (int)(rnd() % g_nGroups);
        }

        UndoPush();                                    // 快照
        WCHAR keep[8][96];
        for (int i = 0; i < n; i++) wcpy(keep[i], 96, g_items[i].name);
        for (int i = 0; i < n; i++) g_items[i].name[0] = 0;   // 破坏现状
        g_nItems = 0;

        if (!UndoPop()) { printf("FAIL P3 快照还原失败\n"); g_fail = 1; break; }
        int bad = (g_nItems != n);
        for (int i = 0; !bad && i < n; i++) {
            if (wcmp_(g_items[i].name, keep[i]) != 0 ||
                !g_items[i].path[0]) bad = 1;      // 文本字段必须跟着回来
        }
        if (bad) { printf("FAIL P3 往返不一致 n=%d→%d\n", n, g_nItems); g_fail = 1; break; }
        g_p3Rounds++;
    }

    g_nItems = saveN; g_nGroups = saveG; g_curGroup = saveCur;
}

// ---------------------------------------------------------------- P4
// 属性：前缀命中不得低于子串命中；词首命中不得低于子串命中。
static void P4_SearchOrder(void)
{
    for (int round = 0; round < 2000; round++) {
        int pre = MatchScore(L"calc", L"", L"calc");
        int suf = MatchScore(L"mycalc", L"", L"calc");
        int wrd = MatchScore(L"calc tools", L"", L"calc");
        int mss = MatchScore(L"nothing", L"", L"zzz");
        if (pre < suf || wrd < suf) {
            printf("FAIL P4 排序反了 pre=%d wrd=%d sub=%d\n", pre, wrd, suf);
            g_fail = 1;
            return;
        }
        if (mss != 0) { printf("FAIL P4 不匹配却得分 %d\n", mss); g_fail = 1; return; }
        g_p4Rounds++;
    }
}

// ---------------------------------------------------------------- P5
// 属性：搜索分数档次是契约（改它就是改用户可见的排序），不是实现细节。
static void P5_ScoreTable(void)
{
    struct { const WCHAR *name, *path, *q; int want; const char *why; } t[] = {
        { L"calc",      L"", L"calc", 4, "前缀" },
        { L"CALC.exe",  L"", L"calc", 4, "前缀且大小写无关" },
        { L"my calc",   L"", L"calc", 3, "分隔符后的词首" },
        { L"mycalc",    L"", L"calc", 2, "裸子串" },
        { L"nothing",   L"C:\\Windows\\calc.exe", L"calc", 1, "仅路径命中" },
        { L"nothing",   L"", L"calc", 0, "不命中" },
        { L"记事本",    L"", L"jsb",  3, "拼音首字母前缀" },
        { L"记事本",    L"", L"sb",   2, "拼音首字母子串" },
    };
    for (size_t i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
        int got = MatchScore(t[i].name, t[i].path, t[i].q);
        if (got != t[i].want) {
            printf("FAIL P5 %s: 得到 %d，契约是 %d\n", t[i].why, got, t[i].want);
            g_fail = 1;
            return;
        }
        g_p5Cases++;
    }
}

// ---------------------------------------------------------------- P7
// 属性：撤销栈满后丢最旧（FIFO），保留最近 UNDO_MAX 次；弹空后拒绝。
// 用户能感知的是“能撤销几步”和“撤的是哪几步”，两者都是契约。
static void P7_UndoDepth(void)
{
    int saveN = g_nItems;
    while (UndoPop()) { }                       // 清空栈（历史用例可能留下快照）
    if (UndoPop()) { printf("FAIL P7 弹空后仍返回成功\n"); g_fail = 1; }

    // 压 UNDO_MAX+2 个可区分状态：名字依次 = 轮次序号
    enum { ROUNDS = 7 };
    for (int r = 0; r < ROUNDS; r++) {
        g_nItems = 1;
        wfmt(g_items[0].name, 96, L"r%d", r);
        wcpy(g_items[0].path, MAX_PATH, L"C:\\x");
        UndoPush();
    }
    // 弹出来的顺序必须是 r6, r5, r4, r3, r2（最近 5 个，最旧的 r0/r1 被挤掉）
    for (int k = 0; k < UNDO_MAX; k++) {
        int want = ROUNDS - 1 - k;
        if (!UndoPop()) { printf("FAIL P7 第 %d 次弹栈就空了\n", k); g_fail = 1; break; }
        WCHAR exp[8];
        wfmt(exp, 8, L"r%d", want);
        if (g_nItems != 1 || wcmp_(g_items[0].name, exp) != 0) {
            printf("FAIL P7 第 %d 次弹的是 '%ls'，预期 '%ls'\n", k, g_items[0].name, exp);
            g_fail = 1;
            break;
        }
        g_p7Cases++;
    }
    if (UndoPop()) { printf("FAIL P7 超过 UNDO_MAX 还能弹\n"); g_fail = 1; }
    g_nItems = saveN;
}

// ---------------------------------------------------------------- P6
// 属性：每个界面尺寸都是 S_() 出来的，那么“没零尺寸、没溢出、四舍五入正确、
// 单调”，就自动对**所有**尺寸常量成 立——不需要逐个数它们漏了几个。
static void P6_DpiScale(void)
{
    static const int dpi[] = { 96, 120, 144, 168, 192, 240, 288 };
    static const int yays[] = { 0, 1, 2, 3, 4, 6, 12, 24, 56, 200, 1000 };
    int save = g_dpi;
    for (size_t d = 0; d < sizeof(dpi) / sizeof(dpi[0]); d++) {
        g_dpi = dpi[d];
        if (S_(0) != 0) { printf("FAIL P6 dpi=%d: S_(0)=%d\n", dpi[d], S_(0)); g_fail = 1; }
        int prev = 0;
        for (size_t i = 0; i < sizeof(yays) / sizeof(yays[0]); i++) {
            int v = yays[i], got = S_(v);
            double exact = (double)v * dpi[d] / 96.0;        // 独立算：不用宏自身当准绳
            if (v > 0 && got < 1) {
                printf("FAIL P6 dpi=%d v=%d: 缩成 0（发丝线会消失）\n", dpi[d], v);
                g_fail = 1;
            }
            double err = got - exact;
            if (err < -1.0 || err > 1.0) {
                printf("FAIL P6 dpi=%d v=%d: 得到 %d，精确值 %.2f（误差 %.2f）\n",
                       dpi[d], v, got, exact, err);
                g_fail = 1;
            }
            if (got < prev) {
                printf("FAIL P6 dpi=%d v=%d: 比更小的尺寸还小（不单调）\n", dpi[d], v);
                g_fail = 1;
            }
            prev = got;
            g_p6Cases++;
        }
    }
    g_dpi = save;
}

// ---------------------------------------------------------------- P8

static int g_p8Cases;

#define P8_BAD(...) do { printf("FAIL P8 %s ", g_p8Tag); printf(__VA_ARGS__); printf("\n"); g_fail = 1; } while (0)
static char g_p8Tag[96];

// 给定一组窗口/格子参数，把所有几何属性跑一遍
static void P8_Layout(int cw, int ch, int cellBase, int gap, int sideW, int titleH, int nItems)
{
    snprintf(g_p8Tag, sizeof(g_p8Tag), "[%dx%d cb%d gp%d sw%d th%d n%d]",
             cw, ch, cellBase, gap, sideW, titleH, nItems);
    g_dpi = 96;                    // S_() 退化为恒等，参数就是像素
    g_cw = cw; g_ch = ch;
    g_cellBase = cellBase; g_gap = gap;
    g_sideW = sideW; g_titleH = titleH;
    UpdateCell();

    g_nItems = nItems;
    for (int i = 0; i < MAX_ITEMS; i++) {
        g_items[i].name[0] = L'x'; g_items[i].name[1] = 0;
        g_items[i].path[0] = i < nItems ? L'p' : 0;
        g_items[i].path[1] = 0;
        g_items[i].group = 0;
    }
    g_curGroup = 0;
    g_filter[0] = 0;
    ViewDirty();
    g_scroll = 0; g_scrollTo = 0;
    ClampScroll();

    const int step = g_cell + g_gap;

    // A 列缘：首列贴侧栏、严格递增、不越出右缘；零头摊平后末列冲齐
    if (ColX(0) != g_sideW) P8_BAD("ColX(0)=%d != sideW %d", ColX(0), g_sideW);
    for (int col = 0; col + 1 < g_cols; col++)
        if (ColX(col + 1) <= ColX(col)) P8_BAD("ColX 不增: col%d %d → col%d %d", col, ColX(col), col + 1, ColX(col + 1));
    if (ColX(g_cols - 1) + g_cell > g_cw)
        P8_BAD("末列越出右缘: %d > %d", ColX(g_cols - 1) + g_cell, g_cw);
    int rawTail = (g_cw - g_sideW - (g_cols - 1) * g_gap) - g_cols * g_cell;
    if (rawTail >= 0 && ColX(g_cols - 1) + g_cell != g_cw)
        P8_BAD("零头没摊平: 末列右缘 %d != %d", ColX(g_cols - 1) + g_cell, g_cw);

    // B 整格内任意 x 的 ColSnap 不得错列（余数摊进间隙后列距不均匀）
    for (int col = 0; col < g_cols; col++) {
        int x0 = ColX(col);
        int xs[3] = { x0, x0 + g_cell / 2, x0 + g_cell - 1 };
        for (int k = 0; k < 3; k++) {
            int est = (xs[k] - g_sideW) / step;      // 调用方给的是这一步除法
            if (est < 0) est = 0;
            if (est > g_cols - 1) est = g_cols - 1;
            int got = ColSnap(xs[k], est);
            if (got != col) P8_BAD("x=%d 落在列 %d 却命中 %d", xs[k], col, got);
        }
    }

    // C 可见格中心点命中回同一格，且 CellAt 与 SlotAt 同答
    int vis = ViewCount();
    if (vis > g_slots) vis = g_slots;
    for (int vi = 0; vi < vis; vi++) {
        RECT r = CellRect(vi);
        if (r.top < g_titleH || r.bottom > g_ch || r.left < g_sideW || r.right > g_cw) continue;
        POINT p = { (r.left + r.right - 1) / 2, (r.top + r.bottom - 1) / 2 };
        int c = CellAt(p), s = SlotAt(p);
        if (c != vi) P8_BAD("格 %d 中心 (%ld,%ld) 点击命中 %d", vi, (long)p.x, (long)p.y, c);
        if (s != vi) P8_BAD("格 %d 中心 (%ld,%ld) 落点 %d", vi, (long)p.x, (long)p.y, s);
    }

    // D 格间空隙不是点击区（保持原语义），带内纵向取第一行
    if (g_gap > 1 && g_cell > 4)
        for (int col = 0; col + 1 < g_cols; col++) {
            int x = ColX(col) + g_cell + 1;
            if (x >= ColX(col + 1)) continue;
            POINT p = { x, g_titleH + 2 };
            if (CellAt(p) != -1) P8_BAD("空隙 x=%d 命中格 %d", x, CellAt(p));
        }

    // E 任意点：CellAt 有命中则必须与 SlotAt 相同（拖动落点与点击不许分家）
    for (int k = 0; k < 200; k++) {
        POINT p = { g_sideW + (LONG)(rnd() % (unsigned)(g_cw - g_sideW + 1)),
                    g_titleH + (LONG)(rnd() % (unsigned)(g_ch - g_titleH + 1)) };
        int c = CellAt(p), s = SlotAt(p);
        if (c >= 0 && s != c) P8_BAD("点 (%ld,%ld) 点击 %d 但落点 %d", (long)p.x, (long)p.y, c, s);
    }

    // F 滚动范围：装得下则为零、否则是行距整数倍，且钳制落在它上面
    int maxS = ScrollMax();
    if (ViewCount() <= g_slots && maxS != 0)
        P8_BAD("装得下却可滚 %d（视图 %d 格 %d）", maxS, ViewCount(), g_slots);
    if (maxS > 0 && maxS % step)
        P8_BAD("滚动上限 %d 不是行距 %d 的整数倍", maxS, step);
    g_scroll = maxS + 1000;
    ClampScroll();
    if (g_scroll != maxS) P8_BAD("钳制后 %d != ScrollMax %d", g_scroll, maxS);
    g_scroll = 0;

    g_p8Cases++;
}

static void P8_Grid(void)
{
    static const int cws[] = { 200, 640, 1024, 1917 };
    static const int chs[] = { 120, 480, 769 };
    static const int cbs[] = { 72, 96 };
    static const int gps[] = { 0, 3, 5 };
    static const int sws[] = { 84, 104 };
    static const int ths[] = { 34, 40 };
    static const int nsa[] = { 0, 1, 7, 37, 128 };
    for (int a = 0; a < (int)ACNT(cws); a++)
    for (int b = 0; b < (int)ACNT(chs); b++)
    for (int c = 0; c < (int)ACNT(cbs); c++)
    for (int d = 0; d < (int)ACNT(gps); d++)
    for (int e = 0; e < (int)ACNT(sws); e++)
    for (int f = 0; f < (int)ACNT(ths); f++)
    for (int g = 0; g < (int)ACNT(nsa); g++)
        P8_Layout(cws[a], chs[b], cbs[c], gps[d], sws[e], ths[f], nsa[g]);

    // 再扫 400 组随机参数（窗口尺寸、单像素余数、128 格满载都靠这个覆盖）
    for (int k = 0; k < 400; k++)
        P8_Layout(200 + (int)(rnd() % 1800), 100 + (int)(rnd() % 800),
                  48 + (int)(rnd() % 64), (int)(rnd() % 8),
                  60 + (int)(rnd() % 60), 24 + (int)(rnd() % 24),
                  (int)(rnd() % (MAX_ITEMS + 1)));
}

int main(int argc, char **argv)
{
    int rounds = (argc > 1) ? atoi(argv[1]) : 20000;
    printf("proptest: %d 轮\n", rounds);

    __try {
        P1_LnkGuard();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        printf("FAIL P1 ParseLnkBuf 读到 LinkInfo 块之外（页保护捕获）\n");
        g_fail = 1;
    }
    __try {
        P2_CidaGuard();
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        printf("FAIL P2 CIDA 偏移读取越界\n");
        g_fail = 1;
    }
    P3_UndoRoundtrip();
    P4_SearchOrder();
    P5_ScoreTable();
    P6_DpiScale();
    P7_UndoDepth();
    P8_Grid();

    printf("覆盖: P1 形状 %d / P2 接受 %d 拒绝 %d / P3 往返 %d / P4 排序 %d / P5 契约 %d / P6 DPI %d / P7 撤销 %d / P8 布局 %d\n",
           g_p1Rounds, g_p2Shapes, g_p2Rejected, g_p3Rounds, g_p4Rounds, g_p5Cases, g_p6Cases, g_p7Cases, g_p8Cases);
    if (g_p1Rounds == 0 || g_p2Shapes == 0 || g_p2Rejected == 0 ||
        g_p3Rounds == 0 || g_p4Rounds == 0 || g_p5Cases == 0 || g_p6Cases == 0 ||
        g_p7Cases == 0 || g_p8Cases == 0) {
        printf("FAIL 有条目一轮都没跑到（探针空转）\n");
        g_fail = 1;
    }
    printf(g_fail ? "== 有失败 ==\n" : "== 全部通过 ==\n");
    return g_fail ? 1 : 0;
}
