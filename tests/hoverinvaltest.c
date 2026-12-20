// hoverinvaltest.c — 悬停/标题栏失效范围契约。
// R155 把按钮、分组、悬停文字的更新从整条标题栏/侧栏收窄到各自矩形。这里不建窗口：
// 把 InvalidateRect 换成记录器，直接断言 HoverFromPoint / RefreshHoverSpots /
// OnMouseLeave 发出的矩形恰好是旧目标+新目标+标题文字区，一个不多（不整栏重画）、
// 一个不少（不会留下旧高亮）。
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

static RECT g_inv[16];
static int  g_invN;
static int  g_full;
static void HoverInv_InvalidateRect(HWND hwnd, const RECT *r, BOOL erase)
{
    (void)hwnd; (void)erase;
    if (!r) { g_full++; return; }
    if (g_invN < (int)(sizeof g_inv / sizeof g_inv[0])) g_inv[g_invN++] = *r;
}
#define InvalidateRect HoverInv_InvalidateRect

#define wWinMain claunch_app_wWinMain
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static int g_checks;

static void Chk(BOOL c, const char *what)
{
    g_checks++;
    if (!c) { printf("FAIL %s\n", what); fflush(stdout); g_fail = 1; }
}

static void ResetInv(void) { g_invN = 0; g_full = 0; }

static BOOL InvMatch(int n, const RECT *r0, const RECT *r1, const RECT *r2)
{
    if (g_full || g_invN != n) return FALSE;
    if (n > 0 && !EqualRect(&g_inv[0], r0)) return FALSE;
    if (n > 1 && !EqualRect(&g_inv[1], r1)) return FALSE;
    if (n > 2 && !EqualRect(&g_inv[2], r2)) return FALSE;
    return TRUE;
}

static POINT Mid(RECT r)
{
    POINT p = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    return p;
}

// 与 OnMouseMove 同序：先把指针模型推进到新目标，再刷新旧/新高亮与标题。
static void MoveTo(POINT p)
{
    int oc = g_hoverCell, og = g_hoverGroup, ob = g_hoverBtn;
    BOOL txtChg = HoverFromPoint(p);
    if (oc != g_hoverCell || og != g_hoverGroup || ob != g_hoverBtn)
        RefreshHoverSpots(oc, og, txtChg);
}

static void Idle(void)
{
    g_hoverCell = g_hoverGroup = -1;
    g_hoverBtn = 0;
    g_pressBtn = 0;
    g_filter[0] = 0;
    g_searchInput = FALSE;
    g_pinned = FALSE;
    UpdateHoverText();
    ResetInv();
}

int main(void)
{
    g_dpi = 96;
    g_cw = 680; g_ch = 520;
    g_cellBase = 68;
    ScaleMetrics();
    UpdateCell();
    g_nGroups = 3;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"甲组");
    wcpy(g_groups[1].name, ACNT(g_groups[1].name), L"乙组");
    wcpy(g_groups[2].name, ACNT(g_groups[2].name), L"丙组");
    g_curGroup = 0;
    g_nItems = 0;
    AddItemRaw(L"项0", L"C:\\a.exe", 0, NULL, NULL);
    AddItemRaw(L"项1", L"C:\\b.exe", 0, NULL, NULL);
    ViewDirty();
    g_scroll = g_scrollTo = 0;

    // ① 按钮：只脏旧按钮、新按钮、标题文字区，不脏搜索键/其它按钮/侧栏/格子。
    Idle();
    MoveTo(Mid(g_btnRect[BTN_PIN]));
    Chk(g_hoverBtn == BTN_PIN && g_hoverActive, "置顶按钮应进入悬停态");
    Chk(InvMatch(2, &g_btnRect[BTN_PIN], &g_titleText, NULL),
        "无→置顶：应只脏置顶按钮与标题文字");
    ResetInv();
    MoveTo(Mid(g_btnRect[BTN_SET]));
    Chk(g_hoverBtn == BTN_SET, "设置按钮应进入悬停态");
    Chk(InvMatch(3, &g_btnRect[BTN_PIN], &g_btnRect[BTN_SET], &g_titleText),
        "置顶→设置：应脏旧/新按钮与标题文字，不得整条标题栏重画");
    ResetInv();
    MoveTo(Mid(g_btnRect[BTN_SEARCH]));
    Chk(g_hoverBtn == BTN_SEARCH, "搜索按钮应进入悬停态");
    Chk(InvMatch(3, &g_btnRect[BTN_SET], &g_btnRect[BTN_SEARCH], &g_titleText),
        "设置→搜索：失效范围应只含两按钮与标题文字");

    // ② 按钮→分组行：按钮不再整条标题栏失效；只脏旧按钮、新行、标题文字。
    ResetInv();
    MoveTo(Mid(GroupRect(0)));
    Chk(g_hoverGroup == 0 && g_hoverBtn == 0, "分组 0 应接管悬停");
    // 顺序：先旧按钮，再旧/新分组（旧 -1 不发），最后标题文字。
    {
        RECT row = GroupRect(0);
        // 旧实现这里会额外发整条侧栏矩形；记录数组里若出现第三个矩形即失败。
        // 直接逐项检查，避免把临时 RECT 的地址传进匹配器。
        Chk(!g_full && g_invN == 3 && EqualRect(&g_inv[0], &g_btnRect[BTN_SEARCH]) &&
            EqualRect(&g_inv[1], &row) && EqualRect(&g_inv[2], &g_titleText),
            "搜索→分组 0：应只脏搜索按钮、该行、标题文字");
    }

    // ③ 分组切行：旧行+新行+标题文字，其它分组行不动。
    ResetInv();
    MoveTo(Mid(GroupRect(1)));
    {
        RECT r0 = GroupRect(0), r1 = GroupRect(1);
        Chk(g_hoverGroup == 1 && !g_full && g_invN == 3 && EqualRect(&g_inv[0], &r0) &&
            EqualRect(&g_inv[1], &r1) && EqualRect(&g_inv[2], &g_titleText),
            "分组 0→1：应只脏旧/新行与标题文字");
    }

    // ④ 分组→新建入口：旧行+新建入口+标题文字，不得整条侧栏重画。
    ResetInv();
    MoveTo(Mid(GroupAddRect()));
    {
        RECT r1 = GroupRect(1), add = GroupAddRect();
        Chk(g_hoverGroup == GROUP_ADD_HOVER && !g_full && g_invN == 3 &&
            EqualRect(&g_inv[0], &r1) && EqualRect(&g_inv[1], &add) &&
            EqualRect(&g_inv[2], &g_titleText),
            "分组 1→新建入口：应只脏旧行、新建入口、标题文字");
        ResetInv();
        MoveTo(Mid(r1));
        Chk(g_hoverGroup == 1 && !g_full && g_invN == 3 &&
            EqualRect(&g_inv[0], &add) && EqualRect(&g_inv[1], &r1) &&
            EqualRect(&g_inv[2], &g_titleText),
            "新建入口→分组 1：应只脏入口、新行、标题文字");
    }

    // ⑤ 分组→格子：先新格子，再旧分组行，最后标题文字。
    ResetInv();
    MoveTo(Mid(CellRect(0)));
    {
        RECT cell0 = CellRect(0), r1 = GroupRect(1);
        Chk(g_hoverCell == 0 && g_hoverGroup == -1 && !g_full && g_invN == 3 &&
            EqualRect(&g_inv[0], &cell0) && EqualRect(&g_inv[1], &r1) &&
            EqualRect(&g_inv[2], &g_titleText),
            "分组 1→格子 0：应只脏格子、旧行、标题文字");
    }

    // ⑥ 格子切格：旧格+新格+标题文字；同格内移动零失效。
    ResetInv();
    MoveTo(Mid(CellRect(1)));
    {
        RECT c0 = CellRect(0), c1 = CellRect(1);
        Chk(g_hoverCell == 1 && !g_full && g_invN == 3 && EqualRect(&g_inv[0], &c0) &&
            EqualRect(&g_inv[1], &c1) && EqualRect(&g_inv[2], &g_titleText),
            "格子 0→1：应只脏旧/新格与标题文字");
    }
    ResetInv();
    {
        RECT c1 = CellRect(1);
        POINT p = { c1.left + 3, c1.top + 3 };
        MoveTo(p);
        Chk(!g_full && g_invN == 0, "同一格内移动不应产生失效");
    }

    // ⑦ 移出窗口：旧格/旧按钮/按压按钮都要擦掉，标题文字随文字变化失效。
    ResetInv();
    g_pressBtn = BTN_SET;
    OnMouseLeave();
    {
        RECT c1 = CellRect(1);
        Chk(g_hoverCell < 0 && g_hoverGroup < 0 && !g_hoverBtn && !g_pressBtn,
            "移出后应清空格子/按钮/按压态");
        Chk(!g_full && g_invN == 3 && EqualRect(&g_inv[0], &c1) &&
            EqualRect(&g_inv[1], &g_titleText) && EqualRect(&g_inv[2], &g_btnRect[BTN_SET]),
            "格子+按压态移出：应只脏旧格、标题文字、按压按钮");
    }
    Idle();
    MoveTo(Mid(g_btnRect[BTN_PIN]));
    ResetInv();
    g_pressBtn = BTN_SET;
    OnMouseLeave();
    Chk(!g_full && g_invN == 3 && EqualRect(&g_inv[0], &g_titleText) &&
        EqualRect(&g_inv[1], &g_btnRect[BTN_PIN]) && EqualRect(&g_inv[2], &g_btnRect[BTN_SET]),
        "按钮悬停+另一按压移出：标题文字+旧悬停按钮+按压按钮");

    printf("hoverinvaltest: %d checks %s\n", g_checks, g_fail ? "FAIL" : "green");
    return g_fail ? 1 : 0;
}
