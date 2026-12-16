// cfgtest.c — 配置落盘的失败语义（真实 bug ea072fa 的回归门）。
// 动机：当年的 bug 是「落盘失败把改动静默丢掉」。修法是原子写 + 失败置脏让心跳
// 重试。但这条语义全靠肉眼看代码，改一个 return 就能悄悄退化而套件全绿。
// 做法：#include 主源码，用一个 STATIC 窗口骗过 GetWindowRect，然后把 ini 置只读
// 制造替换失败，断言三件事：旧配置一字不改、脏位保留、临时件不残留。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#define WIN32_LEAN_AND_MEAN
#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS
#include <windows.h>

// 在原子替换边界计数。可拒绝第一次提交，后续仍走真实文件系统。
static int replaceAttempts;
static BOOL failFirst;
static BOOL CountReplace(LPCWSTR src, LPCWSTR dst, DWORD flags)
{
    replaceAttempts++;
    if (failFirst && replaceAttempts == 1) return FALSE;
    return MoveFileExW(src, dst, flags);
}
#define MoveFileExW CountReplace
#include "../claunch.c"
#undef MoveFileExW
#include <stdio.h>

static int g_fail;
static void Chk(BOOL c, const char *what)
{
    if (!c) { printf("FAIL %s\n", what); fflush(stdout); g_fail = 1; }
}

// 字节级 substring / 比较：不走 CRT（本源码路径上 mem*/str* 是自备桩）
static BOOL Has(const char *h, DWORD n, const char *nd)
{
    size_t m = 0;
    while (nd[m]) m++;
    if (!m || n < m) return FALSE;
    for (DWORD i = 0; i + m <= n; i++) {
        size_t k = 0;
        while (k < m && h[i + k] == nd[k]) k++;
        if (k == m) return TRUE;
    }
    return FALSE;
}

static BOOL Same(const char *a, DWORD na, const char *b, DWORD nb)
{
    if (na != nb) return FALSE;
    for (DWORD i = 0; i < na; i++) if (a[i] != b[i]) return FALSE;
    return TRUE;
}

static char g_buf[3][65536];
static DWORD Slurp(const WCHAR *p, int slot)
{
    HANDLE f = CreateFileW(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return 0;
    DWORD got = 0;
    ReadFile(f, g_buf[slot], sizeof g_buf[slot] - 1, &got, NULL);
    CloseHandle(f);
    g_buf[slot][got] = 0;
    return got;
}

// 真实销毁消息走主窗处理，创建时跳过托盘、热键与钩子注册。
static LRESULT CALLBACK ExitHost(HWND h, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_DESTROY) return WndProc(h, msg, w, l);
    return DefWindowProcW(h, msg, w, l);
}

static void CheckExit(BOOL close, BOOL transient)
{
    DeleteFileW(g_ini);
    g_hwnd = CreateWindowExW(0, L"CfgExitHost", L"", WS_POPUP, 100, 110, 300, 200,
                             NULL, NULL, GetModuleHandleW(NULL), NULL);
    Chk(g_hwnd != NULL, "建退出测试窗口失败");
    if (!g_hwnd) return;
    replaceAttempts = 0;
    failFirst = transient;
    g_cfgDirty = FALSE;    // 移动主窗并不置脏，退出也必须保存最新矩形。
    if (close) WndProc(g_hwnd, WM_CLOSE, 0, 0);
    else WndProc(g_hwnd, WM_COMMAND, IDM_EXIT, 0);
    MSG quit;
    Chk(!g_hwnd && PeekMessageW(&quit, NULL, WM_QUIT, WM_QUIT, PM_REMOVE), "正常退出未销毁窗口或投递退出消息");
    Chk(replaceAttempts == (transient ? 2 : 1), close ? "无托盘关闭提交次数错误" : "菜单退出提交次数错误");
    DWORD bytes = Slurp(g_ini, 0);
    Chk(Has(g_buf[0], bytes, "Rect=100 110 300 200") && !g_cfgDirty && !g_cfgWarned,
        "退出时窗口矩形丢失或临时失败后没有重试成功");
}

int main(void)
{
    // SaveConfig 靠 GetWindowRect 记 Rect，无窗直接返回——用 STATIC 窗骗过去
    HWND w = CreateWindowExW(0, L"STATIC", L"cft", WS_OVERLAPPEDWINDOW,
                             100, 100, 300, 200, NULL, NULL, NULL, NULL);
    Chk(w != NULL, "建窗失败");
    if (!w) { puts("== 有失败项 =="); return 1; }
    g_hwnd = w;

    CreateDirectoryW(L"cft", NULL);
    wcpy(g_ini, MAX_PATH, L"cft\\claunch.ini");
    DeleteFileW(g_ini);
    g_nGroups = 1;
    wcpy(g_groups[0].name, 48, L"主组");
    g_nItems = 1;
    wcpy(g_items[0].name, 48, L"记事本");
    wcpy(g_items[0].path, MAX_PATH, L"C:\\Windows\\notepad.exe");
    g_items[0].group = 0;
    g_curGroup = 0;
    char expDock[16], expNew[16];
    sprintf(expDock, "Dock=%d", DOCK_LEFT);
    sprintf(expNew, "Dock=%d", DOCK_RIGHT);

    // 1) 正常落盘：文件出现、脏位清掉、内容完整
    g_dock = DOCK_LEFT;
    g_cfgDirty = TRUE;
    SaveConfig();
    Chk(GetFileAttributesW(g_ini) != INVALID_FILE_ATTRIBUTES, "正常落盘没写出文件");
    Chk(g_cfgDirty == FALSE, "落盘成功后脏位没清");
    DWORD n1 = Slurp(g_ini, 0);
    Chk(n1 >= 3 && Same(g_buf[0], 3, "\xEF\xBB\xBF", 3), "UTF-8 BOM 丢失");
    Chk(n1 > 0 && Has(g_buf[0], n1, "[Items]"), "落盘内容缺 [Items]");
    Chk(Has(g_buf[0], n1, expDock), "落盘内容里的 Dock 不是当前档位");

    // 2) 替换失败（旧 ini 只读 → MoveFileEx 拒绝）：旧配置一字不改、脏位保留
    SetFileAttributesW(g_ini, FILE_ATTRIBUTE_READONLY);
    g_dock = DOCK_RIGHT;
    g_cfgDirty = TRUE;
    SaveConfig();
    Chk(g_cfgDirty == TRUE, "替换失败后脏位被清（改动被静默丢弃，ea072fa 复发）");
    DWORD n2 = Slurp(g_ini, 1);
    Chk(n2 > 0 && Same(g_buf[0], n1, g_buf[1], n2), "替换失败时旧配置被改了");
    Chk(GetFileAttributesW(L"cft\\claunch.tmp") == INVALID_FILE_ATTRIBUTES,
        "替换失败后遗留 claunch.tmp");
    Chk(!Has(g_buf[1], n2, expNew), "旧配置里出现了没写成功的新值");

    // 3) 解除只读后重试（心跳重试路径）：脏位清掉、新值真落盘
    SetFileAttributesW(g_ini, FILE_ATTRIBUTE_NORMAL);
    SaveConfig();
    Chk(g_cfgDirty == FALSE, "重试成功后脏位没清");
    DWORD n3 = Slurp(g_ini, 2);
    Chk(n3 > 0 && Has(g_buf[2], n3, expNew), "重试后新值没落盘");

    // 4) 防呆：ini 名不符预期时一个字节都不写（避免把任意用户文件当配置覆盖）
    WCHAR keep[MAX_PATH];
    wcpy(keep, MAX_PATH, g_ini);
    wcpy(g_ini, MAX_PATH, L"cft\\other.ini");
    g_cfgDirty = FALSE;
    SaveConfig();
    Chk(g_cfgDirty && g_cfgWarned, "临时路径生成失败后没登记重试");
    StepHeartbeat(w, FALSE);
    Chk(g_cfgDirty && g_cfgWarned, "心跳重试失败后丢了脏位");
    Chk(GetFileAttributesW(L"cft\\other.ini") == INVALID_FILE_ATTRIBUTES,
        "防呆失效：写了非 claunch.ini 的文件");
    wcpy(g_ini, MAX_PATH, keep);
    SaveConfig();
    Chk(!g_cfgDirty && !g_cfgWarned, "路径恢复后失败状态没有复位");

    // 5) 落盘-读回闭环：写出来的东西 LoadConfig 能吃回去（含中文与五字段）
    g_clipFmt = RegisterClipboardFormatW(L"ClaunchTestX");   // 给 LoadConfig 的剪贴板格式位
    WCHAR itemName[96], itemPath[MAX_PATH];
    wcpy(itemName, 96, g_items[0].name);
    wcpy(itemPath, MAX_PATH, g_items[0].path);
    g_items[0].name[0] = 0;
    g_items[0].path[0] = 0;
    g_nItems = 0;
    LoadConfig();
    Chk(g_nItems == 1 && wcmp_(g_items[0].name, itemName) == 0,
        "落盘后 LoadConfig 读不回条目名");
    Chk(wcmp_(g_items[0].path, itemPath) == 0, "落盘后 LoadConfig 读不回路径");
    Chk(g_dock == DOCK_RIGHT, "落盘后 LoadConfig 读不回 Dock");
    // CR 剥离失效时 \r 会停在行尾字段里，而 name/path 看起来完好——所以对每个
    // 读回字段单独断言“不含 \r”，否则这条闭环对 CRLF 剥离全盲
    Chk(!wcschr(g_items[0].name, L'\r') && !wcschr(g_items[0].path, L'\r') &&
        !wcschr(g_items[0].args, L'\r') && !wcschr(g_items[0].tip, L'\r'),
        "读回字段里混进 \\r（CR 剥离失效）");

    // 6) 最长字段往返：一行最长多少由 LINE_MAX 派生（写侧缓冲、冲盘余量、读侧行
    //    缓冲、LoadConfig 的行缓冲）。四个字段都填到结构体上限、全中文
    //    （UTF-8 最坏 3 字节/字）——任何一处截断都会让读回值不等。这就是
    //    “调大字段上限却没调 LINE_MAX” 那条静默数据丢失路径的门
    {
        static WCHAR nm[48], pa[MAX_PATH], ag[192], tp[96];
        static WCHAR keep2[4][MAX_PATH];
        g_nItems = 1;
        for (int i = 0; i < 47; i++) nm[i] = L'中';
        nm[47] = 0;
        for (int i = 0; i < MAX_PATH - 1; i++) pa[i] = L'文';
        pa[MAX_PATH - 1] = 0;
        for (int i = 0; i < 191; i++) ag[i] = L'参';
        ag[191] = 0;
        for (int i = 0; i < 95; i++) tp[i] = L'示';
        tp[95] = 0;
        wcpy(g_items[0].name, 48, nm);
        wcpy(g_items[0].path, MAX_PATH, pa);
        wcpy(g_items[0].args, 192, ag);
        wcpy(g_items[0].tip, 96, tp);
        wcpy(keep2[0], ACNT(keep2[0]), g_items[0].name);
        wcpy(keep2[1], ACNT(keep2[1]), g_items[0].path);
        wcpy(keep2[2], ACNT(keep2[2]), g_items[0].args);
        wcpy(keep2[3], ACNT(keep2[3]), g_items[0].tip);
        SaveConfig();
        g_items[0].name[0] = g_items[0].path[0] = 0;
        g_items[0].args[0] = g_items[0].tip[0] = 0;
        LoadConfig();
        Chk(wcmp_(g_items[0].name, keep2[0]) == 0, "最长名往返被截断");
        Chk(wcmp_(g_items[0].path, keep2[1]) == 0, "最长路径往返被截断");
        Chk(wcmp_(g_items[0].args, keep2[2]) == 0, "最长参数往返被截断");
        Chk(wcmp_(g_items[0].tip, keep2[3]) == 0, "最长提示往返被截断");
    }

    // 7) 转义往返：'|' 是字段分隔符，名/路径/参数/提示里出现必须原样回来。
    //    旧行为是静默把 '|' 写成 '_'（用户参数被篡改而无声），现在写 %7C/%25
    {
        wcpy(g_items[0].name, 48, L"名|%7C%");
        wcpy(g_items[0].path, MAX_PATH, L"C:\\a|b\\%c.exe");
        wcpy(g_items[0].args, 192, L"-x \"a|b\" %TEMP% %25");
        wcpy(g_items[0].tip, 96, L"提示|带竖线%");
        SaveConfig();
        DWORD n4 = Slurp(g_ini, 0);
        Chk(n4 > 0 && Has(g_buf[0], n4, "%7C"), "落盘没有转义 '|'（还是静默改写）");
        g_items[0].name[0] = g_items[0].path[0] = 0;
        g_items[0].args[0] = g_items[0].tip[0] = 0;
        LoadConfig();
        Chk(wcmp_(g_items[0].name, L"名|%7C%") == 0, "名字里的 | 或 % 往返失真");
        Chk(wcmp_(g_items[0].path, L"C:\\a|b\\%c.exe") == 0, "路径里的 | 或 % 往返失真");
        Chk(wcmp_(g_items[0].args, L"-x \"a|b\" %TEMP% %25") == 0, "参数里的 | 或 % 往返失真");
        Chk(wcmp_(g_items[0].tip, L"提示|带竖线%") == 0, "提示里的 | 或 % 往返失真");
    }

    // 7b) 字段里夹着换行（从编辑器粘一列路径进来就是这个形状）：写侧不转义就是
    //     破行——条目被拆成两截，后半截成孤儿行被下次落盘永久抹掉。一字段一行是本
    //     格式唯一的硬约束，写侧必须自己守，不能指望上游都把换行清干净
    {
        wcpy(g_items[0].name, 48, L"上\n下");
        wcpy(g_items[0].path, MAX_PATH, L"C:\\a.exe\r\nC:\\b.exe");
        wcpy(g_items[0].args, 192, L"-a\r-b");
        wcpy(g_items[0].tip, 96, L"提示\n二行");
        SaveConfig();
        DWORD n6 = Slurp(g_ini, 0);
        Chk(n6 > 0 && !Has(g_buf[0], n6, "C:\\a.exe\r\nC:\\b.exe"),
            "带换行的路径被原样写进 ini（条目被拆成两行）");
        g_items[0].name[0] = g_items[0].path[0] = 0;
        g_items[0].args[0] = g_items[0].tip[0] = 0;
        LoadConfig();
        Chk(wcmp_(g_items[0].name, L"上\n下") == 0, "带换行的名字往返失真");
        Chk(wcmp_(g_items[0].path, L"C:\\a.exe\r\nC:\\b.exe") == 0, "带换行的路径往返失真");
        Chk(wcmp_(g_items[0].args, L"-a\r-b") == 0, "带换行的参数往返失真");
        Chk(wcmp_(g_items[0].tip, L"提示\n二行") == 0, "带换行的提示往返失真");
    }

    // 7c) 剪贴板里粘一列路径：只收第一行（与 CF_HDROP 取第一个文件同口径）。
    //     不收就是造出一个永远启动不了、名字还是一整串的条目
    {
        static WCHAR a[64] = L"C:\\a.exe\r\nC:\\b.exe";
        CutAtCtrl(a);
        Chk(wcmp_(a, L"C:\\a.exe") == 0, "多行文本没被切到第一行");
        static WCHAR b[64] = L"C:\\a b.exe";
        CutAtCtrl(b);
        Chk(wcmp_(b, L"C:\\a b.exe") == 0, "空格被当成控制符切掉了");
        static WCHAR c[64] = L"C:\\a.txt\t-b";
        CutAtCtrl(c);
        Chk(wcmp_(c, L"C:\\a.txt") == 0, "制表符没被当分隔切断");
    }

    // 8) 旧配置兼容：手写的裸 % 不在转义表里，读回要原样保留
    {
        static const char old[] = "[Items]\r\nI0=a%b|c|0|d%e|f\r\n";
        HANDLE f = CreateFileW(g_ini, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        Chk(f != INVALID_HANDLE_VALUE, "写旧式 ini 失败");
        if (f != INVALID_HANDLE_VALUE) {
            DWORD put = 0;
            WriteFile(f, old, (DWORD)sizeof old - 1, &put, NULL);
            CloseHandle(f);
            LoadConfig();
            Chk(wcmp_(g_items[0].name, L"a%b") == 0, "旧配置里的裸 % 被吃掉了");
            Chk(wcmp_(g_items[0].args, L"d%e") == 0, "旧配置参数里的裸 % 被吃掉了");
        }
    }

    // 9) 装不下也必须先留底：分组超过 MAX_GROUPS 时多出的会被跳过，随后保存就只写
    //    得下 MAX_GROUPS 个——原先没有留底，手写/迁移来的配置被静默削掉一半
    {
        static const char big[] =
            "[Groups]\r\n"
            "G0=g0\r\nG1=g1\r\nG2=g2\r\nG3=g3\r\nG4=g4\r\nG5=g5\r\nG6=g6\r\nG7=g7\r\n"
            "G8=g8\r\nG9=g9\r\nG10=g10\r\nG11=g11\r\nG12=g12\r\nG13=g13\r\n"
            "G14=g14\r\nG15=g15\r\nG16=g16\r\nG17=g17\r\nG18=g18\r\nG19=g19\r\n"
            "[Items]\r\nI0=a|C:\\a.exe|0\r\nI1=b|C:\\b.exe|0\r\n";
        WCHAR bak[MAX_PATH];
        IniSibling(bak, ACNT(bak), BAKNAME);
        DeleteFileW(bak);
        HANDLE f = CreateFileW(g_ini, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                               FILE_ATTRIBUTE_NORMAL, NULL);
        Chk(f != INVALID_HANDLE_VALUE, "写超限 ini 失败");
        if (f != INVALID_HANDLE_VALUE) {
            DWORD put = 0;
            WriteFile(f, big, (DWORD)sizeof big - 1, &put, NULL);
            CloseHandle(f);
            LoadConfig();
            Chk(g_nGroups == MAX_GROUPS, "超过 MAX_GROUPS 的分组没被跳过");
            Chk(g_nItems == 2 && wcmp_(g_items[1].name, L"b") == 0, "超限时后面的条目也没读进来");
            DWORD nbak = Slurp(bak, 0);
            Chk(nbak > 0 && Has(g_buf[0], nbak, "G19=g19"),
                "装不下时没有把原文件留底（超限部分会被下次保存永久削掉）");
            // 用一份内容不同的坏配置再次启动，最早备份应逐字节保留。
            static const char broken[] = "[Unknown]\r\nBad=2\r\n";
            f = CreateFileW(g_ini, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                            FILE_ATTRIBUTE_NORMAL, NULL);
            Chk(f != INVALID_HANDLE_VALUE, "写第二份坏配置失败");
            if (f != INVALID_HANDLE_VALUE) {
                Chk(WriteFile(f, broken, sizeof broken - 1, &put, NULL) && put == sizeof broken - 1,
                    "第二份坏配置没有完整写入");
                CloseHandle(f);
                LoadConfig();
                DWORD nAgain = Slurp(bak, 1);
                Chk(g_nGroups == 1 && g_nItems == 0, "第二份坏配置没有被读到");
                Chk(Same(g_buf[1], nAgain, big, sizeof big - 1), "连续坏配置覆盖了最早的备份");
            }
            DeleteFileW(bak);
        }
    }

    // 第 10 组：撤销快照必须带滚动位。删组会把组内滚位整体顺移，快照漏存它就回不去，
    // 撤销后切到某组会停在前一个组的滚动位（看上去“撤销没生效”）。
    {
        // 备忘里的滚位必须是行距的整数倍（快照恢复会按当前行距对齐），所以固定值
        // 111/333 会被对齐掉——取行距的倍数，测的仍是“跨组恢复没串位”
        g_nGroups = 0;
        g_curGroup = g_nItems = 0;
        for (int i = 0; i < 4; i++) AddGroup(L"组");
        ViewDirty();
        int rp = RowPitch();
        for (int i = 0; i < MAX_GROUPS; i++) g_groups[i].scroll = 0;
        g_groups[1].scroll = rp * 3;
        g_groups[3].scroll = rp * 5;
        UndoPush();
        g_groups[1].scroll = 0;      // 模拟“删组把备忘录往前挪”
        g_groups[3].scroll = 0;
        UndoCmd();                // 走真入口：快照 ← → 滚动位都应回来
        Chk(g_groups[1].scroll == rp * 3, "撤销没恢复分组的滚动位");
        Chk(g_groups[3].scroll == rp * 5, "撤销没恢复后面分组的滚动位");
        RedoCmd();
        Chk(g_groups[1].scroll == 0 && g_groups[3].scroll == 0, "重做没恢复分组的滚动位");
        g_groups[1].scroll = 0;
        g_groups[3].scroll = 0;
    }

    // 第 11 组：分组重排走真入口必须能撤。MoveGroup 只改 g_groups/组号，
    // 不压栈的话 Ctrl+Z 弹回来的是更早一次操作的状态——用户看到的是“撤销把上一个也撤了”。
    // 组名跟着顺序走，所以用名字断言（组号确实平移，但名字是用户看得见的东西）
    {
        SnapDropAll(g_undo, &g_undoN);   // 清场：前面几组可能压过栈
        SnapDropAll(g_redo, &g_redoN);
        g_nGroups = 3;
        g_nItems = 0;
        g_curGroup = 0;
        GroupSetName(0, L"a");
        GroupSetName(1, L"b");
        GroupSetName(2, L"c");
        MoveGroup(0, 2);                  // a 挪到最后 → b,c,a
        Chk(wcmp_(g_groups[0].name, L"b") == 0 && wcmp_(g_groups[2].name, L"a") == 0,
            "MoveGroup 没把分组挪到位");
        UndoCmd();                        // 走真入口：顺序应回到 a,b,c
        Chk(wcmp_(g_groups[0].name, L"a") == 0 && wcmp_(g_groups[2].name, L"c") == 0,
            "分组重排撤销不回来（MoveGroup 没压撤销栈）");
        RedoCmd();
        Chk(wcmp_(g_groups[0].name, L"b") == 0 && wcmp_(g_groups[2].name, L"a") == 0,
            "分组重排重做不回来");
    }

    // 第 12 组：关机/注销时的最后一次落盘。WndProc 里就一句 `case WM_ENDSESSION: SaveConfig();`，
    // 谁把它删了都不会有任何现有断言变红——而后果是「关机前刚改的东西没了」。
    // 心跳（StepHeartbeat）会定期冲盘，所以还要先证明「没收到 ENDSESSION 时文件里确实是旧值」，
    // 否则这条断言只是被心跳白白满足。
    {
        g_dock = DOCK_LEFT;
        SaveConfig();
        g_dock = DOCK_RIGHT;
        g_cfgDirty = TRUE;                       // 只改了内存：磁盘上要么旧值，要么靠别人冲
        DWORD n0 = Slurp(g_ini, 1);
        Chk(n0 > 0 && Has(g_buf[1], n0, expDock) && !Has(g_buf[1], n0, expNew),
            "控制组不成立：没收到 ENDSESSION 时磁盘上已经是新值，本组断言会被白绿");
        LRESULT q = WndProc(w, WM_QUERYENDSESSION, 0, 0);
        Chk(q != 0, "WM_QUERYENDSESSION 回了 FALSE（会让系统放弃关机）");
        WndProc(w, WM_ENDSESSION, TRUE, 0);
        DWORD nEnd = Slurp(g_ini, 0);
        Chk(nEnd > 0 && Has(g_buf[0], nEnd, expNew),
            "WM_ENDSESSION 没把待落的改动写盘（关机/注销会丢掉最后一次修改）");
    }

    DestroyWindow(w);
    WNDCLASSW wc = { 0 };
    wc.lpfnWndProc = ExitHost;
    wc.hInstance = GetModuleHandleW(NULL);
    wc.lpszClassName = L"CfgExitHost";
    Chk(RegisterClassW(&wc) != 0, "注册退出测试窗口失败");
    // 先跑一次销毁路径预热系统资源。随后每个窗口都有完整的字体、画刷、画笔。
    MakeFontsAndBrushes();
    CheckExit(FALSE, FALSE);
    DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int i = 0; i < 3; i++) {
        MakeFontsAndBrushes();
        Chk(g_brShadow && g_brSideSel && g_font && g_penAccent, "主窗绘制资源初始化失败");
        HBRUSH shadow = g_brShadow, selected = g_brSideSel;
        CheckExit(i == 1, i == 2);
        LOGBRUSH info;
        Chk(!GetObjectW(shadow, sizeof info, &info) && !GetObjectW(selected, sizeof info, &info),
            "销毁后仍可读取阴影或选中分组的画刷");
        Chk(!g_brShadow && !g_brSideSel && !g_font && !g_penAccent, "主窗销毁后保留失效的绘制句柄");
    }
    DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    printf("主窗销毁三轮 GDI %lu -> %lu\n", before, after);
    Chk(after <= before + 1, "反复创建与销毁主窗泄漏绘制资源");
    DeleteFileW(g_ini);
    RemoveDirectoryW(L"cft");
    printf("%s\n", g_fail ? "== 有失败项 ==" : "== 全部通过 ==");
    fflush(stdout);
    return g_fail ? 1 : 0;
}

