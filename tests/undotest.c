// undotest.c — 撤销快照的往返保真（字节布局的行为侧）。
//
// 动机：UndoPush/UndoPop 是手写字节布局，算长、写、读三处必须与 Item/Group 的
// 字段宽度一致。原先三处各写死 96 / MAX_PATH*2 / 192*2 / 96*2。现在宽度全部由
// sizeof 派生（SZ_*），三处不会再各自跑偏——但这不代表往返就是对的：
// 写进错槽、漏一个字段、顺序颠倒，编译器都不报，只有往返能拓。
//
// 分工：本探针管「字段级保真」（谁的字符串回到了谁身上、空槽分支、LIFO、深度上限），
// 以及撤销/重做两向的往返（回退把旧状态留在对面栈、新分支作废前进方向）。
// 宽度与读写的形状由 `docs/invariants.ps1` 不变量 11 静态卡（逐条比对两侧的
// 宽度名序列与算长表达式）。因为 UndoPop 读前会 ZeroMemory，单侧宽度写小是
// 「静默无损」的（尾巴本来就是 0），所以宽度漂移只能靠不变量拓，探针拓不到。
//
// 做法：#include 主源码，建一个 STATIC 窗 + 临时 ini 路径（UndoPop 会 SyncAndSave），
// 再把格子几何设成非零（ScrollMax 按 g_cols 除）。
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

// 定宽填充：第 i 个字符 = 基字 + (i % 26)，这样截断和错位都能看出来
static void Fill(WCHAR *dst, int cch, WCHAR base)
{
    for (int i = 0; i < cch - 1; i++) dst[i] = (WCHAR)(base + i % 26);
    dst[cch - 1] = 0;
}

int main(void)
{
    HWND w = CreateWindowExW(0, L"STATIC", L"ut", WS_OVERLAPPEDWINDOW,
                             100, 100, 300, 200, NULL, NULL, NULL, NULL);
    Chk(w != NULL, "建窗失败");
    if (!w) { puts("== 有失败项 =="); return 1; }
    g_hwnd = w;
    CreateDirectoryW(L"utd", NULL);
    wcpy(g_ini, MAX_PATH, L"utd\\claunch.ini");
    g_cols = 5; g_cell = 64; g_gap = 8;             // ScrollMax 按 g_cols 除
    g_ch = 600; g_cw = 800;

    // 快照内容：一个满宽条目 + 一个空槽（走 has=0 分支）+ 两个分组
    g_nGroups = 2;
    Fill(g_groups[0].name, 48, L'A');
    wcpy(g_groups[1].name, 48, L"第二组");
    g_nItems = 2;
    Item *a = &g_items[0];
    ZeroMemory(a, sizeof *a);
    Fill(a->name, 48, L'a');
    Fill(a->path, MAX_PATH, L'\\');                 // 路径满宽：最长的字段
    Fill(a->args, 192, L'0');
    Fill(a->tip, 96, L'z');
    a->group = 1;
    ZeroMemory(&g_items[1], sizeof g_items[1]);     // 空槽：path 为空
    g_items[1].group = 0;
    g_curGroup = 1;

    // 1) 往返：全字段一字不差
    {
        WCHAR name[48], path[MAX_PATH], args[192], tip[96], g0[48];
        wcpy(name, 48, a->name); wcpy(path, MAX_PATH, a->path);
        wcpy(args, 192, a->args); wcpy(tip, 96, a->tip);
        wcpy(g0, 48, g_groups[0].name);

        UndoPush();
        Chk(g_undoN == 1, "压栈后深度不是 1");

        // 破坏一切：改名、清文本、换组、加条目、换当前组
        wcpy(g_groups[0].name, 48, L"改过");
        wcpy(g_items[0].name, 48, L"也改过");
        g_items[0].args[0] = 0;
        g_items[0].tip[0] = 0;
        g_items[0].group = 0;
        g_nItems = 2; wcpy(g_items[1].path, MAX_PATH, L"C:\\x.exe");
        g_curGroup = 0;

        Chk(UndoPop() == TRUE, "UndoPop 没返回成功");
        Chk(wcmp_(g_groups[0].name, g0) == 0, "分组名没还原");
        Chk(wcmp_(g_items[0].name, name) == 0, "条目名没还原（截断或错位）");
        Chk(wcmp_(g_items[0].path, path) == 0, "路径没还原（最长的字段）");
        Chk(wcmp_(g_items[0].args, args) == 0, "参数没还原");
        Chk(wcmp_(g_items[0].tip, tip) == 0, "提示没还原");
        Chk(g_items[0].group == 1, "条目所属分组没还原");
        Chk(g_items[1].path[0] == 0, "空槽被写脏（has=0 分支）");
        Chk(g_nItems == 2 && g_nGroups == 2, "条目/分组计数没还原");
        Chk(g_curGroup == 1, "当前分组没还原");
        Chk(wlen_(g_items[0].args) == 191 && wlen_(g_items[0].tip) == 95,
            "满宽字段长度不对（宽度算式与结构体脱钩）");

        // 撤销把“被撤掉的那一版”留在重做栈里——两向是同一段码，必须对称
        Chk(g_redoN == 1, "撤销后重做栈应为 1");
        Chk(RedoPop() == TRUE, "RedoPop 没返回成功");
        Chk(wcmp_(g_items[0].name, L"也改过") == 0, "重做没回到被撤销的那一版");
        Chk(wcmp_(g_items[1].path, L"C:\\x.exe") == 0, "重做后条目 1 的路径不对");
        Chk(g_items[0].args[0] == 0 && g_items[0].tip[0] == 0, "重做后清空过的字段应仍是空的");
        Chk(g_curGroup == 0, "重做后当前组不对");
        // 来回走：撤销→重做→撤销→重做，每次都落回对应时刻
        Chk(UndoPop() == TRUE && wcmp_(g_items[0].name, name) == 0, "重做之后还能再撤销");
        Chk(RedoPop() == TRUE && wcmp_(g_items[0].name, L"也改过") == 0, "两向来回走不回来了");
        Chk(UndoPop() == TRUE, "收尾回撤失败");
        Chk(RedoPop() == TRUE, "收尾重做失败");   // 留在“改过”那一版，后续用例从这开始
    }

    // 2) 空栈：不崩、明确返回 FALSE（先把两栈都清空：撤一次就把对面栈丢掉，否则会来回摆）
    while (UndoPop()) SnapDropAll(g_redo, &g_redoN);
    Chk(UndoPop() == FALSE, "空栈 UndoPop 应该返回 FALSE");
    Chk(RedoPop() == FALSE, "空栈 RedoPop 应该返回 FALSE");

    // 3) LIFO：两层各自回到自己的时刻
    wcpy(g_items[0].name, 48, L"第一代");
    UndoPush();
    wcpy(g_items[0].name, 48, L"第二代");
    UndoPush();
    wcpy(g_items[0].name, 48, L"第三代");
    Chk(UndoPop() == TRUE && wcmp_(g_items[0].name, L"第二代") == 0, "第一次撤销没回到第二代");
    Chk(UndoPop() == TRUE && wcmp_(g_items[0].name, L"第一代") == 0, "第二次撤销没回到第一代");
    Chk(UndoPop() == FALSE, "两层撤完后栈应该空");

    // 4) 深度上限：连压 UNDO_MAX+2 次，能撤的恰好是 UNDO_MAX 次（满则丢最旧）
    for (int i = 0; i < UNDO_MAX + 2; i++) UndoPush();
    Chk(g_undoN == UNDO_MAX, "栈深超过 UNDO_MAX");
    int pops = 0;
    while (UndoPop()) pops++;
    Chk(pops == UNDO_MAX, "能撤销的层数不等于 UNDO_MAX");
    Chk(g_redoN == UNDO_MAX, "一路撤到底后重做栈应装满 UNDO_MAX 层");

    // 5) 新分支作废前进方向：撤销后又做破坏性操作，重做栈必须清空
    g_nItems = 1; wcpy(g_items[0].name, 48, L"底");
    UndoPush();
    Chk(g_redoN == 0, "UndoPush 没清掉重做栈");
    wcpy(g_items[0].name, 48, L"甲");
    Chk(UndoPop() == TRUE && g_redoN == 1, "撤销后应有 1 层可重做");
    UndoPush();                                   // 从这里开新分支
    Chk(g_redoN == 0, "新破坏性操作后重做栈必须清空");
    Chk(RedoPop() == FALSE, "重做栈空时 RedoPop 应返回 FALSE");

    DeleteFileW(g_ini);
    DestroyWindow(w);
    if (g_fail) { puts("== 有失败项 =="); return 1; }
    puts("undotest ok");
    return 0;
}
