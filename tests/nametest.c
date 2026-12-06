// nametest.c — NameFromPath 的期望值表（纯函数，不碰 UI）
//
// 这里曾经是「新旧实现逐例对拍」：跑一遍旧实现，要求新实现逐字相同。迁移做完之后
// 那个形式就变成钉子——旧实现对 "C:\a\" 给出空名字，谁想修它都得先把对拍改红。
// 现在直接写期望值：值不对就是行为变了，改进就改期望值，不再有「必须和上一版一样」
// 的隐含约束。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>

// ---- claunch.c 里 NameFromPath 的副本（纯函数，为什么不共用见 tests/README）----
static void wcpy(WCHAR *d, int cch, const WCHAR *s)
{
    int n = cch - 1;
    while (n > 0 && *s) { *d++ = *s++; n--; }
    *d = 0;
}

static const WCHAR *wrchr_(const WCHAR *s, WCHAR c)
{
    const WCHAR *p = NULL;
    for (; *s; s++) if (*s == c) p = s;
    return p;
}

static void NameFromPath(const WCHAR *path, WCHAR *out, int cch)
{
    const WCHAR *p = wrchr_(path, L'\\');
    p = p ? p + 1 : path;
    const WCHAR *dot = wrchr_(p, L'.');
    int cut = (dot && dot > p) ? (int)(dot - p) : 0x7FFFFFFF;
    int n = 0;
    while (n < cch - 1 && n < cut && p[n]) n++;
    memcpy(out, p, (size_t)n * sizeof(WCHAR));
    out[n] = 0;
    // 盘根/尾随分隔符（"C:\"、"C:\a\"）：剥完什么都不剩时退回整条路径并按尾斜杠
    // 回收——无名格子就是一格没字的砖，用户看不出里面是什么
    if (!out[0]) {
        wcpy(out, cch, path);
        int m = 0;
        while (out[m]) m++;
        while (m > 0 && out[m - 1] == L'\\') out[--m] = 0;
    }
}

int wmain(void)
{
    static const struct { const WCHAR *in; const WCHAR *want; } cases[] = {
        { L"C:\\a\\b.txt",                  L"b" },
        { L"C:\\a\\.gitignore",             L".gitignore" },
        { L"C:\\a\\archive.tar.gz",         L"archive.tar" },
        { L"C:\\a\\noext",                  L"noext" },
        { L"b.txt",                         L"b" },
        { L"C:\\a\\a.b.c",                  L"a.b" },
        { L"C:\\a\\.x",                     L".x" },
        { L"C:\\a\\a.",                     L"a" },
        { L"C:\\a\\.",                      L"." },
        { L"C:\\a\\..",                     L"." },
        { L"C:\\a\\中文名字.docx",          L"中文名字" },
        { L"\\\\srv\\share\\f.lnk",         L"f" },
        { L"C:\\a\\\\b",                    L"b" },              // 连续分隔符
        { L"",                              L"" },               // 没有路径就没有名字
        { L"\\",                            L"" },               // 只有根分隔符：剥完什么都不剩
        // 下面四条是「剥完什么都不剩」的兜底：以前全是空名字
        { L"C:\\",                          L"C:" },
        { L"C:\\a\\",                       L"C:\\a" },
        { L"C:\\a\\b\\",                    L"C:\\a\\b" },
        { L"\\\\srv\\share\\",              L"\\\\srv\\share" },
        // 截断：cch=48 时最多留 47 字符
        { L"C:\\a\\aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa.exe",
          L"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" },
    };
    int bad = 0;
    for (int i = 0; i < (int)(sizeof cases / sizeof *cases); i++) {
        WCHAR got[48];
        NameFromPath(cases[i].in, got, 48);
        int same = wcscmp(got, cases[i].want) == 0;
        if (!same) bad++;
        wprintf(L"%-4s [%s] got=[%s] want=[%s]\n", same ? L"ok" : L"FAIL",
                cases[i].in, got, cases[i].want);
    }
    printf("%s  (%d case(s) wrong)\n", bad ? "FAIL" : "ok", bad);
    return bad ? 1 : 0;
}
