// gridtest.c — 网格几何必须互逆：ColX/ColSnap/HitCol/CellAt/CellRect 是一组
// 正反函数，反了的表现不是崩溃而是「点这格选中那格」「拖放落点窜行」（注释里
// 记过：列数取整后右缘窄带算出的 vi 会窜到下一行行首）。
// 属性（任意窗口宽高 × 目标格宽）：
//   ① 列不重叠也不越过右缘，列间隙只有 g_gap 或 g_gap+1（余数摊平）
//   ② RowAt 是 RowTop 的逆
//   ③ 每格的几何中心命中回自己（CellAt 与 SlotAt 一致）
//   ④ 列间隙、右缘窄带、侧栏、标题栏都不算命中
//   ⑤ 滚动后：看得见就画得出、点得中（PaintGrid 的行上界、CellAt/SlotAt 的
//      命中上界、键盘棕停末界三处共用 SlotLimit）——这条锁的是 2026-02 的
//      R44 缺陷：三处各写 g_slots（屏幕容量）当内容坐标上界，一滚动末行整行
//      成死区，滚过 Rows() 拍后整个格子区一行都画不出来。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static int g_checked;

static void Chk(BOOL c, const char *what, int a, int b, int c2)
{
    if (!c) {
        if (g_fail < 12) {          // 逐条刷屏没意义：前 12 条足够定位
            printf("FAIL  %s  cw=%d ch=%d  (%d, %d, %d)\n", what, g_cw, g_ch, a, b, c2);
            fflush(stdout);
        }
        g_fail++;
    }
}

static void Fill(int n)
{
    g_nItems = 0; g_nGroups = 1; g_curGroup = 0;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"组");
    for (int i = 0; i < n; i++) AddItemRaw(L"项", L"C:\\p.exe", 0, NULL, NULL);
    ViewDirty();
}

static void Sweep(int cw, int ch, int cellBase)
{
    g_dpi = 96;
    g_cw = cw; g_ch = ch;
    g_sideW = 110; g_gap = 6; g_cellBase = cellBase; g_titleH = 30;
    g_scroll = 0; g_scrollTo = 0;
    UpdateCell();
    int cells = ViewCount() < g_slots ? ViewCount() : g_slots;

    Chk(g_cols >= 1 && g_cell >= 8, "列数或格宽没钳住", g_cols, g_cell, 0);
    Chk(ColX(0) == g_sideW, "首列没贴住侧栏", ColX(0), g_sideW, 0);
    for (int c = 0; c < g_cols; c++) {
        Chk(ColX(c) + g_cell <= g_cw, "格子越过右缘", c, ColX(c), g_cell);
        if (c + 1 < g_cols) {
            int gap = ColX(c + 1) - ColX(c) - g_cell;         // 余数摊平：前 g_gapR 个隙 +1px
            int want = g_gap + (c + 1 <= g_gapR ? 1 : 0);
            Chk(gap == want, "列间隙不等于 g_gap（余数没摊平）", c, gap, want);
        }
    }
    for (int r = 0; r < Rows(); r++)
        Chk(RowAt(RowTop(r)) == r, "RowAt 不是 RowTop 的逆", r, RowTop(r), 0);

    // ③ 往返：格子中心点必须命中回同一格
    for (int v = 0; v < cells; v++) {
        if (ItemAtView(v) < 0) continue;                     // 空格不在视图里
        RECT rc = CellRect(v);
        POINT p = { (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2 };
        Chk(CellAt(p) == v, "格子中心命中回别的格", v, CellAt(p), 0);
        Chk(SlotAt(p) == v, "槽位命中回别的格", v, SlotAt(p), 0);
        g_checked++;
    }

    // ④ 不该命中的位置
    POINT left = { g_sideW - 1, g_titleH + 4 }, title = { g_sideW + 4, g_titleH - 1 };
    Chk(CellAt(left) == -1, "侧栏被判成格子", 0, 0, 0);
    Chk(CellAt(title) == -1, "标题栏被判成格子", 0, 0, 0);
    if (g_gap >= 1 && g_cols > 1) {                          // 列间隙：点不算命中
        POINT gap = { ColX(0) + g_cell, RowTop(0) + g_cell / 2 };
        Chk(CellAt(gap) == -1, "列间隙被判成格子", 0, 0, 0);
    }
    int rb = ColX(g_cols - 1) + g_cell;                      // 右缘窄带
    if (rb < g_cw) {
        POINT rp = { rb, RowTop(0) + 1 };
        Chk(CellAt(rp) == -1, "右缘窄带被判成格子", 0, 0, 0);
    }
    POINT bottom = { ColX(0) + 1, g_ch - 1 };                // 底部那条半行：画得出就该点得中
    int b = CellAt(bottom);
    Chk(b == -1 || b < SlotLimit(), "底部尾巴命中超出可视带", b, SlotLimit(), 0);
    Chk(SlotLimit() >= g_slots, "可视带上界小于一屏格数（末行会成死区）", SlotLimit(), g_slots, 0);
    for (int v = 0; RowTop(v / g_cols) < g_ch && v < MAX_ITEMS; v++)     // 任何看得见的格都在带内
        Chk(v < SlotLimit(), "看得见的格超出了绘制/命中上界", v, SlotLimit(), 0);
}

int main(void)
{
    Fill(MAX_ITEMS);
    for (int cw = 300; cw <= 1000; cw += 13)                 // 宽：含余数摊平换段的临界宽度
        for (int ch = 220; ch <= 760; ch += 37)
            for (int cb = 40; cb <= 96; cb += 8)             // 目标格宽：Ctrl+滚轮的四档
                Sweep(cw, ch, cb);

    // ③ 带滚动位同样成立（row 顶算的是 g_scroll 之后的屏幕坐标）
    g_cw = 700; g_ch = 420; g_sideW = 110; g_gap = 6; g_cellBase = 56; g_titleH = 30;
    UpdateCell();
    int pitch = RowPitch();
    for (int s = 0; s <= pitch * 3; s += pitch) {
        g_scroll = s;
        for (int v = 0; v < ViewCount() && v < MAX_ITEMS; v++) {
            RECT rc = CellRect(v);
            if (rc.top < g_titleH || rc.bottom > g_ch) continue;   // 只测整格可见的
            POINT p = { (rc.left + rc.right) / 2, (rc.top + rc.bottom) / 2 };
            Chk(CellAt(p) == v, "滚动后格子中心命中回别的格", v, CellAt(p), s);
            g_checked++;
        }
    }
    g_scroll = 0;

    // ⑥ 键盘滚动的终点必须是整行（RowPitch 是滚动的整数单位）。
    //    ScrollCellIntoView 曾用 view = g_ch - g_titleH 算「一格能装多高」，
    //    而实际可见高是 Rows()*RowPitch() - g_gap（Rows 向下取整）：窗口高
    //    不是行距整数倍时，终点会落在半行上——首行上半被切开。
    g_cw = 700; g_ch = 420; g_sideW = 110; g_gap = 6; g_cellBase = 56; g_titleH = 30;
    for (int ch2 = 300; ch2 <= 700; ch2 += 7) {              // 行距整数倍是特例，关键是余数
        g_ch = ch2;
        UpdateCell();
        int pitch2 = RowPitch();
        int band = Rows() * pitch2 - g_gap;                  // 可见带高（对齐后的上限）
        for (int v = 0; v < ViewCount(); v += 7) {
            g_scroll = 0; g_scrollTo = 0;
            ScrollCellIntoView(v);
            Chk(g_scrollTo % pitch2 == 0, "滚动终点不是整行（首行被切开）", v, g_scrollTo, pitch2);
            Chk(g_scrollTo >= 0, "滚动终点为负", v, g_scrollTo, 0);
            g_scroll = g_scrollTo;                           // 动画落定后：目标格必须整格可见
            RECT rc = CellRect(v);
            Chk(rc.top >= g_titleH && rc.bottom <= g_titleH + band, "滚动后目标格没整格落在可视带",
                v, rc.top - g_titleH, rc.bottom - (g_titleH + band));
            g_checked++;
        }
    }

    // ⑦ 边缘自动滚动的方向判定（纯函数）。拖动时没它就只能拖到可见范围内：
    //    20 个分组（侧栏只有七行）时最后几组永远重排不到顶上。横向超界必须返 0：
    //    拖出面板左右是取消手势，不该带着视图跑。
    {
        RECT g = { 110, 30, 700, 420 };                  // 格子区（左边界 = 侧栏宽）
        POINT mid    = { 300, 200 };
        POINT nearT  = { 300, 40 };
        POINT aboveT = { 300, 10 };
        POINT nearB  = { 300, 410 };
        POINT left   = { 109, 200 };
        POINT right  = { 700, 200 };
        Chk(EdgeScrollDir(mid, g, 24) == 0, "带内不该自动滚", 0, 0, 0);
        Chk(EdgeScrollDir(nearT, g, 24) == -1, "顶部边带不往上滚", 0, 0, 0);
        Chk(EdgeScrollDir(aboveT, g, 24) == -1, "拖到区域上方不该停滚（移出即向上）", 0, 0, 0);
        Chk(EdgeScrollDir(nearB, g, 24) == 1, "底部边带不往下滚", 0, 0, 0);
        Chk(EdgeScrollDir(left, g, 24) == 0, "横向越界不该滚（拖出面板 = 取消手势）", 0, 0, 0);
        Chk(EdgeScrollDir(right, g, 24) == 0, "右边界越界不该滚", 0, 0, 0);
        g_checked += 6;
    }

    // ⑧ 两个滚动区一套钳制：内容或可视高变了，偏移就得收回范围。R68 的缺陷是删组
    //    只钳了格子区——20 个分组滚到底、删到只剩两组，侧栏每一行都画在窗口上方
    //    （看着像分组全没了），点空白还会命中原先看不见的那一行。
    {
        g_ch = 300; g_titleH = 30; g_grpPadY = 0; g_grpH = 34; g_grpPadTop = 0;
        g_nGroups = MAX_GROUPS;
        int view = g_ch - g_titleH;
        int maxS = SidebarContentH() - view;
        Chk(maxS > 0, "前提：满员分组应超出可视高（否则本段没测到越界）", maxS, 0, 0);
        g_grpScroll = maxS;                                    // 滚到最底
        while (g_nGroups > 2) DeleteGroup(g_nGroups - 1);       // 删到只剩两组
        Chk(g_grpScroll == 0, "删组后侧栏仍停在越界位（列表画到窗上方、点空白命中隐藏组）",
            g_grpScroll, SidebarContentH() - view, 0);
        g_checked++;
    }

    // ⑨ 条目换组 = 视图缓存作废。视图是按组过滤出来的表，归属变了而表没重建，读
    //    `ViewCount`/`ItemAtView` 就拿到旧成员表（屏幕与数据不一致）。过滤视图下把
    //    别组条目拖到当前组行正好走这条路：`SelectGroup` 在「拖进的正是当前组」时
    //    早退，没人重建。这里直接对写入口断言，不必真拖。
    {
        g_nItems = 0; g_nGroups = 2; g_curGroup = 0;
        int a = AddItemRaw(L"a", L"a.exe", 0, NULL, NULL);
        int b = AddItemRaw(L"b", L"b.exe", 1, NULL, NULL);
        Chk(a == 0 && b == 1, "前提：两条子应落入两个组", a, b, 0);
        ViewRebuild();
        Chk(ViewCount() == 1, "前提：当前组视图只该有一条（否则本段没测到换组）",
            ViewCount(), 0, 0);
        ItemSetGroup(b, 0);                      // 换成当前组：缓存要么作废、要么已经是新的
        // 不许“脏但还没人重建”之后又拿旧表：ClampScroll 会顺手把视图重建一遍，
        // 所以这里允许它是 valid，但内容必须是新的（比只看“作废了没”更直接）
        if (!g_viewValid) ViewRebuild();
        Chk(ViewCount() == 2, "ItemSetGroup 后视图停在旧成员表上（屏幕与数据不一致）",
            ViewCount(), 0, 0);
        g_checked += 2;
    }

    // ⑩ 换屏降 DPI 后滚位必须收钳（R77）。行高 = S_(g_cellBase) 随 DPI 变，屏幕能
    //    装下的行跟着变，而跨屏后像素尺寸不变时系统**不发 WM_SIZE**：OnSize 里的
    //    收钳根本不会跑。行变矮＝能装的多了＝ScrollMax 变小，旧滚位就超过了尾部，
    //    格子整排画到标题栏上方、尾部露一片空白（与 R68 删组那处同一个病）。
    {
        g_cw = 800; g_ch = 600; g_sideW = 80; g_titleH = 40; g_gap = 8;
        g_cellBase = 160;                        // 站在高 DPI 屏上
        UpdateCell();
        Fill(60);
        g_scroll = ScrollMax();                   // 滚到底
        int before = ScrollMax();
        g_cellBase = 96;                          // 挪到低 DPI 屏：行变矮、能装更多
        UpdateCell();
        int after = ScrollMax();
        ClampScroll();
        Chk(after < before, "前提：降 DPI 后 ScrollMax 应该变小（否则本段没测到收钳）",
            before, after, 0);
        Chk(g_scroll == after, "降 DPI 后滚位没收到新上限（滚过尾部）", after, g_scroll, 0);
        g_checked += 2;
    }

    printf("往返比对 %d 次\n", g_checked);
    printf(g_fail ? "== 失败 %d 项 ==\n" : "== 全部通过 ==\n", g_fail);
    fflush(stdout);
    return g_fail ? 1 : 0;
}
