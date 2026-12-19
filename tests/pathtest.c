// pathtest.c — 相对路径基准 pair：AbsPath / MakeRelative。
//
// 契约（ARCHITECTURE §「相对路径」）：
//   · g_exeDir 带尾反斜杠，是唯一的解析基准；
//   · 相对 = 不含冒号且不以 \\ 开头（盘符/UNC/URL/::{CLSID} 一律原样返回）；
//   · 装不下时**原样返回**而不是截断——截断后的路径可能指向另一个真实存在的
//     文件，静默跑错程序比"没解析"危险得多。
// 探针把这三条钉死，包括 MakeRelative 与 AbsPath 的往返（ini 存相对、启动拼
// 绝对，两端必须互逆，否则整目录搬家后条目全失效）。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>

// 只模拟清理用的两个盘符，避免访问真实的可移动盘或网络共享。
static UINT fixedChecks, removableChecks, fileChecks;
static UINT WINAPI ProbeDriveType(LPCWSTR root)
{
    if (root[0] == L'X' || root[0] == L'x') { fixedChecks++; return DRIVE_FIXED; }
    if (root[0] == L'Y') { removableChecks++; return DRIVE_REMOVABLE; }
    return GetDriveTypeW(root);
}

static DWORD WINAPI ProbeAttributes(LPCWSTR path)
{
    fileChecks++;
    return !wcscmp(path, L"X:\\keep") ? FILE_ATTRIBUTE_NORMAL : INVALID_FILE_ATTRIBUTES;
}

#define GetDriveTypeW ProbeDriveType
#define GetFileAttributesW ProbeAttributes
#include "../claunch.c"
#include <stdio.h>

static int g_bad;

static void Eq(const WCHAR *got, const WCHAR *want, const WCHAR *what)
{
    if (!wcscmp(got, want)) return;
    g_bad++;
    wprintf(L"FAIL %-28s got=[%s] want=[%s]\n", what, got, want);
}

static void Base(const WCHAR *dir) { wcpy(g_exeDir, ACNT(g_exeDir), dir); }

int wmain(void)
{
    WCHAR out[MAX_PATH];

    // ---- AbsPath：拼接与"原样返回"三类 ----
    Base(L"C:\\app\\");
    Eq(AbsPath(L"tool.lnk", out, ACNT(out)), L"C:\\app\\tool.lnk", L"相对：平级文件");
    Eq(AbsPath(L"sub\\x.exe", out, ACNT(out)), L"C:\\app\\sub\\x.exe", L"相对：子目录");
    Eq(AbsPath(L"D:\\x\\y.exe", out, ACNT(out)), L"D:\\x\\y.exe", L"盘符绝对");
    Eq(AbsPath(L"\\\\srv\\share\\a.exe", out, ACNT(out)), L"\\\\srv\\share\\a.exe", L"UNC");
    Eq(AbsPath(L"https://a/b", out, ACNT(out)), L"https://a/b", L"URL");
    Eq(AbsPath(L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", out, ACNT(out)),
       L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", L"shell 解析名");

    // 空路径 / 无基准：原样返回，不碰 out
    {
        WCHAR keep[8] = { 0x5A, 0x5A, 0x5A, 0, 0, 0, 0, 0 };
        Eq(AbsPath(L"", keep, ACNT(keep)), L"", L"空路径");
        Eq(keep, L"ZZZ", L"空路径：out 未被写");
        Base(L"");
        Eq(AbsPath(L"tool.lnk", keep, ACNT(keep)), L"tool.lnk", L"无基准：原样返回");
        Eq(keep, L"ZZZ", L"无基准：out 未被写");
    }

    // 装不下：原样返回（宁可没解析，也不截断成另一个路径）
    {
        // Eq 走 wcscmp，比较的缓冲区必须自带终止符：tiny 只给 AbsPath 10 个槽位，
        // 第 11 个留给 '\0'。否则读到的是栈上的垃圾——CI 上 10 个 Z 之后恰好是 '?'、
        // 本地是 0，同一份代码两种结果（git 提交后的首轮 CI 就是这么红的）。
        WCHAR tiny[11];
        for (int i = 0; i < 10; i++) tiny[i] = 0x5A;
        tiny[10] = 0;
        Base(L"C:\\app\\");
        Eq(AbsPath(L"tool.lnk", tiny, ACNT(tiny) - 1), L"tool.lnk", L"装不下：原样返回");
        Eq(tiny, L"ZZZZZZZZZZ", L"装不下：out 未被写");
    }

    // ---- MakeRelative：剥前缀（忽略大小写）/ 不匹配保持 ----
    Base(L"C:\\app\\");
    {
        WCHAR p[MAX_PATH];
        wcpy(p, ACNT(p), L"C:\\APP\\Tool.LNK");       // 大小写不同也要剥
        MakeRelative(p);
        Eq(p, L"Tool.LNK", L"MakeRelative：大小写不敏感");
        wcpy(p, ACNT(p), L"C:\\app\\sub\\x.exe");
        MakeRelative(p);
        Eq(p, L"sub\\x.exe", L"MakeRelative：子目录");
        wcpy(p, ACNT(p), L"C:\\app\\");               // 就是基准目录本身：不动
        MakeRelative(p);
        Eq(p, L"C:\\app\\", L"MakeRelative：等于基准");
        wcpy(p, ACNT(p), L"C:\\apple\\x.exe");        // 前缀的尾反斜杠是分界：不许剥成 "le\x.exe"
        MakeRelative(p);
        Eq(p, L"C:\\apple\\x.exe", L"MakeRelative：同前缀不同目录");
        wcpy(p, ACNT(p), L"D:\\app\\x.exe");
        MakeRelative(p);
        Eq(p, L"D:\\app\\x.exe", L"MakeRelative：别的盘");

        // 往返：ini 存相对、启动拼绝对，两端必须互逆
        const WCHAR *cases[] = { L"C:\\app\\tool.lnk", L"C:\\app\\sub\\x.exe",
                                 L"C:\\app\\a b\\c d.lnk" };
        for (int i = 0; i < 3; i++) {
            wcpy(p, ACNT(p), cases[i]);
            MakeRelative(p);
            Eq(AbsPath(p, out, ACNT(out)), cases[i], L"往返：MakeRelative→AbsPath");
        }
    }

    // ---- PathCheckable：能不能去摸文件系统的安全边界 ----
    // 返回 FALSE 表示「跳过存在性检查」，不是「路径必死」——跳过只会让条目被保留，
    // 而错扣成 TRUE 会让 UI 线程卡在断连的网络盘上，或把真身剪掉。
    {
        if (PathCheckable(L"\\\\srv\\share\\a.exe")) { g_bad++; printf("FAIL PathCheckable: UNC 应跳过\n"); }
        if (PathCheckable(L"https://a/b"))              { g_bad++; printf("FAIL PathCheckable: URL 应跳过\n"); }
        if (PathCheckable(L"steam://run/123"))          { g_bad++; printf("FAIL PathCheckable: steam:// 应跳过\n"); }
        if (!PathCheckable(L"tool.lnk"))                { g_bad++; printf("FAIL PathCheckable: 相对路径应可检查\n"); }
        if (!PathCheckable(L"C:\\"))                   { g_bad++; printf("FAIL PathCheckable: 本地盘应可检查\n"); }
    }

    // 同一轮跨组、盘符大小写混用，下一轮必须重新判断盘符类型。
    AddGroup(L"甲");
    AddGroup(L"乙");
    AddItemRaw(L"失效", L"X:\\gone", 0, NULL, NULL);
    AddItemRaw(L"保留", L"X:\\keep", 1, NULL, NULL);
    AddItemRaw(L"移动盘", L"Y:\\usb", 0, NULL, NULL);
    AddItemRaw(L"失效", L"x:\\lost", 1, NULL, NULL);
    AddItemRaw(L"", L"", 0, NULL, NULL);
    AddItemRaw(L"共享", L"\\\\srv\\share", 1, NULL, NULL);
    if (!PruneInvalidItems() || g_nItems != 4 || !IsBlank(2) || g_undoN != 1) {
        g_bad++; puts("FAIL 清理项数、空位或撤销层数有误");
    }
    Eq(g_items[0].name, L"保留", L"保留跨组条目");
    Eq(g_items[1].name, L"移动盘", L"保留移动盘");
    Eq(g_items[3].name, L"共享", L"保留共享路径");
    if (PruneInvalidItems() || g_undoN != 1 || fixedChecks != 2 || removableChecks != 2 || fileChecks != 4) {
        g_bad++;
        printf("FAIL 两次清理查询次数：固定盘 %u，可移动盘 %u，文件 %u\n", fixedChecks, removableChecks, fileChecks);
    }
    SnapDropAll(g_undo, &g_undoN);

    printf("%s  (pathtest, %d failure(s))\n", g_bad ? "FAIL" : "ok", g_bad);
    return g_bad ? 1 : 0;
}
