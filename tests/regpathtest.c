// regpathtest.c — 注册表值当路径用（`RegValueToPath`）的对抗测试。
// 动机：自启项在 HKCU\...\Run，任何程序都能写。旧代码直接信任 `RegQueryValueExW`
// 的结果：类型不看、长度不看、没带结尾 0 也不看——于是一个 REG_DWORD 或半截
// REG_SZ 会变成「读到了路径」，后续拿它跟自身 exe 比对、甚至拼进命令行。
// 做法：#include 主源码，把注册表换成字节数组喂进去（纯函数，不碰真注册表）。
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

#define OUTSZ 48
static WCHAR out[OUTSZ];
static void Arm(void) { for (int i = 0; i < OUTSZ; i++) out[i] = 0x5A5A; }

int wmain(void)
{
    // 正常：带结尾 0 的 REG_SZ
    {
        const WCHAR v[] = L"C:\\a\\b.exe";
        Arm();
        Chk(RegValueToPath(v, sizeof(v), REG_SZ, out, OUTSZ), "plain REG_SZ rejected");
        Chk(Same(out, v), "plain REG_SZ mangled");
    }

    // 正常：REG_EXPAND_SZ（Run 键里很常见，%LOCALAPPDATA%\...）
    {
        const WCHAR v[] = L"%LOCALAPPDATA%\\x.exe";
        Arm();
        Chk(RegValueToPath(v, sizeof(v), REG_EXPAND_SZ, out, OUTSZ), "REG_EXPAND_SZ rejected");
        Chk(Same(out, v), "REG_EXPAND_SZ mangled");
    }

    // 没带结尾 0：补一个，且不写越界
    {
        const WCHAR v[3] = { L'a', L'b', L'c' };      // cb = 3 个字符，无 NUL
        Arm();
        Chk(RegValueToPath(v, sizeof(v), REG_SZ, out, OUTSZ), "unterminated REG_SZ rejected");
        Chk(Same(out, L"abc"), "unterminated REG_SZ not terminated");
        Chk(out[4] == 0x5A5A, "wrote past the terminator");
    }

    // 装满了还不带 0：补不进去 → 无效，而不是写越界
    {
        const WCHAR v[8] = { L'a', L'b', L'c', L'd', L'e', L'f', L'g', L'h' };
        Arm();
        Chk(!RegValueToPath(v, sizeof(v), REG_SZ, out, 8), "full without NUL accepted");
        Chk(out[8] == 0x5A5A, "wrote past cch");
    }

    // 长度恰好塞满且带 0：可用
    {
        const WCHAR v[3] = { L'a', L'b', 0 };
        Arm();
        Chk(RegValueToPath(v, sizeof(v), REG_SZ, out, 8), "exact-fit REG_SZ rejected");
        Chk(Same(out, L"ab"), "exact-fit REG_SZ mangled");
    }

    // 空值 / 零字节：不算「读到了路径」
    {
        Arm();
        Chk(!RegValueToPath(L"", 0, REG_SZ, out, OUTSZ), "empty REG_SZ accepted");
        const WCHAR z[] = { 0 };
        Chk(!RegValueToPath(z, sizeof(z), REG_SZ, out, OUTSZ), "bare-NUL REG_SZ accepted");
    }

    // 类型不对：REG_DWORD 的 4 字节会被读成一个宽字符，不能当路径
    {
        DWORD dw = 1;
        Arm();
        Chk(!RegValueToPath(&dw, sizeof(dw), REG_DWORD, out, OUTSZ), "REG_DWORD accepted");
    }

    // 长度不是整字数：半截宽字符不能当路径
    {
        const char three[] = { 'a', 'b', 0 };
        Arm();
        Chk(!RegValueToPath(three, 3, REG_SZ, out, OUTSZ), "odd byte count accepted");
    }

    // 比缓冲长：不截断猜，直接无效
    {
        const WCHAR v[] = L"0123456789";
        Arm();
        Chk(!RegValueToPath(v, sizeof(v), REG_SZ, out, 8), "oversized value accepted");
    }

    // 参数防御：cch = 0 不能写任何东西
    {
        Arm();
        Chk(!RegValueToPath(L"x", sizeof(WCHAR) * 2, REG_SZ, out, 0), "cch=0 accepted");
        Chk(out[0] == 0x5A5A, "cch=0 wrote to out");
    }

    // 与调用方同缓冲（QueryAutostart 就是 data == out）：不能被自己的清零吃掉数据
    {
        const WCHAR v[] = L"same buffer";      // 12 个字符（含 NUL）
        Arm();
        for (int i = 0; i < 12; i++) out[i] = v[i];
        Chk(RegValueToPath(out, 12 * sizeof(WCHAR), REG_SZ, out, OUTSZ), "aliased call rejected");
        Chk(Same(out, v), "aliased call mangled");
    }

    printf("%s  (registry path)\n", g_fail ? "FAIL" : "ok");
    return g_fail;
}
