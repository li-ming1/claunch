// cliptest.c — ClipNormalize 的期望值表：从剪贴板/终端/命令行拿到的「路径文本」怎么归一。
//
// 这三条规矩（去首尾空白、多行只留第一行、剥一对包裹引号）原来写在 ClipGet 体内，
// 而 ClipGet 要真剪贴板才能跑——于是二十轮里没有一条断言碰过它们，尽管 Ctrl+V 是
// 每天都在用的路径。R112 把纯字符串部分拆成 ClipNormalize，这里钉住它的行为。
//
// 不碰真剪贴板：跑门禁时用户可能正在用 Ctrl+C，清掉他的剪贴板就是抢电脑（不变量 55）。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"                    // 产品自己的头文件顺序不能被我打乱
#include <stdio.h>
#include <string.h>
#include <wchar.h>

int wmain(void)
{
    // in 是原样（含首尾空白/换行/引号），want 是归一后的路径
    static const struct { const WCHAR *in; const WCHAR *want; } cases[] = {
        { L"C:\\a\\b.exe",                  L"C:\\a\\b.exe" },   // 原样：不受影响
        { L"  C:\\a\\b.exe  ",              L"C:\\a\\b.exe" },   // 首尾空白
        { L"\tC:\\a\\b.exe\t",              L"C:\\a\\b.exe" },   // 制表符也算空白
        { L"C:\\a\\b.exe\r\n",              L"C:\\a\\b.exe" },   // 行尾 CRLF
        { L"C:\\one.exe\r\nC:\\two.exe",    L"C:\\one.exe" },    // 多行只收第一行
        { L"C:\\one.exe\nC:\\two.exe\n",    L"C:\\one.exe" },
        { L"\"C:\\a b.exe\"",               L"C:\\a b.exe" },    // 成对引号剥掉
        { L"  \"C:\\a b.exe\"  ",           L"C:\\a b.exe" },    // 先剥空白再剥引号
        { L"\"C:\\a b.exe",                 L"\"C:\\a b.exe" },  // 只有一个引号：不剥
        { L"C:\\a b.exe\"",                 L"C:\\a b.exe\"" },
        { L"\"\"",                          L"" },               // 只一对空引号：剥完为空
        { L"",                              L"" },               // 空输入不炸
        { L"   ",                           L"" },               // 全空白
        { L"C:\\a b\\c d.exe",              L"C:\\a b\\c d.exe" }, // 内部空格不动
        { L"D:\\中文 目录\\工具.exe",       L"D:\\中文 目录\\工具.exe" },
        { L"C:\\a\\b.exe\x01junk",          L"C:\\a\\b.exe" },   // 控制字符处截断
        // 截断发生在剥引号之前，所以右引号还在、成对 → 仍然剥掉（第一版我把这条期望写反了）
        { L"\"C:\\a\\b.exe\"\x01junk",      L"C:\\a\\b.exe" },
        // 已知限制：带参数的引号串不剥（尾字符是 g 不是引号）——不是 bug，是换行/引号两条规矩
        // 不解析命令行的代价；真正的命令行要拆参数得靠 CommandLineToArgvW（多拉一个导入，不做）
        { L"\"C:\\a.exe\" -arg",            L"\"C:\\a.exe\" -arg" },
    };
    int bad = 0;
    for (int i = 0; i < (int)(sizeof cases / sizeof *cases); i++) {
        WCHAR buf[ACNT(((ClipItem *)0)->path)];
        wcpy(buf, ACNT(buf), cases[i].in);
        ClipNormalize(buf);
        if (wcmp_(buf, cases[i].want)) {
            printf("FAIL N%d 输入=[%ls] 期望=[%ls] 实际=[%ls]\n",
                   i + 1, cases[i].in, cases[i].want, buf);
            bad++;
        }
    }
    // 超长输入先截到剪贴板路径字段的容量，再归一。
    // 这里只看「没崩、以 0 收尾、长度不超容量」——期望值为空是没有意义的（截断点随容量变）
    {
        WCHAR big[ACNT(((ClipItem *)0)->path) * 2];
        for (int i = 0; i < ACNT(big) - 1; i++) big[i] = L'a' + (i % 26);
        big[ACNT(big) - 1] = 0;
        WCHAR buf[ACNT(((ClipItem *)0)->path)];
        wcpy(buf, ACNT(buf), big);
        ClipNormalize(buf);
        if (wlen_(buf) >= ACNT(((ClipItem *)0)->path)) { printf("FAIL N%d 归一后超出容量\n", (int)(sizeof cases / sizeof *cases) + 1); bad++; }
    }

    // 私有格式由历史版本按固定字段顺序读写，逐字节检查完整载荷，包含未用的尾部。
    {
        static const struct {
            WCHAR name[96], path[520], args[384], tip[192];
        } legacy = { L"工具", L"C:\\Apps\\demo.exe", L"/arg", L"提示" };
        Item item = { 0 };
        ItemSetText(&item, legacy.name, legacy.path, legacy.args, legacy.tip);
        ClipItem result;
        memset(&result, 0x5a, sizeof result);
        ItemToClip(&item, &result);
        if (sizeof result != sizeof legacy || memcmp(&result, &legacy, sizeof legacy)) {
            puts("FAIL 私有剪贴板布局改变或字段尾部残留未初始化字节");
            bad++;
        }
    }

    if (bad) { printf("FAIL cliptest: %d 条\n", bad); return 1; }
    printf("ok cliptest: %d 条\n", (int)(sizeof cases / sizeof *cases) + 2);
    return 0;
}
