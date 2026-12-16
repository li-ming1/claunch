// traytiptest.c — 托盘提示文本（R11 归一的回归门）。
// 动机：BuildTrayTip 是「组名 + 置顶 + 自启」三段拼装，纯函数但此前只靠真鼠标
// 悬停截图覆盖（tmp/traytip4.exe），CI 跑不了。改一个分隔符或条件顺序都能悄悄
// 退化。做法：#include 主源码，直接摆 g_groups/g_curGroup/g_pinned/g_autostart
// 四个输入，断言输出文本与截断安全性。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <shellapi.h>

// 只替换 Shell 回执和图标生成的失败点，使用真实绘图和窗口消息处理路径。
static BOOL rejectAdd, rejectUpdate, rejectCreate;
static int iconAttempts, tipAttempts, addAttempts, traySize = 16;
static NOTIFYICONDATAW accepted;
static BOOL NotifyStub(DWORD action, NOTIFYICONDATAW *data)
{
    if (action == NIM_ADD) {
        addAttempts++;
        if (rejectAdd) return FALSE;
        accepted = *data;
    }
    if (action == NIM_DELETE) accepted.hIcon = NULL;
    if (action == NIM_MODIFY) {
        if (data->uFlags & NIF_ICON) iconAttempts++;
        if (data->uFlags & NIF_TIP) tipAttempts++;
        if (rejectUpdate) return FALSE;
        if (data->uFlags & NIF_ICON) accepted.hIcon = data->hIcon;
        if (data->uFlags & NIF_TIP) CopyMemory(accepted.szTip, data->szTip, sizeof accepted.szTip);
    }
    return TRUE;
}
static HICON CreateStub(ICONINFO *info)
{
    return rejectCreate ? NULL : CreateIconIndirect(info);
}
static int MetricsStub(int metric)
{
    return metric == SM_CYSMICON ? traySize : GetSystemMetrics(metric);
}
#define Shell_NotifyIconW NotifyStub
#define CreateIconIndirect CreateStub
#define GetSystemMetrics MetricsStub
#include "../claunch.c"
#undef GetSystemMetrics
#undef CreateIconIndirect
#undef Shell_NotifyIconW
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
    BuildTrayTip(tip, ACNT(tip));
    if (!Same(tip, want)) {
        printf("FAIL %s: got [%ls] want [%ls]\n", what, tip, want);
        fflush(stdout);
        g_fail = 1;
    }
}

static void CheckUpdates(void)
{
    HWND host = CreateWindowExW(0, L"STATIC", L"tray", WS_POPUP, 0, 0, 300, 200,
                                NULL, NULL, NULL, NULL);
    Chk(host != NULL, "无法建立 DPI 测试窗口");
    if (!host) return;
    g_hwnd = host;
    rejectAdd = rejectUpdate = TRUE;
    TrayAdd();
    Chk(!TrayAvailable(), "首次注册失败却将托盘标记为可用");
    rejectAdd = rejectUpdate = FALSE;
    TrayAdd();
    HICON original = accepted.hIcon;
    Chk(original && accepted.hWnd == host && TrayAvailable(), "未创建托盘图标");
    // Explorer 重启后 Shell 中的图标消失，本地句柄仍可复用，TaskbarCreated 必须重新注册。
    accepted.hIcon = NULL;
    g_msgTaskbarCreated = WM_APP + 77;
    int addsBeforeRestart = addAttempts;
    WndProc(host, g_msgTaskbarCreated, 0, 0);
    Chk(addAttempts == addsBeforeRestart + 1 && accepted.hIcon == original && TrayAvailable(),
        "TaskbarCreated 后没有重新注册原有图标");
    rejectAdd = TRUE;
    TrayAdd();
    Chk(iconAttempts == 2 && accepted.hIcon == original, "重复注册没有回退至修改现有图标");
    // Shell 暂时不可用时保留本地句柄，下一条广播仍可重试，关闭按钮也不误变成退出。
    accepted.hIcon = NULL;
    rejectUpdate = TRUE;
    WndProc(host, g_msgTaskbarCreated, 0, 0);
    Chk(addAttempts == addsBeforeRestart + 3 && TrayAvailable() && !accepted.hIcon,
        "托盘注册失败时错误地丢弃了本地句柄");
    rejectAdd = FALSE;
    rejectUpdate = FALSE;
    WndProc(host, g_msgTaskbarCreated, 0, 0);
    Chk(addAttempts == addsBeforeRestart + 4 && accepted.hIcon == original && TrayAvailable(),
        "托盘注册失败后没有在下一次广播恢复");
    iconAttempts = tipAttempts = 0;
    for (int i = 0; i < CCH_GROUP_NAME - 1; i++) g_groups[0].name[i] = L'组';
    g_groups[0].name[CCH_GROUP_NAME - 1] = 0;
    WCHAR expected[ACNT(accepted.szTip)];
    BuildTrayTip(expected, ACNT(expected));
    rejectUpdate = TRUE;
    UpdateTrayTip();
    rejectUpdate = FALSE;
    UpdateTrayTip();
    UpdateTrayTip();
    Chk(tipAttempts == 2, "提示提交失败未重试或成功后重复提交");
    Chk(Same(accepted.szTip, expected), "最长组名的托盘提示更新被截断");

    RECT r = { 0, 0, 300, 200 };
    traySize = 24;
    rejectUpdate = TRUE;
    OnDpiChanged(host, 144, (LPARAM)&r);
    rejectUpdate = FALSE;
    OnDpiChanged(host, 144, (LPARAM)&r);
    OnDpiChanged(host, 144, (LPARAM)&r);
    Chk(iconAttempts == 2, "图标提交失败后未按相同尺寸重试或成功后重复提交");
    traySize = 32;
    rejectCreate = TRUE;
    OnDpiChanged(host, 192, (LPARAM)&r);
    g_hoverBtn = BTN_CLOSE;
    UpdateHoverText();
    Chk(Same(g_hoverText, L"隐藏到托盘"), "图标创建失败改变了关闭按钮行为");
    rejectCreate = FALSE;
    OnDpiChanged(host, 192, (LPARAM)&r);
    Chk(iconAttempts == 3, "图标创建失败后无法恢复更新");
    TrayRemove();
    TrayRemove();
    Chk(!accepted.hIcon && !TrayAvailable(), "托盘移除后仍然可用");
    UpdateHoverText();
    Chk(Same(g_hoverText, L"退出程序"), "移除托盘图标后仍提示隐藏到托盘");
    ReleaseFonts();
    ReleaseThemeObjects();
    DestroyWindow(host);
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

    CheckUpdates();
    printf("%s  (tray tip)\n", g_fail ? "FAIL" : "ok");
    return g_fail;
}
