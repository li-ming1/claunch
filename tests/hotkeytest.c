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

    if (g_fail) return 1;
    printf("hotkeytest ok\n");
    return 0;
}
