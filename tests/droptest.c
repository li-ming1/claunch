// droptest.c — 拖放落位的"回执诚实"（R36 修复的回归门）。
//
// 动机：`DropApply()` 从前返回 void，调用方无条件 `applied++`。条目表满时
// `AddItemRaw` 直接返回 -1，于是「一件也没落下」却报 N 件落下——OLE 侧拿这个
// 计数决定回报 `DROPEFFECT_COPY` 还是 `DROPEFFECT_NONE`，**报 COPY 就等于告诉
// 源端"文件我收下了"**，而 Shift 拖（MOVE）的源端会据此把原文件删掉。
// 修法是让它返回「这条真落位了」。这个探针钉住三种落位方式各自的真假，
// 尤其是表满时的两条假值路径。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static void Chk(BOOL c, const char *what)
{
    if (!c) { printf("FAIL %s\n", what); fflush(stdout); g_fail = 1; }
}

// 造 n 条同组条目（每条都带路径，视图里都看得见）
static void Fill(int n)
{
    g_nItems = 0; g_nGroups = 1; g_curGroup = 0;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"常用");
    for (int i = 0; i < n; i++) AddItemRaw(L"n", L"C:\\p.exe", 0, NULL, NULL);
    ViewDirty();
}

static DropCtx Ctx(int slot, int group)
{
    DropCtx c;
    c.slot = slot; c.g = group; c.lo = c.hi = -1;
    return c;
}

int wmain(void)
{
    WCHAR path[MAX_PATH];

    // 1 网格外追加（slot < 0）：未满时成功、条目数 +1
    Fill(3);
    DropCtx c = Ctx(-1, 0);
    Chk(DropApply(&c, 0, L"C:\\new.exe", NULL), "追加：未满应成功");
    Chk(g_nItems == 4, "追加：条目数应 +1");
    Chk(SameTextI(g_items[3].path, L"C:\\new.exe"), "追加：应落在末尾");

    // 2 网格外追加：表满时必须报失败（这就是"报 COPY 却啥也没收"的那条路径）
    Fill(MAX_ITEMS);
    c = Ctx(-1, 0);
    Chk(!DropApply(&c, 0, L"C:\\new.exe", NULL), "追加：表满必须返回失败");
    Chk(g_nItems == MAX_ITEMS, "追加：表满时不该改条目数");

    // 3 落在已有格上（slot >= 0）：换目标而不是增删，恒成功
    Fill(4);
    c = Ctx(1, 0);
    Chk(DropApply(&c, 0, L"C:\\swap.exe", NULL), "换格：应成功");
    Chk(g_nItems == 4, "换格：条目数不变");
    Chk(SameTextI(g_items[1].path, L"C:\\swap.exe"), "换格：目标格应换上新路径");
    Chk(c.lo == 1 && c.hi == 1, "换格：应记下重绘区间");

    // 4 落点越界（slot 指到视图之外）：回落"追加到末尾"，区间作废
    Fill(2);
    c = Ctx(MAX_ITEMS + 5, 0);                 // 视图里根本没有这一格
    Chk(DropApply(&c, 0, L"C:\\tail.exe", NULL), "越界落点：应回落追加并成功");
    Chk(c.slot == -1 && c.lo == -1 && c.hi == -1, "越界落点：后续文件同走追加、区间作废");

    // 5 越界落点 + 表满：两条退路都走不通 → 必须报失败
    Fill(MAX_ITEMS);
    c = Ctx(MAX_ITEMS + 5, 0);
    Chk(!DropApply(&c, 0, L"C:\\tail.exe", NULL), "越界落点 + 表满：必须返回失败");

    // 6 路径拿到手都不能丢：满宽路径原样落格（不与自己的容量打架）
    Fill(0);
    for (int i = 0; i < MAX_PATH - 1; i++) path[i] = L'q';
    path[0] = L'C'; path[1] = L':'; path[2] = L'\\';
    path[MAX_PATH - 1] = 0;
    c = Ctx(-1, 0);
    Chk(DropApply(&c, 0, path, NULL), "满宽路径：应成功");
    Chk(SameTextI(g_items[0].path, path), "满宽路径：应原样落格");

    printf("%s  (drop apply)\n", g_fail ? "FAIL" : "ok");
    return g_fail;
}
