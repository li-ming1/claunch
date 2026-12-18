// dropprobe.c — 拖放的**落点语义**。
// 已有覆盖只有 journey.ps1 的“拖到窗口左上角”：落点落在标题栏外，走的是
// `c->slot < 0` 那条追加分支。用户日常做的是「拖到某一格」——落在已占用的格上
// （覆盖）与落在空格上（补空格占位）是两条完全不同的路，此前没有任何门禁。
// 窗口自建、隐形，不碰桌面（规则 55/61）。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <commdlg.h>
#include <string.h>

// 真实右键消息、菜单和落盘，只替换需要用户交互的菜单选择和文件选择。
static BOOL cancelPick, pickedShortcut, pickedMultiple;
static const WCHAR *selection;
static DWORD selectionChars;
static DWORD dialogError;
static DWORD WINAPI ErrorStub(void) { return dialogError; }
static int pickCount;
static BOOL WINAPI PickStub(OPENFILENAMEW *of)
{
    pickCount++;
    if (cancelPick || dialogError) return FALSE;
    pickedShortcut = (of->Flags & OFN_NODEREFERENCELINKS) != 0;
    pickedMultiple = (of->Flags & OFN_ALLOWMULTISELECT) != 0;
    if (selection) {
        if (!pickedMultiple || !(of->Flags & OFN_EXPLORER) || of->nMaxFile < selectionChars) return FALSE;
        CopyMemory(of->lpstrFile, selection, selectionChars * sizeof(WCHAR));
        of->nFileOffset = (WORD)(wcslen(selection) + 1);
        return TRUE;
    }
    const WCHAR path[] = L"C:\\Apps\\工具.lnk";
    if (of->nMaxFile < ARRAYSIZE(path)) return FALSE;
    CopyMemory(of->lpstrFile, path, sizeof path);
    of->nFileOffset = (WORD)wcslen(L"C:\\Apps\\");
    // 单选只承诺一条 NUL 结尾的路径，缓冲区剩余内容不能被当成第二个文件。
    if (of->nMaxFile > ARRAYSIZE(path)) of->lpstrFile[ARRAYSIZE(path)] = L'x';
    return TRUE;
}
static FARPROC ResolveStub(HMODULE module, LPCSTR name)
{
    if (!strcmp(name, "GetOpenFileNameW")) return (FARPROC)PickStub;
    if (!strcmp(name, "CommDlgExtendedError")) return (FARPROC)ErrorStub;
    return GetProcAddress(module, name);
}
// 检查应用创建的真实菜单，只有选中的命令实际存在时才返回给窗口过程。
static int menuChoice = -1;
static BOOL hasOpen, hasProps, hasAdmin, hasLocation, hasSlots, hasSort;
static BOOL MenuHas(HMENU menu, UINT command)
{
    int n = GetMenuItemCount(menu);
    for (int i = 0; i < n; ++i)
        if (GetMenuItemID(menu, i) == command) return TRUE;
    return FALSE;
}
static int PickMenu(HMENU m);
static BOOL failHeapAlloc;
#define HeapAlloc(heap, flags, size) (failHeapAlloc ? NULL : HeapAlloc(heap, flags, size))
#define GetProcAddress ResolveStub
#define TrackPopupMenu(menu, flags, x, y, reserved, owner, rect) PickMenu(menu)
#define GetForegroundWindow() g_hwnd
#define IsWindowVisible(hwnd) ((hwnd) == g_hwnd)
#define SetForegroundWindow(hwnd) ((void)(hwnd))
#include "../claunch.c"
#undef SetForegroundWindow
#undef GetForegroundWindow
#undef IsWindowVisible
#undef TrackPopupMenu
#undef GetProcAddress
#undef HeapAlloc
#include <stdio.h>

static int PickMenu(HMENU m)
{
    if (menuChoice < 0) return (int)GetMenuItemID(m, 0);
    hasOpen = MenuHas(m, IDM_LAUNCH);
    hasProps = MenuHas(m, IDM_PROPS);
    hasLocation = MenuHas(m, IDM_LOC);
    hasSort = MenuHas(m, IDM_GRP_SORT);
    hasSlots = hasAdmin = FALSE;
    int cmd = MenuHas(m, menuChoice) ? menuChoice : 0;
    for (int i = 0; i < GetMenuItemCount(m); ++i) {
        HMENU sub = GetSubMenu(m, i);
        if (!sub) continue;
        hasSlots = MenuHas(sub, IDM_INS_SLOT) && MenuHas(sub, IDM_DEL_SLOT);
        hasAdmin = MenuHas(sub, IDM_ADMIN);
        if (MenuHas(sub, menuChoice)) cmd = menuChoice;
    }
    return cmd;
}

static int g_fail;
static void Chk(BOOL c, const char *what)
{
    if (!c) { printf("FAIL %s\n", what); fflush(stdout); g_fail = 1; }
}

// 造一个 HDROP：DROPFILES 头 + 宽字符双零结尾表，fWide=1（与拖放源同构）
static HDROP MkDrop(const WCHAR **files, int n, POINT scr)
{
    size_t bytes = sizeof(DROPFILES) + sizeof(WCHAR);
    for (int i = 0; i < n; i++) bytes += (wlen_(files[i]) + 1) * sizeof(WCHAR);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!hg) return NULL;
    BYTE *base = (BYTE *)GlobalLock(hg);
    DROPFILES *df = (DROPFILES *)base;
    df->pFiles = (DWORD)sizeof(DROPFILES);
    df->pt = scr;
    df->fWide = TRUE;
    WCHAR *q = (WCHAR *)(base + sizeof(DROPFILES));
    for (int i = 0; i < n; i++) {
        CopyMemory(q, files[i], wlen_(files[i]) * sizeof(WCHAR));
        q += wlen_(files[i]);
        *q++ = 0;
    }
    *q = 0;
    GlobalUnlock(hg);
    return (HDROP)hg;
}

// 往某格拖 n 个文件。位置语义直接喂落位核心：合成 HDROP 的 pt 过不了
// DragQueryPoint（它认真拖放会话），OnDropFiles 会退回“真实光标位置”。
static void DropAt(HWND w, int slot, const WCHAR **files, int n)
{
    RECT r = CellRect(slot);
    POINT p = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    HDROP hd = MkDrop(files, n, p);
    if (!hd) { Chk(FALSE, "造 DROPFILES 失败"); return; }
    HandleDroppedFiles(w, hd, p, (UINT)n);
    GlobalFree((HGLOBAL)hd);            // 真 WM_DROPFILES 路径由 DragFinish 收尾
}

// 拼 "C:\Windows\<pre>N.exe"（无 CRT：自己填十进制）
static void MkPath(WCHAR *dst, const WCHAR *pre, int n)
{
    WCHAR num[8];
    int k = 0;
    if (n == 0) num[k++] = L'0';
    while (n > 0) { num[k++] = (WCHAR)(L'0' + n % 10); n /= 10; }
    wcpy(dst, MAX_PATH, pre);
    int len = (int)wlen_(dst);
    while (k > 0) dst[len++] = num[--k];
    wcpy(dst + len, MAX_PATH - len, L".exe");
}

// 空路径占位条目数（ReserveSlot 为落点补出来的空格）
static int CountBlank(void)
{
    int n = 0;
    for (int i = 0; i < g_nItems; i++) if (!g_items[i].path[0]) n++;
    return n;
}

static void SeedItems(int n)
{
    g_nItems = 0;
    for (int i = 0; i < n; i++) {
        wcpy(g_items[i].name, ACNT(g_items[i].name), L"项");
        MkPath(g_items[i].path, L"C:\\Windows\\old", i);
        g_items[i].group = 0;
    }
    g_nItems = n;
    g_nGroups = 1;
    wcpy(g_groups[0].name, 48, L"主组");
    g_curGroup = 0;
    ViewDirty();
    ClampScroll();
}

int main(void)
{
    HWND w = CreateWindowExW(0, L"STATIC", L"drp", WS_OVERLAPPEDWINDOW,
                             80, 80, 420, 320, NULL, NULL, NULL, NULL);
    Chk(w != NULL, "建窗失败");
    if (!w) { puts("== 有失败项 =="); return 1; }
    g_hwnd = w;
    // 窗口是系统类建的，WM_SIZE 不会自己走到我们这里：手动喂一次把面板几何算出来，
    // 否则 CellRect/SlotAt 全是垃圾坐标，落点会静默变成“追加到末尾”
    RECT rc;
    GetClientRect(w, &rc);
    WndProc(w, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
    Chk(g_cols > 0 && g_cell > 8, "WM_SIZE 没算出面板几何（g_cols/g_cell 还是初始值）");

    CreateDirectoryW(L"drp", NULL);
    wcpy(g_ini, MAX_PATH, L"drp\\claunch.ini");
    DeleteFileW(g_ini);

    const WCHAR *f1[] = { L"C:\\Windows\\a1.exe" };
    const WCHAR *f3[] = { L"C:\\Windows\\a1.exe", L"C:\\Windows\\a2.exe", L"C:\\Windows\\a3.exe" };

    // 1) 落在已占用的格上：换掉那一格的路径，条目数不变
    SeedItems(4);
    DropAt(w, 1, f1, 1);
    Chk(g_nItems == 4, "落在已占用格上，条目数变了（应当是覆盖而不是新增）");
    int ii = ItemAtView(1);
    Chk(ii >= 0 && wcmp_(g_items[ii].path, L"C:\\Windows\\a1.exe") == 0,
        "落在已占用格上没换上新路径");

    // 2) 撤销能把被覆盖的那条找回来（整批只压一次栈）
    WndProc(w, WM_COMMAND, IDM_UNDO, 0);
    Chk(g_nItems == 4, "撤销后条目数变了");
    ii = ItemAtView(1);
    Chk(ii >= 0 && wcmp_(g_items[ii].path, L"C:\\Windows\\old1.exe") == 0,
        "撤销没把被拖放覆盖掉的路径还回来");

    // 3) 三个文件落在同一格：占 1/2/3 三格，顺序必须与拖放顺序一致
    SeedItems(6);
    DropAt(w, 1, f3, 3);
    BOOL ord = TRUE;
    for (int k = 0; k < 3; k++) {
        int j = ItemAtView(1 + k);
        if (j < 0 || g_items[j].path[12] != (WCHAR)(L'1' + k)) ord = FALSE;
    }
    Chk(ord, "多文件拖放的顺序被打乱了（落到 1/2/3 格的应当是 a1/a2/a3）");
    Chk(g_nItems == 6, "多文件拖放把条目数改错了");

    // 4) 落在空格上：ReserveSlot 补齐落点前的空位 → “落哪格停哪格”，补出来的是空路径占位
    SeedItems(3);
    DropAt(w, 5, f1, 1);
    int landed = -1;
    for (int s = 0; s < 12; s++) {
        int j = ItemAtView(s);
        if (j >= 0 && wcmp_(g_items[j].path, L"C:\\Windows\\a1.exe") == 0) { landed = s; break; }
    }
    Chk(landed == 5, "落在空格 5 上却停在了别的格（落点语义全错）");
    Chk(g_nItems == 6 && CountBlank() == 2, "落在空格 5 上没把中间的空位补齐（3 条真条目 + 格 3/4 两个空占位）");

    // 5) 一次拖 200 个：封顶在 MAX_ITEMS，不能崩、不能写越界
    SeedItems(0);
    const WCHAR *big[200];
    WCHAR pool[200][64];
    for (int i = 0; i < 200; i++) { MkPath(pool[i], L"C:\\Windows\\bulk", i); big[i] = pool[i]; }
    DropAt(w, 0, big, 200);
    printf("一次拖 200 个：条目数 %d（上限 %d）\n", g_nItems, MAX_ITEMS);
    Chk(g_nItems == MAX_ITEMS, "一次拖 200 个没收到 MAX_ITEMS 条（超限处理丢多了）");

    // 6) 整批都是超长路径：一条也收不下，就不许把落点前的空格补齐（那会白吃预算）
    SeedItems(3);
    static WCHAR longp[MAX_PATH + 40];
    for (int i = 0; i < MAX_PATH + 30; i++) longp[i] = (WCHAR)(L'a' + i % 26);
    longp[MAX_PATH + 30] = 0;
    const WCHAR *fl[] = { longp };
    wcpy(g_filter, ACNT(g_filter), L"项");
    ApplyFilter();
    DropAt(w, 9, fl, 1);
    Chk(!wcmp_(g_filter, L"项"), "文件整批拒收后搜索词丢失");
    ClearFilter();
    int run = 0;
    for (int i = 0; i < g_nItems && run < 12; i++) {
        int k = 0;
        run = 0;
        for (const WCHAR *q = g_items[i].path; *q; q++) {
            run = (*q == (WCHAR)(L'a' + k % 26)) ? run + 1 : 0;
            k++;
            if (run >= 12) break;
        }
    }
    Chk(run < 12, "超长路径被截断后存进了条目（截断后的路径指向别的文件）");
    Chk(g_nItems == 3, "整批都不能收，条目数却变了");
    Chk(CountBlank() == 0, "整批都不能收，却把落点前的空格补出来了（白吃 MAX_ITEMS 预算）");

    // 7) 混批（一条能收 + 一条超长）：空格按“真能收的条数”补，多补一个就是永久垃圾
    SeedItems(0);
    static WCHAR longp2[MAX_PATH + 40];
    for (int i = 0; i < MAX_PATH + 30; i++) longp2[i] = L'z';
    longp2[MAX_PATH + 30] = 0;
    const WCHAR *mix[] = { longp2, f1[0] };
    DropAt(w, 5, mix, 2);
    printf("混批落在格 5：条目数 %d，空占位 %d\n", g_nItems, CountBlank());
    Chk(g_nItems == 6 && CountBlank() == 5, "混批按总条数补了空格（多出一个永远填不上的空占位）");

    // 8) 拖放清掉搜索过滤：落点按全量视图的格位算，否则会落到过滤后的错格
    SeedItems(5);
    wcpy(g_filter, ACNT(g_filter), L"old");
    ApplyFilter();
    Chk(g_filter[0] != 0, "前置条件：过滤没设上");
    DropAt(w, 0, f1, 1);
    Chk(g_filter[0] == 0, "拖放后搜索过滤还在（落点格位会按过滤后的视图算，落到错的格）");

    // 9) 内部拖到末尾之外，撤销必须连同为本次手势补出的格子一起恢复。
    SeedItems(2);
    SnapDropAll(g_undo, &g_undoN);
    g_pressCell = 0;
    g_dragging = TRUE;
    SetDropCell(5, TRUE);
    WndProc(w, WM_LBUTTONUP, 0, 0);
    Chk(g_nItems == 6 && CountBlank() == 4 && !wcmp_(g_items[5].path, L"C:\\Windows\\old0.exe"),
        "内部跨空格互换没落到第 5 格");
    Chk(UndoPop() && g_nItems == 2 && CountBlank() == 0 && g_undoN == 0,
        "内部拖动撤销遗留补位空格");
    Chk(RedoPop() && g_nItems == 6 && CountBlank() == 4, "重做缺失互换后的格位");

    // 10) 另一个组占了几乎所有格子，当前组只能放一个新文件，不能先把容量耗在空格上。
    SeedItems(MAX_ITEMS - 1);
    AddGroup(L"空组");
    SelectGroup(1);
    DropAt(w, 5, f1, 1);
    Chk(g_nItems == MAX_ITEMS && !wcmp_(g_items[MAX_ITEMS - 1].path, f1[0]),
        "容量不足时空格挤掉了本可追加的文件");
    Chk(UndoPop() && g_nItems == MAX_ITEMS - 1, "容量回退追加不能撤销");

    // 11) 拒绝整批时不能写配置、制造空快照或提前创建默认分组。
    SeedItems(0);
    g_nGroups = 0;
    DeleteFileW(g_ini);
    SnapDropAll(g_undo, &g_undoN);
    DropAt(w, 3, fl, 1);
    Chk(!g_nGroups && !g_nItems && !g_undoN, "无效拖放创建了分组或撤销项");
    Chk(GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES, "整批拒收仍然写了配置");
    DropAt(w, 3, f1, 1);
    Chk(g_nGroups == 1 && g_nItems == 4, "删光分组后首次落位失败");
    Chk(UndoPop() && !g_nGroups && !g_nItems, "拖放撤销后残留新建的默认组");

    // 12) 在非首组末尾插格，新增条目的组号必须在首次重建视图前生效。
    SeedItems(1);
    AddGroup(L"空组");
    SelectGroup(1);
    InsertSlotAt(0);
    Chk(ViewCount() == 1 && ItemAtView(0) == 1 && IsBlank(1), "末尾插格落到了首组");

    DeleteFileW(g_ini);
    // 拖入时按原路径取名，存储相对路径。尾分隔符触发整条路径兜底。
    SeedItems(0);
    wcpy(g_exeDir, ACNT(g_exeDir), L"C:\\Apps\\");
    const WCHAR *local[] = { L"C:\\Apps\\tool.exe", L"C:\\Apps\\data\\" };
    DropAt(w, 0, local, 2);
    Chk(!wcmp_(g_items[0].name, L"tool") && !wcmp_(g_items[0].path, L"tool.exe"), "相对路径文件取名变了");
    Chk(!wcmp_(g_items[1].name, L"C:\\Apps\\data") && !wcmp_(g_items[1].path, L"data\\"), "尾斜杠目录取名变了");

    // 复用隐形窗口和临时配置测试 Ctrl+V 的落位语义，直接传入载荷，避开系统剪贴板。
    ClipItem ci = { L"新项", L"tool.exe", L"-v", L"提示" };
    SeedItems(1);
    Chk(PasteItem(4, &ci) && g_nItems == 5 && CountBlank() == 3 && !wcmp_(g_items[4].args, L"-v"),
        "粘贴到末尾之外的格子失败");
    Chk(UndoPop() && g_nItems == 1, "粘贴撤销残留补位空格");
    Chk(PasteItem(-1, &ci) && g_nItems == 2 && UndoPop() && g_nItems == 1, "追加粘贴不能单独撤销");
    SeedItems(MAX_ITEMS);
    SnapDropAll(g_undo, &g_undoN);
    Chk(!PasteItem(-1, &ci) && !g_undoN && g_redoN, "满库追加改了撤销历史");
    AddGroup(L"目标");
    ItemSetGroup(0, 1);
    SelectGroup(1);
    Chk(PasteItem(0, &ci) && g_nItems == MAX_ITEMS && g_items[0].group == 1 && !wcmp_(g_items[0].tip, L"提示"),
        "满库时覆盖已有格子失败或改了组号");
    Chk(UndoPop() && !wcmp_(g_items[0].path, L"C:\\Windows\\old0.exe"), "覆盖后撤销丢失原条目");

    // 空面板点第 3 格。取消无需撤销，确认后一次撤销连补位一起还原。
    SeedItems(0);
    g_hoverCell = -1; g_hoverGroup = -1; g_hoverBtn = 0;
    UpdateHoverText();
    Chk(!wcmp_(g_hoverText, L"主组"), "空组标题应显示当前组名，添加提示由面板中央提供");
    SnapDropAll(g_undo, &g_undoN);
    RECT empty = CellRect(2);
    LPARAM click = MAKELPARAM(empty.left + 4, empty.top + 4);
    cancelPick = TRUE;
    WndProc(w, WM_RBUTTONUP, 0, click);
    Chk(pickCount == 1 && !g_nItems && !g_undoN && !g_dlgOpen, "空格右键取消未正确退出文件选择");
    cancelPick = FALSE;
    WndProc(w, WM_RBUTTONUP, 0, click);
    Chk(pickCount == 2 && pickedShortcut && g_nItems == 3 && CountBlank() == 2 &&
        !wcmp_(g_items[2].path, L"工具.lnk") && !wcmp_(g_items[2].name, L"工具"),
        "右键添加快捷方式未保留路径、名称或目标格");
    Chk(UndoPop() && !g_nItems && !g_undoN, "右键添加文件撤销后残留空格");

    // 用另一个非空分组作对照，空组中央的入口只向本组第一格添加。
    SeedItems(1);
    AddGroup(L"工具组");
    SelectGroup(1);
    LPARAM center = MAKELPARAM((g_sideW + g_cw) / 2, (g_titleH + g_ch) / 2);
    WndProc(w, WM_MOUSEMOVE, 0, center);
    Chk(g_hoverActive && !wcmp_(g_hoverText, L"添加文件…"), "空组中央没有添加文件入口");
    pickCount = 0;
    pickedShortcut = FALSE;
    cancelPick = TRUE;
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(pickCount == 1 && !g_dlgOpen && !g_undoN && !ViewCount(), "取消添加改变了空组或撤销记录");
    cancelPick = FALSE;
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(pickCount == 2 && pickedShortcut && g_nItems == 2 && ItemAtView(0) == 1 &&
        !wcmp_(g_items[1].path, L"工具.lnk") && !wcmp_(g_items[1].name, L"工具"),
        "空组添加未在第一格保留快捷方式");
    Chk(wcmp_(g_hoverText, L"添加文件…") != 0, "首次添加后标题仍在提示添加");
    Chk(UndoPop() && !ViewCount() && g_nItems == 1 && !g_undoN, "空组添加无法一次撤销");
    WndProc(w, WM_CHAR, L'z', 0);
    WndProc(w, WM_MOUSEMOVE, 0, center);
    Chk(g_filter[0] && !ViewCount() && g_hoverActive && !wcmp_(g_hoverText, L"清除搜索"),
        "无匹配结果时没有清除搜索入口");
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(!g_filter[0] && pickCount == 2 && !g_hoverActive && g_curGroup == 1,
        "点击清除搜索时误开文件选择或遗留了悬停提示");
    ClearFilter();
    InsertSlotAt(0);
    WndProc(w, WM_MOUSEMOVE, 0, center);
    Chk(g_hoverActive && !wcmp_(g_hoverText, L"添加文件…"), "仅有空位时无法引导添加");
    WndProc(w, WM_KEYDOWN, VK_HOME, 0);
    Chk(g_hoverCell == 0 && !ShowEmptyGuide(), "空组引导挡住了键盘选中的空位");
    WndProc(w, WM_MOUSEMOVE, 0, center);
    Chk(ShowEmptyGuide() && !wcmp_(g_hoverText, L"添加文件…"), "离开空位后没有恢复空组引导");

    SeedItems(80);
    g_scroll = g_scrollTo = RowPitch();
    WndProc(w, WM_CHAR, L'z', 0);
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(!g_filter[0] && g_scroll == RowPitch() && g_scrollTo == g_scroll && g_hoverCell < 0,
        "清除无结果搜索未恢复进入前的滚位");
    WndProc(w, WM_CHAR, L'项', 0);
    WndProc(w, WM_MOUSEMOVE, 0, center);
    Chk(ViewCount() == 80 && wcmp_(g_hoverText, L"清除搜索"), "有匹配项时仍提示清除搜索");
    ClearFilter();

    // 空位无需常驻边框，鼠标指向尚未写入的槽位时仍应提示右键添加。
    SeedItems(1);
    g_pal = kPaletteDark;
    MakeFontsAndBrushes();
    EnsureMemBuffer(w);
    Chk(g_memDC != NULL, "空位测试画布创建失败");
    if (g_memDC) {
        int x = (empty.left + empty.right) / 2, y = (empty.top + empty.bottom) / 2;
        for (int mode = 0; mode < 2; ++mode) {
            g_gridLines = mode;
            WndProc(w, WM_MOUSEMOVE, 0, click);
            Chk(g_hoverActive && wstr_(g_hoverText, L"右键添加"), "未写入的空位没有添加提示");
            PaintWindow(g_memDC, NULL);
            Chk(GetPixel(g_memDC, x, y) == C_CELL_HI, "鼠标移入空位时缺少高亮");
            WndProc(w, WM_MOUSELEAVE, 0, 0);
            PaintWindow(g_memDC, NULL);
            Chk(GetPixel(g_memDC, x, y) == C_BG && GetPixel(g_memDC, x, empty.top) == C_BG,
                "鼠标离开后空位残留高亮或边框");
        }
    }
    ReleaseMemBuffer();
    ReleaseThemeObjects();
    ReleaseFonts();
    DropAllIcons();
    WndProc(w, WM_CHAR, L'项', 0);
    WndProc(w, WM_MOUSEMOVE, 0, click);
    Chk(g_hoverCell < 0 && !g_hoverActive, "搜索结果后方误提示向当前组添加");
    ClearFilter();

    // 从已留空的首格开始，跳过原有的第二格，按系统返回的顺序放入后续空格。
    SeedItems(2);
    ClearSlotAt(0);
    SnapDropAll(g_undo, &g_undoN);
    static const WCHAR batch[] = L"C:\\Apps\0工具 1.lnk\0工具 2.exe\0第三个.txt\0";
    selection = batch;
    selectionChars = ARRAYSIZE(batch);
    RECT first = CellRect(0);
    WndProc(w, WM_RBUTTONUP, 0, MAKELPARAM(first.left + 4, first.top + 4));
    Chk(pickedMultiple && pickedShortcut && g_nItems == 4 &&
        !wcmp_(g_items[0].path, L"工具 1.lnk") && !wcmp_(g_items[0].name, L"工具 1") &&
        !wcmp_(g_items[1].path, L"C:\\Windows\\old1.exe") &&
        !wcmp_(g_items[2].path, L"工具 2.exe") && !wcmp_(g_items[3].name, L"第三个"),
        "多选添加未按空位落位或覆盖了已有程序");
    Chk(g_undoN == 1 && UndoPop() && g_nItems == 2 && IsBlank(0) && !g_undoN,
        "整批添加无法一次撤销");
    Chk(RedoPop() && g_nItems == 4 && !wcmp_(g_items[3].path, L"第三个.txt"), "整批添加无法重做");

    // 多选只剩两格时整批拒收，原有记录和已经留好的空位都不能被消耗。
    SeedItems(MAX_ITEMS - 1);
    ClearSlotAt(0);
    SnapDropAll(g_undo, &g_undoN);
    WndProc(w, WM_RBUTTONUP, 0, MAKELPARAM(first.left + 4, first.top + 4));
    Chk(g_nItems == MAX_ITEMS - 1 && !g_undoN && IsBlank(0), "容量不足时留下了半批文件");

    // 首格按钮也支持多选。根目录自带分隔符，长列表可以超过单条路径的长度。
    SeedItems(0);
    static const WCHAR rootFiles[] = L"D:\\\0a.exe\0b.lnk\0";
    selection = rootFiles;
    selectionChars = ARRAYSIZE(rootFiles);
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(g_nItems == 2 && !wcmp_(g_items[0].path, L"D:\\a.exe") &&
        !wcmp_(g_items[1].path, L"D:\\b.lnk") && UndoPop() && !g_nItems,
        "空组多选未正确处理根目录或撤销");
    WCHAR paths[2 * MAX_PATH] = L"D:\\tools\0a.exe\0";
    int prefix = (int)wlen_(paths) + 1;      // 目录和分隔符
    WCHAR *last = paths + prefix + ACNT(L"a.exe");
    int tooLong = MAX_PATH - prefix;
    for (int i = 0; i < tooLong; ++i) last[i] = L'b';
    selection = paths;
    selectionChars = ARRAYSIZE(paths);
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(!g_nItems && !g_undoN, "超长路径被截断或只导入了前半批");
    last[tooLong - 1] = 0;
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(g_nItems == 2 && wlen_(g_items[1].path) == MAX_PATH - 1 && UndoPop(),
        "整批长度超出 MAX_PATH 时丢失了可容纳的文件");
    SeedItems(0);
    InsertSlotAt(0);
    EnsureIcon(0);
    selection = rootFiles;
    selectionChars = ARRAYSIZE(rootFiles);
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(g_nItems == 2 && !g_items[0].iconTried, "多选写入旧空格后遗漏图标刷新");
    SeedItems(0);
    g_flashText[0] = 0;
    dialogError = FNERR_BUFFERTOOSMALL;
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(!g_nItems && g_flashText[0], "选择超出对话框容量时没有反馈");
    dialogError = 0;
    g_flashText[0] = 0;
    cancelPick = TRUE;
    WndProc(w, WM_LBUTTONDOWN, 0, center);
    Chk(!g_flashText[0], "主动取消被报成文件选择错误");

    // 同组重复项按最终落位判断，覆盖自身、被后续项替换和跨组复用都无需提示。
    SeedItems(0);
    const WCHAR *copies[] = { L"C:\\Apps\\Tool.exe", L"C:\\APPS\\tool.exe" };
    g_flashAt = 0;
    DropAt(w, 0, copies, 2);
    Chk(g_nItems == 2 && FlashActive() && wstr_(g_flashText, L"重复"), "批内重复拖入未提示或被去重");
    g_flashAt = 0;
    DropAt(w, 2, local + 1, 1);
    Chk(!g_flashAt && g_nItems == 3, "本次拖入与已有重复项无关却提示重复");
    Chk(UndoPop() && g_nItems == 2, "撤销新增文件误删已有重复项");
    Chk(UndoPop() && !g_nItems, "重复拖入没有整批撤销");
    DropAt(w, 0, copies, 1);
    g_flashAt = 0;
    DropAt(w, 0, copies, 1);
    Chk(!g_flashAt, "原格覆盖自身误报重复");
    DropAt(w, 1, copies + 1, 1);
    Chk(g_nItems == 2 && FlashActive() && wstr_(g_flashText, L"重复"), "已有相对路径重复拖入未提示");
    g_flashAt = 0;
    DropAt(w, 0, local, 2);
    Chk(!g_flashAt, "批内覆盖完成后已经唯一的目标误报重复");
    AddGroup(L"工具组");
    SelectGroup(1);
    DropAt(w, 0, copies, 1);
    Chk(g_nItems == 3 && !g_flashAt, "跨组使用相同目标误报重复");
    RECT group = GroupRect(0);
    POINT target = { (group.left + group.right) / 2, (group.top + group.bottom) / 2 };
    DropCtx drop;
    DropBegin(&drop, target);
    DropApply(&drop, copies[0], NULL);
    Chk(DropFinish(w, &drop) == 1 && g_curGroup == 0 && g_items[3].group == 0 &&
        FlashActive() && wstr_(g_flashText, L"重复"), "拖到侧栏时未按目标组提示重复");
    Chk(UndoPop() && g_curGroup == 1 && g_nItems == 3, "撤销侧栏拖入未恢复原组");

    // 已有撤销和重做记录。若本次拖入无法留存快照，Ctrl+Z 会退到更早的状态。
    g_flashAt = 0;
    failHeapAlloc = TRUE;
    DropAt(w, 1, copies, 1);
    failHeapAlloc = FALSE;
    Chk(g_nItems == 4 && !RedoPop(), "快照失败时未完成拖入或仍可重做旧操作");
    Chk(FlashActive() && wstr_(g_flashText, L"内存不足") && !wstr_(g_flashText, L"Ctrl+Z"),
        "重复提示覆盖了快照分配失败的提醒");

    // 从右键菜单整理，夹入其他组、空位和两个同名程序。路径、参数和提示与名称一起移动。
    SeedItems(0);
    AddGroup(L"其他");
    AddItemRaw(L"Zulu", L"z.exe", 0, L"-z", L"最后");
    AddItemRaw(L"保留", L"keep.exe", 1, NULL, NULL);
    AddItemRaw(L"", L"", 0, NULL, NULL);
    AddItemRaw(L"alpha", L"a1.exe", 0, NULL, NULL);
    AddItemRaw(L"Alpha", L"a2.exe", 0, NULL, NULL);
    SnapDropAll(g_undo, &g_undoN);
    LPARAM row = MAKELPARAM(target.x, target.y);
    menuChoice = IDM_GRP_SORT;
    WndProc(w, WM_RBUTTONUP, 0, row);
    Chk(hasSort && !wcmp_(g_items[0].path, L"a1.exe") && !wcmp_(g_items[3].path, L"a2.exe") &&
        !wcmp_(g_items[4].args, L"-z") && !wcmp_(g_items[4].tip, L"最后"), "分组菜单未按名称稳定整理完整条目");
    Chk(IsBlank(2) && g_items[1].group == 1 && !wcmp_(g_items[1].path, L"keep.exe"), "整理移动了空位或其他分组");
    WndProc(w, WM_RBUTTONUP, 0, row);
    Chk(g_undoN == 1 && UndoPop() && !wcmp_(g_items[0].path, L"z.exe"), "重复整理压了空快照或无法一步撤销");
    Chk(RedoPop() && !wcmp_(g_items[4].path, L"z.exe"), "整理无法重做");
    AddItemRaw(L"工具10", L"ten.exe", 1, NULL, NULL);
    AddItemRaw(L"工具2", L"two.exe", 1, NULL, NULL);
    group = GroupRect(1);
    WndProc(w, WM_RBUTTONUP, 0, MAKELPARAM(target.x, (group.top + group.bottom) / 2));
    LoadConfig();
    Chk(g_curGroup == 0 && g_nItems == 7 && !wcmp_(g_items[0].path, L"a1.exe") &&
        IsBlank(2) && !wcmp_(g_items[4].tip, L"最后"), "重读后整理结果、空位或当前组丢失");
    int two = -1, ten = -1;
    for (int i = 0; i < g_nItems; ++i) {
        if (!wcmp_(g_items[i].path, L"two.exe")) two = i;
        if (!wcmp_(g_items[i].path, L"ten.exe")) ten = i;
    }
    Chk(two >= 0 && two < ten, "右键其他分组整理后数字 2 未排在 10 之前");

    menuChoice = IDM_INS_SLOT;
    WndProc(w, WM_RBUTTONUP, 0, MAKELPARAM(first.left + 4, first.top + 4));
    Chk(hasOpen && hasProps && hasLocation && hasAdmin && hasSlots, "程序格子的常用命令或子菜单位置错误");
    Chk(g_nItems == 8 && IsBlank(0) && UndoPop(), "子菜单插入格子或撤销失败");
    menuChoice = 0;
    ItemSetText(&g_items[0], L"回收站", L"::{645FF040-5081-101B-9F08-00AA002F954E}", NULL, NULL);
    WndProc(w, WM_RBUTTONUP, 0, MAKELPARAM(first.left + 4, first.top + 4));
    Chk(hasOpen && hasProps && hasSlots && !hasAdmin && !hasLocation, "虚拟项菜单显示了不适用的操作");

    DeleteFileW(g_ini);
    RemoveDirectoryW(L"drp");
    DestroyWindow(w);
    if (g_fail) { puts("== 有失败项 =="); return 1; }
    puts("dropprobe: 全部通过");
    return 0;
}
