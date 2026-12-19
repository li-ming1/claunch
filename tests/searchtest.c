// searchtest.c — 搜索打分与排序的自动化验证（MatchScore / ViewCount / ItemAtView）。
// 动机：搜索是用户每天按几百次的功能，5 档打分 + 跨组排序 + 同分保序
// 全靠肉眼看标题栏的命中数，改一行权重就可能悄悄劣化而没有门。
// 做法：#include 主源码，直接喂纯函数与全局配置，不建窗口、不碰键鼠。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static void Chk(int got, int want, const WCHAR *name, const WCHAR *q)
{
    if (got != want) {
        printf("FAIL  %-22S q=%-10S 得 %d 期 %d\n", name, q, got, want);
        fflush(stdout);
        g_fail++;
    }
}

// 打分表：前缀 4 / 词首 3 / 名内子串 2 / 拼音首字母 3 或 2 / 路径 1 / 不中 0
static void TestScore(void)
{
    puts("-- MatchScore 打分表");
    Chk(MatchScore(L"Notepad", L"", L"not"),            4, L"Notepad", L"not");
    Chk(MatchScore(L"NOTEPAD", L"", L"notepad"),        4, L"NOTEPAD", L"notepad");
    Chk(MatchScore(L"Notepad", L"", L"pad"),            2, L"Notepad", L"pad");
    Chk(MatchScore(L"Visual Studio Code", L"", L"code"), 3, L"Visual Studio Code", L"code");
    Chk(MatchScore(L"Visual Studio Code", L"", L"studio"), 3, L"Visual Studio Code", L"studio");
    Chk(MatchScore(L"Visual Studio Code", L"", L"al st"), 2, L"Visual Studio Code", L"al st");
    Chk(MatchScore(L"7-Zip", L"", L"zip"),              3, L"7-Zip", L"zip");
    Chk(MatchScore(L"Fn（F1）", L"", L"f1"),             3, L"Fn（F1）", L"f1");
    Chk(MatchScore(L"A·B", L"", L"b"),                  3, L"A·B", L"b");
    // CJK 无词边界：一律按名内子串计（首字符仍是前缀）
    Chk(MatchScore(L"记事本", L"", L"记"),              4, L"记事本", L"记");
    Chk(MatchScore(L"记事本", L"", L"本"),              2, L"记事本", L"本");
    // 拼音首字母：jsb 前缀命中 3，中段命中 2，全拼不参与
    Chk(MatchScore(L"记事本", L"", L"jsb"),             3, L"记事本", L"jsb");
    Chk(MatchScore(L"记事本", L"", L"sb"),              2, L"记事本", L"sb");
    Chk(MatchScore(L"记事本", L"", L"jishiben"),        0, L"记事本", L"jishiben");
    Chk(MatchScore(L"QQ音乐", L"", L"qqyy"),            3, L"QQ音乐", L"qqyy");
    // 每个有收录的首字母取一字，跨过没有对应汉字的 i、u 和 v。
    const WCHAR *groups = L"啊八擦搭鹅发该哈击开拉妈拿欧怕七然撒他挖西压杂";
    const WCHAR *initials = L"abcdefghjklmnopqrstwxyz";
    Chk(MatchScore(groups, L"", initials), 3, groups, initials);
    // “惧”和“哦”各收录两次，保留第一次出现的读法。
    Chk(MatchScore(L"惧哦", L"", L"jn"), 3, L"惧哦", L"jn");
    // 路径兜底：名字不中才轮到路径，且只值 1 分
    Chk(MatchScore(L"WeChat", L"C:\\Program Files\\Tencent\\WeChat\\WeChat.exe", L"tencent"), 1,
        L"WeChat", L"tencent");
    Chk(MatchScore(L"WeChat", L"C:\\Program Files\\Tencent\\WeChat\\WeChat.exe", L"wechat"), 4,
        L"WeChat", L"wechat");
    // 空名条目（只有路径）：文档/快捷方式偶尔如此，靠路径仍可搜到
    Chk(MatchScore(L"", L"C:\\Tools\\foo.exe", L"foo"), 1, L"", L"foo");
    Chk(MatchScore(L"Notepad", L"", L"zzz"),            0, L"Notepad", L"zzz");
}

// 排序：跨全部分组取命中，按分降序，同分保持配置顺序（稳定）
static void TestOrder(void)
{
    puts("-- 视图排序与跨组");
    g_nItems = 6;
    ZeroMemory(g_items, sizeof(g_items));
    wcscpy(g_items[0].name, L"Visual Studio Code"); g_items[0].group = 0;
    wcscpy(g_items[0].path, L"C:\\vscode.exe");
    wcscpy(g_items[1].name, L"Command Prompt");     g_items[1].group = 0;
    wcscpy(g_items[1].path, L"C:\\cmd.exe");
    wcscpy(g_items[2].name, L"WeChat");             g_items[2].group = 1;
    wcscpy(g_items[2].path, L"C:\\co\\wechat.exe");     // 名字不中，路径中
    wcscpy(g_items[3].name, L"Console");            g_items[3].group = 2;
    wcscpy(g_items[3].path, L"C:\\console.exe");
    wcscpy(g_items[4].name, L"Welcome");            g_items[4].group = 1;
    wcscpy(g_items[4].path, L"C:\\welcome.exe");
    wcscpy(g_items[5].name, L"Code");              // 手改配置留下名称，空路径仍是空位

    g_curGroup = 0;                       // 当前组里没有 Console/WeChat，跨组必须也搜到
    wcscpy(g_filter, L"co");
    ViewDirty();
    int count = ViewCount();

    // Command、Console 同分保序，其后是词首、子串、路径。空位不参与排序。
    int want[] = { 1, 3, 0, 4, 2 };
    if (count != ACNT(want)) { printf("FAIL  命中数 %d 期 %d\n", count, ACNT(want)); g_fail++; }
    else for (int i = 0; i < count; i++) {
        int actual = ItemAtView(i);
        if (actual != want[i]) {
            printf("FAIL  第 %d 位是条目 %d 期 %d\n", i, actual, want[i]);
            g_fail++;
        }
    }
    if (s_viewEnd != count) { printf("FAIL  搜索态 viewEnd %d 期 %d\n", s_viewEnd, count); g_fail++; }

    // 无命中：空视图，不崩
    wcscpy(g_filter, L"zzzzz");
    ViewDirty();
    count = ViewCount();
    if (count != 0) { printf("FAIL  无命中却 %d 条\n", count); g_fail++; }
    if (ItemAtView(0) != -1) { puts("FAIL  空视图 ItemAtView 未给 -1"); g_fail++; }

    // 过滤词清空：回到当前组视图，空格子占位但不计入 viewEnd
    g_filter[0] = 0;
    ViewDirty();
    count = ViewCount();
    // 组 0 = 条目 0、1 与空格 5；只有 0、1 有路径 → viewEnd=2
    if (count != 3) { printf("FAIL  组视图 %d 期 3\n", count); g_fail++; }
    if (s_viewEnd != 2) { printf("FAIL  组视图 viewEnd %d 期 2（空格不该结束）\n", s_viewEnd); g_fail++; }
    if (ItemAtView(2) != 5) { printf("FAIL  空格占位 %d 期 5\n", ItemAtView(2)); g_fail++; }

    // 所有结果同分时保持原次序，并绕过多余的桶拷贝。
    Item repeated = g_items[3];
    for (int i = 0; i < MAX_ITEMS; i++) g_items[i] = repeated;
    g_nItems = MAX_ITEMS;
    wcscpy(g_filter, L"co");
    ViewDirty();
    if (ViewCount() != MAX_ITEMS) { puts("FAIL  同分满载搜索漏项"); g_fail++; }
    else for (int i = 0; i < MAX_ITEMS; i++)
        if (ItemAtView(i) != i) { printf("FAIL  同分结果位置 %d 对应 %d\n", i, ItemAtView(i)); g_fail++; break; }
}

int main(void)
{
    TestScore();
    TestOrder();
    printf(g_fail ? "== 失败 %d 项 ==\n" : "== 全部通过 ==\n", g_fail);
    fflush(stdout);
    return g_fail ? 1 : 0;
}
