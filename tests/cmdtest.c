// cmdtest.c — 命令行构造（R35 归一）：`CmdLine()` 是「exe + 参数」的唯一拼装点。
//
// 动机：命令行容量此前是四个手算副本（`MAX_PATH + 208` / `+16` / `+4` / `+8`），
// 每个都是「`Item.args` 字段宽 192」这条知识的复制品；而 `wfmt` 写满即**静默截断**
// ——半截命令行会去启动另一个程序（比"启动失败"危险得多）。做法：容量由 `CMD_MAX`
// 从字段声明派生，写满即返回失败。
//
// 断言四条：
//   · 最坏输入（满宽路径 + 满宽参数）必须原样装下——即 `CMD_MAX` 的余量真的够；
//   · 参数为空时不留尾空格（否则 CreateProcess 收到的是 `"exe" `）；
//   · 参数原样接在路径之后（引号只包路径，不包参数）；
//   · 截断必须返回失败，且 cch 内留 NUL、cch 外一个字节都不许动。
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

// 整串比较：截断只会少字符，前缀比不出来，必须比到结尾 NUL
static BOOL Same(const WCHAR *a, const WCHAR *b)
{
    int i = 0;
    while (a[i] && a[i] == b[i]) i++;
    return a[i] == b[i];
}

static void Fill(WCHAR *s, int cch, WCHAR c)
{
    int i = 0;
    for (; i < cch - 1; i++) s[i] = c;
    s[i] = 0;
}

int wmain(void)
{
    WCHAR got[CMD_MAX], want[CMD_MAX];

    // 1 最坏输入：路径与参数都填到结构体字段的上限（含中文路径的实际形态是
    //   WCHAR，这里按宽度填满即可），必须原样装下
    {
        WCHAR exe[ACNT(((Item *)0)->path)], args[ACNT(((Item *)0)->args)];
        Fill(exe, ACNT(exe), L'p');
        Fill(args, ACNT(args), L'a');
        wfmt(want, ACNT(want), L"\"%s\" %s", exe, args);
        Chk(CmdLine(got, ACNT(got), exe, args),
            "worst case：满宽路径 + 满宽参数装不下（CMD_MAX 的余量不够）");
        Chk(Same(got, want), "worst case：拼装结果与期望不一致");
    }

    // 2 空参数：不能留下尾空格（`"exe" ` 会让 CreateProcess 解析出空参数）
    Chk(CmdLine(got, ACNT(got), L"C:\\a b\\x.exe", L""), "empty args：应成功");
    Chk(Same(got, L"\"C:\\a b\\x.exe\""), "empty args：路径后不该有空格");

    // 3 带空格的参数原样接上：引号只包路径，参数里的引号原样保留（用户自己写的）
    Chk(CmdLine(got, ACNT(got), L"C:\\x.exe", L"/k dir \"a b\""), "args：应成功");
    Chk(Same(got, L"\"C:\\x.exe\" /k dir \"a b\""), "args：拼接结果不对");

    // 4 截断检测：cch 装不下时返回失败，且只写 cch-1 个字符 + NUL，越界哨兵不动
    {
        WCHAR exe[ACNT(((Item *)0)->path)], args[ACNT(((Item *)0)->args)];
        Fill(exe, ACNT(exe), L'p');
        Fill(args, ACNT(args), L'a');
        // 注意不能叫 small：Windows 头里有 `#define small char`
        WCHAR sbuf[16];
        for (int i = 0; i < 16; i++) sbuf[i] = 0x5A5A;
        for (int cch = 1; cch < 12; cch++) {
            Chk(!CmdLine(sbuf, cch, exe, args), "truncation：写满必须报失败");
            Chk(sbuf[cch - 1] == 0, "truncation：cch 内必须留 NUL 收尾");
            BOOL intact = TRUE;
            for (int i = cch; i < 16; i++) if (sbuf[i] != 0x5A5A) intact = FALSE;
            Chk(intact, "truncation：写到 cch 之外（越界）");
            if (g_fail) break;
        }
    }

    // 5 边界：内容恰好 cch-1 个字符时 wfmt 的返回值与「写满被截」不可区分 →
    //   取保守侧报失败（宁可启动失败，也不拿半截命令行去跑别的程序）
    Chk(!CmdLine(got, 4, L"a", L""), "boundary：恰好写满应报失败（保守侧）");
    Chk(CmdLine(got, 5, L"a", L""), "boundary：留出一个字节应成功");

    // 6 工作目录默认值（R49）：直启时工作目录用目标自己的目录（Explorer 惯例）。
    //   继承我们的 CWD 是一类静默错结果——自启时 CWD 是 System32，便携程序就在
    //   System32 里找自己的相对文件/配置
    {
        WCHAR dir[MAX_PATH];
        Chk(Same(DirOf(L"C:\\tools\\app.exe", dir, ACNT(dir)), L"C:\\tools"), "cwd：普通路径的目录不对");
        Chk(Same(DirOf(L"C:\\app.exe", dir, ACNT(dir)), L"C:\\"), "cwd：盘根应是 C:\\ 而不是 C:");
        Chk(Same(DirOf(L"\\\\srv\\share\\a b\\x.exe", dir, ACNT(dir)), L"\\\\srv\\share\\a b"),
            "cwd：UNC 路径的目录不对");
        Chk(Same(DirOf(L"explorer.exe", dir, ACNT(dir)), L""),
            "cwd：裸命令名应返回空串（只能继承调用方 CWD）");
        Chk(Same(DirOf(L"C:\\tools\\app.exe", dir, 5), L""),
            "cwd：装不下应返回空串（不能拿截断的路径当 CWD）");
    }

    printf("%s  (cmd line)\n", g_fail ? "FAIL" : "ok");
    return g_fail;
}
