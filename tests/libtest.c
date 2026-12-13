// libtest.c — 新工具原语与旧实现的穷举对拍：wcpy 对 wcsncpy_s(_TRUNCATE)，
// wcat 对 wcscat_s，S_ 宏对 MulDiv。纯函数；结果写文件（无缓冲）。
//
// 注意：wcscat_s 溢出会走 CRT 的无效参数处理器直接终止进程（它没有"截断"
// 语义），所以 wcat 只在"装得下"的定义域内与它对比；截断域单独断言。
//
// R104：以前这个探针自带一份 wcpy/wcat/S_ 的副本，于是它对拍的是那份副本——
// 产品里真正的实现从来没被比过（我改了产品、探针照样绿）。现在直接 include
// 产品文件，只留 CRT 一侧作对照。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include <stdlib.h>

static FILE *g_f;
static void OnBadParam(const wchar_t *e, const wchar_t *fn, const wchar_t *f,
                       unsigned line, uintptr_t p)
{
    (void)e; (void)fn; (void)f; (void)line; (void)p;
    fprintf(g_f, "FAIL 无效参数处理器被触发\n");
    fflush(g_f);
    ExitProcess(9);
}

int wmain(void)
{
    g_f = fopen("tmp\\libtest.txt", "wb");
    if (!g_f) { printf("FAIL: 请从仓库根目录运行（写 tmp\\libtest.txt）\n"); return 2; }
    _set_invalid_parameter_handler(OnBadParam);
    int bad = 0, nS = 0, nC = 0, nT = 0;

    // ---- S_ vs MulDiv：全部 DPI 档位 × 程序里出现的量级
    static const int dpis[] = { 96, 120, 144, 168, 192, 216, 240, 288, 336, 384, 432, 480 };
    for (int d = 0; d < (int)(sizeof dpis / sizeof *dpis); d++) {
        g_dpi = dpis[d];
        for (int v = 0; v <= 2000; v++) {
            int a = MulDiv(v, g_dpi, 96), b = S_(v);
            nS++;
            if (a != b) {
                if (bad < 10) fprintf(g_f, "DIFF S_: dpi=%d v=%d muldiv=%d macro=%d\n", g_dpi, v, a, b);
                bad++;
            }
        }
    }
    g_dpi = 96;

    // ---- wcpy vs wcsncpy_s(_TRUNCATE)
    static const WCHAR *srcs[] = { L"", L"a", L"abc", L"abcdefghij", L"中文路径测试" };
    for (int si = 0; si < (int)(sizeof srcs / sizeof *srcs); si++)
        for (int cch = 1; cch <= 12; cch++) {
            WCHAR a[16], b[16];
            ZeroMemory(a, sizeof a); ZeroMemory(b, sizeof b);
            wcsncpy_s(a, (size_t)cch, srcs[si], _TRUNCATE);
            wcpy(b, cch, srcs[si]);
            nC++;
            if (wcscmp(a, b) != 0) {
                fprintf(g_f, "DIFF wcpy: src=[%ls] cch=%d old=[%ls] new=[%ls]\n", srcs[si], cch, a, b);
                bad++;
            }
        }

    // ---- wcat vs wcscat_s（仅"装得下"的定义域）
    for (int si = 0; si < (int)(sizeof srcs / sizeof *srcs); si++)
        for (int cch = 4; cch <= 12; cch++) {
            if ((int)wcslen(L"xy") + (int)wcslen(srcs[si]) >= cch) continue;   // 溢出域不测
            WCHAR a[16], b[16];
            wcscpy_s(a, 16, L"xy");
            wcscpy_s(b, 16, L"xy");
            wcscat_s(a, (size_t)cch, srcs[si]);
            wcat(b, cch, srcs[si]);
            nC++;
            if (wcscmp(a, b) != 0) {
                fprintf(g_f, "DIFF wcat: src=[%ls] cch=%d old=[%ls] new=[%ls]\n", srcs[si], cch, a, b);
                bad++;
            }
        }

    // ---- wcat 截断域：装不下就截断，且必带 NUL、绝不越界（旧 wcscat_s 会终止进程）
    {
        WCHAR buf[8];
        wcpy(buf, 8, L"xy");
        wcat(buf, 5, L"abcdefghij");       // 只剩 2 格
        nT++;
        if (wcscmp(buf, L"xyab") != 0) { fprintf(g_f, "FAIL wcat 截断: [%ls]\n", buf); bad++; }
        wcpy(buf, 8, L"1234567");
        wcat(buf, 8, L"9");                // 已满
        nT++;
        if (wcscmp(buf, L"1234567") != 0) { fprintf(g_f, "FAIL wcat 满缓冲: [%ls]\n", buf); bad++; }
        wcpy(buf, 1, L"abc");              // cch=1：只能放 NUL
        nT++;
        if (buf[0] != 0) { fprintf(g_f, "FAIL wcpy cch=1\n"); bad++; }
    }

    // ---- 代理对截断：故意与 wcsncpy_s 不同。它会把半个 emoji 留在末尾，而孤立代理
    //     经过 WideCharToMultiByte 会变成 '?' —— 名字存盘后静默变样。我们退一格。
    {
        WCHAR pr[4]; pr[0] = 0xD83D; pr[1] = 0xDE00; pr[2] = 0;   // U+1F600
        WCHAR ab[4]; ab[0] = L'a'; ab[1] = 0xD83D; ab[2] = 0xDE00; ab[3] = 0;
        WCHAR buf[8];
        wcpy(buf, 2, pr);                  // 只放得下 1 个码元，而那是半个字 → 宁可为空
        nT++;
        if (buf[0] != 0) { fprintf(g_f, "FAIL wcpy 截断切在代理中间（留了孤立高代理）\n"); bad++; }
        wcpy(buf, 3, pr);                  // 装得下整对
        nT++;
        if (wcscmp(buf, pr) != 0) { fprintf(g_f, "FAIL wcpy 装得下整对却没照抄\n"); bad++; }
        wcpy(buf, 3, ab);                  // "a" + 半个 emoji，只放得下 2 码元 → 退成 "a"
        nT++;
        if (wcscmp(buf, L"a") != 0) { fprintf(g_f, "FAIL wcpy 退一格没退回字母\n"); bad++; }
        wcpy(buf, 8, L"xy");
        wcat(buf, 4, pr);                  // 只剩 1 格，整对要 2 格 → 一点不接
        nT++;
        if (wcscmp(buf, L"xy") != 0) { fprintf(g_f, "FAIL wcat 截断切在代理中间: [%ls]\n", buf); bad++; }
        wcpy(buf, 8, L"xy");
        wcat(buf, 4, ab);                  // 只剩 1 格，先接 'a'，然后半个字放不下就停
        nT++;
        if (wcscmp(buf, L"xya") != 0) { fprintf(g_f, "FAIL wcat 接完 'a' 又接了半个代理: [%ls]\n", buf); bad++; }
    }

    fprintf(g_f, "%s  S_:%d 例  wcpy/wcat:%d 例  截断:%d 例  差异:%d\n",
            bad ? "FAIL" : "ok", nS, nC, nT, bad);
    fclose(g_f);
    return bad ? 1 : 0;
}
