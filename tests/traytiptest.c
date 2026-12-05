// traytiptest.c — 托盘提示文本（R11 归一的回归门）。
// 动机：BuildTrayTip 是「组名 + 置顶 + 自启」三段拼装，纯函数但此前只靠真鼠标
// 悬停截图覆盖（tmp/traytip4.exe），CI 跑不了。改一个分隔符或条件顺序都能悄悄
// 退化。做法：#include 主源码，直接摆 g_groups/g_curGroup/g_pinned/g_autostart
// 四个输入，断言输出文本与截断安全性。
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

static BOOL Same(const WCHAR *a, const WCHAR *b)
{
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}

static void Case(const char *what, int cur, const WCHAR *gname, BOOL pin, BOOL auto_,
                 const WCHAR *want)
{
    WCHAR tip[64];
    g_nGroups = 1;
    g_curGroup = cur;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), gname);
    g_pinned = pin;
    g_autostart = auto_;
    BuildTrayTip(tip, 64);
    if (!Same(tip, want)) {
        printf("FAIL %s: got [%ls] want [%ls]\n", what, tip, want);
        fflush(stdout);
        g_fail = 1;
    }
}

int wmain(void)
{
    // 无组名（未选组 / 组名为空）：不出现空方括号
    Case("plain", -1, L"", FALSE, FALSE, L"桌面格子 — 单击显示，右键菜单");
    Case("empty-name", -1, L"", FALSE, FALSE, L"桌面格子 — 单击显示，右键菜单");

    // 组名嵌在方括号里
    Case("group", 0, L"工作", FALSE, FALSE,
         L"桌面格子[工作] — 单击显示，右键菜单");

    // 两个开关固定顺序：置顶在前、自启在后（顺序变了截图对比会红，这里先红）
    Case("pin", 0, L"工作", TRUE, FALSE,
         L"桌面格子[工作] — 置顶 — 单击显示，右键菜单");
    Case("autostart", 0, L"工作", FALSE, TRUE,
         L"桌面格子[工作] — 自启 — 单击显示，右键菜单");
    Case("both", 0, L"工作", TRUE, TRUE,
         L"桌面格子[工作] — 置顶 — 自启 — 单击显示，右键菜单");

    // 越界的组下标要当成"无组名"而不是读越界
    Case("bad-index", 7, L"padding", FALSE, FALSE,
         L"桌面格子 — 单击显示，右键菜单");

    // 截断安全：cch 很小时必须留 NUL 且不写越界（哨兵字节不动）
    {
        WCHAR buf[16];
        for (int i = 0; i < 16; i++) buf[i] = 0x5A5A;
        g_nGroups = 1; g_curGroup = 0;
        wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"很长很长的组名用于触发截断");
        g_pinned = TRUE; g_autostart = TRUE;
        BuildTrayTip(buf, 8);
        BOOL nul = FALSE;
        for (int i = 0; i < 8; i++) if (buf[i] == 0) { nul = TRUE; break; }
        Chk(nul, "truncation: no NUL within cch");
        BOOL intact = TRUE;
        for (int i = 8; i < 16; i++) if (buf[i] != 0x5A5A) intact = FALSE;
        Chk(intact, "truncation: wrote past cch");
    }

    printf("%s  (tray tip)\n", g_fail ? "FAIL" : "ok");
    return g_fail;
}
