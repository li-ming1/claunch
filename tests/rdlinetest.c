// rdlinetest.c — RdLine 行缓冲测试。测的是产品里那份（直接 include），
// 不是副本：R104 之前这里有一份 "逐字拷贝"，产品改了它照样绿。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>
#include <string.h>

static int g_fail = 0;

static void Check(BOOL ok, const char *what)
{
    if (ok) printf("ok   %s\n", what);
    else { printf("FAIL %s\n", what); g_fail++; }
}

// 把一行 UTF-8 字节喂给产品 RdCtx/RdLine，读回 out；返回是否读成功
static BOOL ReadBack(const char *bytes, int n, WCHAR *out, int cch)
{
    FILE *f = fopen("rdline_test.ini", "wb");
    if (!f) return FALSE;
    fwrite(bytes, 1, (size_t)n, f);
    fclose(f);

    RdCtx r;
    ZeroMemory(&r, sizeof r);
    r.first = TRUE;
    r.f = CreateFileW(L"rdline_test.ini", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    BOOL got = RdLine(&r, out, cch);
    if (r.f != INVALID_HANDLE_VALUE) CloseHandle(r.f);
    DeleteFileW(L"rdline_test.ini");
    return got;
}

int wmain(void)
{
    setvbuf(stdout, NULL, _IONBF, 0);

    // 最坏情况行（对齐 SaveConfig 的字段上限）：name 47 中文（141B）、
    // path 259 中文（777B）、args 191 中文（573B）、tip 95 中文（285B），
    // 合计约 1780 UTF-8 字节 > 旧缓冲 1200 —— 截断场景复现
    char name[256], path[1024], args[1024], tip[512];
    int i;
    for (i = 0; i < 47; i++) memcpy(name + i * 3, "\xe9\x95\xbf", 3); name[i * 3] = 0;
    strcpy(path, "D:////");
    for (i = 0; i < 250; i++) memcpy(path + 3 + i * 3, "\xe5\xbe\x84", 3);
    path[3 + i * 3] = 0;
    for (i = 0; i < 191; i++) memcpy(args + i * 3, "\xe5\x8f\x82", 3); args[i * 3] = 0;
    for (i = 0; i < 95; i++) memcpy(tip + i * 3, "\xe6\x8f\x90", 3); tip[i * 3] = 0;
    char line[8192];
    int ln = snprintf(line, sizeof line, "I0=%s|%s|1|%s||%s\r\n", name, path, args, tip);
    printf("行 UTF-8 字节数: %d（产品行缓冲上限 %d 字节）\n", (int)strlen(line) - 2, LINE_BYTES - 1);

    static WCHAR out[LINE_MAX];                     // 与 LoadConfig 里那份同尺寸
    BOOL got = ReadBack(line, ln, out, ACNT(out));
    Check(got, "行读回成功");
    if (!got) return 1;

    // 字段完整性：按 | 切分，逐一比对字节内容
    WCHAR sep = L'|';
    WCHAR *fields[8] = { 0 };
    int nf = 0;
    WCHAR *p = out;
    while (nf < 8) {
        fields[nf++] = p;
        WCHAR *b = wcschr(p, sep);
        if (!b) break;
        *b = 0;
        p = b + 1;
    }
    // 分段：[0]="I0+名字" [1]=路径 [2]=组号 [3]=参数 [4]=空work [5]=提示
    Check(nf == 6, "字段数 = 6（I0 前缀并入名字段）");
    // 逐字段转回 UTF-8 与源比对：截断最敏感的是行尾的 tip 与 args
    char argsUtf8[2048] = "", tipUtf8[1024] = "", pathUtf8[2048] = "";
    WideCharToMultiByte(CP_UTF8, 0, fields[3], -1, argsUtf8, 2048, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, fields[5], -1, tipUtf8, 1024, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, fields[1], -1, pathUtf8, 2048, NULL, NULL);
    Check(strcmp(argsUtf8, args) == 0, "args 字段逐字节完整");
    Check(strcmp(tipUtf8, tip) == 0, "tip 字段逐字节完整");
    Check(strcmp(pathUtf8, path) == 0, "path 字段逐字节完整");

    // 旧版允许手写行占满 3607 个 WCHAR。用三字节字符跨越两次 RdRefill。
    {
        static char legacy[3607 * 3];
        for (i = 0; i < 3607; i++) memcpy(legacy + i * 3, "\xe9\x95\xbf", 3);
        Check(LINE_BYTES >= 10825, "保留旧版 UTF-8 行缓冲下限");
        Check(ReadBack(legacy, sizeof legacy, out, ACNT(out)) && wcslen(out) == 3607 &&
              out[3606] == L'长', "完整读取旧版最长中文行");
    }

    // ---- 超出行缓冲上限的手工行：缓冲在字节边界上截断，会不会切在半个 UTF-8 字里？
    //      切了 → MB_ERR_INVALID_CHARS 拒绝整行 → 退回 CP_ACP → 整行变乱码。
    {
        static char big[LINE_BYTES + 64];
        int n = 0;
        big[n++] = 'I';
        big[n++] = '0';                                  // 2 字节头，让缓冲上限正好落在 3 字节字的中间
        while (n + 3 <= (int)sizeof big) { memcpy(big + n, "\xe9\x95\xbf", 3); n += 3; }
        static WCHAR o2[LINE_MAX];
        BOOL g2 = ReadBack(big, n, o2, ACNT(o2));
        Check(g2, "超长行仍然读回成功");
        int wide = (int)wcslen(o2);
        int low = 0;
        for (i = 2; i < wide; i++) if (o2[i] < 0x100) low++;   // 前 2 个是行首的 "I0"
        printf("     喂 %d 字节（上限 %d），读回 %d 个字符，其中 <U+0100 的 %d 个\n", n, LINE_BYTES, wide, low);
        Check(low == 0, "超长行被字节截断后整行退化成了 ANSI 乱码（切在半个 UTF-8 字上）");
        Check(wide >= 3000, "超长行只读到极少字符（前缀也没保住）");
    }

    printf(g_fail ? "== 结果: %d 项失败 ==\n" : "== 结果: 全部通过 ==\n", g_fail);
    return g_fail ? 1 : 0;
}
