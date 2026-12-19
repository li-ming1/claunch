// keytest.c — 拖动进行中按 Esc 只取消这次拖动，不能把面板收起来。
// 动机：OnKeyDown 的 Esc 分支写在「对话框/拖动不抢键」守卫之前，拖到一半按 Esc
// 会启动淡出（g_fadeDir=-1）——可鼠标还按着、捕获还在，拖动照旧继续：用户以为
// 取消了，松手却把条目换了位，面板同时淡走。淡出与拖动是两条互不相干的状态机，
// 谁都不该在对方跑着的时候启动。
// 另外锁住同族守卫：拖动中打字不进过滤词、对话框开着也不进。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain      // 别和本探针的入口打架
#include "../claunch.c"
#include <stdio.h>

static int g_fail;

static void Chk(BOOL c, const char *what)
{
    if (!c) { printf("FAIL  %s\n", what); fflush(stdout); g_fail++; }
}

// 不建窗口：只要布局缓存自洽，OnCaptureLost 里的 CellRect 就不会踩到除零
static void SetupLayout(void)
{
    g_dpi = 96;
    g_cw = 820; g_ch = 420;
    g_sideW = 110; g_gap = 6; g_cellBase = 48; g_titleH = 30;
    UpdateCell();
    g_nItems = 0; g_nGroups = 1; g_curGroup = 0;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"组");
    AddItemRaw(L"项", L"C:\\p.exe", 0, NULL, NULL);
    ViewDirty();
}

static void Reset(void)
{
    g_pressCell = -1; g_pressGroup = -1; g_dragging = FALSE; g_dropIn = FALSE;
    g_fadeDir = 0; g_dlgOpen = FALSE; g_filter[0] = 0;
}

int main(void)
{
    SetupLayout();

    // 物理按键的自动重复通过 lParam bit 30 标记：启动快捷键应忽略重复，方向导航仍可连按。
    Chk(!IsAutoRepeatLaunchKey(VK_RETURN, 0x001C0001), "回车首次按下被误判为自动重复");
    Chk(IsAutoRepeatLaunchKey(VK_RETURN, 0x401C0001), "回车自动重复没有在消息入口识别");
    Chk(IsAutoRepeatLaunchKey('4', 0x40160001), "数字启动键自动重复没有在消息入口识别");
    Chk(!IsAutoRepeatLaunchKey(VK_LEFT, 0xC04B0001), "方向键自动重复被过滤");

    // 1. 格子拖动中 Esc：取消拖动，且不启动淡出
    Reset();
    g_pressCell = 0; g_pressPt.x = 10; g_pressPt.y = g_titleH + 10; g_dragging = TRUE;
    OnKeyDown(VK_ESCAPE);
    Chk(g_pressCell < 0, "拖动中 Esc 没取消按下态（松手会换位）");
    Chk(g_fadeDir == 0, "拖动中 Esc 启动了淡出");

    // 2. 分组重排中 Esc：同上
    Reset();
    g_nGroups = 2;
    wcpy(g_groups[1].name, ACNT(g_groups[1].name), L"组2");
    g_pressGroup = 0; g_dragGroup = TRUE;
    OnKeyDown(VK_ESCAPE);
    Chk(g_pressGroup < 0, "分组重排中 Esc 没取消按下态");
    Chk(g_fadeDir == 0, "分组重排中 Esc 启动了淡出");

    // 3. 空闲时 Esc 照旧：有过滤词先清词，没有才收面板
    Reset();
    wcpy(g_filter, ACNT(g_filter), L"ab");
    OnKeyDown(VK_ESCAPE);
    Chk(!g_filter[0] && g_fadeDir == 0, "Esc 该先清过滤词");
    OnKeyDown(VK_ESCAPE);
    Chk(g_fadeDir < 0, "空闲时 Esc 该开始收面板");

    // 4. 拖动中打字 / 对话框开着打字：过滤词都不该动
    Reset();
    g_pressCell = 0;
    OnChar(L'x');
    Chk(!g_filter[0], "拖动中打字进了过滤词（视图会在拖动底下重建）");
    Reset();
    g_dlgOpen = TRUE;
    OnChar(L'x');
    Chk(!g_filter[0], "对话框开着打字进了过滤词");

    // 5. 打字与退格的字符边界。WM_CHAR 送的是 UTF-16 码元：补充平面字（emoji、Ext-B 汉字）
    //    来两个码元，退格一次只删半个字就是“按半天删不掉、还留个方块”。括号里的长度用
    //    wlen_（产品自己的），不用 wcslen——探针跟产品看同一份事实。
    Reset();
    for (int i = 0; i < 25; i++) OnChar(L'a' + i);
    Chk(wlen_(g_filter) == 20, "过滤词没有 20 字符上限（缓冲区只有 24）");
    Reset();
    OnChar(8);                                  // 空串上退格
    Chk(!g_filter[0], "空过滤词上退格写坏了缓冲区（n-1 越界）");
    Reset();
    OnChar(0xD83D); OnChar(0xDE00);             // U+1F600
    Chk(wlen_(g_filter) == 2, "代理对被吃掉了一个码元");
    OnChar(8);
    Chk(!g_filter[0], "退格只删掉了代理对的一半（留下孤立码元，用户得按两次）");
    Reset();
    OnChar(0xD83D);                             // 孤立高代理
    OnChar(8);
    Chk(!g_filter[0], "孤立高代理退格后残留");
    Reset();
    OnChar(L'3');                               // 空过滤时数字归快速启动
    Chk(!g_filter[0], "空过滤时数字键进了过滤词（抢了快速启动）");
    Reset();
    for (int i = 0; i < 19; i++) OnChar(L'a');
    OnChar(0xD83D);                             // 第 20 格放不下整对
    Chk(wlen_(g_filter) == 19, "上限处收进了半个代理（存不下整对就不该开始）");

    printf(g_fail ? "== 失败 %d 项 ==\n" : "== 全部通过 ==\n", g_fail);
    fflush(stdout);
    return g_fail ? 1 : 0;
}
