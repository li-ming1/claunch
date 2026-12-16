// navtest.c — 键盘导航必须把高亮带进可视区（OnKeyDown 的位移分支）。
// 动机：Home/End/PageUp/PageDown 都会 ScrollCellIntoView，方向键那一段却没有——
// 条目超过一屏时按 ↓ 能把高亮推到屏幕外：用户看不见高亮在动，回车启动的却是
// 一个看不见的条目（注释里写着「键盘导航没有『光标带着视图走』就等于跳丢」，
// 原则只落在了四个键上）。
// 属性：任意一次导航之后，被高亮的格必须落在 g_scrollTo 展开的可视带里
// （滚动动画还没落定时按终点判断，与用户接下来看到的一致）。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static void Chk(BOOL c, const char *what, int vi)
{
    if (!c) {
        printf("FAIL  %s   hoverCell=%d scroll=%d scrollTo=%d cols=%d cell=%d view=%d\n",
               what, vi, g_scroll, g_scrollTo, g_cols, g_cell, g_ch - g_titleH);
        fflush(stdout);
        g_fail++;
    }
}

// 一屏 7 行 × 13 列的固定几何：不建窗口，直接把布局缓存放好
static void SetupLayout(void)
{
    g_dpi = 96;
    g_cw = 820; g_ch = 420;
    g_sideW = 110; g_gap = 6; g_cellBase = 48; g_titleH = 30;
    UpdateCell();
}

static void Fill(int n)
{
    g_nItems = 0; g_nGroups = 1; g_curGroup = 0;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"组");
    for (int i = 0; i < n; i++) AddItemRaw(L"项", L"C:\\p.exe", 0, NULL, NULL);
    ViewDirty();
}

// 高亮格在「滚动终点」展开的可视带里吗（滚动动画未落定时用户看到的其实是终点）
static BOOL HoverVisible(void)
{
    if (g_hoverCell < 0) return TRUE;
    int top = (g_hoverCell / g_cols) * RowPitch() - g_scrollTo;
    int view = g_ch - g_titleH;
    return top >= 0 && top + g_cell <= view;
}

// 按住一个键 n 次，每一步都要求高亮可见；顺便要求最终停在 navMax 上而不是越界
static void Walk(WPARAM key, int times, const char *name)
{
    for (int i = 0; i < times; i++) {
        OnKeyDown(key);
        Chk(HoverVisible(), name, g_hoverCell);
    }
}

int wmain(void)
{
    SetupLayout();
    printf("几何：cols=%d cell=%d pitch=%d view=%d slots=%d\n",
           g_cols, g_cell, RowPitch(), g_ch - g_titleH, g_slots);

    // 一屏装不下的条目表：满表 128 条（MAX_ITEMS）刚好两屏多一点，滚动才有意义
    Fill(MAX_ITEMS);
    Chk(ViewCount() == MAX_ITEMS, "夹具：视图条目数", ViewCount());

    // ① 从首格一路按 ↓ 到底：跨行时必须跟着滚
    g_hoverCell = 0;
    Walk(VK_DOWN, 12, "按 ↓ 的高亮跑出可视区");
    printf("↓×12 停在 %d（末格 %d）\n", g_hoverCell, ViewCount() - 1);

    // ② 从末格一路按 ↑ 回到首格
    Walk(VK_UP, 14, "按 ↑ 的高亮跑出可视区");

    // ③ 单个 → ← 跨行边界
    g_hoverCell = g_cols - 1;
    Walk(VK_RIGHT, 1, "→ 跨行后不可见");
    Walk(VK_LEFT, 1, "← 跨行后不可见");

    // ④ End / PageDown / PageUp / Home：这四键本来就会滚，作为对照
    Walk(VK_END, 1, "End 后不可见");
    Walk(VK_PRIOR, 1, "PageUp 后不可见");
    Walk(VK_NEXT, 1, "PageDown 后不可见");
    Walk(VK_HOME, 1, "Home 后不可见");

    // 初次方向键只建立高亮。翻页保留自己的跳转语义。
    const WPARAM arrows[] = { VK_LEFT, VK_RIGHT, VK_UP, VK_DOWN };
    for (int i = 0; i < ACNT(arrows); i++) {
        g_hoverCell = -1;
        g_hoverGroup = 0;
        g_hoverBtn = 1;
        OnKeyDown(arrows[i]);
        Chk(g_hoverCell == 0 && g_hoverGroup == -1 && !g_hoverBtn, "初次方向键未选中首格", g_hoverCell);
    }
    g_hoverCell = -1;
    OnKeyDown(VK_NEXT);
    Chk(g_hoverCell == g_slots && HoverVisible(), "无悬停时 PageDown 应跳一屏", g_hoverCell);

    // 清空只留格位。尾部空格既不能撑高滚动范围，也不能让键盘高亮落到屏幕外。
    for (int keep = 0; keep <= 1; keep++) {
        Fill(keep);
        while (g_nItems < MAX_ITEMS) AddItemRaw(L"", L"", 0, NULL, NULL);
        g_scroll = g_scrollTo = 0;
        g_hoverCell = 0;
        OnKeyDown(VK_END);
        Chk(g_hoverCell == g_slots - 1 && HoverVisible(), "End 选中了无法完整显示的尾部空格", g_hoverCell);
        OnKeyDown(VK_RIGHT);
        Chk(g_hoverCell == g_slots - 1 && HoverVisible(), "方向键越过末个可见空格", g_hoverCell);
        OnKeyDown(VK_HOME);
        OnKeyDown(VK_NEXT);
        Chk(g_hoverCell == g_slots - 1 && HoverVisible(), "PageDown 选中了不可见空格", g_hoverCell);
    }

    printf(g_fail ? "== 失败 %d 项 ==\n" : "== 全部通过 ==\n", g_fail);
    fflush(stdout);
    return g_fail ? 1 : 0;
}
