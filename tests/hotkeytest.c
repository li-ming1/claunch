// hotkeytest.c — 唤醒快捷键合法域（HotkeyOk）的回归门。
// 动机：这条规则原先在 LoadConfig（读 ini）和 CapProc（捕获框）各写一遍，
// 两处对「键本身是不是修饰键」的口径还不一致：ini 只挡 Ctrl/Alt/Shift，
// 捕获框挡了 Win/CapsLock。归一成 HotkeyOk 之后，规则改一次只改一处，
// 这个探针把四个分支钉死，防止再分裂。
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

int main(void)
{
    // 合法：Ctrl/Alt 至少一个，修饰位无杂项，键不是修饰键
    Chk(HotkeyOk(MOD_CONTROL | MOD_ALT, 'K'), "Ctrl+Alt+K");
    Chk(HotkeyOk(MOD_CONTROL, VK_F1), "Ctrl+F1");
    Chk(HotkeyOk(MOD_ALT | MOD_SHIFT, VK_SPACE), "Alt+Shift+Space");

    // 拒绝：没有 Ctrl/Alt（裸字母、纯 Shift 都被别的程序先吃掉）
    Chk(!HotkeyOk(0, 'K'), "裸 K 不收");
    Chk(!HotkeyOk(MOD_SHIFT, 'K'), "只有 Shift 不收");

    // 拒绝：混入 Ctrl/Alt/Shift 以外的修饰位
    Chk(!HotkeyOk(MOD_CONTROL | MOD_WIN, 'K'), "Ctrl+Win 不收");
    Chk(!HotkeyOk(MOD_ALT | MOD_NOREPEAT, 'K'), "Alt+NOREPEAT 不收");

    // 拒绝：键本身是修饰键（注册必失败，表现为按了唤不醒）
    Chk(!HotkeyOk(MOD_CONTROL | MOD_ALT, VK_CONTROL), "键=Ctrl 不收");
    Chk(!HotkeyOk(MOD_CONTROL | MOD_ALT, VK_SHIFT), "键=Shift 不收");
    Chk(!HotkeyOk(MOD_CONTROL | MOD_ALT, VK_LWIN), "键=Win 不收");
    Chk(!HotkeyOk(MOD_CONTROL | MOD_ALT, VK_CAPITAL), "键=CapsLock 不收");

    // 拒绝：越界虚拟键
    Chk(!HotkeyOk(MOD_CONTROL, 0), "vk=0 不收");
    Chk(!HotkeyOk(MOD_CONTROL, 0x100), "vk=0x100 不收");

    // ---- HotkeyRisky：注得上但会把系统键从所有程序手里抽走的组合 ----
    // 这一组都是单一修饰键 + 单键：成了全局热键就是「全系统的复制/关闭突然失灵」，
    // 而面板还藏在托盘里，没人会想到是启动器。
    Chk(HotkeyRisky(MOD_CONTROL, 'C'), "Ctrl+C 不收");
    Chk(HotkeyRisky(MOD_CONTROL, 'V'), "Ctrl+V 不收");
    Chk(HotkeyRisky(MOD_CONTROL, 'Z'), "Ctrl+Z 不收");
    Chk(HotkeyRisky(MOD_CONTROL, 'W'), "Ctrl+W 不收");
    Chk(HotkeyRisky(MOD_CONTROL, '1'), "Ctrl+1 不收");
    Chk(HotkeyRisky(MOD_ALT, VK_F4), "Alt+F4 不收");
    Chk(HotkeyRisky(MOD_ALT, VK_SPACE), "Alt+Space 不收");

    // 放行：双修饰组合不会撞上单修饰惯例（默认 Ctrl+Alt+K 就在这一档），
    // 单修饰的冷门键（Q、F1）也没人抢
    Chk(!HotkeyRisky(MOD_CONTROL | MOD_ALT, 'C'), "Ctrl+Alt+C 放行");
    Chk(!HotkeyRisky(MOD_CONTROL | MOD_SHIFT, 'V'), "Ctrl+Shift+V 放行");
    Chk(!HotkeyRisky(MOD_ALT | MOD_SHIFT, VK_SPACE), "Alt+Shift+Space 放行");
    Chk(!HotkeyRisky(MOD_CONTROL, 'Q'), "Ctrl+Q 放行");
    Chk(!HotkeyRisky(MOD_ALT, VK_F1), "Alt+F1 放行");
    // 合法域与风险域互不冲突：风险集合里的每一个都仍能被 HotkeyOk 接受
    // （否则这里的分支就是死代码——两边口径必须先分开再叠）
    Chk(HotkeyOk(MOD_CONTROL, 'C') && HotkeyOk(MOD_ALT, VK_F4), "风险集合仍在合法域内");

    // 最长特殊键名必须完整，短键名不应带出上次写入的尾部。
    WCHAR name[32];
    g_hotMods = MOD_CONTROL | MOD_ALT;
    g_hotVk = VK_NEXT;
    HotkeyName(name, ACNT(name));
    Chk(!wcmp_(name, L"Ctrl+Alt+PageDown"), "PageDown 键名被截断");
    g_hotVk = VK_LEFT;
    HotkeyName(name, ACNT(name));
    Chk(!wcmp_(name, L"Ctrl+Alt+←"), "左箭头键名错误");

    if (g_fail) return 1;
    printf("hotkeytest ok\n");
    return 0;
}
