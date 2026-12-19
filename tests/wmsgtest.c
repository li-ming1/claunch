// wmsgtest.c — 窗口过程作为一个状态机。
// 动机：`WndProc` 认 47 种消息，而所有测试里一次都没提过的有 34 个。挑五个
// 「改错了会静默」的直接喂进去，每喂一条就断言派生状态：悬停、拖动态、最小尺寸、
// 尺寸变化后的滚位对齐、擦背景。都在隐形窗口里做，不碰桌面（规则 55/61）。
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

// 壁纸透出端点是绘制热路径：0% 保留已填充的底色，100% 不创建纱罩 DC。
static void TestWallEndpoints(void)
{
    HDC screen = GetDC(g_hwnd);
    HDC source = screen ? CreateCompatibleDC(screen) : NULL;
    HDC target = screen ? CreateCompatibleDC(screen) : NULL;
    HBITMAP wall = screen ? CreateCompatibleBitmap(screen, 1, 1) : NULL;
    HBITMAP back = screen ? CreateCompatibleBitmap(screen, 1, 1) : NULL;
    HGDIOBJ oldSource = source && wall ? SelectObject(source, wall) : NULL;
    HGDIOBJ oldTarget = target && back ? SelectObject(target, back) : NULL;
    if (!screen || !source || !target || !wall || !back || !oldSource || oldSource == HGDI_ERROR ||
        !oldTarget || oldTarget == HGDI_ERROR) {
        Chk(FALSE, "壁纸端点探针分配 GDI 资源失败");
        goto done;
    }

    HDC savedWallDC = g_wallDC;
    HBITMAP savedWallBmp = g_wallBmp;
    int savedWallW = g_wallW, savedWallH = g_wallH;
    int savedWallShow = g_wallShow, savedW = g_cw, savedH = g_ch;
    HDC savedVeilDC = s_veilDC;
    g_wallDC = source; g_wallBmp = wall; g_wallW = g_wallH = 1;
    g_cw = g_ch = 1;
    SetPixelV(source, 0, 0, RGB(45, 90, 180));

    g_wallShow = 0;
    SetPixelV(target, 0, 0, C_BG);
    PaintWall(target);
    Chk(GetPixel(target, 0, 0) == C_BG, "壁纸透出 0% 改变了已填充的底色");
    Chk(s_veilDC == savedVeilDC, "壁纸透出 0% 创建了纱罩 DC");

    g_wallShow = 100;
    PaintWall(target);
    Chk(GetPixel(target, 0, 0) == RGB(45, 90, 180), "壁纸透出 100% 覆盖了原图颜色");
    Chk(s_veilDC == savedVeilDC, "壁纸透出 100% 创建了无用的纱罩 DC");

    g_wallDC = savedWallDC; g_wallBmp = savedWallBmp;
    g_wallW = savedWallW; g_wallH = savedWallH;
    g_wallShow = savedWallShow; g_cw = savedW; g_ch = savedH;

done:
    if (source && oldSource && oldSource != HGDI_ERROR) SelectObject(source, oldSource);
    if (target && oldTarget && oldTarget != HGDI_ERROR) SelectObject(target, oldTarget);
    if (wall) DeleteObject(wall);
    if (back) DeleteObject(back);
    if (source) DeleteDC(source);
    if (target) DeleteDC(target);
    if (screen) ReleaseDC(g_hwnd, screen);
}

// 建窗时可能已有普通消息排队，按产品顺序派发直到看到退出或读取错误。
static int ReadUntilQuit(MSG *msg)
{
    int result;
    while ((result = ModalGetMessage(msg)) > 0) DispatchMessageW(msg);
    return result;
}

int main(void)
{
    HWND w = CreateWindowExW(0, L"STATIC", L"wmt", WS_OVERLAPPEDWINDOW,
                             100, 100, 340, 240, NULL, NULL, NULL, NULL);
    Chk(w != NULL, "建窗失败");
    if (!w) { puts("== 有失败项 =="); return 1; }
    g_hwnd = w;

    // 配置与目录都落在探针自己的子目录：心跳会冲盘，别写用户的 ini
    CreateDirectoryW(L"wmt", NULL);
    wcpy(g_ini, MAX_PATH, L"wmt\\claunch.ini");
    DeleteFileW(g_ini);
    g_nGroups = 1;
    wcpy(g_groups[0].name, 48, L"主组");
    g_nItems = 100;                                  // 680×520 下也要能滚动
    for (int i = 0; i < g_nItems; i++) {
        wcpy(g_items[i].name, 48, L"项");
        wcpy(g_items[i].path, MAX_PATH, L"C:\\Windows\\notepad.exe");
        g_items[i].group = 0;
    }
    g_curGroup = 0;
    ViewDirty();

    // 模态循环取到 WM_QUIT 时，只有主窗已销毁才应把退出消息交还外层循环。
    // 直接测消息队列边界，不建第二个模态窗口，避免探针抢桌面。
    {
        MSG qm;
        g_hwnd = NULL;
        PostQuitMessage(17);
        int got = ReadUntilQuit(&qm);
        Chk(got == 0 && qm.message == WM_QUIT && qm.wParam == 17,
            "模态取 WM_QUIT 没返回退出状态");
        Chk(PeekMessageW(&qm, NULL, WM_QUIT, WM_QUIT, PM_REMOVE) && qm.wParam == 17,
            "主窗已销毁时模态循环吞掉 WM_QUIT");
        g_hwnd = w;
        PostQuitMessage(23);
        got = ReadUntilQuit(&qm);
        Chk(got == 0 && !PeekMessageW(&qm, NULL, WM_QUIT, WM_QUIT, PM_NOREMOVE),
            "模态正常关闭却重新投递 WM_QUIT");
    }

    // 光标唤醒跨到小屏时，实际窗口的尺寸和位置都必须在目标工作区内。
    {
        POINT pt = { 0, 0 };
        RECT wa, actual;
        if (WorkAreaAt(pt, MONITOR_DEFAULTTOPRIMARY, &wa)) {
            int width = wa.right - wa.left, height = wa.bottom - wa.top;
            HWND panel = CreateWindowExW(0, L"STATIC", L"panel", WS_POPUP,
                                         0, 0, width + 120, height + 80, NULL, NULL, NULL, NULL);
            Chk(panel != NULL, "创建工作区定位测试窗口失败");
            if (panel) {
                g_hwnd = panel;
                pt.x = wa.right - 1;
                pt.y = wa.bottom - 1;
                MoveToPoint(pt);
                Chk(GetWindowRect(panel, &actual) && actual.left == wa.left && actual.top == wa.top &&
                    actual.right == wa.right && actual.bottom == wa.bottom, "光标唤醒超大面板仍越出工作区");
                SetWindowPos(panel, NULL, 0, 0, 240, 180, SWP_NOZORDER | SWP_NOACTIVATE);
                MoveToPoint(pt);
                Chk(GetWindowRect(panel, &actual) && actual.left == wa.right - 240 && actual.top == wa.bottom - 180 &&
                    actual.right == wa.right && actual.bottom == wa.bottom, "右下角唤醒改变了普通面板尺寸或位置");
                g_hwnd = w;
                DestroyWindow(panel);
            }
            // DPI 建议矩形可能大于目标工作区，仍应收进当前显示器。
            {
                RECT suggested = { wa.left - 240, wa.top - 180, wa.right + 240, wa.bottom + 180 };
                g_applySavedRect = FALSE;
                OnDpiChanged(w, MAKELONG(144, 144), (LPARAM)&suggested);
                RECT fit;
                Chk(GetWindowRect(w, &fit) && fit.left >= wa.left && fit.top >= wa.top &&
                    fit.right <= wa.right && fit.bottom <= wa.bottom,
                    "DPI 建议矩形没有收进目标工作区");
                g_applySavedRect = FALSE;
                OnDpiChanged(w, MAKELONG(96, 96), (LPARAM)&wa);
            }
        } else Chk(FALSE, "读取工作区失败");
    }

    // 用实际工作区模拟高缩放，展开后最后一排必须能完整点击。
    // 下限写 18 而不写 24：七项常用设置 + 展开按钮共 8 行，加上高级区 3 行，320 逻辑像素
    // 高的屏上每行只剩 21.6 逻辑像素（(320-46-16)/11-2），24 在数学上就装不下。这里要证明的是
    // 「没有被挤扁或重叠」：行高与相邻行一致、在面板内、仍可点击。
    {
        RECT wa;
        POINT pt = { 0, 0 };
        g_inst = GetModuleHandleW(NULL);
        Chk(RegClass(DLG_CLASS, DlgProc) != 0, "注册设置窗口类失败");
        BOOL haveArea = WorkAreaAt(pt, MONITOR_DEFAULTTOPRIMARY, &wa);
        Chk(haveArea, "读取设置页工作区失败");
        const int logicalHeights[] = { 380, 320 };
        for (int i = 0; haveArea && i < ACNT(logicalHeights); ++i) {
            g_dpi = (wa.bottom - wa.top) * 96 / logicalHeights[i];
            ScaleMetrics();
            HWND page = CreateSettingsDialog();
            Chk(page != NULL, "高缩放下创建设置页失败");
            if (page) {
                SendMessageW(page, WM_COMMAND, IDS_ADVANCED, 0);
                RECT panel, last, previous;
                Chk(!IsWindowVisible(page), "普通探针弹出了设置页");
                Chk(GetWindowRect(page, &panel) && panel.top >= wa.top && panel.bottom <= wa.bottom &&
                    GetWindowRect(GetDlgItem(page, IDS_OPACITY_INC), &last) &&
                    GetWindowRect(GetDlgItem(page, IDS_AUTOSTART), &previous) && last.bottom <= panel.bottom &&
                    last.top >= previous.bottom && last.right <= panel.right &&
                    last.bottom - last.top == previous.bottom - previous.top &&
                    last.bottom - last.top >= S_(18),
                    "高缩放下高级设置最后一行被截断或重叠");
                DestroyWindow(page);
            }
        }
        g_dpi = 96;
    }

    // 从实际按钮中心命中，关闭动作随托盘可用性变化。
    g_cw = 680; g_ch = 520;
    ScaleMetrics();
    UpdateCell();
    const int buttons[] = { BTN_SET, BTN_PIN, BTN_CLOSE };
    const WCHAR *labels[] = { L"设置", L"置顶窗口", L"退出程序" };
    for (int i = 0; i < ACNT(buttons); i++) {
        RECT r = g_btnRect[buttons[i]];
        POINT p = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
        HoverFromPoint(p);
        Chk(g_hoverBtn == buttons[i] && g_hoverActive && !wcmp_(g_hoverText, labels[i]),
            "按钮悬停提示与点击动作不一致");
    }
    // 搜索入口位于侧栏上方。只在命中按钮时送按下消息，避免进入系统移窗循环。
    {
        POINT p = { g_sideW / 2, g_titleH / 2 };
        LPARAM at = MAKELPARAM(p.x, p.y);
        WndProc(w, WM_MOUSEMOVE, 0, at);
        Chk(g_hoverBtn == BTN_SEARCH && g_hoverActive, "侧栏上方缺少搜索按钮");
        if (g_hoverBtn == BTN_SEARCH) {
            wcpy(g_items[1].name, ACNT(g_items[1].name), L"7zip");
            Chk(ScrollMax() >= RowPitch(), "搜索前没有足够内容测试滚位恢复");
            g_scroll = g_scrollTo = RowPitch();
            WndProc(w, WM_LBUTTONDOWN, 0, at);
            WndProc(w, WM_LBUTTONUP, 0, at);
            WndProc(w, WM_CHAR, L'7', 0);
            Chk(!wcmp_(g_filter, L"7") && ViewCount() == 1 && ItemAtView(0) == 1,
                "点击搜索后数字不能作为关键词首字");
            WndProc(w, WM_CHAR, VK_BACK, 0);
            WndProc(w, WM_CHAR, L'7', 0);
            Chk(!wcmp_(g_filter, L"7"), "退格删完关键词后再次输入数字退出了搜索");
            WndProc(w, WM_KEYDOWN, VK_HOME, 0);
            Chk(!wcmp_(g_hoverText, L"7zip · 主组"), "搜索选中项缺少名称和所属分组");
            WndProc(w, WM_LBUTTONDOWN, 0, at);
            WndProc(w, WM_LBUTTONUP, 0, at);
            Chk(!g_filter[0] && g_scroll == RowPitch() && g_hoverCell < 0,
                "点击清除未退出搜索或恢复原组滚位");
            WndProc(w, WM_LBUTTONDOWN, 0, at);
            WndProc(w, WM_LBUTTONUP, 0, at);
            RECT start = CellRect(g_cols);
            WndProc(w, WM_MOUSEMOVE, 0, MAKELPARAM(start.left + 4, start.top + 4));
            int item = ItemAtView(g_hoverCell);
            Chk(item >= 0 && !IsBlank(item), "搜索待输入时鼠标没有命中程序");
            WndProc(w, WM_KEYDOWN, VK_DELETE, 0);
            Chk(!IsBlank(item), "等待输入关键词时 Delete 清空了鼠标下的程序");
            WndProc(w, WM_KEYDOWN, VK_ESCAPE, 0);
            WndProc(w, WM_CHAR, L'7', 0);
            Chk(g_fadeDir == 0 && !g_filter[0], "未输入时 Esc 应退出搜索并恢复数字快捷键");
            g_scroll = g_scrollTo = 0;
        }
        WndProc(w, WM_KEYDOWN, VK_HOME, 0);
        Chk(g_hoverCell == 0 && !wcmp_(g_hoverText, g_items[0].name), "键盘选格后标题缺少程序名");
        WndProc(w, WM_MOUSELEAVE, 0, 0);
    }
    // 最小高度下，固定入口和两侧留白不能把文件投给被遮住的分组。
    {
        g_ch = S_(200);
        g_nGroups = MAX_GROUPS;
        RECT add = GroupAddRect();
        POINT p = { g_sideW / 2, (add.top + add.bottom) / 2 };
        LPARAM at = MAKELPARAM(p.x, p.y);
        WndProc(w, WM_MOUSEMOVE, 0, at);
        Chk(g_hoverActive && !wcmp_(g_hoverText, L"新建分组"),
            "新建分组未给出正确的悬停反馈");
        Chk(GroupAt(p) < 0 && DropGroupAt(p) < 0, "新建入口命中分组");
        p.x = add.left - 1;
        Chk(GroupAt(p) < 0 && DropGroupAt(p) < 0, "固定入口的留白命中了被遮住的分组");
        for (int i = 0; i < MAX_GROUPS; ++i)
            WndProc(w, WM_APP_WHEEL, MAKEWPARAM(0, -WHEEL_DELTA), at);
        RECT last = GroupRect(g_nGroups - 1);
        p.x = g_sideW / 2;
        p.y = last.bottom - 1;
        Chk(g_curGroup == 0 && last.bottom <= add.top && DropGroupAt(p) == g_nGroups - 1,
            "滚到底后末组被新建入口遮挡或无法接收文件");
        p.y = g_titleH + 1;
        Chk(GroupAt(p) < 0, "列表顶部露出的半行仍能选中或接收文件");
        WndProc(w, WM_MOUSEMOVE, 0, at);
        Chk(!wcmp_(g_hoverText, L"新建分组"), "新建入口随分组滚动");
        g_nGroups = 1;
        g_ch = 520;
        ClampGrpScroll();
    }
    WCHAR longTip[96];
    for (int i = 0; i < ACNT(longTip) - 1; ++i) longTip[i] = L'x';
    longTip[ACNT(longTip) - 1] = 0;
    SetHover(longTip, TRUE);
    Chk(!SetHover(longTip, TRUE), "同一长提示重复触发重绘");

    // 1) 鼠标离开：清除格子和标题栏按钮的高亮。
    g_hoverCell = 2;
    g_hoverBtn = 3;
    WndProc(w, WM_MOUSELEAVE, 0, 0);
    Chk(g_hoverCell < 0, "WM_MOUSELEAVE 后仍有格子高亮");
    Chk(!g_hoverBtn, "WM_MOUSELEAVE 后标题栏按钮仍是悬停/按下态");

    // 2) 捕获被夺（拖动中途 Alt+Tab / 弹出系统对话框）：不能把面板留在 armed 状态，
    //    否则下一次抬起会落一次用户根本没做的互换
    g_pressCell = 1;
    g_dragging = TRUE;
    SetDropCell(2, TRUE);
    WndProc(w, WM_CAPTURECHANGED, 0, 0);
    Chk(g_pressCell < 0, "WM_CAPTURECHANGED 后 g_pressCell 还在（往后任何一次抬起都会按它落一次）");
    Chk(!g_dragging, "WM_CAPTURECHANGED 后仍在拖动态");
    Chk(g_dropCell < 0, "WM_CAPTURECHANGED 后落点高亮没灭");

    // 3) 最小尺寸：回 0 等于允许把面板压成一条缝（再点不到任何格子）
    MINMAXINFO mm;
    memset(&mm, 0, sizeof mm);
    WndProc(w, WM_GETMINMAXINFO, 0, (LPARAM)&mm);
    Chk(mm.ptMinTrackSize.x >= S_(200) && mm.ptMinTrackSize.y >= S_(100),
        "WM_GETMINMAXINFO 没给出最小跟踪尺寸");
    Chk(mm.ptMinTrackSize.x <= 4000 && mm.ptMinTrackSize.y <= 4000,
        "WM_GETMINMAXINFO 的最小尺寸大到窗都打不开");

    // 4) 尺寸变化后滚位必须重新对齐行高（R78 的缺陷：停在高半行上，顶行被切一半）
    g_scroll = ScrollMax() / 2 / RowPitch() * RowPitch();
    SetWindowPos(w, NULL, 0, 0, 380, 300, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    RECT rc;
    GetClientRect(w, &rc);
    WndProc(w, WM_SIZE, SIZE_RESTORED, MAKELPARAM(rc.right, rc.bottom));
    Chk(g_scroll >= 0 && g_scroll <= ScrollMax(), "WM_SIZE 后滚位出界");
    Chk(RowPitch() <= 0 || g_scroll % RowPitch() == 0, "WM_SIZE 后滚位没对齐行高");
    Chk(!g_memDC && !g_memBmp, "隐藏窗口收到 WM_SIZE 就分配了整窗缓冲");

    // 5) 心跳/动画：连发六拍，滚位与视图不能被定时器推到非法态
    for (int i = 0; i < 6; i++) WndProc(w, WM_TIMER, 0, 0);
    Chk(g_scroll >= 0 && g_scroll <= ScrollMax(), "WM_TIMER 后滚位出界");
    int count = ViewCount();
    Chk(count >= 0 && count <= g_nItems, "WM_TIMER 后视图条数非法");

    // 6) 擦背景：回 0 会让窗口每帧先刷一遍系统底色（闪烁），回 1 才是"我擦过了"
    HDC dc = GetDC(w);
    LRESULT er = WndProc(w, WM_ERASEBKGND, (WPARAM)dc, 0);
    ReleaseDC(w, dc);
    Chk(er != 0, "WM_ERASEBKGND 没声称擦过背景（每帧闪一下系统底色）");
    TestWallEndpoints();

    // 唤醒清理等淡入结束和当前手势收尾后再做，清理后要同步刷新悬停和落盘。
    {
        Item saved[2] = { g_items[0], g_items[1] };
        int savedItems = g_nItems, savedUndo = g_undoN;
        BOOL savedDirty = g_cfgDirty, savedNeedPrune = g_needPrune;
        int savedHover = g_hoverCell;
        BOOL savedHoverActive = g_hoverActive;
        WCHAR savedHoverText[ACNT(g_hoverText)];
        wcpy(savedHoverText, ACNT(savedHoverText), g_hoverText);

        g_nItems = 2;
        ZeroMemory(g_items, 2 * sizeof(g_items[0]));
        wcpy(g_items[0].name, ACNT(g_items[0].name), L"死项");
        wcpy(g_items[0].path, ACNT(g_items[0].path), L"C:\\_claunch_wake_prune_missing_.exe");
        g_items[0].group = 0;
        wcpy(g_items[1].name, ACNT(g_items[1].name), L"活项");
        wcpy(g_items[1].path, ACNT(g_items[1].path), L"C:\\Windows\\notepad.exe");
        g_items[1].group = 0;
        g_filter[0] = 0;
        g_hoverCell = 0;
        g_hoverGroup = -1;
        g_hoverBtn = 0;
        g_hoverActive = FALSE;
        UpdateHoverText();
        g_cfgDirty = FALSE;
        g_needPrune = TRUE;
        g_pressCell = 0;
        g_pressGroup = -1;
        g_dragging = FALSE;
        g_extDrag = FALSE;
        g_menuOpen = FALSE;
        g_dlgOpen = FALSE;
        g_pinned = FALSE;
        g_fadeDir = 0;
        DeleteFileW(g_ini);

        WndProc(w, WM_TIMER, TIMER_HIDE, 0);
        Chk(g_nItems == 2 && g_needPrune, "按下格子时唤醒清理改动了槽位");
        Chk(g_undoN == savedUndo, "按下格子时唤醒清理写入了撤销记录");

        g_pressCell = -1;
        g_extDrag = TRUE;
        WndProc(w, WM_TIMER, TIMER_HIDE, 0);
        Chk(g_nItems == 2 && g_needPrune, "外部拖放期间唤醒清理改动了槽位");

        g_extDrag = FALSE;
        g_menuOpen = TRUE;
        WndProc(w, WM_TIMER, TIMER_HIDE, 0);
        Chk(g_nItems == 2 && g_needPrune, "菜单期间唤醒清理改动了槽位");

        g_menuOpen = FALSE;
        g_dlgOpen = TRUE;
        WndProc(w, WM_TIMER, TIMER_HIDE, 0);
        Chk(g_nItems == 2 && g_needPrune, "对话框期间唤醒清理改动了槽位");

        g_dlgOpen = FALSE;
        g_hoverCell = 0;
        g_pressCell = -1;
        g_needPrune = TRUE;
        WndProc(w, WM_TIMER, TIMER_HIDE, 0);
        Chk(g_nItems == 1 && !wcmp_(g_items[0].name, L"活项"), "空闲心跳没有移除失效项");
        Chk(!g_needPrune && GetFileAttributesW(g_ini) != INVALID_FILE_ATTRIBUTES,
            "完成清理后没有清除标志并保存配置");
        Chk(g_undoN == savedUndo + 1, "整批唤醒清理没有合并成一条撤销记录");
        Chk(g_hoverActive && !wcmp_(g_hoverText, L"活项"), "清理后悬停文字仍指向失效项");
        Chk(UndoPop() && g_nItems == 2 && !wcmp_(g_items[0].name, L"死项"), "一次撤销没有恢复整批清理");
        Chk(RedoPop() && g_nItems == 1 && !wcmp_(g_items[0].name, L"活项"), "一次重做没有恢复清理结果");

        DeleteFileW(g_ini);
        int undoAfterPrune = g_undoN;
        g_needPrune = TRUE;
        WndProc(w, WM_TIMER, TIMER_HIDE, 0);
        Chk(g_nItems == 1 && !g_needPrune && g_undoN == undoAfterPrune,
            "没有失效项时没有完成无操作检查");
        Chk(GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES, "没有变化时不应重写配置");

        ZeroMemory(g_items, 2 * sizeof(g_items[0]));
        g_items[0] = saved[0];
        g_items[1] = saved[1];
        g_nItems = savedItems;
        g_undoN = savedUndo;
        g_cfgDirty = savedDirty;
        g_needPrune = savedNeedPrune;
        g_hoverCell = savedHover;
        g_hoverActive = savedHoverActive;
        wcpy(g_hoverText, ACNT(g_hoverText), savedHoverText);
        g_pressCell = -1;
        g_pressGroup = -1;
        g_dragging = FALSE;
        g_extDrag = FALSE;
        g_menuOpen = FALSE;
        g_dlgOpen = FALSE;
        ViewDirty();
        DeleteFileW(g_ini);
    }

    DeleteFileW(g_ini);
    // 滚轮消息保留产生时的 Ctrl 标志。处理前松开 Ctrl 也得执行缩放。
    g_cellBase = 96;
    g_cfgDirty = FALSE;
    WndProc(w, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA), 0);
    Chk(g_cellBase == 100 && g_cfgDirty, "Ctrl+滚轮没有按消息中的修饰键缩放并延迟保存");
    Chk(GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES, "滚轮缩放提前写了配置");
    HandleSettingsCommand(w, IDS_CELL_DEC, BN_CLICKED);
    Chk(g_cellBase == 96 && !g_cfgDirty && GetFileAttributesW(g_ini) != INVALID_FILE_ATTRIBUTES,
        "设置页与滚轮步长不同或按钮未即时保存");
    DeleteFileW(g_ini);
    g_cellBase = CELL_BASE_MIN;
    HandleSettingsCommand(w, IDS_CELL_DEC, BN_CLICKED);
    Chk(g_cellBase == CELL_BASE_MIN && !g_cfgDirty && GetFileAttributesW(g_ini) == INVALID_FILE_ATTRIBUTES,
        "到达下限后继续缩小仍写配置");
    g_cellBase = CELL_BASE_MAX - 1;
    WndProc(w, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA), 0);
    Chk(g_cellBase == CELL_BASE_MAX && g_cfgDirty, "滚轮缩放未夹到上限");
    WndProc(w, WM_MOUSEWHEEL, MAKEWPARAM(MK_CONTROL, -WHEEL_DELTA), 0);
    Chk(g_cellBase == CELL_BASE_MAX - 4, "反向滚轮步长与正向不一致");
    WndProc(w, WM_APP_WHEEL, MAKEWPARAM(MK_CONTROL, WHEEL_DELTA), 0);
    Chk(g_cellBase == CELL_BASE_MAX, "转发滚轮与原生滚轮的消息布局不一致");
    WndProc(w, WM_APP_WHEEL, MAKEWPARAM(MK_CONTROL, 0), 0);
    Chk(g_cellBase == CELL_BASE_MAX, "零增量改变了格子大小");
    DeleteFileW(g_ini);
    RemoveDirectoryW(L"wmt");
    DestroyWindow(w);
    if (g_fail) { puts("== 有失败项 =="); return 1; }
    puts("wmsgtest: 全部通过");
    return 0;
}
