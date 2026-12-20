// claunch.c — 桌面格子：单文件、零第三方依赖的桌面启动器
// 分组完全用户自治（默认"常用"，可删可改名、行可拖拽排序决定滚轮切换顺序，
// 无内置"全部"聚合视图）；正方形密集格子（槽位模型：拖放即与落点互换、
// 清空不挪其他格、可插入/删除格子、窗口铺满重排、边缘可拉伸）；
// 格子可拖到侧栏分组行换组；清格/删格/删组/覆盖等破坏性操作可 Ctrl+Z 撤销；
// 滚轮在格子上先滚内容、到头再切组（搜索中只滚不切）。
// 拖程序进格子单击启动（标题栏闪现启动结果）、启动时自动清理失效项目、
// 悬停顶部居中显示名称、移出自动隐藏、置顶二合一按钮、双击桌面空白唤醒、
// 快捷键唤醒（默认 Ctrl+Alt+K，托盘菜单可改，冲突保留原键）。
// 静默启动是唯一行为：直接进托盘，失效清理延到首次唤醒。
// 桌面/资源管理器的文件与回收站等 shell 虚拟项均可拖入（OLE 拖放）：
// 落格子=落位、落分组行=入该组、边缘悬停自动滚动；
// 虚拟项图标状态化（回收站空/满），唤醒时重取与桌面同步。
// 键盘：方向键移动悬停、回车/数字键启动、Del 清格、Home/End/PageUp/PageDown 翻页、
// Ctrl+滚轮缩放（40~160 记忆）；键入即跨分组搜索（前缀>词首>子串>拼音首字母>
// 路径排序，jsb→记事本），回车启动最优，Esc 清空。Ctrl+C/V 复制/粘贴悬停格。
// 托盘菜单：显示面板 / 设置唤醒快捷键 / 开机自启（写 HKCU Run）/ 退出。
// 内存红线：配置流式读写、图标按需加载、SHGetFileInfo 只作兜底、
// .lnk 解析 + CreateProcess 直启替代 ShellExecute、主窗断开 IME、
// OLE 初始化与图标管线延迟到唤醒（见 InitOleDrop 注释）——破防会拖进
// 15~30MB 外部模块链。注意"延迟"延的是初始化与管线，不是 DLL 本身：
// ole32/combase 被 shell32 静态拖着，托盘态模块里那 9 个去不掉。
// 绘制走整窗离屏缓冲：直接绘制在快速滚动时露"画一半"中间帧，频闪。
// 运行时零依赖：不链 libcmt/ucrt 也不链 vcruntime（构建命令行里 /NODEFAULTLIB
// + /D CLAUNCH_NOCRT，见 README）。
// 宽字符原语、格式化核、配置读写全是自实现；入口、/GS cookie 与 claunch.asm
// 里的编译器桩（__chkstk/__GSHandlerCheck）、mem* 四件套也自己来。量化收益见 README
#define WIN32_LEAN_AND_MEAN
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define COBJMACROS              // C 侧 COM 便捷宏（IDataObject_GetData 等）
#define GET_X_LPARAM(lp) ((int)(short)LOWORD(lp))
#define GET_Y_LPARAM(lp) ((int)(short)HIWORD(lp))
#include <windows.h>
#include <shellapi.h>
#include <ole2.h>        // OLE 拖放：IDropTarget/RegisterDragDrop（ole32，唯一新增依赖）
#include <shlobj.h>
#include <commdlg.h>
#include <cderr.h>
#include <imm.h>
#include <stdarg.h>      // 只有 varargs 还来自 CRT：格式化本身走自带的 wfmt
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "imm32.lib")
#pragma comment(lib, "advapi32.lib")   // 开机自启的注册表操作；advapi32 本就经 shell32 间接映射，无新增 DLL
#pragma comment(lib, "ole32.lib")      // OLE 拖放（回收站等虚拟项拖入）


// ---------------------------------------------------------------- 宽字符原语
// 自己实现的几个：wcslen/wcscmp/wcschr/wcsrchr/wcsstr 在 ucrt 里都拖着整条
// 宽字符/locale 支持，而这个程序只需要"取长度/比较/找字符"，全是几行循环。
// 命名加下划线后缀以免与 CRT 同名（将来若链回 CRT 也不会撞）
__declspec(noinline) size_t wlen_(const WCHAR *s)
{
    size_t n = 0;
    while (s[n]) n++;
    return n;
}

__declspec(noinline) WCHAR *wchr_(const WCHAR *s, WCHAR c)
{
    for (; *s; s++) if (*s == c) return (WCHAR *)s;
    return NULL;
}

__declspec(noinline) WCHAR *wrchr_(const WCHAR *s, WCHAR c)
{
    WCHAR *last = NULL;
    for (; *s; s++) if (*s == c) last = (WCHAR *)s;
    return last;
}

__declspec(noinline) int wcmp_(const WCHAR *a, const WCHAR *b)
{
    while (*a && *a == *b) { a++; b++; }
    return (int)*a - (int)*b;
}

__declspec(noinline) WCHAR *wstr_(const WCHAR *h, const WCHAR *nd)
{
    if (!*nd) return (WCHAR *)h;
    for (; *h; h++) {
        const WCHAR *a = h, *b = nd;
        while (*b && *a == *b) { a++; b++; }
        if (!*b) return (WCHAR *)h;
    }
    return NULL;
}

// ---------------------------------------------------------------- 常量
#define MAX_GROUPS      16
#define MAX_ITEMS       128
#define APP_CLASS       L"ClaunchLauncherWnd"
#define DLG_CLASS       L"ClaunchDialogWnd"
#define APPNAME         L"claunch"
#define ININAME         L"claunch.ini"
#define TMPNAME         L"claunch.tmp"    // 与 ININAME 等长：原子写只需换尾名
#define BAKNAME         L"claunch.bak"    // 同理：没读懂的旧配置留一份（等长也是换尾名的前提）

#define WM_APP_WAKE     (WM_APP + 1)
#define WM_APP_WHEEL    (WM_APP + 3)   // 低级钩子转发的滚轮（面板置顶且未聚焦时也可用）
#define WM_APP_WAKE_CAND (WM_APP + 4)  // 钩子转发的“疑似桌面双击”候选，UI 线程确认后再唤醒
#define WM_APP_DRAGWAKE  (WM_APP + 5)  // 钩子转发的“拖动进入面板静置区”：面板就地弹回（不抢前台）
#define WM_APP_EDGEEWAKE (WM_APP + 6)  // 钩子转发的“光标贴上停靠边”：UI 线程确认后停靠弹出
#define WM_APP_PRELOAD   (WM_APP + 7)  // 静默驻留时逐项预热图标（wParam=下一个条目下标）
#define WM_APP_HOOKFAIL  (WM_APP + 8)  // 钩子线程装不上 WH_MOUSE_LL：UI 线程提示用户
#define TIMER_HIDE      1
#define TIMER_FADE      2
#define TIMER_DRAGSCROLL 3   // 拖放悬停网格边缘的自动滚动
#define TIMER_ICONS     4    // 缩放手势停稳后重解析图标
#define TIMER_SCROLL    5    // 滚动缓动：每拍指数逼近 g_scrollTo，收敛即停
#define TIMER_DRAGDWELL 6    // 拖放静置：按住左键在静置区停住够久才唤醒（滤掉拖选文字路过）
#define HOTKEY_ID       1
#define CAP_CLASS       L"ClaunchCapWnd"     // 热键捕获对话框类

// 时间与容差（毫秒 / 像素）：唤醒行为的一组参数，集中在这里调
#define WAKE_GRACE_MS   500    // 唤醒后光标从未进过面板时的宽限：误唤醒不会立刻隐去
#define HEARTBEAT_MS    120    // 心跳拍长（TIMER_HIDE）：隐藏/淡出/拖放判定的共同节拍
#define HIDE_DELAY_MS   30     // 光标移出多久开始淡出（心跳 HEARTBEAT_MS 一拍才是主要延迟）
#define WHEEL_ROWS      3      // 滚轮一格＝几行（格子区的滚动手感；箭头键则是一屏）
// 配置行的字符容量和 UTF-8 字节容量见配置 I/O 段。
#define FLASH_MS        1200   // 标题栏反馈消息的停留时间
#define CURSOR_SLOP     2      // 光标在窗口判定上的外扩：贴边时不“卡”在边缘
#define EDGE_TOUCH      2      // 触边唤出：光标离工作区边多近算“贴上”
#define DRAG_WAKE_DWELL_MS 350 // 拖放唤醒：按住左键在静置区停住多久才弹回面板
#define DRAG_STILL_MS   200    // 拖放唤醒：光标要静止多久才算“停在面板上”而不是拖选路过
#define EDGE_RELEASE    16     // 触边唤出：离开沿口多远才重新武装（迟滞防抖）
#define EDGE_INSET      64     // 触边唤出：沿口两端角部避让（物理像素，防误触角落）
#define DOCK_OFF        0      // 贴边停靠档位：设置页「贴边唤出」五选一与 ini Dock= 共用
#define DOCK_TOP        1
#define DOCK_LEFT       2
#define DOCK_RIGHT      3
#define DOCK_BOTTOM     4      // 下沿：与左/右同属“垂直于边的一侧贴齐”的第四种
#define DOCK_SNAP       48     // 拖动落定：松手时面板离哪条工作区边最近就贴哪条（阈值 px）

// 标题栏按钮编码与 g_hoverBtn / g_pressBtn 一致。
#define BTN_PIN         1
#define BTN_CLOSE       2
#define BTN_SET         3
#define BTN_SEARCH      4
// 两个固定入口独立于分组、格子序号，-1 仍表示无悬停。
#define GROUP_ADD_HOVER (-2)
#define GUIDE_HOVER     (-3)

// 格子缩放与图标尺寸的边界（Ctrl+滚轮的配置记忆值 40~160）
#define CELL_BASE_MIN   40
#define CELL_BASE_MAX   160
#define ICON_SIZE_MIN   12
#define ICON_SIZE_MAX   64
// 面板不透明度（百分比）。域只在这里定义一次：读配置、步进、外观对话框校验、
// 按钮可用态都走 ClampOpacity()，不再各自写 30/100
#define OPACITY_MIN     30
#define OPACITY_MAX     100

#define IDM_LAUNCH      1001
#define IDM_ADMIN       1002
#define IDM_LOC         1003
#define IDM_INS_SLOT    1004
#define IDM_DEL_SLOT    1005
#define IDM_CLR_SLOT    1006
#define IDM_PROPS       1007
#define IDM_GRP_RENAME  1008
#define IDM_GRP_DEL     1009
#define IDM_GRP_NEW     1011
#define IDM_UNDO        1012    // 撤销上一次破坏性操作（清格/删格/删组/覆盖）
#define IDM_REDO        1013    // 再推回去（只在真的撤销过之后存在）
#define IDM_ADD_FILE    1014    // 空格右键直接选文件/快捷方式
#define IDM_GRP_SORT    1015
#define IDM_EXIT        1010

// 托盘
#define TRAY_ID             1
#define WM_TRAY             (WM_APP + 2)   // 托盘回调消息
#define IDM_TRAY_SHOW       1101
#define IDM_SETTINGS        1104    // 托盘「设置...」：打开设置页
#define IDM_SWEEP           1105    // 托盘「清理失效项」：手动跑一次启动修剪的同一套判定
#define IDM_THEME_DARK      1120    // 外观预设/自定义（托盘菜单与 WM_COMMAND 共用）
#define IDM_THEME_LIGHT     1121
#define IDM_THEME_CUSTOM    1122

// 设置页控件 ID（只在本文件的设置对话框里用）
#define IDS_THEME_DARK      3001
#define IDS_THEME_LIGHT     3002
#define IDS_THEME_CUSTOM    3003
#define IDS_PIN             3010
#define IDS_AUTOSTART       3011
#define IDS_DOCK_OFF        3020
#define IDS_DOCK_TOP        3021
#define IDS_DOCK_LEFT       3022
#define IDS_DOCK_RIGHT      3023
#define IDS_DOCK_BOTTOM     3024
#define IDS_HOTKEY          3030
#define IDS_GRIDLINES       3012
#define IDS_OPACITY_DEC     3040     // 数值行：− 值 ＋（页内微调，不用记取值范围）
#define IDS_OPACITY_VAL     3041
#define IDS_OPACITY_INC     3042
#define IDS_CELL_DEC        3043
#define IDS_CELL_VAL        3044
#define IDS_CELL_INC        3045
#define IDS_ADVANCED        3050
#define IDS_WALL            3060     // 背景壁纸：选图（3061 = 清除，3062 = 透出滑杆）
#define IDS_WALL_CLEAR      3061
#define IDS_WALL_SHOW       3062

#define DLG_OK          1
#define DLG_CANCEL      2
#define DLG_RESET       3        // 「恢复默认」：只有带颜色字段的框（外观设置）才建
#define DLG_BROWSE      100      // 浏览按钮：100 + 字段序号
#define ID_EDIT_BASE    1000     // 输入框：1000 + 字段序号
// 注意：输入框与浏览按钮的 ID 段必须分开。输入框会发 EN_* 通知，
// 若与浏览按钮 ID 相同，打开对话框的瞬间就会被当成“点击浏览”而弹出文件选择框。

// 配色（暗色·分层卡片）：背景 deepest，侧栏次之，格子是浮起的小卡片。
// 分隔线压成低对比细线，常规格子靠底色差和圆角
// 与间隙分离，去掉"满屏盒子"的噪声。强调色统一驱动焦点态。
// 实际取值走 g_pal：启动时按 [Theme] 段的 Preset/颜色键合成，绘制只读变量。
typedef struct {
    COLORREF bg;       // 窗口底
    COLORREF side;     // 侧栏底
    COLORREF cell;     // 格子底
    COLORREF cellHi;   // 格子悬停底
    COLORREF line;     // 分隔线/边框
    COLORREF accent;   // 强调色：焦点环、主按钮
    COLORREF accel;    // 选中分组高亮
    COLORREF text;     // 主文字
    COLORREF dim;      // 次要文字
    COLORREF panel;    // 对话框底
    COLORREF shadow;   // 主题文件中的 Shadow 色值
    COLORREF sideSel;  // 选中分组胶囊底
    COLORREF bad;      // 失败反馈文字
    COLORREF close;    // 关闭钮悬停底
    COLORREF closePr;  // 关闭钮按下底
    COLORREF btnPr;    // 按钮按下底
} Palette;

static const Palette kPaletteDark = {
    .bg = RGB(0x24, 0x26, 0x2B), .side = RGB(0x1C, 0x1E, 0x22),
    .cell = RGB(0x31, 0x34, 0x3B), .cellHi = RGB(0x3E, 0x42, 0x4B),
    .line = RGB(0x3C, 0x3F, 0x46), .accent = RGB(0x5B, 0x9B, 0xF0),
    .accel = RGB(0x3E, 0xCF, 0x7A),      // 选中分组高亮色（与参考实现一致：绿）
    .text = RGB(0xF2, 0xF3, 0xF5), .dim = RGB(0x9A, 0x9E, 0xA7),
    .panel = RGB(0x2C, 0x2E, 0x34), .shadow = RGB(0x14, 0x15, 0x18),
    .sideSel = RGB(0x26, 0x3A, 0x30),    // 选中分组胶囊：绿调淡底（呼应 accel）
    .bad = RGB(0xF1, 0x6A, 0x5E),        // 启动失败反馈文字：亮红（暗底上可读）
    .close = RGB(0xC4, 0x2B, 0x2B), .closePr = RGB(0x9C, 0x22, 0x22),
    .btnPr = RGB(0x41, 0x44, 0x4B),
};

// 放 .data 吃现成 512B 对齐余量：省 rdata 跨页边界，表本身从不写
static Palette kPaletteLight = {
    .bg = RGB(0xF6, 0xF7, 0xF9), .side = RGB(0xEC, 0xEE, 0xF2),
    .cell = RGB(0xFF, 0xFF, 0xFF), .cellHi = RGB(0xE8, 0xEE, 0xF8),
    .line = RGB(0xD9, 0xDD, 0xE4), .accent = RGB(0x2F, 0x6F, 0xE0),
    .accel = RGB(0x2E, 0x9E, 0x5B),
    .text = RGB(0x1B, 0x1D, 0x22), .dim = RGB(0x5F, 0x66, 0x72),
    .panel = RGB(0xFF, 0xFF, 0xFF), .shadow = RGB(0xB8, 0xBE, 0xC8),
    .sideSel = RGB(0xDD, 0xEB, 0xD9),
    .bad = RGB(0xD6, 0x3C, 0x2F),
    .close = RGB(0xE8, 0x11, 0x23), .closePr = RGB(0xC5, 0x0F, 0x1F),
    .btnPr = RGB(0xDD, 0xE1, 0xE8),
};

#define THEME_DARK   0
#define THEME_LIGHT  1
#define THEME_CUSTOM 2

static Palette g_pal;               // 生效配色（启动时由预设 + [Theme] 覆盖值合成）
static int     g_theme = THEME_DARK;
static int     g_opacity = 100;     // 面板不透明度（30..100）
static BOOL    g_gridLines = TRUE;  // 已有条目的格子底色，简洁模式仅显示图标与名称
// 背景壁纸：路径来自 [Theme] Wall=，解码后常驻（设了才占内存）。
// 绘制读 g_wallBmp，空 = 走原来的主题底色
static WCHAR   g_wall[MAX_PATH];
static int     g_wallShow = 45;     // 壁纸透出 %（0..100）：越高图越清楚，45 ≈ 纱罩 140/255
static HBITMAP g_wallBmp;
static HDC     g_wallDC;            // 持有 g_wallBmp 的内存 DC：绘制时不必每次 SelectObject
static int     g_wallW, g_wallH;    // 只给等比裁切用

#define C_BG        (g_pal.bg)
#define C_SIDE      (g_pal.side)
#define C_CELL      (g_pal.cell)
#define C_CELL_HI   (g_pal.cellHi)
#define C_LINE      (g_pal.line)
#define C_ACCENT    (g_pal.accent)
#define C_ACCEL     (g_pal.accel)
#define C_TEXT      (g_pal.text)
#define C_DIM       (g_pal.dim)
#define C_PANEL     (g_pal.panel)
#define C_SIDE_SEL  (g_pal.sideSel)
#define C_BAD       (g_pal.bad)
#define C_CLOSE     (g_pal.close)
#define C_CLOSE_PR  (g_pal.closePr)
#define C_BTN_PR    (g_pal.btnPr)
#define C_ON_ACCENT RGB(255, 255, 255)   // 强调底上的前景：不随主题反色

// ---------------------------------------------------------------- 数据
// 字段按访问热度排列：绘制只碰 name/icon/group/ownIcon/iconTried（同一缓存行），
// 启动才碰 path，属性对话框/悬停才碰 args/tip——每帧少跨缓存行。
typedef struct {
    WCHAR name[48];        // 热：每格绘制
    HICON icon;            // 热：每格绘制
    int   group;           // 热：视图过滤
    BOOL  ownIcon;         // 热：图标生命周期
    BOOL  iconTried;       // 热：按需加载哨兵
    WCHAR path[MAX_PATH];  // 温：启动 / 失效清理
    WCHAR args[192];       // 冷：仅属性对话框
    WCHAR tip[96];         // 冷：仅悬停文字
} Item;

typedef struct {
    WCHAR name[48];
    int scroll;             // 组内滚位随组移动，只进内存快照
} Group;

// 快照按字节复制，编辑框容量按 WCHAR 计（含终止符）。
#define SZ_ITEM_NAME  ((int)sizeof(((Item *)0)->name))
#define SZ_ITEM_PATH  ((int)sizeof(((Item *)0)->path))
#define SZ_ITEM_ARGS  ((int)sizeof(((Item *)0)->args))
#define SZ_ITEM_TIP   ((int)sizeof(((Item *)0)->tip))
#define SZ_GROUP      ((int)sizeof(Group))
#define CCH_GROUP_NAME ACNT(((Group *)0)->name)

// 已发布的 ClaunchItem 格式。旧版本把字节数当作 WCHAR 数量，因此每个字段
// 都有额外空间。字段顺序和偏移属于剪贴板协议，不能随内存中的 Item 改变。
typedef struct {
    WCHAR name[96];
    WCHAR path[520];
    WCHAR args[384];
    WCHAR tip[192];
} ClipItem;
_Static_assert(sizeof(((ClipItem *)0)->name) >= SZ_ITEM_NAME &&
               sizeof(((ClipItem *)0)->path) >= SZ_ITEM_PATH &&
               sizeof(((ClipItem *)0)->args) >= SZ_ITEM_ARGS &&
               sizeof(((ClipItem *)0)->tip) >= SZ_ITEM_TIP,
               "ClaunchItem 必须容纳完整条目");

static Item  g_items[MAX_ITEMS];
static int   g_nItems = 0;
static Group g_groups[MAX_GROUPS];
static int  g_nGroups = 0;

// ---------------------------------------------------------------- 状态
static HINSTANCE g_inst;
static HANDLE    g_once;        // 单实例互斥体：进程生命周期持有，OnDestroy 收
static HWND      g_hwnd;
static int       g_dpi = 96;

static HFONT  g_font, g_fontT;
static HFONT  g_fontIcon;   // 标题栏图标（Segoe MDL2 Assets，缺失时显示短标签）
static UINT   g_fontGen;    // 字体重建代数：文字度量缓存按它整批失效
static UINT   g_themeGen;   // 主题/字体对象重建代数：标签贴片按它失效
static HBRUSH g_brBG, g_brSide, g_brCell, g_brCellHi, g_brLine, g_brAccent, g_brAccel, g_brPanel;
static HBRUSH g_brSideSel;           // 选中分组底色
static HPEN   g_penLine;              // 格子/卡片边框（1px C_LINE）
static HPEN   g_penAccent;            // 格子悬停/拖动焦点环（1px C_ACCENT）
static HBRUSH g_brPinOff, g_brBtnPress, g_brClose, g_brClosePr;
static HBRUSH g_brWhite;              // 强调底上的白色元素（开关旋钮/按键文字底）
static int    g_cw, g_ch;
static HDC    g_memDC;          // 离屏缓冲：WM_SIZE 释放旧缓冲，首次可见绘制时按最终尺寸创建
static HBITMAP g_memBmp;
static HRGN   g_updRgn;         // WM_PAINT 复用更新区，避免每帧建删 GDI 区域
static BOOL   g_memFresh;       // 缓冲重建后第一帧必须整窗重画
static BOOL   g_exactClip;       // 当前缓冲裁剪是复杂更新区（RectVisible 才有信息）
static const RECT *g_paintClip;  // PaintWindow 传给 PaintHit，省每格一个参数

static int  g_titleH = 34, g_sideW = 84, g_gap = 3, g_cell = 72, g_grpH = 34;   // 格子正方形
// 上行的数值是 96dpi 下的结果，启动后 ScaleMetrics() 按实际 DPI 重算；两处必须
// 一致（曾经 g_sideW 写成 104、S_(84) 算出 84：同一个宽两个来源）
// 侧栏分行几何：ScaleMetrics 随 DPI 一次算好，五个函数共用
static int  g_grpPadX, g_grpPadTop, g_grpRowGap, g_grpPadY, g_grpSelBar;
static int  g_cols = 1;    // 列数：只随窗口宽度变（WM_SIZE→UpdateCell），命中/绘制路径缓存读
static int  g_slots = 1;   // 可视格数=列×行：同出处缓存，命中/绘制/滚动钳制直接读
static int  g_gapR = 0;    // 列宽整除余数（0..列数-1）：摊进前 g_gapR 个列间隙，右边缘冲齐
static int  g_cellBase = 56;   // 格子目标宽基准：Ctrl+滚轮调节，配置持久化（UpdateCell 据此算列数）
static BOOL g_pinned = FALSE;    // 置顶：常驻不自动隐藏 + HWND_TOPMOST（原“定住”与“置顶”合并）
static int  g_dock = DOCK_OFF;   // 贴边唤出档位：钩子线程跨线程只读（同 g_dlgOpen 的对齐整型读）
static int  g_dockPos = -1;      // 沿停靠边的偏移（工作区起点起算 px，-1=居中）：拖动落定记忆，
                                 // 三档共用一个值（ponytail: 分边记忆的升级路径是 int[3] 按 g_dock-1 索引）
static BOOL g_dockDrag;          // 本次拖动确实动了窗（WM_MOVING/WM_SIZING 报过）：区分落定与纯点击
static BOOL g_needPrune;         // 静默启动把失效清理延到首次唤醒：托盘就绪不该等磁盘
static BOOL g_firstRun;          // 无配置文件：首跑给一条引导气球（可发现性）
// 唤醒快捷键（用户可配置，默认 Ctrl+Alt+K；配置行 Hotkey=<mods> <vk>）。
// mods 位：1=Shift 2=Ctrl 4=Alt。Win 组合不提供——那是系统的地盘
static UINT g_hotMods = MOD_CONTROL | MOD_ALT;
static UINT g_hotVk = 'K';
static BOOL g_hotOk = FALSE;     // 唤醒热键是否在手：占用者退出后靠唤醒时机补注册
static BOOL g_autostart = FALSE; // 开机自启：以 HKCU Run 键为准，启动时读入（不进配置）
static UINT g_clipFmt = 0;       // 私有剪贴板格式原子（Ctrl+C/V；注册失败则只用纯文本）
static BOOL g_cfgDirty = FALSE;  // 配置有待落盘：缩放等连续操作防抖，避免每格滚轮都写文件
static BOOL g_cfgWarned = FALSE; // 这连次的落盘失败已经解释过（心跳每秒重试，每拍都弹就是噪音）
static int  g_curGroup = 0;
static WCHAR g_filter[24];   // 非空时跨组搜索
static BOOL g_searchInput;   // 点击搜索进入输入状态，退格删空后数字仍用于搜索
static int  g_scroll = 0;       // 格子区滚动（像素）：布局权威值，命中/绘制直读
static int  g_scrollTo = 0;     // 滚动缓动终点：滚轮/翻页改它，TIMER_SCROLL 每拍收敛 g_scroll
static int  g_grpScroll = 0;    // 侧栏滚动（像素）


static int  g_hoverCell = -1, g_hoverGroup = -1, g_hoverBtn = 0;
static WCHAR g_hoverText[80];
static WCHAR g_flashText[80];   // 标题栏启动反馈（"已启动/启动失败: 名"）
static COLORREF g_flashColor;   // 反馈文字色：每次反馈前重设（成功绿 / 失败红 / 中性）
static ULONGLONG g_flashAt = 0;  // 反馈起始时刻；1.2s 后自然过期（0=无）。64 位时刻：无 49 天回绕

static int  g_pressCell = -1;   // 按下的格子：原地抬起=启动，拖过阈值=排序
static BOOL g_dragging;         // 已越过拖动阈值
static int  g_dropCell = -1;    // 拖动悬停的目标格（视图序号）
static BOOL g_dropIn;           // 目标在格子区内（区外释放=取消）
static int  g_dropGrp = -1;    // 落组目标（悬停的侧栏分组行；-1=不在分组上）。内部排序
                                // 拖动与外部 OLE 拖放共用：两条路径互斥（见下 g_extDrag）
static BOOL g_extDrag;          // 外部 OLE 拖放悬停中：落点高亮与内部排序同源同款，
                                // 与内部拖动互斥（OLE 拖动时光标捕获在拖放源）
static int  g_oleAutoDir;       // 拖放自动滚动方向（-1 上 +1 下，0 停）
static POINT g_oleAutoPt;       // 自动滚动期间复算落点的最后光标（屏幕坐标）
// 内部拖动（格子排序 / 分组重排）的边缘自动滚动：与 OLE 拖放共用 TIMER_DRAGSCROLL。
// 没有它，拖到第 8 行之外就只能松手重来——20 个分组时最后几组永远拖不到顶上
static int  g_dragAutoDir;      // -1 上 +1 下，0 停
static int  g_dragAutoSide;     // 1 = 侧栏分组列表（g_grpScroll），0 = 格子区（g_scroll）
static POINT g_dragAutoPt;      // 最后光标（客户端坐标）：滚动后按它复算落点
static UINT g_cfShellIdList;    // CFSTR_SHELLIDLIST 格式原子（0=注册失败：虚拟项不可收）
static int  g_pressGroup = -1;  // 按下的分组行（侧栏重排用）
static BOOL g_dragGroup;        // 分组重排中（已越过拖动阈值）
static int  g_dropGroup = -1;   // 分组重排的落点行
static POINT g_pressPt;
static BOOL g_hoverActive = FALSE;
static BOOL g_tracking = FALSE;

static ULONGLONG g_outSince = 0;
static ULONGLONG g_wakeAt = 0;
static BOOL  g_entered = FALSE;   // 唤醒后光标进过面板：进过则移出即快速隐藏，宽限不再拦
static int   g_alpha = 0, g_fadeDir = 0;

// 淡入收尾/稳态上限：不透明度设置作用于整条淡入链，淡出仍到 0
static int AlphaMax(void) { return g_opacity * 255 / 100; }
static BOOL  g_dlgOpen = FALSE;
static BOOL  g_menuOpen = FALSE;   // TrackPopupMenu 弹着（模态循环里 WM_TIMER 仍会派发：
                                   // 心跳里的 shell 调用此刻一律回避，防卡 UI）

static HHOOK g_hook = NULL;
static HANDLE g_hookH;              // 钩子专用线程：回调不再与绘制抢 UI 线程
static DWORD  g_hookTid;
static WCHAR g_ini[MAX_PATH];
static WCHAR g_exeDir[MAX_PATH];   // exe 所在目录（带尾反斜杠）：相对条目路径的解析基准
static int   g_savedX, g_savedY, g_savedW, g_savedH;
static BOOL  g_applySavedRect = FALSE;

static UINT  g_msgTaskbarCreated = 0;

typedef BOOL (WINAPI *PFN_SetProcDpiCtx)(HANDLE);
static PFN_SetProcDpiCtx pSetDpi = NULL;

#define UNREF(x) ((void)(x))

// 对话框字段描述（格子属性/重命名/新建分组共用，RunDialog 消费）。
// 定义在这里是因为新建分组（NewGroup）在条目/分组节就要用它
typedef struct {
    const WCHAR *label;
    WCHAR *buf;
    int    cch;
    int    mode;      // 0 文本 / 1 带"浏览"按钮 / 2 带"选色"按钮
} DlgField;

// ---------------------------------------------------------------- 跨段契约
// 前向声明：只保留使用点早于定义的函数。这是单编译单元里唯一允许的「反向依赖」
// 形状，所以全部集中在这一个段——想知道某个后面的段被谁提前使上，只读这里
static void NameFromPath(const WCHAR *path, WCHAR *out, int cch);   // ItemSetText 在定义之前用（有空路径就取名的兜底）
static void ReleaseMemBuffer(void);   // 双缓冲释放：隐藏即放，唤醒首绘重建
static void DropWallCache(void);      // 壁纸合成缓存释放（双缓冲/壁纸源变更时）
static void DropLabelCache(void);     // 标签贴片缓存释放（隐藏/缩放时）
static void ApplyAlpha(void);
static void InitOleDrop(HWND h);   // 延迟到首次唤醒（见定义处注释：静默态不付 COM 的钱）
static void HotkeyName(WCHAR *out, int cch);   // 唤醒快捷键的可读名（定义在 OnCreate 区）
static void ModsName(WCHAR *out, int cch, UINT mods);   // 仅修饰键部分（捕获框预览用）
static BOOL ApplyHotkey(HWND h);                  // 注册/更换唤醒快捷键（先撤后注）
static void TrayBalloon(const WCHAR *text);       // 一次性气球提示（定义在托盘区）
static void SaveConfig(void);
static void Notify(const WCHAR *text);              // 回执唯一通道：面板可见闪标题栏/隐藏走气球（UndoCmd 在它定义前用）
static void NotifyFmt(const WCHAR *fmt, ...);        // 同上，要带数字时用（容量上限）
static void AlignScrolls(void);                     // 同上：滚位（含切组备忘）一次性对齐到行边界
static BOOL FlashActive(void);                      // 反馈是否仍在屏（心跳判断过期用）
static void InvalidateBtn(int b);
static void InvalidateGroup(int gi);
static void InvalidateTitleText(void);
static void InvalidateCell(int vi);
static int  Rows(void);
static void UpdateBtnRects(void);
static void RefreshHoverView(void);   // 视图变化后重算标题栏悬停文字
static void ClearFilter(void);    // 在完整视图中插格前清过滤
static BOOL TrayAvailable(void);
static void UpdateTrayTip(void);
static void CloseSettings(void);              // 主面板收起/退出时一并关设置页
static void RefreshSettings(void);            // 外部改动状态后刷新设置页控件（缩放/主题落地也走它）
static void SetThemePreset(int preset);
static void ShowAppearanceDialog(HWND owner);  // owner 分层：设置页里再开也不能启用主窗
static void ToggleAutostart(void);
static BOOL QueryAutostart(WCHAR *pathOut, int cch);
static BOOL RunHotkeyCapture(HWND owner, UINT *mods, UINT *vk);

// ---------------------------------------------------------------- 工具
// 正数尺寸按 96 DPI 四舍五入。布局和绘制共用这段算式，避免在每个调用点展开乘除。
__declspec(noinline) static int S_(int v)
{
    return (v * g_dpi + 48) / 96;
}

// 容量取“目标数组自己的声明”，不手写数字：改一次字段尺寸，所有拷贝点跟着变
#define ACNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

// 设计 token（均过 DPI 缩放）。同一件东西只在这里写一次数值：
// 标题栏高：主窗与两个对话框共享同一行字高，之前三处各写 S_(34)
#define TITLEBAR_H   S_(34)
// 窗口外沿圆角：描边与 SetWindowRgn 的裁剪区必须同值——一边 14 一边 10 时，
// 四角那圈 1px 描边会被裁掉，看起来像没画边框
#define WIN_RADIUS   S_(14)
// 模态对话框的外沿与纵向节奏：窗口高度（RunDialog）与行/按钮位置（OnDlgCreate）
// 分在两个段里，这几个数值必须双边一致
#define DLG_PAD_TOP  S_(10)   // 标题栏下到首行的间距
#define DLG_GAP_BTN  S_(12)   // 末行到按钮行的间距
#define DLG_BTN_H    S_(27)   // 底部按钮高
#define DLG_PAD      S_(14)   // 右、下边距（内容与按钮的外沿）
#define DLG_LABEL_W  S_(100)
#define SET_PAD      S_(20)   // 设置页左右边距
#define SET_MARGIN   S_(7)    // 行内留白之外的上下边距
#define SET_BTN_H    S_(30)
#define SET_MAIN_ROWS 8       // 七项常用设置和展开按钮
#define SET_MORE_ROWS 3

// 定长宽字符拷贝：截断且必带 NUL。替代 wcsncpy_s——后者每次调用都走 CRT 的
// 参数校验分支，热路径（悬停文字、每格字段）上纯属白付
static void wcpy(WCHAR *d, int cch, const WCHAR *s)
{
    int n = cch - 1, k = 0;
    while (k < n && *s) d[k++] = *s++;
    // 截断不许切在代理对中间：留下的孤立高代理会被 WideCharToMultiByte 换成 '?'，
    // 用户的“😀项目”存盘后就静默变成“?项目”（emoji 正好卡在缓冲边界时）
    if (k == n && *s && k > 0 && d[k - 1] >= 0xD800 && d[k - 1] <= 0xDBFF) k--;
    d[k] = 0;
}

// 在剩余空间内追加，截断和代理对处理与直接拷贝一致。
static void wcat(WCHAR *d, int cch, const WCHAR *s)
{
    int n = 0;
    while (n < cch - 1 && d[n]) n++;
    wcpy(d + n, cch - n, s);
}

// 配置行的字段游走：NUL 掉分隔符、返回后半段（无分隔符返回 NULL）。
static WCHAR *SplitField(WCHAR *s)
{
    WCHAR *b = wchr_(s, L'|');
    if (!b) return NULL;
    *b = 0;
    return b + 1;
}

// 大小写不敏感的整串比较，只折叠 ASCII。替代 _wcsicmp——后者走 locale 表
//（nlsdata/lcidtoname 一整条链，几十 KB）。扩展名、路径比较和查重共用折叠规则。
static WCHAR LowW(WCHAR c)
{
    return (c >= L'A' && c <= L'Z') ? (WCHAR)(c + 32) : c;
}

static BOOL SameTextI(const WCHAR *a, const WCHAR *b)
{
    for (;; a++, b++) {
        WCHAR ca = LowW(*a), cb = LowW(*b);
        if (ca != cb) return FALSE;
        if (!ca) return TRUE;
    }
}

// ---------------------------------------------------------------- 格式化
// 全文件只需要 %s/%d/%u/%llX 四种形状，且都落在配置读写与提示文案上。自带一个
// 几十行的核替掉 libc 的 printf/scanf 整条链（cfout/cvt/input/atox + 宽字符转换
// 与 locale 数据），顺带让"写用户数据"这条路径不再经过不可控的格式解析。
// 契约：dst 恒 NUL 收尾、空间不足即截断、返回实际写入长度。
// 宽度前缀按补零处理（本文件只用 %02X 这种写法），l/h 修饰符读入即忽略。

static WCHAR *wNum(WCHAR *d, WCHAR *e, unsigned long long v, int base, int width, BOOL upper)
{
    WCHAR tmp[24];
    int n = 0;
    const WCHAR *dig = upper ? L"0123456789ABCDEF" : L"0123456789abcdef";
    do {
        tmp[n++] = dig[v % (unsigned)base];
        v /= (unsigned)base;
    } while (v);
    while (n < width && n < 24) tmp[n++] = L'0';
    while (n > 0 && d < e) *d++ = tmp[--n];
    return d;
}

static WCHAR *wStr(WCHAR *d, WCHAR *e, const WCHAR *s)
{
    while (d < e && *s) *d++ = *s++;
    return d;
}

static int wfmtv(WCHAR *dst, int cch, const WCHAR *fmt, va_list ap)
{
    WCHAR *d = dst, *e = dst + cch - 1;
    for (const WCHAR *p = fmt; *p; p++) {
        if (*p != L'%') { if (d < e) *d++ = *p; continue; }
        if (p[1] == L'%') { if (d < e) *d++ = L'%'; p++; continue; }
        p++;
        int width = 0;
        while (*p >= L'0' && *p <= L'9') width = width * 10 + (*p++ - L'0');
        while (*p == L'l' || *p == L'h') p++;
        switch (*p) {
        case L's': d = wStr(d, e, va_arg(ap, const WCHAR *)); break;
        case L'd': {
            long long v = va_arg(ap, int);
            if (v < 0) { if (d < e) *d++ = L'-'; v = -v; }
            d = wNum(d, e, (unsigned long long)v, 10, width, FALSE);
            break;
        }
        case L'u': d = wNum(d, e, va_arg(ap, unsigned), 10, width, FALSE); break;
        case L'X': d = wNum(d, e, va_arg(ap, unsigned long long), 16, width, TRUE); break;
        default:   if (d < e) *d++ = L'%';      // 不认识的转换按字面量吐回
                   if (d < e && *p) *d++ = *p;
                   break;
        }
    }
    *d = 0;
    return (int)(d - dst);
}

static int wfmt(WCHAR *dst, int cch, const WCHAR *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int n = wfmtv(dst, cch, fmt, ap);
    va_end(ap);
    return n;
}

// 十进制整数解析（等价 _wtoi：跳过前导空白与正负号，遇非数字即停）
static int wToI(const WCHAR *s)
{
    while (*s == L' ' || *s == L'\t') s++;
    BOOL neg = (*s == L'-');
    if (neg || *s == L'+') s++;
    int v = 0;
    while (*s >= L'0' && *s <= L'9') {
        int d = (int)(*s++ - L'0');
        // 超 int 就饱和：ini 里 Cell=99999999999 这类值回绕成负数再钳制，是未定义行为
        if (v > (0x7FFFFFFF - d) / 10) { v = 0x7FFFFFFF; continue; }
        v = v * 10 + d;
    }
    return neg ? -v : v;
}

// "3 70" → 两个无符号数（配置里的 Hotkey 行）。返回解析到的个数
static int wScanU2(const WCHAR *s, unsigned *a, unsigned *b)
{
    unsigned *out[2] = { a, b };
    int n = 0;
    while (n < 2) {
        while (*s == L' ' || *s == L'\t') s++;
        if (*s < L'0' || *s > L'9') break;
        unsigned v = 0;
        while (*s >= L'0' && *s <= L'9') v = v * 10 + (unsigned)(*s++ - L'0');
        *out[n++] = v;
    }
    return n;
}

// "770 333 842 631" → 四个整数（配置里的 Rect 行）。返回解析到的个数
static int wScanI4(const WCHAR *s, int *a, int *b, int *c, int *d)
{
    int *out[4] = { a, b, c, d };
    int n = 0;
    while (n < 4) {
        while (*s == L' ' || *s == L'\t') s++;
        BOOL neg = (*s == L'-');
        if (neg || *s == L'+') s++;
        if (*s < L'0' || *s > L'9') break;
        int v = 0;
        while (*s >= L'0' && *s <= L'9') {
            int dig = (int)(*s++ - L'0');
            // 与 wToI 同款饱和：ini 里 Rect=99999999999 这类值回捶成负数，
            // 而只能钳到一个荒唐的窗口尺寸（UB）
            if (v > (0x7FFFFFFF - dig) / 10) { v = 0x7FFFFFFF; continue; }
            v = v * 10 + dig;
        }
        *out[n++] = neg ? -v : v;
    }
    return n;
}

// 格子缩放基准的合法区间（配置与 Ctrl+滚轮共用同一处钳制）
static int ClampCellBase(int v)
{
    return v < CELL_BASE_MIN ? CELL_BASE_MIN : v > CELL_BASE_MAX ? CELL_BASE_MAX : v;
}

// 不透明度的唯一钳制点（与 ClampCellBase 同构）：域改了只改 OPACITY_MIN/MAX
static int ClampOpacity(int v)
{
    return v < OPACITY_MIN ? OPACITY_MIN : v > OPACITY_MAX ? OPACITY_MAX : v;
}

// 当前分组序号的唯一钳制点。合法域是 [0, g_nGroups)：越上界时夹到末组而不是
// 跳回首组——删掉末组、配置里留个越界号，用户看到的都应该还是“原来那片”
static int ClampGroup(int v)
{
    if (g_nGroups <= 0) return 0;
    return v < 0 ? 0 : v >= g_nGroups ? g_nGroups - 1 : v;
}


// 快捷键的合法域：唯一实现，配置读取（LoadConfig）与捕获框（CapProc）共用。
// 必须含 Ctrl/Alt 之一——裸字母会被别的程序吃掉；键本身不能是修饰键，
// 否则 RegisterHotKey 必失败，表现为“按了唤不醒”
static BOOL IsModVk(UINT vk)
{
    return vk == VK_CONTROL || vk == VK_MENU || vk == VK_SHIFT ||
           vk == VK_LWIN || vk == VK_RWIN || vk == VK_CAPITAL;
}

static BOOL HotkeyOk(UINT mods, UINT vk)
{
    return (mods & (MOD_CONTROL | MOD_ALT)) != 0 &&
           (mods & ~(MOD_CONTROL | MOD_ALT | MOD_SHIFT)) == 0 &&
           vk > 0 && vk <= 0xFF && !IsModVk(vk);
}

// 「注册得上」不等于「能给用户注」。单一修饰键 + 单键的全世界都在用的组合，一旦成了
// 全局热键，系统会把它从**所有**程序手里抽走：复制突然没反应、标签关不掉、窗口关
// 不掉——而面板还藏在托盘里，用户根本想不到是启动器干的。双修饰组合（含默认的
// Ctrl+Alt+K）撞不上这些单修饰惯例，一律放行。
// 只收录确实会造成这种事的：Ctrl+字母/数字（编辑与标签页）、Alt+空格/回车/F4
// （窗口菜单/属性/关闭）。它拦手误，不是安全边界。
static BOOL HotkeyRisky(UINT mods, UINT vk)
{
    if (mods == MOD_CONTROL) {
        if (vk >= '0' && vk <= '9') return TRUE;          // 切标签页
        return vk >= 'A' && vk <= 'Z' && wrchr_(L"ACEFNOPRSTVWXYZ", (WCHAR)vk);
    }
    if (mods == MOD_ALT)
        return vk == VK_SPACE || vk == VK_RETURN || vk == VK_F4;
    return FALSE;
}
// 图标尺寸随缩放等级走：加载（EnsureIcon）与绘制（PaintGrid）共用同一公式，
// 保证拿到的图标就是绘制尺寸，不重采样；只跟 g_cellBase 走而不跟 g_cell 走，
// 窗口缩放时图标尺寸不变，不会引发重新加载
static int IconSize(void)
{
    int v = S_(g_cellBase) * 3 / 7;
    return v < ICON_SIZE_MIN ? ICON_SIZE_MIN : v > ICON_SIZE_MAX ? ICON_SIZE_MAX : v;
}

// 字段转义表：'|' 分字段、'%' 引导转义，两者都要编码才能原样往返。
// CR/LF 也得转：一字段一行是这个格式唯一的硬约束，写侧不自己守就是“条目被拆两行”，
// 后半截成孤儿行被下次落盘抹掉。剪贴板粘一列路径就是这种输入
// 放 .data 吃现成 512B 对齐余量：省一次性 rdata 边界，表本身从不写
static struct { WCHAR ch; WCHAR code[4]; } kEsc[] = {
    { L'|', L"%7C" },
    { L'%', L"%25" },
    { L'\r', L"%0D" },
    { L'\n', L"%0A" },
};

// 编码进 dst（cch 装不下就截断，不越界）；返回 dst，便于直接塞进 FmtLine
static const WCHAR *EscField(WCHAR *dst, int cch, const WCHAR *src)
{
    int o = 0;
    for (const WCHAR *p = src; *p; p++) {
        const WCHAR *rep = NULL;
        for (unsigned i = 0; i < ACNT(kEsc); i++) if (kEsc[i].ch == *p) rep = kEsc[i].code;
        int n = rep ? 3 : 1;
        if (o + n + 1 > cch) break;
        if (rep) { for (int j = 0; j < 3; j++) dst[o++] = rep[j]; }
        else dst[o++] = *p;
    }
    dst[o] = 0;
    return dst;
}

// 就地解码（EscField 的反函数）：表外写法（旧配置里的裸 %）原样留着
static void UnescField(WCHAR *s)
{
    WCHAR *d = s;
    for (const WCHAR *p = s; *p; p++) {
        BOOL hit = FALSE;
        if (*p == L'%')
            for (unsigned i = 0; i < ACNT(kEsc); i++)
                if (p[1] == kEsc[i].code[1] && p[2] == kEsc[i].code[2]) {
                    *d++ = kEsc[i].ch;
                    p += 2;
                    hit = TRUE;
                    break;
                }
        if (!hit) *d++ = *p;
    }
    *d = 0;
}

// 大小写不敏感子串查找（ASCII 折叠大小写，CJK 原样比较。不引 shlwapi 的 StrStrIW，
// 名称≤47 字符，但路径可以更长。先筛首字符，仅在候选位置比较其余部分。
static int FindTextI(const WCHAR *hay, const WCHAR *needle)
{
    WCHAR first = LowW(needle[0]);
    if (!first) return 0;
    for (const WCHAR *p = hay; *p; ++p) {
        if (LowW(*p) != first) continue;
        const WCHAR *a = p + 1, *b = needle + 1;
        while (*b && LowW(*a) == LowW(*b)) { ++a; ++b; }
        if (!*b) return (int)(p - hay);
    }
    return -1;
}

static BOOL IsSepW(WCHAR c)
{
    return c == L' ' || c == L'\t' || c == L'(' || c == L')' || c == L'-' ||
           c == L'_' || c == L'.' || c == L'[' || c == L']' || c == L'（' ||
           c == L'）' || c == L'【' || c == L'】' || c == L'·' || c == L'—' ||
           c == L',' || c == L'，';
}

// ---------------------------------------------------------------- 拼音首字母
// 汉字表按拼音首字母分组，组内按码点升序存增量：1 字节直存 1..250，0xFB 后接 1 字节存 251..506，
// 0xFC 后接 2 字节小端存更大增量，0xFD 换下一组（首字母 a..z 依次）。可读表在下方注释里，
// 不参与编译；改表后跑 tools/genpinyin.ps1 -Write，tests 会跑 -Check 校验两者一致。
// 首次查询时建立直接索引，重复字沿用首次收录的读音。
static const unsigned char PINYIN_PACKED[] = {
    0xFC, 0x00, 0x00, 0xFC, 0xCB, 0x02, 0x8A, 0xFC, 0x44, 0x04, 0xFB, 0x34, 0xFC, 0x56, 0x04, 0x1F, 0xFC, 0xDF, 0x00, 0x95, 0xFB, 0xB6, 0xFC, 0xE5,
    0x01, 0xFC, 0x0E, 0x04, 0xFC, 0xC2, 0x03, 0x9F, 0xFC, 0xB4, 0x0A, 0xFC, 0x08, 0x0F, 0xFD, 0x0E, 0x0C, 0xFB, 0x1B, 0x05, 0x8B, 0x1E, 0x30, 0x80,
    0xDE, 0x0A, 0x3B, 0x7B, 0x3A, 0x39, 0x25, 0x42, 0x12, 0x33, 0x07, 0x09, 0x7E, 0x4F, 0xFC, 0x3B, 0x01, 0xC4, 0xE6, 0x4D, 0xFC, 0x4E, 0x00, 0x21,
    0xFB, 0x70, 0xCB, 0x0D, 0x02, 0x2B, 0x48, 0xF4, 0x12, 0x49, 0xED, 0xFB, 0x94, 0x11, 0x1C, 0x1C, 0x1B, 0x0C, 0x1B, 0x08, 0x08, 0x0C, 0x6D, 0xBA,
    0x1D, 0x1A, 0x67, 0xE4, 0xFB, 0x28, 0x78, 0x43, 0x10, 0x45, 0x0B, 0x38, 0xFB, 0x9A, 0xFB, 0xCE, 0x6F, 0x01, 0xFB, 0x12, 0xFC, 0x0B, 0x00, 0xFC,
    0x55, 0x01, 0x10, 0xFB, 0x78, 0x32, 0xF6, 0xC1, 0x21, 0xB8, 0x01, 0xFC, 0x18, 0x00, 0xFC, 0x88, 0x00, 0x14, 0xFC, 0xAE, 0x01, 0x26, 0x1F, 0x4C,
    0xFB, 0x6F, 0x12, 0xA2, 0x42, 0x6A, 0xFC, 0x5D, 0x01, 0xFC, 0xE6, 0x00, 0x03, 0x43, 0xFC, 0x77, 0x02, 0x08, 0xFC, 0x68, 0x00, 0x17, 0x09, 0x01,
    0x10, 0x83, 0x11, 0x32, 0x69, 0x31, 0xFC, 0xD9, 0x02, 0xFB, 0x11, 0x7D, 0x37, 0xD4, 0xF0, 0x0B, 0xF7, 0xFC, 0xCD, 0x02, 0xFD, 0x12, 0x0A, 0x17,
    0x26, 0x4F, 0x20, 0x07, 0x52, 0x87, 0x1C, 0xBC, 0x29, 0x04, 0x99, 0x47, 0x26, 0x48, 0x21, 0x02, 0x1D, 0xDF, 0x69, 0x26, 0x1A, 0x07, 0x3A, 0x32,
    0x04, 0x0F, 0xE9, 0xFC, 0x0E, 0x00, 0x48, 0x4C, 0xFB, 0x3B, 0xFC, 0x59, 0x00, 0x87, 0x19, 0x20, 0x22, 0x08, 0x52, 0x73, 0xD6, 0x11, 0x4A, 0x52,
    0xDF, 0x12, 0xFB, 0x72, 0x01, 0x18, 0x47, 0xC8, 0x23, 0x1A, 0x22, 0x10, 0x05, 0x39, 0x09, 0x3B, 0xD1, 0xBF, 0x13, 0x29, 0x19, 0x78, 0xC7, 0xF8,
    0x33, 0x01, 0x94, 0x0F, 0xFC, 0x32, 0x01, 0x43, 0x27, 0xD5, 0x29, 0xC2, 0xFC, 0x28, 0x00, 0xFB, 0x16, 0x0B, 0x08, 0xFC, 0x8F, 0x00, 0xFC, 0x2E,
    0x00, 0x69, 0xFC, 0x97, 0x00, 0x81, 0xFB, 0x34, 0x1B, 0x15, 0x5F, 0x18, 0x05, 0xBA, 0x23, 0xFB, 0x23, 0xFC, 0x1D, 0x00, 0x49, 0x28, 0xA5, 0x1B,
    0x5B, 0xCB, 0xE7, 0x44, 0x08, 0x94, 0x69, 0x13, 0x93, 0xFB, 0xF8, 0x9C, 0x2A, 0xFB, 0x92, 0x9F, 0xFB, 0x2A, 0xFB, 0xEC, 0x0D, 0xFB, 0x4D, 0x42,
    0x1D, 0x04, 0xA4, 0x44, 0xF9, 0x79, 0xFB, 0xB1, 0x3C, 0x06, 0xFC, 0x2A, 0x01, 0x27, 0x0B, 0x5B, 0x70, 0x59, 0x1C, 0xFC, 0x45, 0x00, 0x6C, 0xFC,
    0x74, 0x04, 0xFD, 0x02, 0x1B, 0x06, 0x17, 0xAA, 0x63, 0x08, 0xC4, 0xFB, 0x4D, 0x1E, 0x34, 0x0F, 0x38, 0x0D, 0x30, 0x78, 0xAD, 0x8B, 0x0E, 0x1C,
    0x1E, 0x1E, 0xFC, 0xEF, 0x00, 0x7B, 0x5B, 0x0F, 0x0F, 0x11, 0xE5, 0x0D, 0x13, 0xFC, 0x65, 0x00, 0x5F, 0x03, 0x9F, 0xFB, 0x87, 0x09, 0x6F, 0x02,
    0x0F, 0x79, 0x1A, 0x1A, 0x32, 0x12, 0x20, 0x69, 0x9C, 0xFB, 0x0B, 0x72, 0x1F, 0x43, 0x1F, 0x10, 0x5C, 0xFB, 0x11, 0xFB, 0x24, 0x4B, 0x16, 0x39,
    0xFB, 0x54, 0x27, 0xAF, 0x58, 0xFC, 0x1B, 0x01, 0x3C, 0x0A, 0x13, 0xFB, 0x51, 0xC3, 0x40, 0xD3, 0xFB, 0x80, 0x4A, 0xFB, 0x85, 0xB3, 0xFC, 0x4E,
    0x00, 0xFB, 0x4B, 0x09, 0x53, 0x18, 0x0F, 0x65, 0x8A, 0xFC, 0x53, 0x00, 0xB4, 0x2C, 0x11, 0x1D, 0x0B, 0xFC, 0xBF, 0x01, 0xFB, 0x91, 0x2C, 0xFB,
    0x74, 0xFB, 0x31, 0xFC, 0x6F, 0x01, 0xAB, 0xFB, 0x1A, 0xFC, 0x1C, 0x01, 0x3C, 0x1D, 0x08, 0x43, 0xF1, 0x15, 0x80, 0x7C, 0x2A, 0x40, 0xFB, 0x11,
    0x54, 0x05, 0x3C, 0xAA, 0xFC, 0x91, 0x01, 0x0A, 0xFB, 0x91, 0x42, 0x74, 0xFB, 0xA6, 0x09, 0x21, 0xFD, 0x8D, 0xFC, 0xB8, 0x00, 0xFC, 0xDA, 0x08,
    0xFC, 0x5A, 0x02, 0xFC, 0xA8, 0x1D, 0x27, 0xFC, 0xD0, 0x04, 0xFC, 0xA4, 0x0F, 0xD8, 0xFC, 0xD5, 0x02, 0xFD, 0x31, 0x1F, 0x89, 0x25, 0x12, 0x01,
    0x4B, 0xFB, 0x2F, 0xFB, 0x61, 0x03, 0x22, 0x69, 0xFB, 0x63, 0x04, 0x55, 0xFC, 0x3E, 0x01, 0xFB, 0xB3, 0x1E, 0x1E, 0x02, 0x3C, 0xFB, 0xF3, 0x57,
    0x35, 0xEF, 0xFB, 0x1B, 0x3F, 0x5A, 0xFC, 0x8A, 0x00, 0xFB, 0x57, 0x24, 0xFC, 0xA9, 0x00, 0xFB, 0xD4, 0xFC, 0xB0, 0x03, 0x1D, 0x06, 0x93, 0xFC,
    0x7D, 0x01, 0xFB, 0x55, 0x79, 0xFC, 0xC0, 0x00, 0x45, 0xFC, 0xE5, 0x01, 0xFB, 0x9C, 0xFB, 0x68, 0x21, 0xFB, 0x9C, 0x76, 0x03, 0x63, 0x3D, 0xA1,
    0xA9, 0x01, 0xAB, 0x29, 0xFB, 0x38, 0x57, 0xEF, 0xFC, 0x15, 0x01, 0xFC, 0x89, 0x00, 0xFC, 0x3E, 0x00, 0xFB, 0x65, 0x0A, 0x10, 0x12, 0xFC, 0x3F,
    0x00, 0x0B, 0x44, 0x4E, 0xFC, 0xEE, 0x02, 0xF5, 0x44, 0xFB, 0x1F, 0xFB, 0x75, 0x10, 0x8F, 0xFD, 0x2B, 0x2C, 0xDA, 0x6B, 0xFB, 0xB3, 0x23, 0x05,
    0x02, 0x15, 0x18, 0x7A, 0x14, 0x44, 0x2D, 0x5F, 0xE6, 0x20, 0x46, 0x9B, 0xFC, 0x1A, 0x00, 0x03, 0xFC, 0x27, 0x00, 0xB2, 0xFB, 0x98, 0x34, 0x13,
    0xEC, 0xFB, 0x53, 0x8D, 0x0D, 0x94, 0x3F, 0xD8, 0x43, 0x82, 0x30, 0xFB, 0xB6, 0x32, 0xFB, 0x21, 0xFB, 0x20, 0x02, 0x0A, 0x1D, 0xFB, 0x97, 0x52,
    0x1A, 0x24, 0x18, 0x9D, 0x03, 0x91, 0xB5, 0xFB, 0xCF, 0xFB, 0x58, 0xFB, 0x95, 0xAB, 0xFB, 0x77, 0xFC, 0x95, 0x02, 0x3C, 0xFB, 0xC3, 0xFB, 0x74,
    0xFB, 0xFF, 0xFB, 0x67, 0xFB, 0x39, 0xFB, 0xE2, 0x27, 0x5F, 0x18, 0xFB, 0x52, 0x04, 0x52, 0xFC, 0xD9, 0x00, 0xFC, 0x00, 0x04, 0x02, 0xFC, 0x26,
    0x00, 0x52, 0xEA, 0x0C, 0x02, 0x06, 0x41, 0x69, 0xFB, 0xED, 0xFC, 0xE0, 0x02, 0x07, 0x5C, 0xFB, 0x01, 0x93, 0xFB, 0xEF, 0xFB, 0x0D, 0xFB, 0x27,
    0x30, 0x64, 0xFC, 0x06, 0x01, 0xD6, 0x8C, 0xFD, 0x4F, 0x44, 0x87, 0x01, 0x3B, 0xC4, 0xFB, 0xFE, 0xFB, 0x09, 0x38, 0x4C, 0x5D, 0x11, 0x06, 0x1D,
    0x11, 0x40, 0x10, 0x38, 0x04, 0x0F, 0x4D, 0x66, 0x13, 0xFB, 0x46, 0x71, 0xFB, 0xAC, 0x87, 0xDD, 0xFB, 0x14, 0x4A, 0x1F, 0xFC, 0xBB, 0x01, 0x75,
    0x03, 0x52, 0x10, 0x06, 0x2C, 0x0F, 0x3D, 0x6C, 0x1B, 0x57, 0x58, 0x8E, 0x81, 0x3D, 0xFB, 0x5F, 0xFB, 0x3A, 0x1E, 0x34, 0xFB, 0xFA, 0xFB, 0xF7,
    0xF8, 0x9F, 0x2A, 0x5C, 0x02, 0x0E, 0x5C, 0x77, 0x11, 0x16, 0x18, 0x0E, 0x77, 0x09, 0x5F, 0x7B, 0xFB, 0x9F, 0x05, 0x68, 0x74, 0xFB, 0x89, 0x64,
    0x7B, 0xFB, 0x91, 0xFB, 0x51, 0x4B, 0xFC, 0xAB, 0x00, 0x46, 0xFC, 0x11, 0x01, 0xFB, 0xDD, 0x36, 0x3B, 0xFB, 0xD3, 0xFB, 0xD5, 0xA1, 0xFC, 0x01,
    0x01, 0x2B, 0xFB, 0xED, 0xFC, 0x81, 0x01, 0x31, 0x33, 0x29, 0xBD, 0x13, 0x05, 0xFC, 0x36, 0x00, 0x19, 0xFC, 0xBE, 0x09, 0xFC, 0x87, 0x01, 0x0D,
    0xFD, 0xFD, 0x3F, 0x07, 0x18, 0x38, 0x0F, 0x21, 0x31, 0x01, 0x7C, 0x57, 0x27, 0x2E, 0x07, 0x21, 0x1E, 0x90, 0x82, 0x05, 0x1F, 0x18, 0x0D, 0x0F,
    0x11, 0x1B, 0x56, 0x16, 0x03, 0x36, 0x12, 0x6E, 0x53, 0x04, 0x53, 0x1B, 0x06, 0x1E, 0x12, 0xFB, 0xF3, 0xFB, 0x43, 0x13, 0xA0, 0x89, 0xB6, 0x1D,
    0x86, 0x2B, 0xBA, 0xF5, 0x0C, 0x02, 0x42, 0x10, 0x1B, 0x0C, 0x03, 0x05, 0x05, 0xD1, 0xCD, 0x09, 0xFB, 0x0E, 0xFB, 0x30, 0xC2, 0xFB, 0x48, 0xA8,
    0xA5, 0x21, 0x0D, 0x45, 0x03, 0x18, 0xFB, 0x51, 0x08, 0x13, 0x76, 0x05, 0x8F, 0xC4, 0x36, 0x11, 0x35, 0xFB, 0x0F, 0x52, 0xFC, 0x6F, 0x00, 0xE3,
    0xA2, 0x24, 0x21, 0x08, 0xC2, 0xFB, 0xB5, 0xFB, 0x6B, 0xFC, 0x11, 0x02, 0x1A, 0x3A, 0x38, 0xC8, 0x4B, 0xFC, 0x23, 0x01, 0x87, 0x68, 0x01, 0x0E,
    0x93, 0x2D, 0xA0, 0x71, 0x69, 0xFB, 0x7E, 0x07, 0x28, 0x04, 0x0A, 0x0A, 0x02, 0x4B, 0xFB, 0x2B, 0x32, 0x1D, 0x4D, 0x14, 0x10, 0xEB, 0x2B, 0x40,
    0x12, 0xFC, 0xDA, 0x03, 0xFB, 0x6F, 0x08, 0x09, 0x11, 0xFB, 0x88, 0x3B, 0x0F, 0x02, 0xFC, 0x30, 0x00, 0x18, 0xFB, 0x8F, 0x04, 0x0E, 0x40, 0x0A,
    0xEF, 0x88, 0x1F, 0x60, 0xA3, 0xFC, 0xB7, 0x00, 0x08, 0x2E, 0x98, 0x42, 0x17, 0x79, 0x93, 0xFC, 0x26, 0x00, 0xFB, 0x09, 0x06, 0xFC, 0xA2, 0x01,
    0xFD, 0x90, 0xFC, 0xC1, 0x00, 0x6A, 0x3A, 0x1B, 0x31, 0xFB, 0xAD, 0x06, 0x06, 0xC4, 0xFC, 0x42, 0x00, 0x61, 0x06, 0x4F, 0x08, 0x7C, 0xC9, 0x45,
    0xFC, 0x21, 0x00, 0x4E, 0x1B, 0xFC, 0xDB, 0x00, 0x24, 0x49, 0xEB, 0x65, 0x23, 0xB4, 0x41, 0x0F, 0xE4, 0x08, 0x06, 0x2E, 0x77, 0x38, 0x61, 0xFC,
    0x64, 0x00, 0xFC, 0x45, 0x00, 0xAF, 0xFC, 0x4E, 0x00, 0xFC, 0xFB, 0x00, 0x4F, 0xFC, 0x17, 0x00, 0x4F, 0xFB, 0xE3, 0xFC, 0x4E, 0x02, 0xF4, 0x0E,
    0xFB, 0xC9, 0xA9, 0xFC, 0x8E, 0x03, 0xAC, 0xFC, 0x3C, 0x00, 0xFB, 0x94, 0xFC, 0x74, 0x02, 0xFC, 0x1F, 0x01, 0xFB, 0xEF, 0xFC, 0x94, 0x01, 0xFC,
    0xA2, 0x02, 0xFB, 0x51, 0xFB, 0x3C, 0xFD, 0x25, 0x10, 0x3D, 0x15, 0x28, 0x36, 0x42, 0x65, 0xFB, 0xE7, 0x03, 0x47, 0x12, 0x03, 0x0F, 0x3C, 0x01,
    0x11, 0x72, 0x08, 0x0E, 0x02, 0xC2, 0x11, 0x03, 0x0F, 0x85, 0xFB, 0x4E, 0xFC, 0x04, 0x05, 0x48, 0xFB, 0x70, 0xB1, 0x01, 0x8B, 0x36, 0x91, 0x2F,
    0xFB, 0x8C, 0xCF, 0x28, 0x1D, 0x78, 0x42, 0x62, 0xA7, 0xF0, 0x2C, 0xFB, 0x57, 0x37, 0x17, 0x32, 0x5C, 0x1C, 0x72, 0x27, 0xD4, 0xFC, 0x73, 0x01,
    0x31, 0x26, 0x0E, 0x1B, 0x33, 0x2E, 0xD1, 0x49, 0x2A, 0xFB, 0x6B, 0x14, 0x33, 0x06, 0x06, 0xFB, 0x9F, 0x1F, 0x7B, 0x12, 0x79, 0x2B, 0x54, 0x2D,
    0x50, 0xD6, 0x0C, 0x32, 0xFC, 0x38, 0x01, 0x72, 0x7F, 0xFB, 0x15, 0x71, 0xB2, 0x8D, 0x17, 0x1C, 0x81, 0xFB, 0x99, 0x3C, 0x58, 0xAA, 0x49, 0x01,
    0x09, 0xE4, 0x12, 0xFB, 0x2A, 0x37, 0xFB, 0x10, 0x01, 0x6B, 0x20, 0xA0, 0xA1, 0xD3, 0xD0, 0x99, 0xFB, 0x0D, 0x36, 0xD0, 0xFB, 0xF7, 0x4B, 0xFB,
    0x56, 0x99, 0xFB, 0x84, 0x18, 0x1D, 0x1A, 0x21, 0xDD, 0x13, 0xFB, 0x03, 0x03, 0xFC, 0xF9, 0x00, 0xAD, 0xD6, 0x70, 0x40, 0x01, 0x3B, 0xFB, 0x59,
    0xFB, 0xF3, 0x12, 0xFC, 0x00, 0x00, 0x5D, 0xFB, 0xA6, 0xFB, 0x0A, 0x15, 0xFD, 0x49, 0x28, 0x39, 0x43, 0xFC, 0x66, 0x00, 0x45, 0xFB, 0x3C, 0x8D,
    0xB7, 0x0A, 0x66, 0xFC, 0x1B, 0x02, 0x15, 0xE0, 0x11, 0xF9, 0xFB, 0x39, 0xFC, 0x7C, 0x00, 0x18, 0x44, 0x8C, 0xB4, 0xFB, 0x81, 0x0D, 0xFB, 0x5C,
    0xFB, 0x1B, 0x9A, 0xE6, 0xBF, 0xFB, 0x1F, 0x03, 0x6F, 0xEB, 0x21, 0x23, 0xFB, 0x5D, 0xFB, 0xB1, 0x02, 0x0C, 0x36, 0x90, 0xFC, 0x8F, 0x00, 0xFB,
    0x47, 0xF7, 0xFB, 0x08, 0xB4, 0x10, 0x80, 0xFC, 0x39, 0x01, 0x0F, 0x04, 0x17, 0x17, 0xBB, 0x26, 0xE7, 0xEA, 0x06, 0xFC, 0xA0, 0x00, 0xFC, 0x87,
    0x00, 0x99, 0xFB, 0x80, 0x93, 0xF6, 0x45, 0xD4, 0x12, 0x4F, 0x8D, 0x7A, 0xFB, 0x03, 0xDD, 0x2E, 0xFC, 0xF4, 0x02, 0x11, 0x70, 0xAC, 0xFC, 0x95,
    0x00, 0x2F, 0xFC, 0xF6, 0x03, 0x0F, 0xFB, 0x17, 0x59, 0xFC, 0x0F, 0x01, 0x16, 0xD2, 0xFC, 0xD4, 0x00, 0x83, 0x15, 0x1D, 0xFD, 0xFB, 0x66, 0xFC,
    0x2A, 0x00, 0x17, 0x41, 0xCD, 0x95, 0x18, 0xFB, 0x10, 0x84, 0x04, 0xFB, 0xE5, 0xFC, 0xAE, 0x00, 0x01, 0x02, 0xA2, 0xD1, 0x98, 0xBB, 0x03, 0xFC,
    0x3A, 0x00, 0x90, 0xF1, 0x1D, 0x96, 0xFB, 0xCA, 0x72, 0x20, 0x21, 0x0A, 0x25, 0xFC, 0x4C, 0x01, 0xFC, 0x54, 0x04, 0x6E, 0xFC, 0x0D, 0x03, 0xFC,
    0xE1, 0x00, 0xFC, 0x81, 0x07, 0x0A, 0xFB, 0x58, 0xED, 0x14, 0x6A, 0xFC, 0x84, 0x08, 0xFC, 0xAE, 0x02, 0xDC, 0xFC, 0x7F, 0x02, 0xC5, 0xFC, 0x66,
    0x05, 0xFD, 0xFC, 0x2D, 0x1B, 0xFC, 0x03, 0x31, 0xFD, 0x53, 0x01, 0x73, 0xA3, 0xE6, 0xFB, 0xA3, 0x37, 0x64, 0xB1, 0xA2, 0xE6, 0xF6, 0xFC, 0x47,
    0x00, 0xFC, 0x52, 0x00, 0xFC, 0x00, 0x00, 0x0E, 0xFC, 0x29, 0x00, 0xFB, 0xA7, 0xFC, 0x41, 0x00, 0x28, 0x22, 0x10, 0x22, 0x9A, 0x2B, 0xFB, 0x73,
    0xFB, 0x73, 0x9D, 0x29, 0xFB, 0xAB, 0xFC, 0x0C, 0x02, 0x1B, 0x42, 0xFB, 0xC9, 0xFB, 0xB1, 0xFB, 0xA3, 0xFC, 0xAF, 0x00, 0xBC, 0xFB, 0x01, 0x18,
    0x12, 0xFB, 0x61, 0x7C, 0xFC, 0x1C, 0x01, 0xFC, 0x96, 0x02, 0x7E, 0xFC, 0x28, 0x00, 0xFB, 0x6D, 0x8B, 0xFC, 0xA6, 0x01, 0xFC, 0x3C, 0x01, 0x6D,
    0xFB, 0x28, 0x60, 0x1D, 0xFC, 0x1F, 0x00, 0xFB, 0x67, 0xFC, 0xB2, 0x01, 0xFB, 0x75, 0xFC, 0x73, 0x00, 0xFB, 0xC4, 0xAD, 0xFC, 0x10, 0x01, 0xFD,
    0x04, 0x15, 0x46, 0x54, 0x4F, 0xA7, 0x0D, 0x89, 0xFB, 0x2F, 0x9F, 0x46, 0x50, 0x47, 0x56, 0x09, 0x31, 0x47, 0x1B, 0x59, 0x2C, 0xFC, 0x12, 0x00,
    0xA0, 0xFC, 0xB8, 0x00, 0x7B, 0xFC, 0x17, 0x00, 0x3A, 0xFB, 0x6A, 0x9F, 0x7D, 0x37, 0xFB, 0x3B, 0x55, 0xFB, 0xE2, 0x51, 0x9D, 0xFB, 0x43, 0xA4,
    0x65, 0x9D, 0x7E, 0x2D, 0x24, 0x67, 0x6C, 0x4F, 0x66, 0xFC, 0x5A, 0x00, 0x1A, 0xDA, 0x2E, 0x3B, 0x4C, 0x74, 0x08, 0xC0, 0xFB, 0x06, 0x56, 0xFC,
    0x1E, 0x01, 0x37, 0xFB, 0x5C, 0xFC, 0x70, 0x02, 0xFB, 0x62, 0x1B, 0x91, 0x0C, 0xFB, 0x00, 0xFC, 0xC1, 0x01, 0x6A, 0xFB, 0xB5, 0xFC, 0xEC, 0x03,
    0xFC, 0xC1, 0x02, 0x2F, 0xFB, 0x56, 0x14, 0x18, 0xFB, 0xDD, 0x46, 0x03, 0x9F, 0xFC, 0x53, 0x02, 0x14, 0xFC, 0x00, 0x00, 0x92, 0xFB, 0x2A, 0xFB,
    0xFF, 0x20, 0xFC, 0xC4, 0x02, 0xFD, 0x74, 0x47, 0x07, 0x0C, 0x2E, 0xFC, 0x1C, 0x00, 0x53, 0x9E, 0xFC, 0x84, 0x05, 0xFC, 0x3C, 0x00, 0xFC, 0x7D,
    0x01, 0x9C, 0xFC, 0x8C, 0x00, 0x1C, 0xFC, 0xAD, 0x00, 0xCD, 0xFB, 0xF3, 0x01, 0xFC, 0xD7, 0x03, 0xFC, 0x4C, 0x01, 0x49, 0x8D, 0xFC, 0xA0, 0x00,
    0xFC, 0x79, 0x08, 0xFB, 0xBC, 0xFC, 0x61, 0x00, 0x7E, 0xFC, 0x2F, 0x02, 0xFC, 0x1C, 0x02, 0x05, 0xFC, 0xCB, 0x01, 0x42, 0xFC, 0x64, 0x03, 0xE0,
    0xFC, 0x8B, 0x01, 0xFD, 0x0A, 0x01, 0x0C, 0x07, 0x0A, 0x3F, 0x25, 0x93, 0x06, 0x14, 0x04, 0x43, 0x0E, 0x4A, 0xE4, 0xC2, 0xA3, 0x49, 0x56, 0x82,
    0x06, 0x5F, 0x26, 0x0B, 0x1B, 0x06, 0xF0, 0x5E, 0x3E, 0xFB, 0x5C, 0x48, 0xFB, 0x33, 0x0D, 0x8D, 0x05, 0x41, 0x9A, 0xAB, 0x4C, 0x97, 0x2F, 0x16,
    0x03, 0x03, 0x1B, 0x3B, 0x05, 0x05, 0x0D, 0x09, 0x1E, 0x26, 0x13, 0x10, 0xFB, 0x86, 0x03, 0x03, 0xFC, 0x1A, 0x00, 0xFC, 0x28, 0x00, 0x07, 0x04,
    0x20, 0x93, 0x50, 0x11, 0xBD, 0x76, 0xA4, 0x2D, 0x0D, 0x86, 0x39, 0x23, 0xDD, 0x11, 0x3E, 0x93, 0x40, 0x62, 0x3B, 0xFC, 0x92, 0x00, 0x94, 0x25,
    0x54, 0x11, 0xFB, 0x5D, 0x26, 0x68, 0xFC, 0x6D, 0x00, 0xB8, 0xFC, 0x80, 0x01, 0x05, 0x14, 0x5C, 0x97, 0xB5, 0x86, 0x4B, 0x47, 0x62, 0xE5, 0x04,
    0x20, 0x63, 0x4D, 0x49, 0x7F, 0x35, 0x50, 0x3C, 0xFB, 0x8E, 0x02, 0xFB, 0x94, 0x1C, 0x26, 0x36, 0xFB, 0x14, 0x4B, 0x03, 0x38, 0x1E, 0xFB, 0x36,
    0x05, 0x46, 0x1A, 0x5D, 0xFB, 0x5E, 0xFB, 0x09, 0xFB, 0x56, 0x03, 0x47, 0xFC, 0x04, 0x01, 0xFB, 0xFD, 0x08, 0x03, 0x0C, 0x02, 0x1D, 0x01, 0x0C,
    0xFB, 0x53, 0x0C, 0xFB, 0x55, 0xE8, 0x6E, 0x01, 0x1B, 0x02, 0xFB, 0x5E, 0x52, 0xFC, 0x3C, 0x01, 0xE9, 0x6B, 0x3A, 0xFB, 0xF0, 0x65, 0x91, 0x02,
    0x24, 0xE0, 0xFC, 0xAF, 0x02, 0xFD, 0xAE, 0x29, 0x7D, 0xFB, 0x0E, 0xF8, 0xEF, 0xFB, 0x47, 0x6B, 0x09, 0x13, 0x04, 0x0E, 0x0E, 0xE4, 0xFB, 0xD7,
    0x1C, 0x21, 0x3C, 0x0B, 0x9C, 0x52, 0x04, 0x13, 0xBE, 0x01, 0x0A, 0x23, 0x22, 0x2C, 0xFB, 0xE3, 0xEC, 0xFB, 0xAC, 0x97, 0xE5, 0x6F, 0xFC, 0x5C,
    0x00, 0x3D, 0x17, 0x2A, 0x3B, 0x29, 0x55, 0x13, 0x06, 0x28, 0x7A, 0xFC, 0xBA, 0x00, 0x62, 0xE2, 0x0D, 0x26, 0x39, 0x7E, 0xFC, 0xC7, 0x00, 0x75,
    0x8C, 0x92, 0x19, 0x3D, 0x23, 0xEE, 0xFB, 0xC9, 0x3E, 0xFB, 0x93, 0xFC, 0xA8, 0x00, 0x14, 0x8C, 0x1F, 0x15, 0xFC, 0xD8, 0x01, 0xBE, 0x64, 0xFB,
    0xF6, 0xFC, 0x0E, 0x00, 0xFB, 0xF4, 0x63, 0x4D, 0x01, 0xFC, 0x2E, 0x08, 0x60, 0xFB, 0x27, 0x0A, 0x6B, 0x54, 0x1C, 0x13, 0x98, 0xFB, 0x4B, 0x03,
    0x0C, 0x05, 0x06, 0xFC, 0xAC, 0x02, 0x1B, 0xFB, 0x9F, 0xFC, 0x27, 0x00, 0xFB, 0xE9, 0xFD, 0xFD, 0xFD, 0x08, 0x33, 0x12, 0x48, 0x79, 0x12, 0x0B,
    0x23, 0xFC, 0x59, 0x01, 0xA7, 0x1F, 0x04, 0x06, 0xC3, 0x3F, 0xBC, 0x53, 0xFB, 0x77, 0xFC, 0x27, 0x00, 0xBE, 0x2D, 0x02, 0xFB, 0x8E, 0xB2, 0x0D,
    0xFC, 0xE9, 0x00, 0x51, 0x2E, 0x2A, 0xC7, 0xFB, 0x77, 0xFB, 0x0A, 0x27, 0xA4, 0xFB, 0xAB, 0x59, 0x1A, 0x60, 0xC1, 0x0F, 0xFC, 0x41, 0x02, 0xFB,
    0x00, 0xFB, 0x45, 0x88, 0x55, 0xFC, 0xF0, 0x01, 0xFB, 0x27, 0x1E, 0xFB, 0x42, 0xFC, 0xB6, 0x01, 0xFB, 0xA1, 0x6A, 0xFC, 0x14, 0x02, 0x0D, 0x3B,
    0x5D, 0x70, 0xFC, 0x62, 0x00, 0xFC, 0x83, 0x04, 0xFC, 0x58, 0x01, 0x24, 0xFC, 0xCF, 0x01, 0xFC, 0x16, 0x04, 0x0D, 0xFC, 0x87, 0x00, 0xFD, 0x0C,
    0x56, 0x3A, 0x10, 0x66, 0xD0, 0x0D, 0xE1, 0x75, 0x30, 0x25, 0x5D, 0x1B, 0x39, 0xFB, 0x0A, 0x29, 0x47, 0x1A, 0x38, 0x27, 0x95, 0xFC, 0xC3, 0x00,
    0xFB, 0x89, 0xC4, 0xF9, 0x9A, 0x3D, 0x12, 0x46, 0x14, 0x42, 0x90, 0xFB, 0x05, 0x16, 0x15, 0x21, 0x4B, 0x17, 0xD3, 0x48, 0x19, 0x64, 0x48, 0x1A,
    0x23, 0x30, 0x17, 0xFC, 0x4C, 0x01, 0xFB, 0x13, 0x54, 0x14, 0x1B, 0x54, 0x1F, 0x15, 0xEA, 0x12, 0x41, 0x91, 0xFC, 0x2B, 0x01, 0xFB, 0x82, 0x53,
    0x71, 0xD0, 0x52, 0xFC, 0xE5, 0x00, 0xE8, 0x08, 0x73, 0x41, 0x82, 0xFC, 0x4D, 0x01, 0x96, 0xCF, 0xFB, 0x0D, 0x5B, 0x40, 0x74, 0xFB, 0x42, 0xFB,
    0x4F, 0xFB, 0xC9, 0x07, 0x1D, 0x07, 0x03, 0xB1, 0x36, 0xED, 0x37, 0x6D, 0xFB, 0x4F, 0xFB, 0x7D, 0xFC, 0x38, 0x00, 0x24, 0xFB, 0x80, 0x47, 0x0C,
    0x4A, 0x17, 0xD2, 0xFC, 0x33, 0x00, 0x02, 0x09, 0x2A, 0x04, 0x3C, 0x3F, 0xFC, 0x69, 0x01, 0x44, 0xA1, 0xE8, 0xFC, 0x73, 0x01, 0x08, 0x19, 0xFB,
    0x34, 0x19, 0x5B, 0x26, 0x34, 0xFB, 0x60, 0x02, 0xFB, 0x23, 0xFD, 0x01, 0x0E, 0x17, 0x24, 0x07, 0x09, 0x06, 0x2F, 0x03, 0x09, 0x0C, 0x19, 0x26,
    0x05, 0x2E, 0x41, 0x0A, 0x3A, 0x7D, 0xFB, 0x66, 0x3B, 0xFB, 0x16, 0x74, 0x35, 0x1B, 0x3D, 0x03, 0x28, 0x03, 0x29, 0x21, 0x6C, 0x11, 0x14, 0xEA,
    0xFB, 0x2A, 0xFB, 0x04, 0xFB, 0x42, 0x12, 0x68, 0x9B, 0xFB, 0x70, 0x18, 0x70, 0x85, 0xFB, 0x4E, 0x8A, 0x18, 0x24, 0x3E, 0x0C, 0x13, 0x5C, 0x08,
    0x28, 0x25, 0x21, 0xB9, 0x68, 0x01, 0x06, 0xFB, 0x62, 0x50, 0x29, 0xC4, 0x9E, 0xFB, 0xD1, 0x0D, 0xE9, 0x5F, 0xCF, 0xCE, 0xFB, 0x31, 0xFB, 0x99,
    0x62, 0x11, 0x81, 0x06, 0x34, 0x18, 0x69, 0x18, 0x26, 0x47, 0x1B, 0x24, 0xFC, 0xAC, 0x00, 0x51, 0xFB, 0x0C, 0x22, 0x60, 0x38, 0xFC, 0x3C, 0x00,
    0x09, 0x60, 0x1A, 0x27, 0xF8, 0x06, 0x6C, 0xFC, 0xB0, 0x00, 0x14, 0xFC, 0x94, 0x03, 0x72, 0xB6, 0xBE, 0xFB, 0x08, 0x07, 0x43, 0x34, 0x7E, 0xFC,
    0x17, 0x01, 0xFB, 0xD1, 0x16, 0xFB, 0x23, 0x7F, 0x89, 0xFB, 0x2A, 0x23, 0x20, 0x19, 0xFB, 0x5D, 0xFC, 0x71, 0x00, 0x02, 0x0C, 0x62, 0x09, 0x10,
    0x0E, 0x1B, 0x2E, 0x13, 0xFB, 0x12, 0xFC, 0x2D, 0x01, 0xFB, 0x42, 0x01, 0x5C, 0x35, 0xFB, 0x33, 0x82, 0x0F, 0x18, 0xFB, 0xF5, 0xFB, 0xF5, 0xFB,
    0xAF, 0x4A, 0xFD, 0x09, 0x0B, 0x1A, 0x0E, 0x10, 0x3E, 0x69, 0x25, 0x38, 0x01, 0x0C, 0x4A, 0x94, 0x02, 0x1E, 0xFB, 0x38, 0x39, 0x39, 0x37, 0x73,
    0xAA, 0x0D, 0x8A, 0x02, 0x7C, 0x49, 0x41, 0xFB, 0x44, 0xF7, 0x18, 0x10, 0xFB, 0x53, 0x50, 0x61, 0xB0, 0xFB, 0x56, 0x07, 0x2E, 0x12, 0x19, 0x38,
    0x22, 0x4B, 0xD8, 0xB1, 0x08, 0x2A, 0x74, 0x23, 0x79, 0x61, 0x56, 0x09, 0x2E, 0x2D, 0xFB, 0xE2, 0x36, 0x30, 0x15, 0x05, 0x41, 0x02, 0x0E, 0x1E,
    0x1C, 0x0C, 0x1A, 0x43, 0x41, 0x8B, 0x46, 0x74, 0x1D, 0x10, 0x35, 0x35, 0x26, 0x19, 0x01, 0x3F, 0x52, 0x08, 0x7E, 0x31, 0x11, 0x53, 0x08, 0x06,
    0x4E, 0x39, 0x13, 0x0F, 0x1D, 0x6C, 0x38, 0xFC, 0x5A, 0x00, 0x01, 0xDE, 0x7A, 0x03, 0x2A, 0x15, 0x35, 0x18, 0x0F, 0x4F, 0x7B, 0xA8, 0xFB, 0xB0,
    0x08, 0x5D, 0x8C, 0x07, 0xBC, 0x8C, 0xFB, 0x1C, 0x13, 0xFB, 0xEC, 0xBB, 0x2F, 0x1E, 0x25, 0x2B, 0x09, 0x18, 0x01, 0xA4, 0x31, 0xFB, 0x45, 0x07,
    0x70, 0x12, 0x0A, 0x9B, 0x55, 0x07, 0x19, 0x58, 0xFB, 0x4C, 0x0D, 0x3A, 0x4C, 0xFB, 0x8F, 0x03, 0x0C, 0x03, 0x01, 0x34, 0x6D, 0x01, 0x04, 0x97,
    0x47, 0x4C, 0x27, 0x43, 0x0D, 0xDB, 0xFC, 0x87, 0x00, 0x4C, 0xFB, 0x48, 0xFC, 0xCF, 0x00, 0xFC, 0x01, 0x01, 0x07, 0x02, 0x2E, 0xFB, 0x30, 0x03,
    0x02, 0x06, 0x0E, 0x08, 0x16, 0x04, 0x12, 0x05, 0x3E, 0x77, 0xFB, 0x47, 0x08, 0x09, 0x5C, 0x24, 0x13, 0x5D, 0x01, 0x07, 0xFB, 0x19, 0xFC, 0x04,
    0x01, 0x17, 0x1C, 0x3D, 0x4F, 0xB1, 0x3D, 0x06, 0x61, 0xFC, 0xE4, 0x01, 0x29, 0xFD
};
/* 可读源表（不参与编译，改表后跑 tools/genpinyin.ps1 -Write）：
L"a啊阿哀挨矮蔼爱碍安氨俺岸按案暗昂"
L"b八巴扒吧疤拔把靶坝爸罢白百柏摆败拜斑般班颁搬板版办半伴扮拌瓣帮绑榜膀傍包胞雹饱宝保堡报抱暴杯卑悲碑北贝备背倍被辈奔本笨崩绷逼鼻比彼笔鄙币必毕闭辟避臂边编鞭扁便变遍辨辩标彪表别宾滨兵冰丙柄饼并病拨波玻剥播伯驳勃博搏薄补捕不布步部"
L"c擦猜才材财裁采彩踩菜参餐残蚕惨灿苍舱藏操草册侧测策层蹭叉差插茶查察岔拆柴缠产铲颤长场常偿厂敞畅唱抄超朝潮吵炒车扯撤尘沉陈趁称撑成呈城诚承乘程惩吃池迟持匙尺齿耻翅赤充冲虫崇重抽仇愁绸稠筹丑臭出初厨除础储处触川穿传船串疮窗床闯创吹炊垂锤春纯蠢戳词慈磁此次刺从丛粗醋促窜催脆翠村存寸错彻"
L"d搭达答打大呆歹代带待怠袋戴贷单担丹胆旦但诞弹淡蛋当挡党荡档刀导岛倒蹈到悼盗道稻得德的灯登等凳低堤滴敌笛底抵地帝弟递第颠典点电店垫殿雕吊钓调爹跌叠蝶丁叮盯钉顶订定丢东冬懂动冻栋洞都斗抖陡豆逗督毒读独堵赌杜肚度渡端短段断缎堆队对吨蹲盾顿多夺朵躲舵堕"
L"e鹅蛾额恩儿而耳尔饵二"
L"f发罚伐乏阀法帆番翻凡烦繁反返犯泛饭范贩访纺放飞非菲肥废沸费分纷芬坟粉份奋愤粪丰风封疯峰锋蜂逢缝凤奉佛否夫肤孵伏扶服浮符幅福辐抚辅腐父付妇负附复副赋傅富腹覆"
L"g该改盖概干甘杆肝赶敢感冈刚钢纲缸岗港杠高糕搞稿告哥胳鸽割歌阁格隔个各给根跟更工弓公功攻供宫恭共贡勾沟钩构购够估姑孤菇古谷股骨鼓固故顾瓜刮挂乖拐怪关观官冠馆管贯惯灌罐光广归龟规硅鬼贵滚棍锅国果过"
L"h哈孩海害含寒喊汉汗旱撼憾号毫豪好浩喝禾合何和河核盒贺黑恨横衡恒轰哄烘红洪虹猴吼后厚候乎呼忽狐胡壶湖糊虎互护花华哗滑化划画话怀淮坏欢环缓换唤患荒慌皇黄煌晃谎灰恢挥辉回毁悔汇会绘贿惠慧昏婚浑魂混豁活火伙或货祸很"
L"j击机肌鸡积基绩激及吉级即极急疾集籍几己脊计记既济继寂寄加夹佳家嘉甲假价驾架嫁歼坚尖间肩艰兼监检减剪简见件建剑健舰渐践鉴键箭江姜将浆僵疆讲奖匠降酱交郊娇骄胶椒焦角饺脚搅缴叫轿较教阶皆揭接街节杰洁结捷截竭界借届金津紧锦仅尽进近劲晶精经井警净竞竟敬境静镜纠究揪九久酒旧救就舅居局举句巨拒具俱剧惧距聚卷倦决绝觉掘崛军均君俊解辑"
L"k开凯慨刊堪砍看康慷扛抗炕考烤靠科棵颗壳咳可渴克刻客课肯垦恳坑空孔恐惧控口叩扣苦库裤酷夸垮挎跨块快宽款狂框况矿亏葵愧溃昆捆困扩阔"
L"l拉啦蜡腊辣来莱赖蓝篮拦栏兰懒烂滥郎狼廊朗浪捞劳牢老涝雷磊蕾累泪类冷厘离梨犁璃理里礼李力历厉立利励例隶粒帘连怜莲联廉镰脸恋练炼良凉梁粮两亮谅辆量撩聊辽疗料列劣烈猎裂邻林临淋琳鳞凛吝灵玲凌铃零龄领岭令溜刘流留浏览柳六龙笼聋楼搂漏露芦炉鲁陆录鹿路驴旅履律虑率绿卵乱掠略抡轮伦论罗萝螺裸落洛骆了"
L"m妈抹麻马码骂吗买迈麦卖脉蛮慢漫蔓忙芒盲莽猫毛矛冒贸帽貌么没玫枚眉梅媒煤霉每美门闷们萌蒙盟猛梦弥谜迷米秘蜜密眠绵棉免勉面苗描秒妙庙灭民敏名明鸣命谋模膜摩磨蘑魔末莫墨默亩母墓幕慕木目牧"
L"n拿哪内那纳奶耐南男难囊挠脑闹呢嫩能尼泥你拟匿腻年念娘酿鸟尿捏您宁凝牛扭纽农浓弄奴努怒女暖挪诺哦"
L"o哦欧鸥"
L"p怕趴拍排牌派攀盘判叛乓乒胖抛炮袍跑泡陪培赔佩配喷盆朋棚蓬鹏捧碰批披劈皮疲匹屁偏篇骗飘漂瓶品聘平评苹凭屏泼婆破迫魄仆扑铺葡朴普谱"
L"q七妻栖期欺漆齐骑棋旗企乞岂启起气弃汽迄掐恰洽千迁牵铅谦签前钱潜浅遣欠枪呛腔强抢敲桥侨巧切窃亲侵秦勤青轻倾清蜻情晴顷请庆穷丘秋求球区曲驱屈趋取娶去趣圈全权泉拳犬劝缺确却雀群擎器"
L"r然燃染攘让饶扰热人仁忍刃认任扔仍日绒荣容融柔肉如儒乳辱入软锐瑞闰润若弱"
L"s撒萨塞赛三伞散桑丧扫嫂色森杀沙纱傻厦筛晒山删闪陕扇善伤商赏上尚捎烧少绍哨蛇舍设社射申伸身深神沈审婶肾甚渗生升声绳圣胜盛剩尸失师诗湿十石时识实拾食蚀史使驶始士氏世市示事侍势视试饰室是适逝释收手守首寿兽受瘦书梳舒疏输蔬熟属鼠数树竖帅双谁水税睡顺瞬说硕丝司私思死肆四寺似饲松耸送诵搜艘苏俗诉肃素速宿塑酸算虽随岁穗孙损笋缩所索锁术"
L"t他她它塔踏胎台抬太态泰贪摊滩坛谈痰坦毯叹探炭汤塘堂唐糖躺烫趟掏涛桃逃淘陶讨套特疼腾梯踢提题体剃替天添田甜填挑条跳贴铁帖厅听亭庭停挺通同桐铜童统桶痛头投透秃突图途徒涂土吐兔团推腿退吞屯托拖脱驼妥椭"
L"w挖娃瓦袜外弯湾完玩顽挽晚碗万王网往忘旺望危威微为围违唯维伟伪尾纬委卫未位味谓喂温文纹闻稳问翁涡窝我卧握乌污屋无吴五午武伍舞务物误悟"
L"x西吸希析息牺牲悉惜稀溪锡袭席洗系细虾瞎峡狭霞下夏嫌显险现献县线限相香箱乡湘详祥翔享响想向巷象像项削消宵萧硝销小晓校效些歇协邪斜胁写泄卸屑蟹谢心芯信兴星腥刑行形型醒杏姓幸性凶兄胸雄熊休修羞朽秀袖绣锈虚须许序叙绪续宣悬旋选穴学雪血寻巡询循训讯迅新携"
L"y压呀押鸦牙芽哑雅亚咽烟淹延严言岩沿盐颜衍掩眼宴艳焰验央秧扬羊阳杨洋养氧痒样妖腰邀摇遥咬药要爷也冶野页叶夜液一衣医依仪宜移遗疑乙已以蚁倚椅义亿忆艺议亦异役译易疫益谊意毅翼因阴音吟银引隐印应英樱鹰迎赢影映拥佣庸永泳勇涌用优忧悠尤由犹油游友有又右幼诱于余鱼娱渔愉逾喻御遇郁育狱浴预域誉愈邮与运云远乐"
L"z杂灾栽宰载再在咱攒暂赞脏葬遭糟凿枣早藻皂灶责择泽贼怎增扎渣闸眨诈摘宅窄债寨沾粘盏斩展崭占战站张章涨掌丈帐账障招着找召赵照罩遮折哲者这浙针侦珍真诊枕阵振镇蒸争征挣睁整正证政症之支枝知织脂汁直值职植止只旨址纸指志制治质秩智置中忠终钟肿众种仲周洲州粥轴肘皱骤朱珠株诸竹烛逐主煮嘱住助注贮驻柱祝筑铸抓爪专砖转赚庄桩装壮状撞追准捉拙卓桌浊姿资滋子紫自字宗综棕踪总纵走奏揍租足族阻组祖钻醉最罪尊遵昨左佐作坐座做"
*/

static unsigned char g_pyMap[0x9FA5 - 0x4E00 + 1];   // 0=无读音，否则 'a'..'z'

static void PyMapInit(void)
{
    const unsigned char *p = PINYIN_PACKED, *end = PINYIN_PACKED + sizeof PINYIN_PACKED;
    unsigned char initial = L'a';
    unsigned c = 0x4DFF;
    while (p < end) {
        unsigned d = *p++;
        if (d == 0xFD) { ++initial; c = 0x4DFF; continue; }
        if (d == 0xFB) d = 251 + *p++;
        else if (d == 0xFC) { d = 507 + p[0] + ((unsigned)p[1] << 8); p += 2; }
        c += d;
        if (c <= 0x9FA5 && !g_pyMap[c - 0x4E00]) g_pyMap[c - 0x4E00] = initial;
    }
}

static unsigned char PyInitial(WCHAR c)
{
    static BOOL ready = FALSE;
    if (c < 0x4E00 || c > 0x9FA5) return 0;
    if (!ready) { PyMapInit(); ready = TRUE; }
    return g_pyMap[c - 0x4E00];
}

// 名字的拼音首字母序列：ASCII 原样小写、CJK 查首字母表、其余（符号）跳过。
// “记事本”→jsb、“HP Support Assistant”→hpsupportassistant
static int NameInitials(const WCHAR *name, WCHAR *out, int cch)
{
    int n = 0;
    for (const WCHAR *p = name; *p && n < cch - 1; p++) {
        WCHAR c = LowW(*p);
        if ((c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9')) {
            out[n++] = c;
        } else {
            unsigned char ini = PyInitial(c);
            if (ini) out[n++] = ini;
        }
    }
    out[n] = 0;
    return n;
}

// 搜索权重：路径 1、子串 2、词首或拼音首字母 3、名称前缀 4。
enum { MATCH_NONE, MATCH_PATH, MATCH_PART, MATCH_WORD, MATCH_PREFIX };

static int MatchScore(const WCHAR *name, const WCHAR *path, const WCHAR *q)
{
    int pos = FindTextI(name, q);
    if (pos == 0) return MATCH_PREFIX;
    if (pos > 0) return IsSepW(name[pos - 1]) ? MATCH_WORD : MATCH_PART;
    WCHAR ini[64];
    if (NameInitials(name, ini, ACNT(ini))) {
        pos = FindTextI(ini, q);
        if (pos == 0) return MATCH_WORD;
        if (pos > 0) return MATCH_PART;
    }
    return (path[0] && FindTextI(path, q) >= 0) ? MATCH_PATH : MATCH_NONE;
}

// ---------------------------------------------------------------- 布局
// 列数按目标格宽最近取整、格子尺寸由列数反推（横向铺满保持正方形）；
// g_cols/g_slots 只在 WM_SIZE/DPI 变化时算，命中/绘制/滚动直读缓存
static void UpdateCell(void)
{
    int w = g_cw - g_sideW;
    int step = S_(g_cellBase) + g_gap;
    int c = (w + g_gap + step / 2) / step;
    g_cols = c < 1 ? 1 : c;
    g_cell = (g_cw - g_sideW - (g_cols - 1) * g_gap) / g_cols;
    if (g_cell < 8) g_cell = 8;
    // 整除零头摊进列间隙（每隙 ≤1px 肉眼不可分），右边缘永远冲齐
    g_gapR = (g_cw - g_sideW - (g_cols - 1) * g_gap) - g_cols * g_cell;
    if (g_gapR < 0) g_gapR = 0;   // g_cell 撞 8px 下限钳制时可能为负：放弃摊平
    g_slots = g_cols * Rows();   // 每帧命中/绘制/滚动钳制直接读缓存
    // 行距变了（换屏/改窗口宽/Ctrl+滚轮缩放格子）：滚位必须重新对齐到新行边界。
    // 不对齐的话 g_scroll 停在旧行距的整数倍上，那个差距会**永久**留在画面里——
    // 首行被切开、末行露半截，而滚轮步长也是行距的整数倍，再怎么滚也只能平移不
    // 能擦掉它（只有滚回 0 才消失）。一个像素的窗口宽度变化就能触发。
    // 注意 g_cell 是**由窗口宽度反推**的，所以每拉一下窗宽行距就变：要对齐的不只是
    // 当前滚位，还有切组备忘里那 MAX_GROUPS 个存着的滚位（R78 只修了前者，
    // “拉宽→切组”就会把旧行距的值恢复回来，首行照样被切——R88 随机序列撞出来的）
    AlignScrolls();
    UpdateBtnRects();            // 标题栏按钮随窗口宽度重定位
}

// 行距与行顶：网格纵向几何的唯一来源（横向是 ColX/ColSnap）。行距同时是
// 滚动的整数单位——ScrollMax 与滚轮步长都得是它的倍数，否则停在半行上
static int RowPitch(void)
{
    return g_cell + g_gap;
}
static int RowTop(int row)
{
    return g_titleH + row * RowPitch() - g_scroll;
}

// 所有“滚位”一次性对齐到行边界。滚位有三份：当前值、缓动目标、切组备忘——
// 三份都是 RowPitch 的整数倍，而行距随窗口宽度变（g_cell 由列数反推），
// 所以行距一变三份全得重算；只对当前值而不对备忘的后果是“拉宽→切组”又把
// 旧行距的值恢复回来（R88）。撤销快照里的备忘同理：恢复后也是滚位
static void AlignScrolls(void)
{
    int p = RowPitch();
    g_scroll = g_scroll / p * p;
    g_scrollTo = g_scroll;       // 正在缓动的目标也得落在行上
    for (int i = 0; i < g_nGroups; i++) g_groups[i].scroll = g_groups[i].scroll / p * p;
}

static int Rows(void)
{
    int r = (g_ch - g_titleH + g_gap) / RowPitch();
    return r < 1 ? 1 : r;
}

// 第 col 列的左缘：格子等宽，余数摊进前 g_gapR 个间隙（每隙 +1px）。
// 绘制和命中共用列坐标。
static int ColX(int col)
{
    return g_sideW + col * RowPitch() + (col < g_gapR ? col : g_gapR);
}

// 均匀步长除法给出的列估计 → 真实列号：摊匀后每列距偏差 ≤1px、累计不足一列，
// 最多回退/前进各一步。命中是鼠标移动的最高频路径，保持 O(1)
static int ColSnap(int x, int col)
{
    while (col > 0 && x < ColX(col)) col--;
    while (col + 1 < g_cols && x >= ColX(col + 1)) col++;
    return col;
}

static RECT CellRect(int vi)
{
    int c = g_cols, col = vi % c, row = vi / c;
    RECT r;
    r.left   = ColX(col);
    r.top    = RowTop(row);
    r.right  = r.left + g_cell;
    r.bottom = r.top + g_cell;
    return r;
}

// 当前视图：按分组顺序或搜索相关度排列的条目下标。失效后在首次查询时重建，
// 之后 ViewCount/ItemAtView 都是 O(1) 读表——绘制、悬停、滚轮每帧都走这条路。
static int  s_viewIdx[MAX_ITEMS];
static int  s_viewN = 0;
static int  s_viewEnd = 0;   // 最后一个非空格的后一位：滚动/键盘末界（尾部空格只是落点槽位，不撑范围）
static BOOL s_viewValid = FALSE;

// 视图缓存失效：条目增/删/移/换组、切组、删组后调用
static void ViewDirty(void)
{
    s_viewValid = FALSE;
}

// 相同分数的常见输入在一次扫描后直接结束。分数混杂时再稳定计数分桶。
static int BuildSearchView(void)
{
    BYTE scores[MAX_ITEMS];
    int offsets[MATCH_PREFIX + 1] = {0};
    int hits = 0, first = MATCH_NONE;
    BOOL uniform = TRUE;
    for (int i = 0; i < g_nItems; ++i) {
        const Item *it = &g_items[i];
        int score = it->path[0] ? MatchScore(it->name, it->path, g_filter) : MATCH_NONE;
        scores[i] = (BYTE)score;
        if (!score) continue;
        s_viewIdx[hits++] = i;
        if (first == MATCH_NONE) first = score;
        else if (first != score) uniform = FALSE;
        ++offsets[score];
    }
    if (uniform) return hits;
    for (int score = MATCH_PREFIX, n = 0; score > MATCH_NONE; --score) {
        int count = offsets[score];
        offsets[score] = n;
        n += count;
    }
    for (int i = 0; i < g_nItems; ++i) {
        int score = scores[i];
        if (score) s_viewIdx[offsets[score]++] = i;
    }
    return hits;
}

static void EnsureView(void)
{
    if (s_viewValid) return;
    if (g_filter[0]) {
        s_viewN = s_viewEnd = BuildSearchView();
    } else {
        s_viewN = 0;
        int end = 0;
        for (int i = 0; i < g_nItems; i++) {
            if (g_items[i].group != g_curGroup) continue;
            s_viewIdx[s_viewN++] = i;
            if (g_items[i].path[0]) end = s_viewN;
        }
        s_viewEnd = end;
    }
    s_viewValid = TRUE;
}

static int ViewCount(void)
{
    EnsureView();
    return s_viewN;
}

static int ItemAtView(int vi)
{
    EnsureView();
    return (vi >= 0 && vi < s_viewN) ? s_viewIdx[vi] : -1;
}

// 空格：有格位（占视图序号、参与重排）但没有程序路径的条目。
// 配置里记为 I#=||组|||，空路径即空格。空格让"拖到第 N 格就停第 N 格"成为可能。
static BOOL IsBlank(int i)
{
    return i >= 0 && i < g_nItems && !g_items[i].path[0];
}

// 末界忽略占位格。空分组和搜索零结果共用引导的绘制与命中。
static BOOL EmptyView(void)
{
    EnsureView();
    return !s_viewEnd;
}

// 只剩占位格时，键盘仍能选择粘贴位置。鼠标移回面板后再显示引导。
static BOOL ShowEmptyGuide(void)
{
    return !g_dropIn && EmptyView() && ItemAtView(g_hoverCell) < 0;
}

static const WCHAR *GuideAction(void)
{
    return g_filter[0] ? L"清除搜索" : L"添加文件…";
}

static RECT GuideButtonRect(void)
{
    int x = (g_sideW + g_cw) / 2;
    int y = (g_titleH + g_ch) / 2;
    RECT r = { x - S_(60), y - S_(17), x + S_(60), y + S_(17) };
    return r;
}

// 光标落在哪一列；不在格子区（侧栏/标题栏/右缘窄带）返回 -1。
// SlotAt 与 CellAt 共用这个开头：列估计的除法与余数摊平后的校正只写一遍
static int HitCol(POINT p)
{
    if (p.x < g_sideW || p.y < g_titleH) return -1;
    int col = (p.x - g_sideW) / RowPitch();
    // 列数取整后右边缘可能剩一条窄带：落进去的 col 会等于 g_cols，算出的
    // vi 就窜到下一行行首——拖放落点会指错格。拦在这里
    if (col >= g_cols) return -1;
    return ColSnap(p.x, col);     // 余数摊进间隙后列距不均匀：按真实列缘校正
}

// 第几行（RowTop 的逆）：两处纵向取整都走这里，与 RowTop 互为反函数
static int RowAt(int y)
{
    return (y - g_titleH + g_scroll) / RowPitch();
}

// 可视带在内容坐标里的上界（不含）：屏幕最后一行（含底部那条半行）往后一格。
// 绘制行上界、命中上界、键盘悬停末界三处共用——曾经三处各写 g_slots，
// 而 g_slots 是「一屏能装多少格」（屏幕容量），跟内容坐标不是一个空间：
// 一滚动，末行整行就成了死区，滚过 Rows() 拍后整个格子区一行都画不出来。
static int SlotLimit(void)
{
    return RowAt(g_ch - 1) * g_cols + g_cols;
}

// 原始格位：不筛已占项，空格也返回序号（拖动落点/末尾补格用）；超出可视格返回 -1。
// 命中测试核心——CellAt 与拖动落点判定都基于它，不各写一遍除法
static int SlotAt(POINT p)
{
    int col = HitCol(p);
    if (col < 0) return -1;
    int vi = RowAt(p.y) * g_cols + col;
    return vi < SlotLimit() ? vi : -1;
}

// 右键空白格也需要一个稳定的槽位编号，供“添加文件”直接落位。
static int AddSlotAt(POINT p)
{
    int slot = SlotAt(p);
    if (slot < 0 || slot < ViewCount()) return -1;
    return slot;
}

// 悬停可指向尚未写入的空位。与条目命中共用几何，跳过格间的缝隙。
static int GridSlotAt(POINT p)
{
    int col = HitCol(p);
    if (col < 0) return -1;
    int row = RowAt(p.y);
    int x = ColX(col), y = RowTop(row);
    // 已保证 p.x >= x、p.y >= y（除法取整的构造），只需查右/下边界
    if (p.x >= x + g_cell || p.y >= y + g_cell) return -1;
    int vi = row * g_cols + col;
    return vi < SlotLimit() ? vi : -1;
}

static int CellAt(POINT p)
{
    int vi = GridSlotAt(p);
    return vi < ViewCount() ? vi : -1;
}

static int ScrollMax(void)
{
    EnsureView();
    int need = s_viewEnd;        // 只算到最后一个非空条目：尾部空格不撑滚动范围
    int visible = g_slots;
    return need > visible ? (need - visible + g_cols - 1) / g_cols * RowPitch() : 0;
}

static void ClampScroll(void)
{
    int maxS = ScrollMax();
    if (g_scroll > maxS) g_scroll = maxS;
    if (g_scroll < 0) g_scroll = 0;
    if (g_scrollTo > maxS) g_scrollTo = maxS;   // 终点与当前位一并钳制
    if (g_scrollTo < 0) g_scrollTo = 0;
}

// 滚动缓动（“丝滑”）：只改终点，TIMER_SCROLL 每拍指数逼近、快起缓停。
// 连续滚轮时终点累积、动画连续不丢步。终点与当前位一致就不起表
static void ScrollTo(int target)
{
    g_scrollTo = target;
    ClampScroll();
    if (g_scroll != g_scrollTo)
        SetTimer(g_hwnd, TIMER_SCROLL, 16, NULL);
}

// 把视图格 vi 滚进可视区（最小滚动量）。返回是否会有位移——
// 调用方据此决定要不要整窗重绘（Home/End/翻页键走这条）；
// 位移由 TIMER_SCROLL 缓动完成，重绘在各拍里做
static BOOL ScrollCellIntoView(int vi)
{
    if (vi < 0 || vi >= ViewCount()) return FALSE;
    int oldT = g_scrollTo;
    int top = (vi / g_cols) * RowPitch();   // 未减滚动的行顶：这里跟的是滚动终点
    // 可见带高 = Rows()*RowPitch() - g_gap，不是 g_ch - g_titleH：后者含不足一行距的
    // 零头，用它算出的终点会落在半行上（首行被切开、目标格底部被截断）
    int view = Rows() * RowPitch() - g_gap;
    if (top < g_scrollTo) g_scrollTo = top;
    else if (top + g_cell > g_scrollTo + view) g_scrollTo = top + g_cell - view;
    ClampScroll();
    if (g_scrollTo != oldT) SetTimer(g_hwnd, TIMER_SCROLL, 16, NULL);
    return g_scroll != g_scrollTo || g_scrollTo != oldT;
}

// 键盘可选范围包括内容和当前能看见的空格。末尾半行可以被鼠标命中，
// 只有滚动终点能完整显示它时，键盘才可以把高亮移过去。
static int NavigationTarget(WPARAM key, int current)
{
    int count = ViewCount();
    if (!count) return -1;
    int visLast = SlotLimit() - 1;
    int reachable = ScrollMax() / RowPitch() * g_cols + g_slots - 1;
    if (visLast > reachable) visLast = reachable;
    if (visLast >= count) visLast = count - 1;
    int last = s_viewEnd - 1;
    if (last < visLast) last = visLast;

    BOOL fresh = current < 0 || current >= count;
    if (fresh) current = 0;
    int next;
    switch (key) {
    case VK_HOME:  return 0;
    case VK_END:   return last;
    case VK_PRIOR: return current > g_slots ? current - g_slots : 0;
    case VK_NEXT:  return current + g_slots < last ? current + g_slots : last;
    case VK_LEFT:  next = current - 1;      break;
    case VK_RIGHT: next = current + 1;      break;
    case VK_UP:    next = current - g_cols; break;
    case VK_DOWN:  next = current + g_cols; break;
    default: return -1;
    }
    if (fresh) return 0;   // 首次方向键只建立高亮
    return next >= 0 && next <= last ? next : -1;
}

// 侧栏分组列表的虚拟内容高度（行高 + 上下留白）：滚动钳制与滚动条
// 几何必须共用同一算式，否则 thumb 与钳制对不上
static int SidebarContentH(void)
{
    return g_nGroups * g_grpH + g_grpPadY;
}

// 侧栏末尾固定一行，列表绘制、命中和拖动边缘都止于这行上方。
// SidebarViewH 和 GroupRow 都由绘制与命中多次调用，保留各自一份几何计算。
__declspec(noinline) static int SidebarViewH(void)
{
    int space = g_ch - g_titleH - g_grpH - g_grpPadY;
    return space > 0 ? space : 0;
}

static void ClampGrpScroll(void)
{
    int content = SidebarContentH();
    int view = SidebarViewH();
    int maxS = content > view ? content - view : 0;
    if (g_grpScroll > maxS) g_grpScroll = maxS;
    if (g_grpScroll < 0) g_grpScroll = 0;
}

// 分组多到装不下时，把指定分组滚进可视区（最小滚动量）
static void EnsureGroupVisible(int gi)
{
    int view = SidebarViewH();
    int top = g_grpPadTop + gi * g_grpH;
    int bottom = top + g_grpH;
    if (top - g_grpScroll < 0) g_grpScroll = top;
    else if (bottom - g_grpScroll > view) g_grpScroll = bottom - view;
    ClampGrpScroll();
}

// 搜索投影跨组。进入搜索前、切组和拍快照时记住组内实际滚位。
static void RememberGroupScroll(void)
{
    if (!g_filter[0] && g_curGroup >= 0 && g_curGroup < g_nGroups) {
        int pitch = RowPitch();
        g_groups[g_curGroup].scroll = g_scroll / pitch * pitch;
    }
}

// 组号与数据已经稳定后再重投，缓动目标和侧栏可见性随当前组重置。
static void RestoreGroupView(void)
{
    ViewDirty();
    g_scroll = g_scrollTo = g_nGroups ? g_groups[g_curGroup].scroll : 0;
    ClampScroll();
    EnsureGroupVisible(g_curGroup);
}

// 只切换模型和布局。数据命令会自行刷新显示，避免中途重绘。
static BOOL SwitchGroup(int gi)
{
    if (gi < 0 || gi >= g_nGroups || gi == g_curGroup) return FALSE;
    RememberGroupScroll();
    g_curGroup = gi;
    RestoreGroupView();
    return TRUE;
}

__declspec(noinline) static RECT GroupRow(int top)
{
    RECT r = { g_grpPadX, top, g_sideW - g_grpPadX, top + g_grpH - g_grpRowGap };
    return r;
}

static RECT GroupRect(int i)
{
    return GroupRow(g_titleH + g_grpPadTop + i * g_grpH - g_grpScroll);
}

static RECT GroupAddRect(void)
{
    return GroupRow(g_titleH + SidebarViewH() + g_grpPadTop);
}

// DPI 变化和滚动到末尾都可能留下不足一行的余量。只画、只命中完整行。
static BOOL GroupVisible(RECT r)
{
    return r.top >= g_titleH && r.bottom <= g_titleH + SidebarViewH();
}

static int GroupAt(POINT p)
{
    if (p.x < 0 || p.x >= g_sideW || p.y < g_titleH) return -1;
    int i = (p.y - (g_titleH + g_grpPadTop) + g_grpScroll) / g_grpH;
    if (i >= 0 && i < g_nGroups) {
        RECT r = GroupRect(i);
        if (GroupVisible(r) && p.y >= r.top && p.y < r.bottom) return i;
    }
    return -1;
}

// 落点判定：内部排序拖动与外部 OLE 拖放共用同一把尺。两处各写一套时，
// 「这一格算不算落点」「哪一行是落组目标」很快就各说一套，光标一侧又一套
static BOOL InGridArea(POINT p)   // 网格区：侧栏与标题栏都不算
{
    return p.x >= g_sideW && p.y >= g_titleH;
}

static BOOL InSidebar(POINT p)    // 侧栏（含列表下方空白）
{
    return p.x < g_sideW && p.y >= g_titleH;
}

// 只看横向：拖动的边缘滚动要分“滚格子还是滚分组”，拖到标题栏里仍算格子列
static BOOL InGridColumn(POINT p)
{
    return p.x >= g_sideW;
}

static int DropGroupAt(POINT p)   // 落组目标：侧栏分组行
{
    return InSidebar(p) ? GroupAt(p) : -1;
}

// 标题栏右侧按钮与悬停、按压状态共用 BTN_* 编码。
// 几何缓存成矩形表，命中/绘制只读——热路径上不做乘除
static RECT g_btnRect[BTN_SEARCH + 1];  // 下标即按钮编码（0 号位不用）
static int  g_pressBtn = 0;   // 正按下的按钮：纯视觉反馈，动作仍即时生效
static RECT g_titleText;      // 标题栏文字区：悬停文字变化只脏这一块，按钮不跟着重画
static int  g_titleW = -1;    // 上次画出的悬停文字带宽：只脏新旧较宽的居中带（-1=整段）

static void UpdateBtnRects(void)
{
    int w = S_(28), h = S_(20);
    SetRect(&g_btnRect[BTN_SEARCH], S_(6), S_(6), g_sideW - S_(6), g_titleH - S_(5));
    int y = (g_titleH - h) / 2;
    int x = g_cw - S_(6) - w;                 // 关闭：贴右
    SetRect(&g_btnRect[BTN_CLOSE], x, y, x + w, y + h);
    x -= w + S_(4);                           // 钉住：左边一位
    SetRect(&g_btnRect[BTN_PIN], x, y, x + w, y + h);
    x -= w + S_(4);                           // 设置：最左
    SetRect(&g_btnRect[BTN_SET], x, y, x + w, y + h);
    SetRect(&g_titleText, g_sideW + S_(8), 0, x - S_(8), g_titleH);
    g_titleW = -1;
}

static int BtnAt(POINT p)
{
    for (int b = BTN_PIN; b <= BTN_SEARCH; ++b)
        if (PtInRect(&g_btnRect[b], p)) return b;
    return 0;
}

// ---------------------------------------------------------------- .lnk 解析
// 图标和启动都不过 shell。字段缺失不算失败（target/iconLoc 为空即无），越界才拒绝。
typedef struct {
    WCHAR target[MAX_PATH];
    WCHAR iconLoc[MAX_PATH];
    int   iconIdx;
    WCHAR args[192];
    WCHAR work[MAX_PATH];
} LnkInfo;

// 从 .lnk 缓冲里截一段字符串进定长字段：avail 是源可用字符数上限（遇 NUL 就停，
// 故带不带尾 NUL 两种写法通吃），写到 dst 的第 at 个 WCHAR 起（at>0 即接着前半段
// 写），超 cch 就截断并保证收尾 0。三处路径字段（StringData / LocalBasePath /
// CommonPathSuffix）各自 Unicode/ANSI 两份——六份手写循环的差别只在参数里
static void LnkPutW(WCHAR *dst, int cch, int at, const WCHAR *s, int avail)
{
    int m = 0;
    while (m < avail && s[m]) m++;
    if (at < 0 || at >= cch) return;
    if (at + m > cch - 1) m = cch - 1 - at;
    if (m > 0) memcpy(dst + at, s, (size_t)m * sizeof(WCHAR));
    dst[at + m] = 0;
}

static void LnkPutA(WCHAR *dst, int cch, int at, const char *s, int avail)
{
    int m = 0;
    while (m < avail && s[m]) m++;
    if (at < 0 || at >= cch) return;
    if (at + m > cch - 1) m = cch - 1 - at;
    if (m > 0) MultiByteToWideChar(CP_ACP, 0, s, m, dst + at, cch - at - 1);
    dst[at + m] = 0;
}

static BOOL ParseLnkBuf(const BYTE *b, DWORD n, LnkInfo *li)
{
    if (n < 0x4C) return FALSE;
    const BYTE *end = b + n;
    DWORD hdr   = *(const DWORD *)(b + 0x00);
    if (hdr < 0x4C || hdr > n) return FALSE;   // 先验头部：hdr 是文件里读的，b+hdr 会回绕到缓冲之前
    DWORD flags = *(const DWORD *)(b + 0x14);
    DWORD hicon = *(const DWORD *)(b + 0x38);               // 头部 IconIndex
    ZeroMemory(li, sizeof *li);
    const BYTE *p = b + hdr;

    if (flags & 0x0001) {                                   // HasLinkTargetIDList
        if (p + 2 > end) return FALSE;
        p += 2 + *(const WORD *)p;
    }
    const BYTE *linfo = NULL;
    if (flags & 0x0002) {                                   // HasLinkInfo
        if (p + 4 > end) return FALSE;
        DWORD lisz = *(const DWORD *)p;
        if (lisz < 0x1C || p + lisz > end) return FALSE;
        linfo = p;
        p += lisz;
    }
    // StringData：固定顺序 NAME/REL_PATH/WORK_DIR/ARGS/ICON_LOC，各自带 u16 长度前缀
    BOOL uni = (flags & 0x0080) != 0;
    struct { DWORD bit; WCHAR *dst; int cch; } ss[5] = {
        { 0x0004, NULL,          0   },                     // NAME_STRING：跳过
        { 0x0008, NULL,          0   },                     // RELATIVE_PATH：跳过
        { 0x0010, li->work,    MAX_PATH },
        { 0x0020, li->args,    192 },
        { 0x0040, li->iconLoc, MAX_PATH },
    };
    for (int i = 0; i < 5; i++) {
        if (!(flags & ss[i].bit)) continue;
        if (p + 2 > end) return FALSE;
        DWORD cch = *(const WORD *)p;
        p += 2;
        DWORD nb = uni ? cch * 2u : cch;
        if (nb && p + nb > end) return FALSE;
        if (ss[i].dst && cch) {
            // cch 有两种实现：规范含尾 NUL、WScript/PowerShell 不含。
            // LnkPutW/LnkPutA 遇 NUL 即停，两种写法通吃
            if (uni) LnkPutW(ss[i].dst, ss[i].cch, 0, (const WCHAR *)p, (int)cch);
            else     LnkPutA(ss[i].dst, ss[i].cch, 0, (const char *)p, (int)cch);
        }
        p += nb;
    }
    // LinkInfo → 本地目标路径（Unicode 优先，退 ANSI）
    if (linfo) {
        DWORD lisz = *(const DWORD *)linfo;
        DWORD lhs  = *(const DWORD *)(linfo + 4);
        DWORD lfl  = *(const DWORD *)(linfo + 8);
        if (lfl & 0x01) {                                   // VolumeIDAndLocalBasePath
            DWORD offu = (lhs >= 0x24 && lisz >= 0x20) ? *(const DWORD *)(linfo + 0x1C)
                                       : 0;                 // LocalBasePathOffsetUnicode（lhs 是自称头长，越界判据看 lisz）
            if (offu && offu + 2 <= lisz) {
                LnkPutW(li->target, ACNT(li->target), 0, (const WCHAR *)(linfo + offu),
                        (int)((lisz - offu) / 2));
            } else {
                DWORD off = *(const DWORD *)(linfo + 0x10); // LocalBasePathOffset（ANSI）
                if (off && off < lisz)
                    LnkPutA(li->target, ACNT(li->target), 0, (const char *)(linfo + off), (int)(lisz - off));
            }
        }
        // CommonPathSuffix：本地路径的后半段（路径被拆开存时 LocalBasePath 只是
        // 前缀，完整目标 = LocalBasePath + CommonPathSuffix——漏掉它目标被截断）
        DWORD sfxoff = *(const DWORD *)(linfo + 0x18);
        if (lhs >= 0x24 && lisz >= 0x24) {   // 同上：读 0x20..0x23，得块里真有这 4 字节（真实 Unicode .lnk 的 lhs 就是 0x24）
            DWORD soffu = *(const DWORD *)(linfo + 0x20);
            if (soffu && soffu + 2 <= lisz)
                LnkPutW(li->target, ACNT(li->target), (int)wlen_(li->target),
                        (const WCHAR *)(linfo + soffu), (int)((lisz - soffu) / 2));
        } else if (sfxoff && sfxoff < lisz) {
            LnkPutA(li->target, ACNT(li->target), (int)wlen_(li->target),
                    (const char *)(linfo + sfxoff), (int)(lisz - sfxoff));
        }
    }
    // ICON_LOCATION 的 ",N" 后缀 → 图标索引；没有则用头部 IconIndex
    WCHAR *c = wrchr_(li->iconLoc, L',');
    if (c && c[1] >= L'0' && c[1] <= L'9') {
        li->iconIdx = wToI(c + 1);
        *c = 0;
    } else if (!li->iconIdx && (hicon & 0x7FFFFFFF)) {
        li->iconIdx = (int)(hicon & 0x7FFFFFFF);
    }
    return TRUE;
}

static BOOL ParseLnk(const WCHAR *path, LnkInfo *li)
{
    BYTE buf[8192];   // 只读前 8KB：结构溢出 8KB 才当异常走 ShellExecute 兜底，
                      // 带 ExtraData 大尾巴的 .lnk 仍正常解析（尾巴本来就与启动无关）
    HANDLE f = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;
    DWORD n = 0;
    BOOL ok = ReadFile(f, buf, sizeof buf, &n, NULL) && n > 0x4C;
    CloseHandle(f);
    return ok && ParseLnkBuf(buf, n, li);
}

// ---------------------------------------------------------------- 相对路径
// 自身 exe 的完整路径。API 在超长时不写结尾 0，这里统一封一下——调用方不必各自记得
static void SelfPath(WCHAR *out, int cch)
{
    GetModuleFileNameW(NULL, out, cch);
    out[cch - 1] = 0;
}

// 相对 → 绝对（以 exe 目录为基准）。盘符/UNC/URL/“::”解析名一律原样返回——
// 相对路径的定义就是“不含冒号且不以 \\ 开头”。返回值可能指向入参也可能指向
// out：调用方按只读用，不长期持有
// out/cch：容量由调用方按自己的数组给（wcpy/wcat 同风格），不在这里再写一遍 MAX_PATH
static const WCHAR *AbsPath(const WCHAR *p, WCHAR *out, int cch)
{
    if (!p[0] || !g_exeDir[0]) return p;
    if (p[0] == L'\\' && p[1] == L'\\') return p;            // UNC
    for (const WCHAR *q = p; *q; q++)
        if (*q == L':') return p;                            // 盘符/URL/::{CLSID}
    // 拼不下就原样返回：截断后的路径可能指向另一个真实存在的文件（静默跑错程序）
    if (wlen_(g_exeDir) + wlen_(p) >= (SIZE_T)cch) return p;
    wcpy(out, cch, g_exeDir);
    wcat(out, cch, p);
    return out;
}

// exe 目录下的绝对路径改存相对：整目录（连同 exe）挪到 U 盘/别的机器后条目
// 依旧有效。前缀不匹配（别的盘/别的目录）原样保留。ini 读入也走这里——
// 旧配置里同目录的绝对路径在下次落盘时自然迁移成相对
static void MakeRelative(WCHAR *path)
{
    if (!g_exeDir[0]) return;
    const WCHAR *a = path, *b = g_exeDir;
    while (*b) {                                             // 前缀比较：忽略大小写（FindTextI 同款）
        if (LowW(*a) != LowW(*b)) return;
        a++; b++;
    }
    if (!*a) return;                                         // 路径就是 exe 目录本身：不动
    int n = 0;                                               // 去掉前缀：余下部分原地前移
    while (a[n]) { path[n] = a[n]; n++; }
    path[n] = 0;
}

// 断开的映射盘会让 GetFileAttributesW 在 UI 线程阻塞数秒。先判 UNC、URL 和盘符，
// 清理时按盘符缓存本轮结果，避免每条本地路径重复查同一个驱动器。缓存不跨清理复用。
enum { DRIVE_UNCHECKED = 0xFF };

static UINT PathDriveType(const WCHAR *path, BYTE *types)
{
    if (!path[0] || (path[0] == L'\\' && path[1] == L'\\') || wstr_(path, L"://"))
        return DRIVE_UNKNOWN;
    if (path[1] != L':') return DRIVE_FIXED;
    unsigned drive = LowW(path[0]) - L'a';
    if (drive >= 26) return DRIVE_UNKNOWN;
    if (types && types[drive] != DRIVE_UNCHECKED) return types[drive];

    WCHAR root[] = { path[0], L':', L'\\', 0 };
    UINT type = GetDriveTypeW(root);
    if (types) types[drive] = (BYTE)type;
    return type;
}

static BOOL PathCheckable(const WCHAR *path)
{
    UINT type = PathDriveType(path, NULL);
    return type == DRIVE_FIXED || type == DRIVE_REMOVABLE || type == DRIVE_CDROM;
}

// 扩展名判断：.lnk 检测等处共用（大小写不敏感）
static BOOL HasExt(const WCHAR *path, const WCHAR *ext)
{
    const WCHAR *dot = wrchr_(path, L'.');
    return dot && SameTextI(dot, ext);
}

// shell 命名空间解析名（回收站/此电脑等 = "::{CLSID}"）统一判定：
// 图标状态化（回收站空/满）、无文件位置可去、提权打开无意义
static BOOL IsVirtualPath(const WCHAR *path)
{
    return path[0] == L':' && path[1] == L':';
}

// ---------------------------------------------------------------- 图标
// 轻量链优先：PrivateExtractIconsW → ExtractIconExW/资源映射 → 注册表关联链，
// 全部失败才 SHGetFileInfo 兜底——它会拖来 ~15MB 常驻 shell 图标管线，
// 代价只由轻量链解不出的文件类型（如打包应用关联）承担
typedef int (WINAPI *PFN_PrivateExtractIconsW)(LPCWSTR, int, int, int,
                                               HICON *, int *, int, int);
static PFN_PrivateExtractIconsW pExtractIcons = NULL;

// 从映像文件（exe/dll/ico…）取指定大小/索引的图标；失败返回 NULL
static HICON IconFromImage(const WCHAR *path, int want, int idx)
{
    HICON icons[1] = { 0 };
    int ids[1] = { 0 };
    if (pExtractIcons) {
        if (pExtractIcons(path, idx, want, want, icons, ids, 1, 0) > 0 && icons[0])
            return icons[0];
        // 部分程序图标只在特定尺寸档有资源：换标准档位再试（DrawIconEx 绘制时会缩放到位）
        static const int fb[3] = { 32, 48, 16 };
        for (int k = 0; k < 3; k++) {
            icons[0] = NULL;
            if (pExtractIcons(path, idx, fb[k], fb[k], icons, ids, 1, 0) > 0 && icons[0])
                return icons[0];
        }
    }
    // 把目标当数据文件映射，遍历它的 RT_GROUP_ICON（存根程序图标 ID 不一定是 1）
    HMODULE hm = LoadLibraryExW(path, NULL,
                                LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (hm) {
        HICON out = NULL;
        for (DWORD id = 1; id <= 32 && !out; id++) {
            HRSRC hg = FindResourceW(hm, MAKEINTRESOURCEW(id), RT_GROUP_ICON);
            if (!hg) continue;
            HGLOBAL gl = LoadResource(hm, hg);
            BYTE *dir = gl ? (BYTE *)LockResource(gl) : NULL;
            if (!dir) continue;
            WORD pic = (WORD)LookupIconIdFromDirectoryEx(dir, TRUE, want, want, 0);
            if (!pic) continue;
            if (!FindResourceW(hm, MAKEINTRESOURCEW(pic), RT_ICON)) continue;
            out = (HICON)LoadImageW(hm, MAKEINTRESOURCEW(pic), IMAGE_ICON,
                                    want, want, LR_DEFAULTCOLOR);
        }
        FreeLibrary(hm);
        if (out) return out;
    }
    // 再试轻量的 ExtractIconEx（不触发缩略图管道）
    // 注意：变量名不能叫 small —— Windows 头里有 #define small char
    HICON big = NULL, sml = NULL;
    if (ExtractIconExW(path, idx, &big, &sml, 1) && (big || sml)) {
        // 两个尺寸可能同时提取成功：大的直接用，小的要么缩放成大尺寸
        // 要么销毁——只 return big 会把 sml 泄漏掉（每次加载一枚）
        HICON out;
        if (big) {
            out = big;
        } else {
            out = (HICON)CopyImage(sml, IMAGE_ICON, want, want, LR_DEFAULTCOLOR);
        }
        if (sml) DestroyIcon(sml);
        return out;
    }
    return NULL;
}

// 图标画布：32bpp 自上而下 DIBSection 当颜色位图。GDI 绘制不动 alpha
// （还会把触碰处 alpha 清 0），所以 alpha 必须画完后在 CanvasEnd 写；
// 掩码位图只是占位——32bpp 颜色位图下 CreateIconIndirect 忽略掩码内容
typedef struct { HDC dc; HBITMAP col, msk; DWORD *bits; } IconCanvas;

static BOOL CanvasBegin(IconCanvas *cv, int sz)
{
    HDC scr = GetDC(NULL);
    if (!scr) return FALSE;
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof bi.bmiHeader;
    bi.bmiHeader.biWidth = sz;
    bi.bmiHeader.biHeight = -sz;              // 自上而下
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    cv->col = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, (void **)&cv->bits, NULL, 0);
    cv->msk = CreateBitmap(sz, sz, 1, 1, NULL); // 占位：须与颜色位图同尺寸
    cv->dc = (cv->col && cv->msk) ? CreateCompatibleDC(scr) : NULL;
    ReleaseDC(NULL, scr);
    if (!cv->col || !cv->msk || !cv->dc || !cv->bits) {
        if (cv->col) DeleteObject(cv->col);
        if (cv->msk) DeleteObject(cv->msk);
        if (cv->dc) DeleteDC(cv->dc);
        return FALSE;
    }
    SelectObject(cv->dc, cv->col);
    return TRUE;
}

// 收尾出图标：alpha 整体置 255（不透明），keep 非空时区外挖空（托盘图标的圆角）。
// 两个手绘图标只画内容，新建/写 alpha/建图标/弃画布的样板都收在这里
static HICON CanvasEnd(IconCanvas *cv, int sz, HRGN keep)
{
    DWORD n = (DWORD)sz * (DWORD)sz;
    for (DWORD i = 0; i < n; i++) cv->bits[i] |= 0xFF000000;
    if (keep) {
        for (int y = 0; y < sz; y++)
            for (int x = 0; x < sz; x++)
                if (!PtInRegion(keep, x, y))
                    cv->bits[y * sz + x] &= 0x00FFFFFF;   // 区外透明：只清 alpha
    }
    ICONINFO ii;
    ZeroMemory(&ii, sizeof ii);
    ii.fIcon = TRUE;
    ii.hbmColor = cv->col;
    ii.hbmMask = cv->msk;                     // 占位掩码：颜色位图带 alpha，以它为准
    HICON ico = CreateIconIndirect(&ii);      // 图标自拷贝位图，画布随后可弃
    if (cv->dc) DeleteDC(cv->dc);
    if (cv->col) DeleteObject(cv->col);
    if (cv->msk) DeleteObject(cv->msk);
    return ico;
}

// 文件夹：画一个最简琥珀色文件夹。整幅不透明，无需挖孔
static HICON MakeFolderIcon(int sz)
{
    IconCanvas cv;
    if (!CanvasBegin(&cv, sz)) return NULL;
    HBRUSH fb = CreateSolidBrush(RGB(0xE2, 0xB2, 0x3E));
    RECT tab  = { sz / 8, sz / 5, sz / 8 + sz / 3, sz / 5 + sz / 6 };
    RECT body = { sz / 8, sz / 5 + sz / 6 - 1, sz - sz / 8, sz - sz / 5 };
    FillRect(cv.dc, &tab, fb);
    FillRect(cv.dc, &body, fb);
    DeleteObject(fb);
    return CanvasEnd(&cv, sz, NULL);
}

// 读注册表 DefaultIcon 值并提取图标。值形如 "路径[,索引]"（负索引 = 资源 ID），
// 引号包路径也认；REG_EXPAND_SZ 的环境变量由 RegGetValueW 自动展开。
// src：%1/%0 占位符的替换源——exefile 的 DefaultIcon 就是 "%1"（用文件自己当图标）
static HICON IconFromDefaultKey(const WCHAR *subkey, const WCHAR *src, int want)
{
    WCHAR val[600];
    DWORD cb = sizeof val;
    if (RegGetValueW(HKEY_CLASSES_ROOT, subkey, NULL, RRF_RT_REG_SZ,
                     NULL, val, &cb) != ERROR_SUCCESS || !val[0])
        return NULL;
    int idx = 0;
    WCHAR *icon = val;
    if (*icon == L'"') {                       // "带引号的路径",索引
        WCHAR *e = wchr_(icon + 1, L'"');
        if (!e) return NULL;
        *e = 0;
        if (e[1] == L',') idx = wToI(e + 2);
        icon = icon + 1;
    } else {
        WCHAR *c = wrchr_(icon, L',');        // 从右往左找逗号（路径可能含逗号）
        if (c && c[1]) { *c = 0; idx = wToI(c + 1); }
    }
    if (!icon[0]) return NULL;
    if (!wcmp_(icon, L"%1") || !wcmp_(icon, L"%0")) icon = (WCHAR *)src;
    return IconFromImage(icon, want, idx);
}

// 文档类型关联图标：扩展名 → ProgID → DefaultIcon。手工走注册表，
// 不碰 SHGetFileInfo 的 shell 图标管线（内存红线）。顺序与资源管理器
// 一致：先用户选择（FileExts\UserChoice）再退机器默认——反了会显示
// 用户已换掉的旧关联图标
static HICON AssocIcon(const WCHAR *path, int want)
{
    const WCHAR *ext = wrchr_(path, L'.');
    if (!ext || wlen_(ext) < 2 || wlen_(ext) > 30) return NULL;
    WCHAR key[300];
    WCHAR uc[300];
    if (wfmt(uc, ACNT(uc),
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FileExts\\%s\\UserChoice",
                 ext) < ACNT(uc)) {
        WCHAR up[128];
        DWORD cb = sizeof up;
        if (RegGetValueW(HKEY_CURRENT_USER, uc, L"ProgID", RRF_RT_REG_SZ,
                         NULL, up, &cb) == ERROR_SUCCESS && up[0]) {
            if (wfmt(key, ACNT(key), L"%s\\DefaultIcon", up) < ACNT(key)) {
                HICON h = IconFromDefaultKey(key, path, want);
                if (h) return h;
            }
        }
    }
    WCHAR progid[128];
    DWORD cb = sizeof progid;
    if (RegGetValueW(HKEY_CLASSES_ROOT, ext, NULL, RRF_RT_REG_SZ,
                     NULL, progid, &cb) == ERROR_SUCCESS && progid[0]) {
        if (wfmt(key, ACNT(key), L"%s\\DefaultIcon", progid) < ACNT(key))
            return IconFromDefaultKey(key, path, want);
    }
    return NULL;
}

// 文件夹图标：Directory\DefaultIcon（系统真实文件夹），失败退手绘琥珀文件夹
static HICON FolderIcon(const WCHAR *path, int want)
{
    HICON h = IconFromDefaultKey(L"Directory\\DefaultIcon", path, want);
    return h ? h : MakeFolderIcon(want);
}

// 兜底：SHGetFileInfo 取资源管理器同款图标。会拉起 shell 图标管线（文件头内存
// 红线所禁），故只在前面的轻量链路全部失败时才走到——代价仅由确实解不出的
// 文件类型承担（如 Win11 新版记事本的打包应用关联、本机无关联的 .doc）。
// 返回的句柄归我们所有（ownIcon=TRUE），DropIcon 时销毁
static HICON ShellIcon(const WCHAR *path)
{
    SHFILEINFOW fi = { 0 };
    if (SHGetFileInfoW(path, 0, &fi, sizeof fi, SHGFI_ICON | SHGFI_LARGEICON) && fi.hIcon)
        return fi.hIcon;                        // 32px：绘制时 DrawIconEx 缩到格宽
    return NULL;
}

// shell 命名空间项（回收站/此电脑/控制面板…）的图标：路径是 "::{CLSID}"
// 解析名，SHGetFileInfo 直接吃字符串不认，经 SHParseDisplayName
// 拿 PIDL 再走 SHGFI_PIDL 就能取到资源管理器同款真图标。纯注册表/
// 内存操作，无文件系统 I/O，UI 线程安全
static HICON NamespaceIcon(const WCHAR *path)
{
    PIDLIST_ABSOLUTE pidl;
    if (FAILED(SHParseDisplayName(path, NULL, &pidl, 0, NULL))) return NULL;
    SHFILEINFOW fi = { 0 };
    DWORD_PTR ok = SHGetFileInfoW((LPCWSTR)pidl, 0, &fi, sizeof fi,
                                  SHGFI_ICON | SHGFI_PIDL | SHGFI_LARGEICON);
    CoTaskMemFree(pidl);
    return ok ? fi.hIcon : NULL;               // 32px：绘制时 DrawIconEx 缩到格宽
}

// shell 虚拟项图标随状态变化（回收站空/满，与桌面同款状态感知）。
// 缓存一次就冻结，故唤醒时重取：先取新再换旧，绘制无空窗。
// 刻意不做心跳刷新——SHGetFileInfo 在 shell 忙时同步阻塞 UI 线程，
// 定时触发等于埋雷；唤醒是用户主动动作，时机安全
static void RefreshVirtualIcons(void)
{
    if (g_menuOpen || g_dlgOpen) return;   // 菜单/对话框模态期间回避 shell 调用：
                                           // SHGetFileInfo 在 shell 忙时同步阻塞，会卡 UI
    for (int i = 0; i < g_nItems; i++) {
        if (!IsVirtualPath(g_items[i].path)) continue;
        HICON h = NamespaceIcon(g_items[i].path);
        if (!h) continue;
        if (g_items[i].ownIcon && g_items[i].icon) DestroyIcon(g_items[i].icon);
        g_items[i].icon = h;
        g_items[i].ownIcon = TRUE;
        g_items[i].iconTried = TRUE;
        for (int v = 0; v < ViewCount(); v++)       // 在当前视图里才需局部重绘
            if (ItemAtView(v) == i) { InvalidateCell(v); break; }
    }
}

static HICON IconFor(const WCHAR *path, int want)
{
    HICON h = NULL;
    // shell 命名空间解析名（"::{CLSID}"）：不进文件系统检查/扩展名关联链，
    // 直接问 shell 要图标（状态感知，见 RefreshVirtualIcons）
    if (IsVirtualPath(path))
        return NamespaceIcon(path);
    // 网络路径/URL 整体早退：不做任何路径 I/O（断连映射盘会阻塞数秒且
    // 阻塞在 UI 线程），图标只按扩展名走注册表关联链；解析不出时返回
    // NULL，由 EnsureIcon 落到通用图标
    if (!PathCheckable(path))
        return AssocIcon(path, want);
    BOOL isDir = FALSE;
    {
        DWORD a = GetFileAttributesW(path);
        isDir = a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
    }
    if (isDir) {
        h = FolderIcon(path, want);
    } else if (HasExt(path, L".lnk")) {
        LnkInfo lnk;
        if (ParseLnk(path, &lnk)) {
            if (lnk.iconLoc[0]) {
                if (PathCheckable(lnk.iconLoc))
                    h = IconFromImage(lnk.iconLoc, want, lnk.iconIdx);
                else
                    h = AssocIcon(lnk.iconLoc, want);   // 图标位置在网络盘：注册表兜底
            }
            if (!h && lnk.target[0]) {
                if (!PathCheckable(lnk.target)) {
                    h = AssocIcon(lnk.target, want);    // 目标在网络盘：注册表兜底
                } else {
                    DWORD ta = GetFileAttributesW(lnk.target);
                    if (ta != INVALID_FILE_ATTRIBUTES && (ta & FILE_ATTRIBUTE_DIRECTORY))
                        h = FolderIcon(lnk.target, want);   // 指向文件夹的快捷方式
                    else {
                        h = IconFromImage(lnk.target, want, 0);
                        if (!h) h = ShellIcon(lnk.target);  // 目标：资源管理器同款
                    }
                }
            }
        }
    } else {
        h = IconFromImage(path, want, 0);
    }
    if (!h) h = AssocIcon(path, want);          // 文档类型：注册表关联图标兜底
    if (!h) h = ShellIcon(path);                // 最终兜底：资源管理器同款
    return h;
}

static void DropIcon(int i)
{
    if (g_items[i].ownIcon && g_items[i].icon) DestroyIcon(g_items[i].icon);
    g_items[i].icon = NULL;
    g_items[i].ownIcon = FALSE;
    g_items[i].iconTried = FALSE;
}

static void DropAllIcons(void)
{
    for (int i = 0; i < g_nItems; i++) DropIcon(i);
}

static void EnsureIcon(int i)
{
    if (g_items[i].iconTried) return;
    g_items[i].iconTried = TRUE;
    if (!g_items[i].path[0]) return;
    WCHAR abs[MAX_PATH];
    HICON h = IconFor(AbsPath(g_items[i].path, abs, ACNT(abs)), IconSize());
    if (h) { g_items[i].icon = h; g_items[i].ownIcon = TRUE; }
    else    g_items[i].icon = LoadIconW(NULL, IDI_APPLICATION);   // 共享图标，不销毁
}

// ---------------------------------------------------------------- 条目与分组
// 条目文本字段的唯一写入口：新建/换目标/粘贴三条路径共用，截断规则只此一处
static void ItemSetText(Item *it, const WCHAR *name, const WCHAR *path,
                        const WCHAR *args, const WCHAR *tip)
{
    wcpy(it->name, ACNT(it->name), name);
    wcpy(it->path, ACNT(it->path), path);
    MakeRelative(it->path);   // exe 目录下的目标存相对：新建/换目标/粘贴/ini 读入四处共用此收敛
    wcpy(it->args, ACNT(it->args), args ? args : L"");
    wcpy(it->tip, ACNT(it->tip), tip ? tip : L"");
    // 有路径却没名字（手改配置里 N= 留空、或将来漏传）：退回路径取名。
    // 这里是条目文字的**唯一入口**（新建/换目标/粘贴/ini 读入都过它），名字
    // 为空只该发生在“路径也为空”的空位占位上
    if (!it->name[0] && it->path[0]) NameFromPath(it->path, it->name, ACNT(it->name));
}

static int AddItemRaw(const WCHAR *name, const WCHAR *path, int group,
                      const WCHAR *args, const WCHAR *tip)
{
    if (g_nItems >= MAX_ITEMS) return -1;
    Item *it = &g_items[g_nItems];
    ZeroMemory(it, sizeof *it);
    ItemSetText(it, name, path, args, tip);
    it->group = group;
    g_nItems++;
    ViewDirty();
    return g_nItems - 1;
}

static void NameFromPath(const WCHAR *path, WCHAR *out, int cch)
{
    const WCHAR *p = wrchr_(path, L'\\');
    p = p ? p + 1 : path;
    const WCHAR *dot = wrchr_(p, L'.');
    // 只剥"真扩展名"：点必须落在首字符之后。".workbuddy"/".gitignore" 这类
    // 点开头的名字（隐藏目录/文件的命名习惯）从首字符剥会剩一个 "."，
    // 连同 "archive.tar.gz" 只剥最后一截的规则一样，都是取"最后一个真扩展名"。
    // 一遍扫到"结尾或扩展名点"即停，不再 wcslen + 再拷一遍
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

// 写归属立即作废视图。批量改号期间成员表不完整，滚位由整个命令结束时钳制。
static void ItemSetGroup(int ii, int group)
{
    if (ii < 0 || ii >= g_nItems) return;
    g_items[ii].group = group;
    ViewDirty();
}

// slots 按原始下标递增，每次只搬动两个删除点之间的保留条目。
static void RemoveItems(const int *slots, int count)
{
    for (int i = 0; i < count; ++i) {
        int at = slots[i];
        int end = i + 1 < count ? slots[i + 1] : g_nItems;
        DropIcon(at);
        int keep = end - at - 1;
        if (keep > 0)
            memmove(&g_items[at - i], &g_items[at + 1], (size_t)keep * sizeof(Item));
    }
    g_nItems -= count;
    ViewDirty();
}

// 分组名的唯一写入口：新建 / 重命名两处共用（空名落成「未命名」只此一处）
static void GroupSetName(int gi, const WCHAR *name)
{
    wcpy(g_groups[gi].name, ACNT(g_groups[gi].name),
         (name && name[0]) ? name : L"未命名");   // 空名字＝看不见的分组页签
}

static int AddGroup(const WCHAR *name)
{
    if (g_nGroups >= MAX_GROUPS) return -1;
    GroupSetName(g_nGroups, name);
    g_groups[g_nGroups].scroll = 0;
    return g_nGroups++;
}

// 默认落组：第一分组；一个分组都没有时兜底建“常用”（删光后拖入仍可落）
static int DefaultGroup(void)
{
    if (g_nGroups <= 0) AddGroup(L"常用");
    return 0;
}

// 新增条目的落组：当前分组（当前组失效——如删空——则回落首组）
static int TargetGroup(void)
{
    if (g_curGroup >= g_nGroups) return DefaultGroup();
    return g_curGroup;
}

// ---------------------------------------------------------------- 分组视图
static void RefreshGroupView(void)
{
    RefreshHoverView();
    UpdateTrayTip();
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void SelectGroup(int gi)
{
    ClearFilter();
    if (!SwitchGroup(gi)) return;
    RefreshGroupView();
    UpdateWindow(g_hwnd);   // 滚轮连发时 WM_PAINT 会被消息饿死，立即同步重绘
}

// 内容改变时刷新视图与托盘，再提交配置。纯切组只更新显示。
static void SyncAndSave(void)
{
    RefreshGroupView();
    SaveConfig();
}

// ---------------------------------------------------------------- 撤销
// 破坏性操作（清格/删格/删组/粘贴覆盖/整批拖放/格子换组）前压入全量状态快照，
// Ctrl+Z 弹出恢复，Ctrl+Y 再推回去。紧凑序列化：空格只占 2 字节（内容标志+组号），
// 非空格才带全部文本字段——典型配置几十 KB，128 条全满最坏 ~150KB/层；HeapAlloc
// 按需分配、两栈各限 5 层、满则丢最旧。快照语义是“回到这次破坏之前”：期间夹着的
// 非破坏性改动（改名/拖拽互换）会被一并还原——快照 undo 的已知取舍。
// 撤销与重做是同一段码的两向：回退前先把“此刻”存进对面栈（SnapStep），
// 所以两栈都只存“整状态”，不存增量，也就不存在两侧还原逻辑跑偏的可能。
#define UNDO_MAX 5
typedef struct { BYTE *data; } Snap;
static Snap g_undo[UNDO_MAX], g_redo[UNDO_MAX];
static int  g_undoN = 0, g_redoN = 0;

// 当前全量状态的序列化：算长、写、读三处共用 SZ_*，改字段宽不会再有哪一处错位
static BYTE *SnapSave(void)
{
    int nb = 0;
    for (int i = 0; i < g_nItems; i++) if (g_items[i].path[0]) nb++;
    // 布局：3 个 int（nItems/nGroups/curGroup）+ 分组数组 + 每条目 2 字节头
    //（内容标志+组号），非空条目再带 name/path/args/tip 全部文本
    int size = 12 + g_nGroups * SZ_GROUP + g_nItems * 2
             + nb * (SZ_ITEM_NAME + SZ_ITEM_PATH + SZ_ITEM_ARGS + SZ_ITEM_TIP);
    BYTE *base = (BYTE *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)size);
    if (!base) return NULL;             // 分配失败：本次操作不进撤销，功能降级不影响主流程
    BYTE *w = base;
    *(int *)w = g_nItems;   w += 4;
    *(int *)w = g_nGroups;  w += 4;
    *(int *)w = g_curGroup; w += 4;
    RememberGroupScroll();
    memcpy(w, g_groups, (size_t)g_nGroups * SZ_GROUP);
    w += g_nGroups * SZ_GROUP;
    for (int i = 0; i < g_nItems; i++) {
        *w++ = g_items[i].path[0] ? 1 : 0;
        *w++ = (BYTE)g_items[i].group;
        if (g_items[i].path[0]) {
            memcpy(w, g_items[i].name, SZ_ITEM_NAME); w += SZ_ITEM_NAME;
            memcpy(w, g_items[i].path, SZ_ITEM_PATH); w += SZ_ITEM_PATH;
            memcpy(w, g_items[i].args, SZ_ITEM_ARGS); w += SZ_ITEM_ARGS;
            memcpy(w, g_items[i].tip, SZ_ITEM_TIP);   w += SZ_ITEM_TIP;
        }
    }
    return base;
}

// 满则丢最旧后压入：b 的所有权归栈
static void SnapPush(Snap *st, int *n, BYTE *b)
{
    if (*n == UNDO_MAX) {
        HeapFree(GetProcessHeap(), 0, st[0].data);
        memmove(st, st + 1, (size_t)(UNDO_MAX - 1) * sizeof(Snap));
        (*n)--;
    }
    st[*n].data = b;
    (*n)++;
}

// 弹出一层，所有权转给调用方；空栈返回 NULL
static BYTE *SnapTake(Snap *st, int *n)
{
    if (!*n) return NULL;
    BYTE *b = st[--(*n)].data;
    st[*n].data = NULL;
    return b;
}

// 整栈释放：新的破坏性操作一开，前进方向的旧历史就无意义了
static void SnapDropAll(Snap *st, int *n)
{
    while (*n) HeapFree(GetProcessHeap(), 0, SnapTake(st, n));
}

static BOOL UndoPush(void)
{
    BYTE *b = SnapSave();
    // 重做历史先断：失败的快照也要断。新的破坏性操作一开，前进方向的旧状态就
    // 无意义了；留着它，Ctrl+Y 会把「刚做的这次操作」整个弹掉（比不能重做更糟）
    SnapDropAll(g_redo, &g_redoN);
    // 分配失败：本次操作不进撤销。沉默的后果是 Ctrl+Z 静默跳过一层、回到更早的
    // 状态——用户会以为“撤销把这个也一起撤了”，必须出声
    if (!b) { Notify(L"内存不足：这次操作没进撤销栈"); return FALSE; }
    SnapPush(g_undo, &g_undoN, b);
    return TRUE;
}

// 反序列化整份状态：图标/槽位/视图/配置一起跟上
static void SnapLoad(const BYTE *r)
{
    // 现存图标先销毁：快照恢复会整槽覆写，挂着不放就漏了
    DropAllIcons();
    g_nItems   = *(const int *)r; r += 4;
    g_nGroups  = *(const int *)r; r += 4;
    g_curGroup = *(const int *)r; r += 4;
    if (g_nItems < 0 || g_nItems > MAX_ITEMS ||
        g_nGroups < 0 || g_nGroups > MAX_GROUPS) {   // 自产快照不该到这里：纯防御
        g_nItems = 0;
        g_nGroups = 0;
        g_curGroup = 0;
    }
    g_curGroup = ClampGroup(g_curGroup);
    memcpy(g_groups, r, (size_t)g_nGroups * SZ_GROUP);
    r += g_nGroups * SZ_GROUP;
    for (int i = 0; i < g_nItems; i++) {
        BOOL has = *r++ != 0;
        int grp = *r++;
        Item *it = &g_items[i];
        ZeroMemory(it, sizeof *it);
        it->group = grp;
        if (has) {
            memcpy(it->name, r, SZ_ITEM_NAME); r += SZ_ITEM_NAME;
            memcpy(it->path, r, SZ_ITEM_PATH); r += SZ_ITEM_PATH;
            memcpy(it->args, r, SZ_ITEM_ARGS); r += SZ_ITEM_ARGS;
            memcpy(it->tip, r, SZ_ITEM_TIP);   r += SZ_ITEM_TIP;
        }
    }
    g_filter[0] = 0;        // 整体恢复只刷新最终视图，避免清过滤时提前刷新一遍
    g_searchInput = FALSE;
    AlignScrolls();         // 快照可能使用了旧行距
    RestoreGroupView();
    SyncAndSave();
}

// 两个方向共用的一次回退：先把“此刻”存进对面栈，再恢复本栈顶——
// 撤销是重做的逆，两段代码只差参数顺序，所以只留这一份
static BOOL SnapStep(Snap *from, int *fn, Snap *to, int *tn)
{
    BYTE *back = SnapTake(from, fn);
    if (!back) return FALSE;
    BYTE *now = SnapSave();
    SnapLoad(back);
    HeapFree(GetProcessHeap(), 0, back);
    if (now) SnapPush(to, tn, now);
    return TRUE;
}

static BOOL UndoPop(void) { return SnapStep(g_undo, &g_undoN, g_redo, &g_redoN); }
static BOOL RedoPop(void) { return SnapStep(g_redo, &g_redoN, g_undo, &g_undoN); }

// 撤销/重做的对外唯一入口：回退一层并给一个可见回执。格子菜单 / 标题菜单 /
// Ctrl+Z / Ctrl+Y 四处共用——回执文案与“只在真回退了才提示”的语义只在这里
static void UndoCmd(void) { if (UndoPop()) Notify(L"已撤销"); }
static void RedoCmd(void) { if (RedoPop()) Notify(L"已重做"); }

// ---------------------------------------------------------------- 槽位操作
// 槽位模型：格子是固定槽位，条目住在槽位里。清空不挪其他格子；插入/删除才挪。

// 条目容量到顶：插入格子 / 粘贴新格两条静默失败共用一句。
// 刻意不放进 AddItemRaw——配置装载也走它，装不下的行另有 .bak 兜底，
// 启动时弹一条「格子已满」是噪音，而用户手动加格子时一声不吭才是缺陷
static void NotifyItemsFull(void)
{
    NotifyFmt(L"格子已满（最多 %d 个）：先删掉一些再加", MAX_ITEMS);
}

// 侧栏接收一格。搜索结果可能来自别组，拖到当前组时也要刷新。
static BOOL MoveItemToGroup(int ii, int group)
{
    if (ii < 0 || ii >= g_nItems || group < 0 || group >= g_nGroups || g_items[ii].group == group) return FALSE;
    UndoPush();
    ItemSetGroup(ii, group);
    ClampScroll();
    SwitchGroup(group);
    for (int v = 0; v < ViewCount(); v++) {
        if (ItemAtView(v) == ii) {
            ScrollCellIntoView(v);
            break;
        }
    }
    SyncAndSave();
    return TRUE;
}

// 同一个置换同时作用于条目和当前分组。
static int MovedGroupIndex(int group, int from, int to)
{
    if (group == from) return to;
    if (from < group && group <= to) return group - 1;
    if (to <= group && group < from) return group + 1;
    return group;
}

static void MoveGroup(int from, int to)
{
    if (from < 0 || to < 0 || from >= g_nGroups || to >= g_nGroups || from == to) return;
    UndoPush();   // 分组顺序与组的归属都在快照里：不压栈，Ctrl+Z 就越过这次重排去撤上一次
    Group tmp = g_groups[from];
    if (from < to)
        memmove(&g_groups[from], &g_groups[from + 1], (size_t)(to - from) * sizeof(Group));
    else
        memmove(&g_groups[to + 1], &g_groups[to], (size_t)(from - to) * sizeof(Group));
    g_groups[to] = tmp;
    for (int i = 0; i < g_nItems; i++) {
        int group = MovedGroupIndex(g_items[i].group, from, to);
        if (group != g_items[i].group) ItemSetGroup(i, group);
    }
    g_curGroup = MovedGroupIndex(g_curGroup, from, to);
    ViewDirty();
    ClampScroll();
    SyncAndSave();
}

// 在调用方压栈后才创建分组和空格。位置超过剩余容量时优先留一格给实际内容。
// 搜索结果不是完整的组，过滤时只能替换命中项或追加，不能向结果集补空格。
static int ReserveSlot(int vi, int group)
{
    int ii = ItemAtView(vi);
    if (ii >= 0) return ii;
    if (g_nItems >= MAX_ITEMS) return -1;
    if (group < 0) group = TargetGroup();
    int have = ViewCount();
    if (!g_filter[0] && vi - have < MAX_ITEMS - g_nItems) {
        for (; have < vi; have++) AddItemRaw(L"", L"", group, NULL, NULL);
    }
    return AddItemRaw(L"", L"", group, NULL, NULL);
}

// 交换整格，返回实际落点供消息层局部重绘。无效落点沿用落到末格的规则。
static int SwapSlots(int from, int to)
{
    int source = ItemAtView(from);
    int count = ViewCount();
    int limit = count + (g_filter[0] ? 0 : MAX_ITEMS - g_nItems);
    if (to < 0) to = count - 1;
    if (to >= limit) to = limit - 1;
    if (source < 0 || from == to) return from;
    UndoPush();
    int dest = ReserveSlot(to, -1);
    if (dest < 0) return from;
    Item tmp = g_items[source];
    g_items[source] = g_items[dest];
    g_items[dest] = tmp;
    ViewDirty();
    ClampScroll();
    SaveConfig();
    return to;
}

// 槽位操作共用的收尾：视图重算 + 滚动钳制 + 数据变更统一收尾
static void SlotOpRefresh(void)
{
    ViewDirty();
    ClampScroll();
    SyncAndSave();
}

// 只移动指定组的非空条目。记录原槽位后稳定插入，空位、同名次序和图标所有权都保留。
static void SortGroupByName(int group)
{
    int slots[MAX_ITEMS], count = 0;
    BOOL changed = FALSE;
    for (int i = 0; i < g_nItems; ++i) {
        if (g_items[i].group != group || IsBlank(i)) continue;
        slots[count] = i;
        int pos = count++;
        while (pos > 0 && CompareStringEx(LOCALE_NAME_USER_DEFAULT, NORM_IGNORECASE | SORT_DIGITSASNUMBERS,
                                         g_items[slots[pos - 1]].name, -1, g_items[i].name, -1,
                                         NULL, NULL, 0) == CSTR_GREATER_THAN) pos--;
        if (slots[pos] == i) continue;
        if (!changed) UndoPush();
        changed = TRUE;
        Item item = g_items[i];
        for (int j = count - 1; j > pos; --j) g_items[slots[j]] = g_items[slots[j - 1]];
        g_items[slots[pos]] = item;
    }
    if (changed) SlotOpRefresh();
    else Notify(L"已按名称排序");
}

// 在视图位 vi 前插入一个空格（其后条目整体后移）；vi 超出视图则追加到末尾
static void InsertSlotAt(int vi)
{
    if (g_nItems >= MAX_ITEMS) { NotifyItemsFull(); return; }
    UndoPush();            // 插格让后面的槽位整体后移，是破坏性写：Ctrl+Z 能撤回
    ClearFilter();         // 过滤视图下 vi 是搜索结果的格位，全量视图里对不上（与拖放同款）
    int at = ItemAtView(vi);
    int pos = (at >= 0) ? at : g_nItems;
    int g = TargetGroup();
    memmove(&g_items[pos + 1], &g_items[pos], (size_t)(g_nItems - pos) * sizeof(Item));
    ZeroMemory(&g_items[pos], sizeof g_items[pos]);
    g_nItems++;
    ItemSetGroup(pos, g);
    SlotOpRefresh();
}

// 清空视图位 vi 的条目成空格：槽位保留，其他格子原位不动
static void ClearSlotAt(int vi)
{
    int at = ItemAtView(vi);
    if (at < 0) return;
    UndoPush();
    int g = g_items[at].group;            // 空格留在原来的组里
    DropIcon(at);
    ZeroMemory(&g_items[at], sizeof g_items[at]);
    ItemSetGroup(at, g);
    SlotOpRefresh();
}

// 删除视图位 vi 的整个槽位（条目一并删除，其后条目前移）
static void DeleteSlotAt(int vi)
{
    int at = ItemAtView(vi);
    if (at < 0) return;
    UndoPush();
    RemoveItems(&at, 1);
    SlotOpRefresh();
}

// 只清理本地固定盘上的失效项。可移动盘暂时离线时保留入口，空位也原样保留。
// UNC、URL 与映射盘不查文件属性，避免用户主动唤醒时卡在不可达的远程文件系统上。
static BOOL PruneInvalidItems(void)
{
    BYTE types[26];
    memset(types, DRIVE_UNCHECKED, sizeof types);
    int slots[MAX_ITEMS], count = 0;
    for (int i = 0; i < g_nItems; ++i) {
        WCHAR abs[MAX_PATH];
        const WCHAR *path = AbsPath(g_items[i].path, abs, ACNT(abs));
        if (PathDriveType(path, types) != DRIVE_FIXED) continue;
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) slots[count++] = i;
    }
    if (!count) return FALSE;
    UndoPush();
    RemoveItems(slots, count);
    ClampScroll();
    return TRUE;
}

// 手动体检：与启动修剪同一套判定（PruneInvalidItems），回执说清删了几条。
// 删除可撤销所以不弹确认框；U 盘/网络路径按同一策略跳过，回执里如实说明
static void SweepCmd(void)
{
    int before = g_nItems;
    BOOL removed = PruneInvalidItems();
    // 数据变更走统一收尾：删掉的可能正是悬停格——不重算就留着死条目的名字，
    // 而回车启动的是顺移上来的下一个（纯 SaveConfig 只落盘、不收尾）
    if (removed) SyncAndSave();
    WCHAR msg[128];
    if (removed) wfmt(msg, ACNT(msg), L"已清理 %d 个失效项（Ctrl+Z 可撤销）", before - g_nItems);
    else         wcpy(msg, ACNT(msg), L"没有可清理的失效项（U 盘/网络路径不参与）");
    Notify(msg);
}

static void DeleteGroup(int i)
{
    if (i < 0 || i >= g_nGroups) return;    // 分组由用户自主管理，首组也可删除
    UndoPush();
    int slots[MAX_ITEMS], count = 0;
    for (int k = 0; k < g_nItems; ++k) {
        int group = g_items[k].group;
        if (group == i) slots[count++] = k;
    }
    RemoveItems(slots, count);
    if (i + 1 < g_nGroups) {
        memmove(&g_groups[i], &g_groups[i + 1], (size_t)(g_nGroups - i - 1) * sizeof(Group));
    }
    g_nGroups--;
    // 分组数组收缩后，再按新编号更新留下来的条目。
    for (int k = 0; k < g_nItems; k++)
        if (g_items[k].group > i) ItemSetGroup(k, g_items[k].group - 1);
    if (g_curGroup == i && !g_filter[0]) {
        g_curGroup = ClampGroup(i);
        RestoreGroupView();
    } else {
        if (g_curGroup > i) g_curGroup--;
        g_curGroup = ClampGroup(g_curGroup);
        ViewDirty();
        ClampScroll();
        ClampGrpScroll();
    }
    SyncAndSave();
}

// ---------------------------------------------------------------- 启动
// 常规启动一律 CreateProcess：ShellExecuteW 会把 WinRT 启动栈
// （Windows.System.Launcher → Windows.Storage 等约 15MB）拉进进程且常驻不卸。
// ShellExecuteW 只留给 runas 提权和 CreateProcess 不认识的目标兜底。

// 命令行容量：exe 路径与参数两个字段的最坏宽度 + 两枚引号 + 一个空格 + NUL 的余量。
// 从前四处各写一个手算值（CreateRun 的 MAX_PATH+208、OpenLocation 的 +16、Run 注册表值
// 的 +4 与读取侧的 +8），四个都是「args 字段宽 192」这条知识的副本：字段一改宽，
// 命令行就在别处静默截断——而截断后的命令行会去启动另一个程序
#define CMD_MAX (ACNT(((Item *)0)->path) + ACNT(((Item *)0)->args) + 8)

// 命令行的唯一构造点（CreateProcess 与 Run 注册表值共用）：exe 恒加引号（路径可含
// 空格），args 非空才接在后面。wfmt 写满即停，返回 cch-1 与「刚好写满」不可区分——
// 取保守侧报失败：宁可启动失败，也不拿半截命令行去跑别的程序
static BOOL CmdLine(WCHAR *dst, int cch, const WCHAR *exe, const WCHAR *args)
{
    return wfmt(dst, cch, L"\"%s\"%s%s", exe, args[0] ? L" " : L"", args) < cch - 1;
}

// 目标自己的目录：直启时的默认工作目录（Explorer 的惯例）。裸命令名（`explorer.exe`
// 这类靠 PATH 找的）返回空串——那种情况只能继承调用方的 CWD。装不下也返回空串：
// 宁可继承，也不拿一个被截断、不存在的路径去当 CWD（CreateProcess 会直接失败）
static const WCHAR *DirOf(const WCHAR *path, WCHAR *out, int cch)
{
    out[0] = 0;
    const WCHAR *p = wrchr_(path, L'\\');
    if (!p) return out;
    int n = (int)(p - path);
    if (n >= cch) return out;
    for (int i = 0; i < n; i++) out[i] = path[i];
    if (n && out[n - 1] == L':') out[n++] = L'\\';   // "C:\\x.exe" 的目录是 "C:\\" 而不是 "C:"
    out[n] = 0;
    return out;
}

static BOOL CreateRun(const WCHAR *exe, const WCHAR *args, const WCHAR *work)
{
    WCHAR cmd[CMD_MAX], dir[MAX_PATH];
    if (!CmdLine(cmd, ACNT(cmd), exe, args)) return FALSE;
    // 调用方给的工作目录（.lnk 里那个）优先；没给就用目标自己的目录。
    // 继承我们的 CWD 是一类静默错结果：自启时 CWD 是 System32，便携程序找
    // 自己旁边的配置、`cmd /c x.bat` 里的相对路径都会落到别的目录去
    if (!work[0]) work = DirOf(exe, dir, ACNT(dir));
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    ZeroMemory(&si, sizeof si);
    si.cb = sizeof si;
    ZeroMemory(&pi, sizeof pi);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL,
                             work[0] ? work : NULL, &si, &pi);
    if (ok) {
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return ok;
}

static BOOL Launch(int idx, BOOL asAdmin)
{
    if (idx < 0 || idx >= g_nItems) return FALSE;
    const Item *it = &g_items[idx];
    WCHAR abs[MAX_PATH];
    const WCHAR *path = AbsPath(it->path, abs, ACNT(abs));
    if (!path[0]) return FALSE;                  // 空格：没有可启动的目标
    if (!asAdmin) {
        if (HasExt(path, L".lnk")) {
            LnkInfo lnk;
            // 必须用绝对化后的 path：it->path 可能是相对存储，CreateFileW 按
            // 进程 CWD 解析（自启时在 System32），相对 .lnk 会静默解析失败
            if (ParseLnk(path, &lnk) && lnk.target[0]) {
                // .lnk 的工作目录常含环境变量（如 Git CMD 的 %HOMEDRIVE%%HOMEPATH%），
                // CreateProcess 不展开 lpCurrentDirectory：不先展开直启必败，
                // 白白退到 shell 兜底路径
                WCHAR wexp[MAX_PATH];
                const WCHAR *work = lnk.work;
                if (work[0] && ExpandEnvironmentStringsW(work, wexp, ACNT(wexp)) && wexp[0])
                    work = wexp;
                if (CreateRun(lnk.target, it->args[0] ? it->args : lnk.args, work))
                    return TRUE;
            }
        } else if (CreateRun(path, it->args, L"")) {
            return TRUE;
        }
        // CreateProcess 不认识的目标（文件夹/文档/协议）：退回 shell
    }
    // ShellExecuteW 返回值 ≤32 即失败（SE_ERR_*）；调用方据此给启动反馈
    WCHAR sdir[MAX_PATH];
    const WCHAR *sd = DirOf(path, sdir, ACNT(sdir));
    return (INT_PTR)ShellExecuteW(g_hwnd, asAdmin ? L"runas" : L"open", path,
                                  it->args[0] ? it->args : NULL,
                                  sd[0] ? sd : NULL, SW_SHOWNORMAL) > 32;
}

static void OpenLocation(const WCHAR *path)
{
    WCHAR abs[MAX_PATH], args[CMD_MAX];
    path = AbsPath(path, abs, ACNT(abs));
    wfmt(args, ACNT(args), L"/select,\"%s\"", path);
    CreateRun(L"explorer.exe", args, L"");
}

// ---------------------------------------------------------------- 配置 I/O
// 配置文件一行最长多少 WCHAR：写侧缓冲、读侧行缓冲、落盘缓冲的余量全由它派生。
// 三处曾各写 1200/3600/4096 且只靠注释约束——调大任一侧字段上限就会静默截断字段
// （读回的路径/参数损坏），这是数据丢失而不是显示问题。
// 最坏情况：每个字符都落进转义表变成 %XX（3 个 WCHAR）
#define ESC_MAX(n)    ((n) * 3)
// 旧版按字段字节数预留 WCHAR。保留可读行长下限，字段增长时按实际字符数扩容。
#define ITEM_LINE_CCH (ESC_MAX(ACNT(((Item *)0)->name) + ACNT(((Item *)0)->path) + \
                               ACNT(((Item *)0)->args) + ACNT(((Item *)0)->tip)) + 32)
#define LEGACY_LINE_CCH 3608
#define LINE_MAX      (ITEM_LINE_CCH > LEGACY_LINE_CCH ? ITEM_LINE_CCH : LEGACY_LINE_CCH)
#define LINE_BYTES    (LINE_MAX * 3 + 1)   // UTF-8 最坏字节数，含 NUL
_Static_assert(LINE_MAX >= ESC_MAX(CCH_GROUP_NAME) + 16, "LINE_MAX 要容得下组名行");

static void IniPath(void)
{
    SelfPath(g_ini, ACNT(g_ini));
    WCHAR *p = wrchr_(g_ini, L'\\');
    if (p) {
        p[1] = 0;
        wcpy(g_exeDir, ACNT(g_exeDir), g_ini);   // 此刻 g_ini 恰为“目录\”：直接存作解析基准
    }
    wcat(g_ini, ACNT(g_ini), ININAME);
}

typedef struct { HANDLE f; BYTE buf[4096]; int len, pos; BOOL first; } RdCtx;

static BOOL RdRefill(RdCtx *r)
{
    if (r->pos < r->len) return TRUE;
    DWORD n = 0;
    if (!ReadFile(r->f, r->buf, sizeof r->buf, &n, NULL)) { r->len = r->pos = 0; return FALSE; }
    r->pos = 0;
    r->len = (int)n;
    return n > 0;
}

static BOOL RdLine(RdCtx *r, WCHAR *out, int cch)
{
    // 行缓冲按字节算，上限取自 LINE_BYTES（与写侧 FmtLine 同一个宏）：
    // 一条含中文路径的行每字 UTF-8 至多 3 字节，缓冲小于它就会把超出的字段
    // 静默截掉（读回的路径/参数损坏）
    static BYTE line[LINE_BYTES];   // 静态化：帧压在 4KB 以下，编译器不发 __chkstk
    int n = 0;
    for (;;) {
        if (r->pos >= r->len && !RdRefill(r)) {
            if (n == 0) return FALSE;
            break;
        }
        BYTE c = r->buf[r->pos++];
        if (c == '\n') break;
        if (n < (int)sizeof line) line[n++] = c;
    }
    if (n > 0 && line[n - 1] == '\r') n--;
    // 先严格按 UTF-8 解：带 MB_ERR_INVALID_CHARS 才会失败，不带则非法字节被替换成 U+FFFD 后当作成功
    // （手改成 ANSI 的 ini 会整行变成一串 U+FFFD，配合索引校验等于整份读不出），失败再退系统 ANSI
    int w = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)line, n, out, cch - 1);
    if (w <= 0) {
        // 缓冲被填满时最后几个字节可能正切在半个 UTF-8 字上，严格模式就会拒绝整行；宽化后
        // 也可能超 out 容量。退到字符边界、按需要的比例缩一下再试，否则整行落到 ANSI 分支：
        // 要么乱码，要么同样装不下（w=0）——条目凭空消失。
        int k = n;
        while (k > 0 && (line[k - 1] & 0xC0) == 0x80) k--;                 // 回退到字符首字节
        int need = k > 1 ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)line, k - 1, NULL, 0) : 0;
        if (need > cch - 1) {
            k = (int)((long long)k * (cch - 1) / need);
            while (k > 0 && (line[k - 1] & 0xC0) == 0x80) k--;
            need = k > 1 ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)line, k - 1, NULL, 0) : 0;
        }
        if (need > 0) w = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, (char *)line, k - 1, out, cch - 1);
        if (w <= 0) w = MultiByteToWideChar(CP_ACP, 0, (char *)line, n, out, cch - 1);
        if (w <= 0) w = MultiByteToWideChar(CP_ACP, 0, (char *)line, cch - 1, out, cch - 1);
    }
    if (w < 0) w = 0;
    out[w] = 0;
    if (r->first) {
        r->first = FALSE;
        if (out[0] == 0xFEFF)                        // 去掉 UTF-8 BOM
            memmove(out, out + 1, (size_t)w * sizeof(WCHAR));
    }
    return TRUE;
}

// 和 RdCtx 一样，每次操作独占写入位置与失败状态。一次能容纳两条最宽行，
// 给下一行留足转换空间，任一短写或转换失败都禁止替换原文件。
typedef struct {
    HANDLE file;
    DWORD len;
    BOOL failed;
    BYTE buf[LINE_BYTES * 2];
} OutCtx;

static void OutFlush(OutCtx *out)
{
    if (!out->len || out->failed) return;
    DWORD written = 0;
    if (!WriteFile(out->file, out->buf, out->len, &written, NULL) || written != out->len)
        out->failed = TRUE;
    out->len = 0;
}

static void FmtLine(OutCtx *out, const WCHAR *fmt, ...)
{
    if (out->len + LINE_BYTES > sizeof out->buf) OutFlush(out);
    if (out->failed) return;
    static WCHAR line[LINE_MAX];
    va_list ap;
    va_start(ap, fmt);
    int len = wfmtv(line, ACNT(line), fmt, ap);
    va_end(ap);
    // 格式上限包含额外余量，写满缓冲区表示截断。UTF-8 输出不含行末 NUL。
    int n = WideCharToMultiByte(CP_UTF8, 0, line, len, (char *)out->buf + out->len,
                                LINE_BYTES, NULL, NULL);
    if (!n || len == ACNT(line) - 1) out->failed = TRUE;
    out->len += n;
}

static void SetDefaultRect(void)
{
    RECT wa;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    g_savedW = S_(680);
    g_savedH = S_(520);
    g_savedX = (wa.left + wa.right - g_savedW) / 2;
    g_savedY = (wa.top + wa.bottom - g_savedH) / 2;
}

// ---------------------------------------------------------------- 配置
// [Theme] 的 Preset/颜色键 ↔ g_pal。COLORREF 是 0x00BBGGRR，配置里按 RRGGBB
// 手写更直观：写入时换位，读出时换回。
static unsigned RgbToHex(COLORREF c)
{
    return ((unsigned)(c & 0xFF) << 16) | (c & 0xFF00) | ((unsigned)(c >> 16) & 0xFF);
}

static BOOL ParseHexColor(const WCHAR *s, COLORREF *out)
{
    while (*s == L' ' || *s == L'\t') s++;
    if (*s == L'#') s++;
    unsigned v = 0;
    int n = 0;
    for (; *s; s++, n++) {
        WCHAR ch = *s;
        unsigned d;
        if (ch >= L'0' && ch <= L'9')      d = (unsigned)(ch - L'0');
        else if (ch >= L'a' && ch <= L'f') d = (unsigned)(ch - L'a' + 10);
        else if (ch >= L'A' && ch <= L'F') d = (unsigned)(ch - L'A' + 10);
        else return FALSE;
        if (n >= 6) return FALSE;
        v = v * 16 + d;
    }
    if (n == 0) return FALSE;
    *out = RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
    return TRUE;
}

// 调色板键表：ini 键名 / g_pal 字段偏移 / 外观对话框标签（NULL = 只走配置，不进对话框）。
// [Theme] 段的读、写、外观对话框七色、恢复默认全从这张表派生——加一个颜色只改这里，
// CI 不变量负责核对表与 Palette 字段一一对应（加了字段忘加键 = 该项不落盘）
typedef struct { const WCHAR *key; size_t off; const WCHAR *label; } PalKey;

static const PalKey kPalKeys[] = {
    { L"Bg",      offsetof(Palette, bg),      L"背景色:"     },
    { L"Side",    offsetof(Palette, side),    L"侧栏色:"     },
    { L"Cell",    offsetof(Palette, cell),    L"格子色:"     },
    { L"CellHi",  offsetof(Palette, cellHi),  NULL           },
    { L"Line",    offsetof(Palette, line),    NULL           },
    { L"Accent",  offsetof(Palette, accent),  L"强调色:"     },
    { L"Accel",   offsetof(Palette, accel),   L"选中绿:"     },
    { L"Text",    offsetof(Palette, text),    L"文字色:"     },
    { L"Dim",     offsetof(Palette, dim),     L"次要文字色:" },
    { L"Panel",   offsetof(Palette, panel),   NULL           },
    { L"Shadow",  offsetof(Palette, shadow),  NULL           },
    { L"SideSel", offsetof(Palette, sideSel), NULL           },
    { L"Bad",     offsetof(Palette, bad),     NULL           },
    { L"Close",   offsetof(Palette, close),   NULL           },
    { L"ClosePr", offsetof(Palette, closePr), NULL           },
    { L"BtnPr",   offsetof(Palette, btnPr),   NULL           },
};

// 预设 → 基准调色板。自定义主题以深色为基底，再按七色派生（见 PaletteDerive）
static const Palette *PresetPalette(int theme)
{
    return theme == THEME_LIGHT ? &kPaletteLight : &kPaletteDark;
}

// 键名 → 调色板字段。大小写按配置惯例精确匹配（写出去的就是这些名字）
static COLORREF *PaletteField(const WCHAR *key)
{
    for (int i = 0, n = (int)_countof(kPalKeys); i < n; i++)
        if (!wcmp_(key, kPalKeys[i].key))
            return (COLORREF *)((BYTE *)&g_pal + kPalKeys[i].off);
    return NULL;
}

// 配置的兄弟文件（claunch.ini → claunch.tmp / claunch.bak）：只换尾名、不拼路径，
// 所以尾名必须与 ini 名等长——不等长就换名换出另一个目录，这里直接拒绝
static BOOL IniSibling(WCHAR *dst, int cch, const WCHAR *tail)
{
    const int iniLen = (int)wlen_(ININAME), tailLen = (int)wlen_(tail);
    wcpy(dst, cch, g_ini);
    SIZE_T len = wlen_(dst);
    if (iniLen != tailLen || len < (SIZE_T)iniLen) return FALSE;
    if (wcmp_(dst + len - iniLen, ININAME)) return FALSE;   // ini 名不符预期：防呆
    wcpy(dst + len - iniLen, cch - (int)(len - iniLen), tail);
    return TRUE;
}

static void LoadConfig(void)
{
    RdCtx r;
    ZeroMemory(&r, sizeof r);
    r.first = TRUE;
    r.f = CreateFileW(g_ini, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
    g_firstRun = (r.f == INVALID_HANDLE_VALUE);   // 无配置=首跑：托盘就绪后给引导气球

    // 归位块只写「能被配置键覆盖」的状态：没写到的（如 g_cellBase、g_hotMods）
    // 默认值归它们自己的声明/ScaleMetrics 所有，这里再写一遍就是第二个所有者。
    // 本函数只在启动调一次，不存在「重载留旧值」的场景；真要加重载，先加归位
    g_pinned = FALSE;
    g_nItems = 0;                // 条目也从头开始：AddItemRaw 是追加式，重载不对零就会重复
    g_nGroups = 0;               // 分组完全用户自治：无内置“全部”，空配置兜底建“常用”
    g_pal = kPaletteDark;        // 主题缺省：深色；[Theme] 段在其上覆盖
    g_theme = THEME_DARK;
    g_opacity = 100;
    g_gridLines = TRUE;
    g_wall[0] = 0;                                     // 壁纸也归位：位图由随后的 LoadWall 重建
    g_wallShow = 45;

    static WCHAR line[LINE_MAX];
    WCHAR section[32] = L"";
    int lines = 0;                                     // 真读到的行数：判断“文件有东西却没读懂”
    int dropped = 0;                                   // 装不下（超 MAX_GROUPS/MAX_ITEMS）的行数
    WCHAR rect[64] = L"";
    // 无配置文件时循环条件直接为假：保持默认分组。这里不能提前 return——
    // 会跳过 SetDefaultRect，首启创建出 0x0 的不可见窗口
    while (r.f != INVALID_HANDLE_VALUE && RdLine(&r, line, ACNT(line))) {
        lines++;
        if (line[0] == L'[') {
            int n = 0;
            for (int i = 1; line[i] && line[i] != L']' && n < ACNT(section) - 1; i++) section[n++] = line[i];
            section[n] = 0;
            continue;
        }
        if (!line[0] || line[0] == L'#' || line[0] == L';') continue;
        WCHAR *eq = wchr_(line, L'=');
        if (!eq) continue;
        *eq = 0;
        WCHAR *key = line, *val = eq + 1;

        if (!wcmp_(section, L"Main")) {
            if (!wcmp_(key, L"Pinned"))  g_pinned = wToI(val) ? TRUE : FALSE;
            else if (!wcmp_(key, L"Dock"))   { int v = wToI(val); g_dock = (v >= DOCK_TOP && v <= DOCK_BOTTOM) ? v : DOCK_OFF; }
            else if (!wcmp_(key, L"DockPos")){ int v = wToI(val); g_dockPos = v >= 0 ? v : -1; }
            else if (!wcmp_(key, L"Hotkey")) {           // Hotkey=<mods> <vk>
                unsigned mm = 0, vv = 0;
                if (wScanU2(val, &mm, &vv) == 2 && HotkeyOk(mm, vv) && !HotkeyRisky(mm, vv)) {
                    g_hotMods = mm;
                    g_hotVk = vv;
                }
            }
            else if (!wcmp_(key, L"Group"))   g_curGroup = wToI(val);
            else if (!wcmp_(key, L"Cell"))    g_cellBase = ClampCellBase(wToI(val));
            else if (!wcmp_(key, L"Rect"))    wcpy(rect, ACNT(rect), val);
        } else if (!wcmp_(section, L"Theme")) {
            if (!wcmp_(key, L"Preset")) {
                g_theme = !wcmp_(val, L"light")  ? THEME_LIGHT :
                          !wcmp_(val, L"custom") ? THEME_CUSTOM : THEME_DARK;
                g_pal = *PresetPalette(g_theme);   // 颜色键在此之上覆盖
            } else if (!wcmp_(key, L"Alpha")) {
                int v = wToI(val);
                g_opacity = ClampOpacity(v);
            } else if (!wcmp_(key, L"GridLines")) {
                g_gridLines = wToI(val) ? TRUE : FALSE;
            } else if (!wcmp_(key, L"Wall")) {
                wcpy(g_wall, ACNT(g_wall), val);      // 图片不存在/解不开：LoadWall 报失败，面板照旧
            } else if (!wcmp_(key, L"WallShow")) {
                int v = wToI(val);
                g_wallShow = v < 0 ? 0 : v > 100 ? 100 : v;
            } else {
                COLORREF *slot = PaletteField(key);   // 颜色键覆盖预设里的同名字段
                COLORREF cv;
                if (slot && ParseHexColor(val, &cv)) *slot = cv;
            }
        } else if (!wcmp_(section, L"Groups")) {
            if (key[0] != L'G' || key[1] < L'0' || key[1] > L'9') continue;
            if (AddGroup(val) < 0) dropped++;
        } else if (!wcmp_(section, L"Items")) {
            // 键里的序号只用来认出「这是条目行」，不当位置契约：手改/损坏留个号
            // 缺口（I0,I2,I3）曾经会把后面的条目全部丢掉，而 g_nItems 还>0、
            // dropped 也是0，于是既没有提示也不留 .bak，下次保存就把丢掉的那行
            // 彻底烧掉。序号本来就是写的时候顺手套上的，读的时候按出场顺序收
            if (key[0] != L'I' || key[1] < L'0' || key[1] > L'9') continue;
            WCHAR *f[5];
            int nf = 1;
            f[0] = val;
            while (nf < 5 && (f[nf] = SplitField(f[nf - 1]))) nf++;   // 名|路径|组|参数|提示
            for (int k = 0; k < nf; k++) if (k != 2) UnescField(f[k]);   // 2 是组号，不转义
            if (nf < 2) {         // 坏行也占一个位：保住用户排好的格子位置（与排版对齐无关的号）
                if (AddItemRaw(L"", L"", DefaultGroup(), NULL, NULL) < 0) dropped++;
                continue;
            }
            int grp = (nf >= 3 && f[2][0]) ? wToI(f[2]) : 0;
            if (grp < 0 || grp >= g_nGroups) grp = DefaultGroup();
            if (AddItemRaw(f[0], f[1], grp,
                           nf >= 4 ? f[3] : NULL, nf >= 5 ? f[4] : NULL) < 0) dropped++;
        }
    }
    if (r.f != INVALID_HANDLE_VALUE) CloseHandle(r.f);
    // 有内容却一条分组/条目都没读懂（UTF-16 存错、ANSI 乱码、格式改过），或者读懂了
    // 但装不下（超过 MAX_GROUPS/MAX_ITEMS）：随后保存都会用当前状态整体覆盖。覆盖前
    // 先把原文留一份——「读不懂」和「装不下」都不该等于「删干净」，而且这一步
    // 不覆盖已有的 .bak：坏文件重开十次也只留最早那次的原样
    if ((lines > 0 && g_nGroups == 0 && g_nItems == 0) || dropped > 0) {
        WCHAR bak[MAX_PATH];
        if (IniSibling(bak, ACNT(bak), BAKNAME)) CopyFileW(g_ini, bak, TRUE);
    }
    DefaultGroup();     // 空配置和删光后的首次添加共用默认组
    g_curGroup = ClampGroup(g_curGroup);
    ViewDirty();

    int x = 0, y = 0, cx = 0, cy = 0;
    if (rect[0] && wScanI4(rect, &x, &y, &cx, &cy) == 4 && cx > 200 && cy > 160) {
        g_savedX = x; g_savedY = y; g_savedW = cx; g_savedH = cy;
        g_applySavedRect = TRUE;      // 首次 WM_DPICHANGED 时按物理像素还原
    } else {
        SetDefaultRect();
    }
    ClampScroll();
    ClampGrpScroll();
}

// 落盘失败的唯一出口：置脏等下个心跳重试，并且只解释一次。
// 一句不说的话，磁盘满/目录只读/安全软件锁住时用户看到的是「设置都生效了」，
// 重启后全变回去——他不会想到是写盘失败，只会以为这程序记不住东西。
// 通道复用 Notify：面板可见闪标题栏、静默态走托盘气球，两种情况都看得见
static void CfgSaveFailed(void)
{
    g_cfgDirty = TRUE;
    if (g_cfgWarned) return;
    g_cfgWarned = TRUE;
    if (g_hwnd) Notify(L"配置写不进去（磁盘已满或无权限）：改动只在内存里，会自动重试");
}

// INI 序列化只负责输出有序小节与字段，BOM 与首行一起走同一条受检写入路径。
static void WriteConfig(OutCtx *out, const RECT *r)
{
    FmtLine(out, L"\xFEFF# claunch 桌面格子配置 (UTF-8)\r\n");
    FmtLine(out, L"# Hotkey=<mods> <vk>：唤醒快捷键（mods: 1=Alt 2=Ctrl 4=Shift 可相加；vk=虚拟键码）\r\n");
    FmtLine(out, L"[Main]\r\n");
    FmtLine(out, L"Rect=%d %d %d %d\r\n", r->left, r->top,
            r->right - r->left, r->bottom - r->top);
    FmtLine(out, L"Pinned=%d\r\n", g_pinned ? 1 : 0);
    FmtLine(out, L"Dock=%d\r\n", g_dock);
    FmtLine(out, L"DockPos=%d\r\n", g_dockPos);
    FmtLine(out, L"Hotkey=%u %u\r\n", g_hotMods, g_hotVk);
    FmtLine(out, L"Group=%d\r\n", g_curGroup);
    FmtLine(out, L"Cell=%d\r\n", g_cellBase);
    FmtLine(out, L"[Theme]\r\n");
    FmtLine(out, L"Preset=%s\r\n", g_theme == THEME_LIGHT ? L"light" :
                             g_theme == THEME_CUSTOM ? L"custom" : L"dark");
    for (int i = 0, n = (int)_countof(kPalKeys); i < n; i++)
        FmtLine(out, L"%s=%06llX\r\n", kPalKeys[i].key,
                (unsigned long long)RgbToHex(*(COLORREF *)((BYTE *)&g_pal + kPalKeys[i].off)));
    FmtLine(out, L"Alpha=%d\r\n", g_opacity);
    FmtLine(out, L"GridLines=%d\r\n", g_gridLines ? 1 : 0);
    FmtLine(out, L"Wall=%s\r\n", g_wall);
    FmtLine(out, L"WallShow=%d\r\n", g_wallShow);
    FmtLine(out, L"[Groups]\r\n");
    for (int i = 0; i < g_nGroups; i++) {
        FmtLine(out, L"G%d=%s\r\n", i, g_groups[i].name);
    }
    FmtLine(out, L"[Items]\r\n");
    // 条目行五字段：名|路径|组|参数|提示。四个字段必须各有各的缓冲——参数求值
    // 顺序不确定，共用一块就会互相覆盖；用栈上的局部量而非函数静态，省 BSS。
    // 缓冲宽按转义后的最坏长度算（每个字符都可能变成 %XX）
    for (int i = 0; i < g_nItems; i++) {
        WCHAR nm[ESC_MAX(ACNT(((Item *)0)->name))], tp[ESC_MAX(ACNT(((Item *)0)->tip))];
        WCHAR pa[ESC_MAX(ACNT(((Item *)0)->path))], ag[ESC_MAX(ACNT(((Item *)0)->args))];
        FmtLine(out, L"I%d=%s|%s|%d|%s|%s\r\n", i,
                EscField(nm, ACNT(nm), g_items[i].name),
                EscField(pa, ACNT(pa), g_items[i].path), g_items[i].group,
                EscField(ag, ACNT(ag), g_items[i].args),
                EscField(tp, ACNT(tp), g_items[i].tip));
    }
}

static BOOL TrySaveConfig(void)
{
    WCHAR tmp[MAX_PATH];
    RECT rect;
    if (!IniSibling(tmp, ACNT(tmp), TMPNAME) || !GetWindowRect(g_hwnd, &rect)) return FALSE;
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return FALSE;

    // 仅 UI 线程同步保存，缓冲留在静态区。每次新建临时文件后重置写入进度。
    static OutCtx out;
    out.file = f;
    out.len = 0;
    out.failed = FALSE;
    WriteConfig(&out, &rect);
    OutFlush(&out);
    BOOL ok = !out.failed && FlushFileBuffers(f);
    CloseHandle(f);
    if (ok && MoveFileExW(tmp, g_ini, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
        return TRUE;
    DeleteFileW(tmp);
    return FALSE;
}

static void SaveConfig(void)
{
    if (!g_hwnd) return;
    if (!TrySaveConfig()) { CfgSaveFailed(); return; }
    g_cfgDirty = FALSE;   // 磁盘已与内存一致
    g_cfgWarned = FALSE;  // 写成功一次，下次再失败重新解释
}

// ---------------------------------------------------------------- 剪贴板
// 双格式：私有格式存全字段（本程序自识别），另附一份 CF_UNICODETEXT 路径，
// 复制出来的内容也能粘到别的程序里。粘贴目标：悬停格（空格也填），
// 没有悬停格就追加到当前组
static void ItemToClip(const Item *it, ClipItem *ci)
{
    ZeroMemory(ci, sizeof *ci);
    wcpy(ci->name, ACNT(ci->name), it->name);
    wcpy(ci->path, ACNT(ci->path), it->path);
    wcpy(ci->args, ACNT(ci->args), it->args);
    wcpy(ci->tip, ACNT(ci->tip), it->tip);
}

static BOOL ClipSet(const ClipItem *ci)
{
    if (!OpenClipboard(g_hwnd)) return FALSE;   // 剪贴板被别的程序占着：本次复制失败
    EmptyClipboard();
    BOOL put = FALSE;                   // 至少一份格式真进了剪贴板
    if (g_clipFmt) {
        HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, sizeof(ClipItem));
        if (h) {
            ClipItem *dst = (ClipItem *)GlobalLock(h);
            if (dst) {
                *dst = *ci;
                GlobalUnlock(h);
                // SetClipboardData 成功后系统接管句柄，失败才由我们释放
                if (SetClipboardData(g_clipFmt, h)) put = TRUE;
                else GlobalFree(h);
            } else {
                GlobalFree(h);
            }
        }
    }
    size_t cb = (wlen_(ci->path) + 1) * sizeof(WCHAR);
    HGLOBAL ht = GlobalAlloc(GMEM_MOVEABLE, cb);
    if (ht) {
        WCHAR *dst = (WCHAR *)GlobalLock(ht);
        if (dst) {
            wcpy(dst, (int)(cb / sizeof(WCHAR)), ci->path);
            GlobalUnlock(ht);
            if (SetClipboardData(CF_UNICODETEXT, ht)) put = TRUE;
            else GlobalFree(ht);
        } else {
            GlobalFree(ht);
        }
    }
    CloseClipboard();
    // 两份都没放进去：剪贴板已被清空，再报“已复制”就是假回执
    return put;
}

// 在第一个控制字符处截断（就地）：Windows 路径/名字里不可能有 < 0x20 的字符，
// 出现的必是换行、制表符这类上游带着的分隔。空格不是控制符——不许切
static void CutAtCtrl(WCHAR *s)
{
    for (; *s; s++) if (*s < L' ') { *s = 0; return; }
}

// 从剪贴板/终端/命令行拿到的"路径文本"归一（就地）：去首尾空白、多行只留第一行、
// 剥一对包裹引号。这三条在 R112 之前写在 ClipGet 体内，因此碰不了真剪贴板就无法测——
// 而它们本来就与剪贴板无关，只是一段纯字符串逻辑。拆出来才能用 10 个用例钉住。
// 调用方只传可写缓冲（ClipGet 的 ci->path），不碰 CF_HDROP 那条路。
static void ClipNormalize(WCHAR *s)
{
    WCHAR *b = s, *e = b + wlen_(s);
    while (*b && *b <= L' ') b++;
    while (e > b && e[-1] <= L' ') e--;
    *e = 0;
    if (b != s) { WCHAR *q = s; while ((*q++ = *b++) != 0); }
    CutAtCtrl(s);
    // 属性框/命令行里复制来的路径常带一层引号："C:\a b.exe"。Windows 文件名不允许
    // 引号，成对包着就剥——留着 CreateProcess 找不到目标
    int L = (int)wlen_(s);
    if (L >= 2 && s[0] == L'"' && s[L - 1] == L'"') {
        s[L - 1] = 0;
        WCHAR *q = s, *r = q + 1;
        while ((*q++ = *r++) != 0);
    }
}

// 从剪贴板取条目：优先私有格式（全字段），退化到纯文本（只当路径，名字由路径推导），
// 最后退化到 CF_HDROP（资源管理器里"复制"文件给的是文件句柄表而非文本——
// 不认它，复制文件后 Ctrl+V 会莫名其妙地失败）。多文件复制只取第一个
static BOOL ClipGet(ClipItem *ci)
{
    if (!OpenClipboard(g_hwnd)) return FALSE;
    BOOL ok = FALSE;
    if (g_clipFmt) {
        HANDLE h = GetClipboardData(g_clipFmt);
        if (h && GlobalSize(h) == sizeof(ClipItem)) {   // 尺寸不符当不存在（防伪造格式名）
            ClipItem *src = (ClipItem *)GlobalLock(h);
            if (src) { *ci = *src; GlobalUnlock(h); ok = TRUE; }
        }
    }
    if (!ok) {
        HANDLE h = GetClipboardData(CF_UNICODETEXT);
        if (h) {
            WCHAR *s = (WCHAR *)GlobalLock(h);
            if (s && s[0]) {
                ZeroMemory(ci, sizeof *ci);
                wcpy(ci->path, ACNT(ci->path), s);
                // 去空白/只收第一行/剥成对引号的规矩在 ClipNormalize（纯字符串逻辑，可探针）
                ClipNormalize(ci->path);
                if (ci->path[0]) {
                    NameFromPath(ci->path, ci->name, ACNT(ci->name));
                    ok = TRUE;
                }
            }
            if (s) GlobalUnlock(h);
        }
    }
    if (!ok) {
        HANDLE h = GetClipboardData(CF_HDROP);           // 剪贴板里的文件列表
        if (h) {
            WCHAR p[MAX_PATH];
            if (DragQueryFileW((HDROP)h, 0, p, MAX_PATH) > 0) {   // 取第一个文件
                ZeroMemory(ci, sizeof *ci);
                wcpy(ci->path, ACNT(ci->path), p);
                NameFromPath(ci->path, ci->name, ACNT(ci->name));
                ok = TRUE;
            }
        }
    }
    CloseClipboard();
    return ok;
}

// 现有格保留原组号，追加和补位同属本次撤销。
static BOOL PasteItem(int vi, const ClipItem *ci)
{
    if (g_nItems >= MAX_ITEMS && ItemAtView(vi) < 0) {
        NotifyItemsFull();
        return FALSE;
    }
    UndoPush();
    int ii = ReserveSlot(vi, -1);
    if (ii < 0) return FALSE;
    DropIcon(ii);
    ItemSetText(&g_items[ii], ci->name, ci->path, ci->args, ci->tip);
    SlotOpRefresh();
    return TRUE;
}

// ---------------------------------------------------------------- 窗口定位
static void ForceForeground(HWND h)
{
    HWND fg = GetForegroundWindow();
    // 前台线程挂死时 AttachThreadInput 会无限等（输入队列同步要等对方处理）——
    // 托盘右键由此卡死整条 UI 线程。挂死窗口绕过附加，直上 SetForegroundWindow
    if (fg && fg != h && !IsHungAppWindow(fg)) {
        DWORD fgTid = GetWindowThreadProcessId(fg, NULL);
        DWORD me = GetCurrentThreadId();
        if (fgTid != me) {
            AttachThreadInput(fgTid, me, TRUE);
            SetForegroundWindow(h);
            AttachThreadInput(fgTid, me, FALSE);
            return;
        }
    }
    SetForegroundWindow(h);
}

// 点所在显示器的工作区（已去掉任务栏）。flags 用 MONITOR_DEFAULT*；取不到返回 FALSE。
// MONITORINFO 的填法全文件只在这里写一遍——曾有五处各填一次，改一处就漏掉其余
static BOOL WorkAreaAt(POINT pt, DWORD flags, RECT *out)
{
    MONITORINFO mi;
    ZeroMemory(&mi, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(MonitorFromPoint(pt, flags), &mi)) return FALSE;
    *out = mi.rcWork;
    return TRUE;
}

// 把窗口矩形收进工作区：先缩到装得下，再四边推进去（各定位路径共用）。
// 尺寸由这里算 right/bottom——调用方只给「想要的左上角 + 现有尺寸」，
// 不用先自己摆一遍矩形字段再让下一步读回宽高（那样漏改一处就静默错位）。
static RECT FitRectToWorkArea(RECT wa, int x, int y, int w, int h)
{
    if (w > wa.right - wa.left) w = wa.right - wa.left;
    if (h > wa.bottom - wa.top) h = wa.bottom - wa.top;
    if (x < wa.left) x = wa.left;
    if (y < wa.top) y = wa.top;
    if (x + w > wa.right) x = wa.right - w;
    if (y + h > wa.bottom) y = wa.bottom - h;
    RECT wr = { x, y, x + w, y + h };
    return wr;
}

// 四条面板定位路径同时应用收缩后的尺寸与位置。贴边偏移按同一矩形计算。
static RECT PlacePanel(RECT wa, int x, int y, int w, int h)
{
    RECT wr = FitRectToWorkArea(wa, x, y, w, h);
    SetWindowPos(g_hwnd, NULL, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    return wr;
}

static void ClampToWorkArea(void)
{
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    // 收进"窗口中心所在显示器"的工作区（多显示器：副屏上的面板不该被
    // 钳回主屏——SPI_GETWORKAREA 只报主屏）。中心点不在任何显示器上
    // （窗口被拖到屏外）时 MONITOR_DEFAULTTONEAREST 取最近的那个
    POINT c = { (cur.left + cur.right) / 2, (cur.top + cur.bottom) / 2 };
    RECT wa;
    if (!WorkAreaAt(c, MONITOR_DEFAULTTONEAREST, &wa)) return;
    PlacePanel(wa, cur.left, cur.top, cur.right - cur.left, cur.bottom - cur.top);
}

static void MoveToPoint(POINT pt)
{
    RECT wa;
    if (!WorkAreaAt(pt, MONITOR_DEFAULTTOPRIMARY, &wa)) return;
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    // 以光标为中心，再收进该显示器工作区（拖到边上时被推回可视区内）
    PlacePanel(wa, pt.x - w / 2, pt.y - h / 2, w, h);
}

// ---------------------------------------------------------------- 显示/隐藏
// 淡入就位（唤醒与首启共用）：透明度从 0 起、淡入定时器启动、移出宽限清零
static void StartFadeIn(void)
{
    // 已完整显示（g_alpha 已到 AlphaMax）时再唤一次不该回到全透明重淡一遗——托盘左键
    // 连点/二次启动都会打到这里。判据必须是 g_alpha 而不是 IsWindowVisible：ShowPanel
    // 里 ShowWindow 先执行，到这里可见性恒为真，按可见判会让每次唤醒都跳过淡入，
    // 窗口停在淡出留下的半透明上（Alpha=100 也只剩 55/255）
    if (g_fadeDir > 0) return;                     // 淡入在跑：交给 StepFade 走完，别回 0
    if (IsWindowVisible(g_hwnd) && g_alpha == AlphaMax()) return;
    g_outSince = 0;
    g_wakeAt = GetTickCount64();
    // 宽限只保护"唤醒后光标从未进过面板"的误唤醒；唤醒时光标已在面板上就免宽限，
    // 移出立刻走快速隐藏——否则唤醒后几秒内移出都不消失，体感很慢
    POINT cp; GetCursorPos(&cp);
    RECT wr; GetWindowRect(g_hwnd, &wr);
    g_entered = PtInRect(&wr, cp);
    RefreshVirtualIcons();       // 唤醒即对时：回收站空/满等状态化图标对齐当前真实状态
    // 呼出即抬 TOPMOST：非置顶面板在前台是全屏（游戏）或管理员权限窗口时，
    // SW_SHOW 后被整个压住——热键/托盘呼出“看似没反应”。隐藏完成再还原
    // （见 StepFade），可见期间始终保证看得见（NOACTIVATE 不抢前台）
    SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    if (g_fadeDir < 0) {         // 淡出途中被唤回：就地反向淡入，不闪黑重淡
        g_fadeDir = 1;           // TIMER_FADE 还在跑，交给 StepFade 继续爬
        return;
    }
    g_alpha = 0;
    ApplyAlpha();
    g_fadeDir = 1;
    SetTimer(g_hwnd, TIMER_FADE, 12, NULL);
}

// 静默启动延后的失效清理：由可见面板的心跳在淡入和当前交互结束后执行。
// 非静默启动不走这里——启动时就地清完（见 wWinMain）。
static void WakePrune(void)
{
    if (!g_needPrune || g_extDrag) return;
    g_needPrune = FALSE;
    if (PruneInvalidItems()) SyncAndSave();
}

// 热键抢不到就别一直撑着：占用者退出后，下次唤醒时自己把热键拿回来。
// 用户不必重启、也不必进设置页重选——被占用时启动的那份程序也能自愈
static void HotkeyRetry(void)
{
    if (g_hotOk) return;                  // 在手：零代价
    if (!ApplyHotkey(g_hwnd)) return;     // 还被占着：静默，不刷气球
    WCHAR t[40], msg[128];
    g_hotOk = TRUE;
    HotkeyName(t, ACNT(t));
    wfmt(msg, ACNT(msg), L"唤醒快捷键 %s 已恢复", t);
    Notify(msg);
}

// 面板唤醒的唯一收尾：隐藏就显示（cmd 决定抢不抢激活）+ 淡入 + 重启隐藏心跳。
// 四条唤醒路径（热键、贴边、拖放兜底、钩子）都走这里：少写一处就是「面板弹出来了，
// 但心跳没重启，三秒后自己消失」。cmd 用哪个由调用方就近写理由。
// 唤醒前置也在这里：三条都是幂等且只在唤醒时才该发生的事，调用方各自写一遍就会漏
// （钩子/拖放唤醒路径就漏过——首次唤醒是钩子触发时拖放目标根本没注册）。
// 热键自愈与拖放注册在显示前完成。失效清理由心跳延到淡入和当前交互结束后。
static void ShowPanel(DWORD cmd, BOOL activate)
{
    HotkeyRetry();
    InitOleDrop(g_hwnd);
    if (!IsWindowVisible(g_hwnd)) ShowWindow(g_hwnd, cmd);
    if (activate) ForceForeground(g_hwnd);
    StartFadeIn();
    SetTimer(g_hwnd, TIMER_HIDE, HEARTBEAT_MS, NULL);   // 隐藏期间定时器是停的，这里才重启
}

static void ShowLauncher(void)
{
    POINT pt;
    GetCursorPos(&pt);
    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    if (!PtInRect(&wr, pt)) MoveToPoint(pt);
    else ClampToWorkArea();

    ShowPanel(SW_SHOW, TRUE);
}

// 贴边停靠弹出（issue #1）：面板在触发沿口所在屏滑出，沿边落位在用户拖定的地方
// （g_dockPos，-1=未拖过则居中）、不跟光标、不抢前台（SW_SHOWNA：鼠标唤出，点下
// 哪格哪格自然激活）。隐藏与自动隐藏仍走 TIMER_HIDE 心跳，收尾与热键呼出共用同一套
static void ShowDocked(POINT pt)
{
    RECT wa;
    if (!WorkAreaAt(pt, MONITOR_DEFAULTTONEAREST, &wa)) return;
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    int off = g_dockPos;                       // 跨屏共用一个偏移：小屏上越界由收底钳回
    int x, y;
    if (g_dock == DOCK_TOP) {
        x = off >= 0 ? wa.left + off : wa.left + (wa.right - wa.left - w) / 2;
        y = wa.top;
    } else if (g_dock == DOCK_LEFT) {
        x = wa.left;
        y = off >= 0 ? wa.top + off : wa.top + (wa.bottom - wa.top - h) / 2;
    } else if (g_dock == DOCK_BOTTOM) {
        x = off >= 0 ? wa.left + off : wa.left + (wa.right - wa.left - w) / 2;
        y = wa.bottom - h;
    } else {                                   // DOCK_RIGHT
        x = wa.right - w;
        y = off >= 0 ? wa.top + off : wa.top + (wa.bottom - wa.top - h) / 2;
    }
    PlacePanel(wa, x, y, w, h);
    ShowPanel(SW_SHOWNOACTIVATE, FALSE);   // 不用 SHOWNA：Win+D 最小化后它拉不回来
}

static void BeginHide(BOOL force)
{
    if (!force && g_pinned) return;
    CloseSettings();        // 主面板要收起：设置页一并收，避免孤立悬浮
    g_pressBtn = 0;         // 隐藏时按压态一并作废，重新唤回不留残影
    g_searchInput = FALSE;
    g_fadeDir = -1;
    SetTimer(g_hwnd, TIMER_FADE, 12, NULL);
}

// 关闭按钮 / WM_CLOSE：有托盘图标时只隐藏到托盘，托盘图标不可用才真正退出。
static void CloseToTray(void)
{
    if (!TrayAvailable()) { DestroyWindow(g_hwnd); return; }
    SaveConfig();
    BeginHide(TRUE);
}

// 把工作集裁到最小：任务管理器内存回到低位，触碰时按需软调入（CLaunch 同款策略）
static void TrimWS(void)
{
    SetProcessWorkingSetSize(GetCurrentProcess(), (SIZE_T)-1, (SIZE_T)-1);
}

// 心跳：反馈过期收起、待落盘配置刷盘、以及「该不该自动隐藏」的整条判断。
// 曾经这一整块就住在 OnTimer 的 TIMER_HIDE 分支里，跟其它五个定时器挤在一个
// 114 行的 if 链里；隐藏策略是显示/隐藏段的东西，不该由消息分介拦着
static void StepHeartbeat(HWND h, BOOL setOpen)
{
    if (g_flashAt && !FlashActive()) { g_flashAt = 0; InvalidateTitleText(); }   // 反馈过期：收起
    if (g_cfgDirty) SaveConfig();   // 待落盘的配置（缩放防抖）
    if (g_dlgOpen) {          // 对话框开着：定期裁剪，输入法/WinRT 的堆不驻留工作集。
                              // 120ms 一次是空转——裁完立刻又被触碰，一秒一次足够
        static int tick;
        if (++tick >= 8) { tick = 0; TrimWS(); }
        g_outSince = 0;
        return;
    }
    if (g_menuOpen) {         // 弹出菜单开着（模态循环照派 WM_TIMER）：面板
        g_outSince = 0;       // 不在眼底时也别隐藏——用户还在读菜单
        return;
    }
    if (setOpen) {            // 设置页开着：别把主面板从底下收走
        g_outSince = 0;
        return;
    }
    if (g_extDrag) {          // 外部拖放悬停中：绝不自动隐藏（进入时已就地稳住）
        g_outSince = 0;
        return;
    }
    if (g_needPrune) {
        if (g_fadeDir || g_pressCell >= 0 || g_pressGroup >= 0 || g_searchInput ||
            (GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            g_outSince = 0;
            return;
        }
        WakePrune();
    }
    if (g_pinned || !IsWindowVisible(h) || g_fadeDir) { g_outSince = 0; return; }
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) { g_outSince = 0; return; }
    POINT p;
    GetCursorPos(&p);
    RECT r;
    GetWindowRect(h, &r);
    InflateRect(&r, CURSOR_SLOP, CURSOR_SLOP);
    if (PtInRect(&r, p)) {
        g_entered = TRUE;
        g_outSince = 0;
    } else {
        // 宽限只拦"从未进过面板"的误唤醒；进过的，移出即快速隐藏
        if (!g_entered && GetTickCount64() - g_wakeAt < WAKE_GRACE_MS) { g_outSince = 0; return; }
        ULONGLONG now = GetTickCount64();
        if (!g_outSince) g_outSince = now;
        else if (now - g_outSince > HIDE_DELAY_MS) BeginHide(FALSE);   // 移出即开始消失
    }
}

static void StepFade(void)
{
    if (g_fadeDir > 0) {
        int amax = AlphaMax();
        g_alpha += 45;
        if (g_alpha >= amax) { g_alpha = amax; g_fadeDir = 0; KillTimer(g_hwnd, TIMER_FADE); }
        ApplyAlpha();
    } else if (g_fadeDir < 0) {
        g_alpha -= 100;              // 消失比出现利落：淡入 45（柔），淡出 100（干脆）
        if (g_alpha <= 0) {
            g_alpha = 0; g_fadeDir = 0;
            ApplyAlpha();               // 隐藏前落 0：否则窗口属性停在半透明，下次首帧闪一下
            KillTimer(g_hwnd, TIMER_FADE);
            ShowWindow(g_hwnd, SW_HIDE);
            if (!g_pinned)                     // 还原非置顶：呼出时的置顶只在可见期间成立
                SetWindowPos(g_hwnd, HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            KillTimer(g_hwnd, TIMER_HIDE);     // 已隐藏：停掉移出检测心跳，进托盘零轮询
            KillTimer(g_hwnd, TIMER_SCROLL);   // 缓动随隐藏收尾：终点直接落位
            g_scroll = g_scrollTo;
            ReleaseMemBuffer();                // 双缓冲 ~2MB 随隐藏释放，唤醒首绘重建
            g_flashAt = 0;                    // 心跳停了：反馈不可能再过期重绘，直接收掉
            if (g_cfgDirty) SaveConfig();   // 心跳将停：待落盘的立即落
            TrimWS();
        } else {
            ApplyAlpha();
        }
    }
}

// 离松手点最近的那条工作区边（DOCK_SNAP 内），垂直于边的一侧贴齐，沿边位置取用户
// 松手处并记忆（DockPos=）——拖到哪条边就贴哪条，配置里的 Dock= 跟着改，不必先去
// 设置页选边。纯点击不开拖动循环里的移动：热键呼出的临时位置不会被误吸走
// 松手离每条边都超出 DOCK_SNAP（拖到中间用）：就地留着，不吸回旧贴边位——
// 从前四条 if 都不命中时 g_dock 仍是旧值，后面的吸附照样执行，于是从贴边位置拖到
// 中间又被拉回原处
static void SettleDocked(void)
{
    if (!g_dock || !g_dockDrag || !IsWindowVisible(g_hwnd)) return;
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    POINT c = { (cur.left + cur.right) / 2, (cur.top + cur.bottom) / 2 };
    RECT wa;
    if (!WorkAreaAt(c, MONITOR_DEFAULTTONEAREST, &wa)) return;
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    int od = g_dock, bd = DOCK_SNAP, dock = DOCK_OFF;
    if (cur.top    - wa.top    < bd) { bd = cur.top - wa.top;            dock = DOCK_TOP; }
    if (wa.bottom - cur.bottom < bd) { bd = wa.bottom - cur.bottom;      dock = DOCK_BOTTOM; }
    if (cur.left   - wa.left   < bd) { bd = cur.left - wa.left;          dock = DOCK_LEFT; }
    if (wa.right  - cur.right  < bd) {                                  dock = DOCK_RIGHT; }
    if (dock == DOCK_OFF) return;
    g_dock = dock;
    int x = cur.left, y = cur.top;
    if (g_dock == DOCK_TOP)         y = wa.top;
    else if (g_dock == DOCK_BOTTOM) y = wa.bottom - h;
    else if (g_dock == DOCK_LEFT)   x = wa.left;
    else                            x = wa.right - w;
    RECT wr = PlacePanel(wa, x, y, w, h);
    BOOL hor = (g_dock == DOCK_TOP || g_dock == DOCK_BOTTOM);
    int pos = hor ? wr.left - wa.left : wr.top - wa.top;
    if (pos != g_dockPos || g_dock != od) {
        g_dockPos = pos; SaveConfig();
        RefreshSettings();      // 设置页开着时五枚「贴边唤出」胶囊跟着走
    }
}

// ---------------------------------------------------------------- 资源
// 窗口不透明度唯一写入口：g_alpha 是状态的唯一所有者，窗口只是它的渲染。
// 从前 6 处各写一遍 SetLayeredWindowAttributes，其中两处还各自算 AlphaMax()，
// 于是「状态里是 0、窗口上是满不透明」（OnCreate）这种不一致能悄悄活下来
static void ApplyAlpha(void)
{
    SetLayeredWindowAttributes(g_hwnd, 0, (BYTE)g_alpha, LWA_ALPHA);
}

static void ScaleMetrics(void)
{
    g_titleH = TITLEBAR_H;
    g_sideW  = S_(84);
    g_gap    = S_(3);
    g_grpH   = S_(34);
    g_grpPadX   = S_(6);      // 分行左右留白
    g_grpPadTop = S_(6);      // 首行距标题栏
    g_grpRowGap = S_(3);      // 行高里的间距（行视觉高度 = 行高 - 间距）
    g_grpPadY   = S_(12);     // 列表内容高度的上下留白
    g_grpSelBar = S_(2);      // 选中分组下方指示条粗细
    UpdateBtnRects();      // 标题栏按钮垂直居中于新标题栏高度
}

static void ReleaseFonts(void)
{
    g_fontGen++;
    if (g_font)  { DeleteObject(g_font);  g_font  = NULL; }
    if (g_fontT) { DeleteObject(g_fontT); g_fontT = NULL; }
    if (g_fontIcon) { DeleteObject(g_fontIcon); g_fontIcon = NULL; }
}

static void MakeFonts(void)
{
    ReleaseFonts();
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof lf);
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcpy(lf.lfFaceName, LF_FACESIZE, L"Microsoft YaHei UI");
    lf.lfHeight = -MulDiv(9, g_dpi, 72);
    lf.lfWeight = FW_NORMAL;
    g_font = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(11, g_dpi, 72);
    lf.lfWeight = FW_SEMIBOLD;
    g_fontT = CreateFontIndirectW(&lf);

    // 系统可能静默替换字体，确认字体名后才能使用专用区的图标。
    wcpy(lf.lfFaceName, LF_FACESIZE, L"Segoe MDL2 Assets");
    lf.lfHeight = -S_(14);
    lf.lfWeight = FW_NORMAL;
    lf.lfQuality = ANTIALIASED_QUALITY;   // 图标字在暗底上用灰度 AA：ClearType 会出彩边
    HFONT fi = CreateFontIndirectW(&lf);
    if (fi) {
        HDC dc = GetDC(NULL);
        HGDIOBJ old = SelectObject(dc, fi);
        WCHAR face[LF_FACESIZE] = L"";
        GetTextFaceW(dc, LF_FACESIZE, face);
        SelectObject(dc, old);
        ReleaseDC(NULL, dc);
        if (!wcmp_(face, L"Segoe MDL2 Assets")) g_fontIcon = fi;
        else DeleteObject(fi);
    }
}

// 主题变化与销毁共用一份清单。逐个检查句柄，部分创建成功也能完整回收。
static void ReleaseThemeObjects(void)
{
    HBRUSH *brushes[] = {
        &g_brBG, &g_brSide, &g_brCell, &g_brCellHi, &g_brLine, &g_brAccent,
        &g_brAccel, &g_brPanel, &g_brSideSel, &g_brPinOff,
        &g_brBtnPress, &g_brClose, &g_brClosePr, &g_brWhite,
    };
    HPEN *pens[] = { &g_penLine, &g_penAccent };
    for (int i = 0; i < ACNT(brushes); i++) {
        if (*brushes[i]) DeleteObject(*brushes[i]);
        *brushes[i] = NULL;
    }
    for (int i = 0; i < ACNT(pens); i++) {
        if (*pens[i]) DeleteObject(*pens[i]);
        *pens[i] = NULL;
    }
}

static void MakeThemeObjects(void)
{
    ++g_themeGen;                     // 配色/画刷换代：旧标签贴片整批失效
    ReleaseThemeObjects();
    g_brBG     = CreateSolidBrush(C_BG);
    g_brSide   = CreateSolidBrush(C_SIDE);
    g_brCell   = CreateSolidBrush(C_CELL);
    g_brCellHi = CreateSolidBrush(C_CELL_HI);
    g_brLine   = CreateSolidBrush(C_LINE);
    g_brAccent = CreateSolidBrush(C_ACCENT);
    g_brAccel  = CreateSolidBrush(C_ACCEL);
    g_brPanel  = CreateSolidBrush(C_PANEL);
    g_brSideSel = CreateSolidBrush(C_SIDE_SEL);
    g_penLine    = CreatePen(PS_SOLID, 1, C_LINE);
    g_penAccent  = CreatePen(PS_SOLID, 1, C_ACCENT);   // 格子悬停/拖动焦点环
    g_brPinOff   = CreateSolidBrush(C_DIM);       // 关闭状态的开关旋钮
    g_brBtnPress = CreateSolidBrush(C_BTN_PR);    // 钉住·按下底
    g_brClose    = CreateSolidBrush(C_CLOSE);     // 关闭·悬停底
    g_brClosePr  = CreateSolidBrush(C_CLOSE_PR);  // 关闭·按下底
    g_brWhite    = CreateSolidBrush(C_ON_ACCENT);   // 强调底上的白元素
}

static void MakeFontsAndBrushes(void)
{
    MakeFonts();
    MakeThemeObjects();
}

// 两色线性混合（pct = 第二色占比 0..100）：自定义主题的派生色统一走这里
static COLORREF MixColor(COLORREF a, COLORREF b, int pct)
{
    int aR = (int)(a & 0xFF), aG = (int)((a >> 8) & 0xFF), aB = (int)((a >> 16) & 0xFF);
    int bR = (int)(b & 0xFF), bG = (int)((b >> 8) & 0xFF), bB = (int)((b >> 16) & 0xFF);
    return RGB(aR + (bR - aR) * pct / 100,
               aG + (bG - aG) * pct / 100,
               aB + (bB - aB) * pct / 100);
}

// 自定义主题的派生色：只由七个核心色算出，改基色整套跟着走，不会半套新半套旧
static void PaletteDerive(Palette *p)
{
    p->cellHi  = MixColor(p->cell, p->text, 12);
    p->line    = MixColor(p->bg,   p->text, 14);
    p->panel   = MixColor(p->bg,   p->text, 7);
    p->shadow  = MixColor(p->bg,   RGB(0, 0, 0), 30);
    p->sideSel = MixColor(p->side, p->accel, 14);
    p->btnPr   = MixColor(p->cell, RGB(0, 0, 0), 8);
}

typedef HRESULT (WINAPI *DwmSetAttrFn)(HWND, DWORD, LPCVOID, DWORD);

#define DWMWA_DARK_MODE    20    // DWMWA_USE_IMMERSIVE_DARK_MODE（Win10 2004+）
#define DWMWA_CORNER_PREF  33    // DWMWA_WINDOW_CORNER_PREFERENCE（Win11 22000+）
#define DWMWCP_ROUND        2

static BOOL IsDarkColor(COLORREF color)
{
    return GetRValue(color) * 30 + GetGValue(color) * 59 + GetBValue(color) * 11 < 12800;
}

// 非客户区（标题栏/边框/圆角）是 DWM 画的，主题改不到它：不告诉 DWM，暗色主题就
// 顶着一条亮边框。dwmapi 动态取（不占导入表，老系统上没这项就静默跳过）；
// 函数指针只查一次，查不到也不再有第二次 LoadLibrary
static void ApplyDwmTheme(HWND h)
{
    static DwmSetAttrFn fn;
    static BOOL probed;
    if (!h) return;
    if (!probed) {
        probed = TRUE;
        HMODULE dll = LoadLibraryW(L"dwmapi.dll");
        if (dll) fn = (DwmSetAttrFn)GetProcAddress(dll, "DwmSetWindowAttribute");
    }
    if (!fn) return;
    // 亮暗只看底色的感知亮度：自定义主题没有预设名可查，预设也不用特判
    BOOL dark = IsDarkColor(C_BG);
    fn(h, DWMWA_DARK_MODE, &dark, sizeof dark);
    int corner = DWMWCP_ROUND;      // 属性未知的旧系统直接失败返回，下面不检查
    fn(h, DWMWA_CORNER_PREF, &corner, sizeof corner);
}

// 主题落地：GDI 整套重建 + 稳态不透明度收敛 + 整窗重绘。
// 只在菜单/模态对话框回调里调用——此时没有绘制在途，删旧建新安全
static void ApplyTheme(void)
{
    MakeThemeObjects();
    g_flashColor = C_TEXT;
    ApplyDwmTheme(g_hwnd);
    if (IsWindowVisible(g_hwnd) && g_fadeDir == 0) {
        g_alpha = AlphaMax();
        ApplyAlpha();
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

// ---------------------------------------------------------------- 悬停文字
// 长提示可能超过标题缓冲，按实际显示的内容和激活态判断是否需要重绘。
static BOOL SetHover(const WCHAR *s, BOOL active)
{
    WCHAR text[ACNT(g_hoverText)];
    wcpy(text, ACNT(text), s);
    if (active == g_hoverActive && !wcmp_(text, g_hoverText)) return FALSE;
    wcpy(g_hoverText, ACNT(g_hoverText), text);
    g_hoverActive = active;
    return TRUE;
}

// 刷新悬停文字，返回是否变化（没变就不重绘标题栏）
static BOOL UpdateHoverText(void)
{
    if (g_hoverGroup == GUIDE_HOVER) {
        if (ShowEmptyGuide()) return SetHover(GuideAction(), TRUE);
        g_hoverGroup = -1;      // 首次添加或切换到非空组后撤掉引导高亮
    }
    if (g_hoverCell >= 0) {
        int ii = ItemAtView(g_hoverCell);
        if (ii < 0 || IsBlank(ii)) {
            if (!g_filter[0] && !EmptyView()) return SetHover(L"拖入文件或右键添加", TRUE);
        } else {
            const Item *it = &g_items[ii];
            if (g_filter[0]) {
                // 搜索跨组，同名条目通过分组区分。
                WCHAR txt[96];
                wfmt(txt, ACNT(txt), L"%s · %s", it->name, g_groups[it->group].name);
                return SetHover(txt, TRUE);
            }
            return SetHover(it->tip[0] ? it->tip : it->name, TRUE);
        }
    }
    if (g_hoverGroup == GROUP_ADD_HOVER) return SetHover(L"新建分组", TRUE);
    if (g_hoverGroup >= 0 && g_hoverGroup < g_nGroups)
        return SetHover(g_groups[g_hoverGroup].name, TRUE);
    switch (g_hoverBtn) {
    case BTN_PIN:   return SetHover(g_pinned ? L"取消置顶" : L"置顶窗口", TRUE);
    case BTN_CLOSE: return SetHover(TrayAvailable() ? L"隐藏到托盘" : L"退出程序", TRUE);
    case BTN_SET:   return SetHover(L"设置", TRUE);
    case BTN_SEARCH: return SetHover(g_filter[0] ? L"清除搜索" : L"直接输入即可搜索", TRUE);
    }
    return SetHover(g_nGroups ? g_groups[g_curGroup].name : APPNAME, FALSE);
}

// 返回悬停是否变化。鼠标在同一个格子上滑动是最高频事件：CellAt 一次算清
// 列/行/槽位（两除），与旧悬停比较后直接早退——不再单设"整格矩形包含"快路径
static BOOL HoverFromPoint(POINT p)
{
    int nc = -1, ng = -1, nb = 0;
    if (InGridArea(p)) {
        if (EmptyView()) {
            RECT button = GuideButtonRect();
            if (PtInRect(&button, p)) ng = GUIDE_HOVER;
        } else {
            nc = GridSlotAt(p);
            if (nc >= ViewCount() && (g_filter[0] || g_nItems >= MAX_ITEMS)) nc = -1;
        }
    } else if (InSidebar(p)) {
        RECT add = GroupAddRect();
        ng = PtInRect(&add, p) ? GROUP_ADD_HOVER : GroupAt(p);
    } else nb = BtnAt(p);
    if (nc == g_hoverCell && ng == g_hoverGroup && nb == g_hoverBtn)
        return FALSE;
    if (nb != g_hoverBtn) {
        InvalidateBtn(g_hoverBtn);
        InvalidateBtn(nb);
    }
    g_hoverCell = nc; g_hoverGroup = ng; g_hoverBtn = nb;
    return UpdateHoverText();
}

// ---------------------------------------------------------------- 悬停与搜索刷新
// 组内内容或顺序变化后，即使悬停下标相同，标题也要跟着当前条目更新。
static void RefreshHoverView(void)
{
    if (UpdateHoverText()) InvalidateTitleText();
}

// 鼠标与键盘共用局部重绘，清掉旧高亮并画出新目标。
// 空组的键盘高亮与引导切换时，整片网格都需要更新。
static void RefreshHoverSpots(int oc, int og, BOOL txtChg)
{
    if ((oc >= 0) != (g_hoverCell >= 0) && EmptyView()) {
        InvalidateRect(g_hwnd, NULL, FALSE);
    } else {
        InvalidateCell(oc);
        InvalidateCell(g_hoverCell);
        if (og != g_hoverGroup) {
            InvalidateGroup(og);
            InvalidateGroup(g_hoverGroup);
        }
        if (txtChg) InvalidateTitleText();
    }
}

// 搜索过滤词变化后：重建视图、钳制滚动、刷新悬停与整窗重绘。
static void ApplyFilter(void)
{
    // 输入后让回车对应首个匹配项。清词时恢复组内位置，丢弃结果页的格号。
    g_hoverCell = -1;
    if (g_filter[0]) {
        ViewDirty();
        g_scroll = g_scrollTo = 0;
        g_hoverGroup = -1;
        g_hoverBtn = 0;
        // 由回车路径选择首个匹配项，输入热路径不提前查询视图。
    } else {
        if (g_hoverGroup == GUIDE_HOVER) g_hoverGroup = -1;
        RestoreGroupView();
    }
    RefreshHoverView();
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void ClearFilter(void)
{
    if (g_searchInput) {
        g_searchInput = FALSE;
        InvalidateBtn(BTN_SEARCH);
        InvalidateTitleText();
    }
    if (!g_filter[0]) return;
    g_filter[0] = 0;
    ApplyFilter();
}

// ---------------------------------------------------------------- 绘制
// 单行文字的唯一入口：字体/颜色走形参，恒透明底 + 垂直居中 + 单行 + 不改 & 前缀，
// 调用方只补对齐与省略号。这四件套散在十几处写过，漏一件就是白底或换行
// 度量按哈希槽缓存：须字体同代且原文一致；20 字以内缓存，长串仍现算。
typedef struct { HFONT f; UINT gen; SIZE sz; WCHAR s[20]; } TmEnt;
static TmEnt s_tm[64];
static void DrawText1(HDC dc, HFONT f, RECT r, const WCHAR *txt, COLORREF col, UINT flags)
{
    HFONT old = (HFONT)SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, col);
    int n = 0;
    UINT h = 0;
    while (txt[n] >= L' ') h = h * 33 + txt[n++];
    SIZE sz = {0};
    BOOL got = FALSE;
    if (n && !txt[n]) {
        TmEnt *c = &s_tm[h & 63];
        if (c->f == f && c->gen == g_fontGen && !wcmp_(c->s, txt)) { sz = c->sz; got = TRUE; }
        else if (GetTextExtentPoint32W(dc, txt, n, &sz)) {
            got = TRUE;
            if (n < 20) { c->f = f; c->gen = g_fontGen; c->sz = sz; wcpy(c->s, ACNT(c->s), txt); }
        }
    }
    if (got && sz.cx <= r.right - r.left) {      // 能放下才走直排：省略号/裁剪语义不变
        int x = r.left;
        if (flags & DT_CENTER) x += (r.right - r.left - sz.cx) / 2;
        else if (flags & DT_RIGHT) x = r.right - sz.cx;
        ExtTextOutW(dc, x, r.top + (r.bottom - r.top - sz.cy) / 2,
                    ETO_CLIPPED, &r, txt, (UINT)n, NULL);
    } else {
        DrawTextW(dc, txt, -1, &r, flags | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }
    SelectObject(dc, old);
}

// 圆角填充+描边：rad<=0 表示全胶囊（半高半径），否则按给定像素半径
static void DrawRoundFill(HDC dc, RECT r, HBRUSH bg, HPEN pen, int rad)
{
    if (rad <= 0) rad = r.bottom - r.top;      // 半高半径 = 全胶囊
    HPEN op = (HPEN)SelectObject(dc, pen);
    HBRUSH ob = (HBRUSH)SelectObject(dc, bg);
    RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
    SelectObject(dc, op); SelectObject(dc, ob);
}

// 内缩 inset 的 1px 焦点框：格子拖动源/落点与分组重排落点共用同一强调色
static void FrameInset(HDC dc, RECT r, int inset, HBRUSH br)
{
    InflateRect(&r, -inset, -inset);
    FrameRect(dc, &r, br);
}

static void InvalidateCell(int vi)
{
    if (vi < 0) return;
    RECT r = CellRect(vi);
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 重绘 [a, b] 闭区间格子：多文件拖放的落点区间重绘用。
// 区间在网格里连续——按行列算一个外接矩形一次失效，别逐格发 N 个更新区
static void InvalidateCells(int a, int b)
{
    if (a > b) { int t = a; a = b; b = t; }
    if (b < 0 || a >= SlotLimit()) return;
    if (a < 0) a = 0;
    int c = g_cols;
    int ra = a / c, rb = b / c;
    int lo = (ra == rb) ? a % c : 0;      // 同行取两端，跨行铺满宽
    int hi = (ra == rb) ? b % c : c - 1;
    RECT r;
    r.left   = ColX(lo);
    r.right  = ColX(hi) + g_cell;
    r.top    = RowTop(ra);
    r.bottom = RowTop(rb) + g_cell;
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 拖动阈值判断（格子排序与分组重排共用）：位移超过系统拖动矩形即算拖动。
// 系统拖动矩形读一次缓存——拖动中每帧都问，而它不随 DPI 变
static BOOL PastDragThreshold(POINT cur, POINT org)
{
    static int cx = -1, cy = -1;
    if (cx < 0) {
        cx = GetSystemMetrics(SM_CXDRAG);
        cy = GetSystemMetrics(SM_CYDRAG);
    }
    int dx = cur.x - org.x, dy = cur.y - org.y;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    return dx > cx || dy > cy;
}

// 重绘单个悬停/落点目标：分组行，或侧栏新建/空组引导按钮
static void InvalidateGroup(int gi)
{
    RECT r;
    if (gi == GROUP_ADD_HOVER) r = GroupAddRect();
    else if (gi == GUIDE_HOVER) r = GuideButtonRect();
    else if (gi < 0) return;
    else r = GroupRect(gi);
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 重绘 [a, b] 分组行区间：侧栏重排每次移动只发一个更新区。
// 行按 y 序排：上取 a 行顶、下取 b 行底即外接矩形（与 InvalidateCells 同构）
static void InvalidateGroups(int a, int b)
{
    if (a > b) { int t = a; a = b; b = t; }
    if (b < 0 || a >= g_nGroups) return;
    if (a < 0) a = 0;
    RECT r = GroupRect(a);
    r.bottom = GroupRect(b).bottom;
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 落点格高亮的差量刷新（两个目标都有效时合成一个外接矩形；-1 各自单发）
static void SetDropCell(int nc, BOOL nin)
{
    if (nc == g_dropCell && nin == g_dropIn) return;
    // 空组进入和离开有效落点时需要在引导与整片网格之间切换。
    if (nin != g_dropIn && EmptyView()) InvalidateRect(g_hwnd, NULL, FALSE);
    else if (g_dropCell >= 0 && nc >= 0) InvalidateCells(g_dropCell, nc);
    else {
        InvalidateCell(g_dropCell);
        InvalidateCell(nc);
    }
    g_dropCell = nc;
    g_dropIn = nin;
}

// 落组高亮的差量刷新（内部拖动与外部拖放共用 g_dropGrp，故也共用此刷新）
static void SetDropGroup(int gi)
{
    if (gi == g_dropGrp) return;
    InvalidateGroup(g_dropGrp);
    InvalidateGroup(gi);
    g_dropGrp = gi;
}

// 拖动态只有这三个收尾入口，各自是它那几个字段唯一的清零处。这几个字段被内部
// 拖动、落组、外部 OLE 拖放三路共用，任一调用点手写清零就得跟着记住全部字段——
// 漏一个的表现是「松手后高亮不灭」或「下次拖动带着上一轮的落点」。高亮擦除走上面
// 两个差量刷新：只重绘真正亮过的那格/那行。
static void DropClear(void)          // 悬停落点（三路共用）
{
    SetDropCell(-1, FALSE);
    SetDropGroup(-1);
    g_dragAutoDir = 0;               // 内部拖动的边缘滚动一并停（滞后的那拍自己停表）
}

static void DragEnd(void)            // 单元格拖动全部收尾（按下态 + 落点）
{
    g_pressCell = -1;
    g_dragging = FALSE;
    DropClear();
}

static void DragGroupEnd(void)       // 分组重排收尾（按下态 + 落点）
{
    int from = g_pressGroup;
    g_pressGroup = -1;
    g_dragGroup = FALSE;
    InvalidateGroup(from);           // 源行自己亮过（按下高亮），先擦再清零
    SetDropGroup(-1);
}

// 绘制剔除：先碰外接框（简单矩形就到此为止），复杂更新区再问 dc 的真实裁剪。
// 不能只信 clip：多块失效时它只是外接框；也不能每次都问 GDI：悬停单格也走这里
static BOOL PaintHit(HDC dc, const RECT *r)
{
    if (!g_paintClip) return TRUE;
    if (r->right <= g_paintClip->left || r->left >= g_paintClip->right ||
        r->bottom <= g_paintClip->top || r->top >= g_paintClip->bottom) return FALSE;
    return !g_exactClip || RectVisible(dc, r);
}

__declspec(noinline) static void InvalidateBtn(int b)
{
    if (b > 0) InvalidateRect(g_hwnd, &g_btnRect[b], FALSE);
}

__declspec(noinline) static void InvalidateTitleText(void)
{
    RECT r = g_titleText;
    if (g_titleW >= 0 && !g_flashAt && !g_filter[0] && !g_searchInput) {
        int lim = r.right - r.left, w = S_((int)wlen_(g_hoverText) * 32 + 4);
        if (w < g_titleW) w = g_titleW;
        if (w < lim) { r.left += (lim - w) / 2; r.right = r.left + w; }
    }
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 侧栏整段失效（滚轮滚分组列表）：InvalidateBtn/InvalidateCell/InvalidateGroup 同族
static void InvalidateSidebar(void)
{
    RECT r = { 0, 0, g_sideW, g_ch };
    InvalidateRect(g_hwnd, &r, FALSE);
}

// ---------------------------------------------------------------- 交互反馈
// 标题栏闪现一条消息 FLASH_MS（时间戳驱动，不占新定时器；过期重绘由 TIMER_HIDE 顺带做）
// 绘制原语：通道选择不在这里（见 Notify），所以它只有 Notify 一个调用点。
static void FlashMsg(const WCHAR *text)
{
    wcpy(g_flashText, ACNT(g_flashText), text);
    g_flashColor = C_TEXT;       // 通用反馈中性色；FlashLaunch 随后按结果覆写
    g_flashAt = GetTickCount64();
    InvalidateTitleText();
}

// 回执的唯一通道。面板可见 → 闪标题栏（回执就落在操作处，不用抬头找）；面板隐藏 →
// 走托盘气球。这条判据以前是每个调用点自己记的，于是设置页（从托盘打开时面板是隐藏的）
// 里点自启、改外观、改颜色，回执全闪在看不见的标题栏上 —— 等于没有反馈。
static void Notify(const WCHAR *text)
{
    if (IsWindowVisible(g_hwnd)) FlashMsg(text);
    else TrayBalloon(text);
}

// 回执里带变量（名字/数量/阈值）时用这个：格式化后同样只走 Notify 一条路
static void NotifyFmt(const WCHAR *fmt, ...)
{
    WCHAR t[128];
    va_list ap;
    va_start(ap, fmt);
    wfmtv(t, ACNT(t), fmt, ap);
    va_end(ap);
    Notify(t);
}

static void FlashLaunch(BOOL ok, const WCHAR *name)
{
    NotifyFmt(ok ? L"已启动: %s" : L"启动失败: %s", name);
    g_flashColor = ok ? C_ACCEL : C_BAD;   // 结果一眼可辨：成功绿 / 失败红
}

static BOOL FlashActive(void)
{
    return g_flashAt && GetTickCount64() - g_flashAt < FLASH_MS;
}

// 启动视图位 vi 的格子并在标题栏闪现结果（单击抬起/回车/数字键 1-9 共用）
static void LaunchView(int vi)
{
    // 同一格 600ms 内只启一次：独立的双击/重复命令不能多开进程，换格操作不受影响。
    static ULONGLONG lastAt; static int lastVi = -1;
    ULONGLONG now = GetTickCount64();
    if (vi == lastVi && now - lastAt < 600) return;
    lastVi = vi; lastAt = now;
    int ii = ItemAtView(vi);
    if (ii >= 0 && !IsBlank(ii))
        FlashLaunch(Launch(ii, FALSE), g_items[ii].name);
}

// ---------------------------------------------------------------- 标题栏按钮图形
// 搜索入口占用侧栏上方，标题栏右侧三枚按钮共用系统图标字体。
static void PaintTitleButtons(HDC dc)
{
    RECT search = g_btnRect[BTN_SEARCH];
    BOOL active = g_searchInput || g_filter[0];
    BOOL hot = g_hoverBtn == BTN_SEARCH;
    if (PaintHit(dc, &search)) {
        DrawRoundFill(dc, search, hot ? g_brCellHi : g_brCell, active ? g_penAccent : g_penLine, S_(8));
        if (g_fontIcon) {
            RECT icon = search;
            icon.left += S_(10);
            DrawText1(dc, g_fontIcon, icon, active ? L"\xE711" : L"\xE721", active ? C_ACCENT : C_DIM, DT_LEFT);
            search.left += S_(19);
        }
        DrawText1(dc, g_font, search, g_filter[0] ? L"清除" : g_searchInput ? L"取消" : L"搜索", C_TEXT, DT_CENTER);
    }

    for (int b = BTN_PIN; b <= BTN_SET; b++) {
        RECT r = g_btnRect[b];
        if (!PaintHit(dc, &r)) continue;
        BOOL hov = (g_hoverBtn == b), prs = (g_pressBtn == b);
        BOOL exitsApp = b == BTN_CLOSE && !TrayAvailable();
        if (hov || prs) {
            HBRUSH bg = prs ? g_brBtnPress : g_brCellHi;
            if (exitsApp) bg = prs ? g_brClosePr : g_brClose;
            RECT pill = r;
            InflateRect(&pill, -S_(1), -S_(1));
            DrawRoundFill(dc, pill, bg, GetStockObject(NULL_PEN), (pill.bottom - pill.top) / 2);
        }
        COLORREF col = hov ? C_TEXT : C_DIM;
        const WCHAR *glyph;
        if (b == BTN_PIN) {
            if (g_pinned && !hov) col = C_ACCENT;
            glyph = g_fontIcon ? L"\xE718" : L"置顶";
        } else if (b == BTN_SET) {
            glyph = g_fontIcon ? L"\xE713" : L"设置";
        } else if (exitsApp) {
            glyph = g_fontIcon ? L"\xE8BB" : L"×";
        } else {
            glyph = g_fontIcon ? L"\xE896" : L"收起";
        }
        DrawText1(dc, g_fontIcon ? g_fontIcon : g_font, r, glyph, col, DT_CENTER);
    }
}

// ---------------------------------------------------------------- 整窗绘制
// 离屏双缓冲：隐藏即释放（~2MB commit，挂托盘时纯占窝），
// 首绘/尺寸变化时惰性重建（OnSize 必重建保尺寸配对，OnPaint 兜底）
static void ReleaseMemBuffer(void)
{
    DropWallCache();
    DropLabelCache();
    if (g_memDC) { DeleteDC(g_memDC); g_memDC = NULL; }
    if (g_memBmp) { DeleteObject(g_memBmp); g_memBmp = NULL; }
}

static void EnsureMemBuffer(HWND h)
{
    if (g_memDC) return;
    HDC scr = GetDC(h);
    HDC dc = CreateCompatibleDC(scr);
    HBITMAP bmp = CreateCompatibleBitmap(scr, g_cw, g_ch);
    ReleaseDC(h, scr);
    if (dc && bmp) {
        SelectObject(dc, bmp);
        g_memDC = dc;
        g_memBmp = bmp;
        g_memFresh = TRUE;
    } else {                          // 建不起：退回直接绘制路径（OnPaint 有兜底）
        if (dc) DeleteDC(dc);
        if (bmp) DeleteObject(bmp);
    }
}

static void PaintSidebar(HDC dc)
{
    RECT sr = { 0, 0, g_sideW, g_ch };
    // 设了壁纸就别铺侧栏底色：整块不透明的板会把图从中间切断
    if (!g_wallBmp) FillRect(dc, &sr, g_brSide);
    RECT ln = { g_sideW - 1, 0, g_sideW, g_ch };
    FillRect(dc, &ln, g_brLine);

    int view = SidebarViewH();
    const int pad = S_(4);
    for (int i = 0; i < g_nGroups; i++) {
        RECT r = GroupRect(i);
        if (!GroupVisible(r)) continue;
        if (!PaintHit(dc, &r)) continue;   // 行不在脏区：整行跳过
        BOOL sel = (i == g_curGroup), hov = (i == g_hoverGroup);
        // 选中/悬停行画成内缩圆角胶囊（选中绿调淡底、悬停格色浅底）——
        // 行与行之间留出呼吸，侧栏不再是一块整板
        RECT pill = r;
        InflateRect(&pill, -S_(1), -S_(2));
        if (sel || hov)
            DrawRoundFill(dc, pill, sel ? g_brSideSel : g_brCell, GetStockObject(NULL_PEN), S_(8));
        // 选中行左侧圆头竖指示条，文字让开它
        if (sel) {
            int bh = (pill.bottom - pill.top) * 3 / 5;
            int cy = (pill.top + pill.bottom) / 2;
            RECT bar = { pill.left + S_(3), cy - bh / 2,
                         pill.left + S_(3) + g_grpSelBar, cy + bh / 2 };
            DrawRoundFill(dc, bar, g_brAccel, GetStockObject(NULL_PEN), g_grpSelBar);
        }
        // 让开左指示条时两侧对称内缩：DT_CENTER 下选中行文字与未选中行保持同一中心
        int inset = sel ? S_(6) : 0;
        RECT tr = { r.left + pad + inset, r.top, r.right - pad - inset, r.bottom };
        DrawText1(dc, g_font, tr, g_groups[i].name, sel ? C_ACCEL : (hov ? C_TEXT : C_DIM),
                  DT_CENTER | DT_END_ELLIPSIS);
        // 落组高亮：三种落点（重排/外部落组/内部落组）同一视觉语言，源行即当前
        // 选中行时已有底色，不重复画
        BOOL drop = i == g_dropGrp || (g_dragGroup && i == g_dropGroup && i != g_pressGroup);
        if (drop) FrameInset(dc, r, S_(2), g_brAccent);
    }

    RECT add = GroupAddRect();
    if (PaintHit(dc, &add)) {
        BOOL hov = g_hoverGroup == GROUP_ADD_HOVER;
        DrawRoundFill(dc, add, hov ? g_brCellHi : g_brSide, hov ? g_penAccent : g_penLine, S_(8));
        DrawText1(dc, g_font, add, L"+ 新建分组", hov ? C_TEXT : C_DIM, DT_CENTER | DT_END_ELLIPSIS);
    }

    // 分组超出可视高度时，右侧画一个细滚动条，让“可以滚”看得见
    int content = SidebarContentH();
    if (content > view && view > S_(8)) {
        int trackTop = g_titleH + S_(4);
        int trackH = view - S_(8);
        int thumbH = trackH * view / content;
        if (thumbH < S_(20)) thumbH = S_(20);
        if (thumbH > trackH) thumbH = trackH;
        int maxS = content - view;
        int thumbY = trackTop + (maxS > 0 ? (trackH - thumbH) * g_grpScroll / maxS : 0);
        RECT th = { g_sideW - S_(6), thumbY, g_sideW - S_(3), thumbY + thumbH };
        DrawRoundFill(dc, th, g_brLine, GetStockObject(NULL_PEN), S_(3));
    }
}

static void PaintTitle(HDC dc)
{
    RECT ttl = g_titleText;
    if (!PaintHit(dc, &ttl)) {
        // 更新区只碰按钮/分隔线时全部跳过
    } else if (FlashActive()) {
        g_titleW = -1;
        // 启动反馈优先：刚点过启动，先让用户看到结果（悬停/搜索都让位）
        DrawText1(dc, g_fontT, ttl, g_flashText, g_flashColor, DT_CENTER | DT_END_ELLIPSIS);
    } else if (g_filter[0]) {
        g_titleW = -1;
        WCHAR txt[128];
        int ii = ItemAtView(g_hoverCell);
        if (ii >= 0 && ttl.right - ttl.left < S_(160)) {
            // 窄窗口的格子已有程序名，标题优先标明它来自哪个分组。
            wcpy(txt, ACNT(txt), g_groups[g_items[ii].group].name);
        } else if (ii >= 0) {
            wfmt(txt, ACNT(txt), L"%s   ·   %s", g_filter, g_hoverText);
        } else {
            wfmt(txt, ACNT(txt), L"%s   ·   %d 项", g_filter, ViewCount());
        }
        DrawText1(dc, g_fontT, ttl, txt, C_TEXT, DT_LEFT | DT_END_ELLIPSIS);
    } else if (g_searchInput) {
        g_titleW = -1;
        DrawText1(dc, g_font, ttl, ttl.right - ttl.left < S_(120) ? L"输入搜索" : L"输入关键词搜索所有分组",
                  C_DIM, DT_LEFT | DT_END_ELLIPSIS);
    } else {
        int lim = ttl.right - ttl.left, w = S_((int)wlen_(g_hoverText) * 32 + 4);
        DrawText1(dc, g_fontT, ttl, g_hoverText, g_hoverActive ? C_TEXT : C_DIM,
                  DT_CENTER | DT_END_ELLIPSIS);
        g_titleW = w < lim ? w : -1;
    }
    PaintTitleButtons(dc);    // 钉住/关闭：悬停底、按下底、字形
    // 标题栏底部 1px 分隔线：与侧栏右边线连贯，把头部与内容区从视觉上分开
    RECT ln = { 0, g_titleH - 1, g_cw, g_titleH };
    FillRect(dc, &ln, g_brLine);
}

static void PaintEmptyGuide(HDC dc)
{
    RECT button = GuideButtonRect();
    RECT hint = { g_sideW, button.top - S_(44), g_cw, button.top - S_(10) };
    RECT help = { g_sideW, button.bottom + S_(10), g_cw, button.bottom + S_(40) };
    const WCHAR *title = g_filter[0] ? L"未找到匹配项" : L"拖入文件，或右键添加";
    const WCHAR *tip = g_filter[0] ? L"换个关键词或按 Esc 返回" : L"输入即搜索 · Esc 清除";
    DrawText1(dc, g_fontT, hint, title, C_TEXT, DT_CENTER);
    BOOL hover = g_hoverGroup == GUIDE_HOVER;
    DrawRoundFill(dc, button, hover ? g_brCellHi : g_brAccent, g_penAccent, S_(10));
    COLORREF label = IsDarkColor(C_ACCENT) ? C_ON_ACCENT : RGB(0, 0, 0);
    DrawText1(dc, g_font, button, GuideAction(), hover ? C_TEXT : label, DT_CENTER);
    DrawText1(dc, g_font, help, tip, C_DIM, DT_CENTER);
}

// 标签贴片缓存：网格重绘的主要 CPU 开销是每格 DrawTextW。把（底色+圆角卡片+文字）
// 做成按条目下标直映射的贴片，滚动、局部重绘、悬停复原都整块 BitBlt。命中校验文字、
// 网格线与资源代数（换肤/改 DPI 由 MakeThemeObjects 推进 g_themeGen）；壁纸底随格位移动而变，壁纸可见时绕过。
#define LBL_N 512                   // 标签贴片直映槽数：序号 & 511；整张 2×256 位图，滚动换帧不重排字
                                          // 同余序号同屏会互相顶替：只回退重建，正确性不受影响

typedef struct {
    WCHAR    text[48];
    UINT     gen, themeGen;
    BOOL     lines;
} LblTile;

static LblTile s_lbl[LBL_N];
static HDC     s_lblDC;
static HBITMAP s_lblBmp;
static int     s_lblW, s_lblH;
static RECT    s_lblRc;
static UINT32  s_lblGen;              // 丢缓存/改尺寸即换代，旧贴片自然失效

__declspec(noinline) static void DropLabelCache(void)
{
    if (s_lblDC) { DeleteDC(s_lblDC); s_lblDC = NULL; }
    if (s_lblBmp) { DeleteObject(s_lblBmp); s_lblBmp = NULL; }
    s_lblW = s_lblH = 0;
    ++s_lblGen;
}

// 贴片只在无壁纸整窗重绘时落成：从已画好的底+卡片+文字带切出，命中路径只 BitBlt。
// 壁纸底随格位移动而变、局部裁剪区外是旧像素，两者都不采。
__declspec(noinline) static BOOL LabelTile(HDC dc, int ii, const RECT *lr,
                                         const WCHAR *txt, BOOL allow)
{
    LblTile *e = &s_lbl[ii & (LBL_N - 1)];
    int w = lr->right - lr->left, h = lr->bottom - lr->top;
    int tx = (ii & 1) * w, ty = ((ii & (LBL_N - 1)) >> 1) * h;
    if (!(s_lblDC && s_lblW == w && s_lblH == h && e->gen == s_lblGen &&
          e->themeGen == g_themeGen && e->lines == g_gridLines &&
          !wcmp_(e->text, txt))) {
        if (!allow) return FALSE;
        if (!s_lblDC || s_lblW != w || s_lblH != h) {
            DropLabelCache();
            s_lblDC = CreateCompatibleDC(dc);
            s_lblBmp = CreateCompatibleBitmap(dc, w * 2, h * (LBL_N / 2));
            if (!s_lblDC || !s_lblBmp) { DropLabelCache(); return FALSE; }
            SelectObject(s_lblDC, s_lblBmp);
            s_lblW = w; s_lblH = h;
        }
        s_lblRc.left = tx; s_lblRc.top = ty;
        s_lblRc.right = tx + w; s_lblRc.bottom = ty + h;
        BitBlt(s_lblDC, tx, ty, w, h, dc, lr->left, lr->top, SRCCOPY);
        DrawText1(s_lblDC, g_font, s_lblRc, txt, C_TEXT, DT_CENTER | DT_END_ELLIPSIS);
        wcpy(e->text, ACNT(e->text), txt);
        e->lines = g_gridLines;
        e->gen = s_lblGen;
        e->themeGen = g_themeGen;
    }
    BitBlt(dc, lr->left, lr->top, w, h, s_lblDC, tx, ty, SRCCOPY);
    return TRUE;
}

static void PaintGrid(HDC dc, const RECT *clip)
{
    if (ShowEmptyGuide()) {
        PaintEmptyGuide(dc);
        return;
    }
    const int isz    = IconSize();
    const int rad0   = g_cell / 2 - 1;
    const int rad    = rad0 > S_(12) ? S_(12) : rad0;   // 圆角上限 8→12：默认格宽下约 17%，看得出的柔和
    // 每格要用的缩放量全部提到循环外：每格 5 次 S_、两次除法
    const int lblIn  = S_(2), lblH = S_(14), lblBot = S_(3);
    const int lblW   = g_cell - 2 * lblIn;
    const int lblTop = lblH + lblBot;             // 标签带从格底往上：lblH 高 + 底部 lblBot
    const int iconX  = (g_cell - isz) / 2;        // 图标在格内的相对位置
    const int iconY  = (g_cell - lblTop - isz) / 2;   // 图标居中于标签带以上（预留量就是标签带本身）
    // 普通卡片在循环外选好画笔和画刷，悬停和空位用共用的圆角绘制原语。
    HPEN   op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH ob = (HBRUSH)SelectObject(dc, g_brCell);
    for (int row = g_scroll / RowPitch(); row * g_cols < SlotLimit(); row++) {
        int y = RowTop(row);
        if (y + g_cell <= g_titleH) continue;       // 整行已滚出上方
        int vi = row * g_cols;
        for (int col = 0; col < g_cols; col++, vi++) {
            int x = ColX(col);
            RECT r = { x, y, x + g_cell, y + g_cell };
            // 按真实更新区剔除脏格：多块失效的外接矩形不再拖累无关格
            if (!PaintHit(dc, &r)) continue;
            int ii = ItemAtView(vi);
            BOOL empty = (ii < 0 || !g_items[ii].path[0]);
            BOOL hov = vi == g_hoverCell;
            // 拖动标示两路共用：内部排序（g_dragging）与外部 OLE 拖放（g_extDrag，
            // 无按下格概念）互斥，任一激活时落点格画常规底 + accent 边
            BOOL drag = (g_dragging && (vi == g_pressCell ||
                                        (g_dropIn && vi == g_dropCell && vi != g_pressCell)))
                     || (g_extDrag && g_dropIn && vi == g_dropCell);
            if (hov || drag) {          // 简洁模式也显示键盘焦点与拖入落点
                DrawRoundFill(dc, r, hov ? g_brCellHi : g_brCell, g_penAccent, rad);
            } else if (!empty && g_gridLines) {
                RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
            }
            // 空槽到此为止：它没有图标/名字，而 ii 此时是 -1（槽位在视图条目之外）——
            // 往下走就是 g_items[-1] 越界读写。外部拖放在空槽上悬停即可触发
            if (empty) continue;
            if (!g_items[ii].iconTried) EnsureIcon(ii);     // 已解析的格子省一次调用
            // 格子是剔除粒度；命中后图标/标签交给 dc 裁剪，不再各问一次
            if (g_items[ii].icon) {
                DrawIconEx(dc, x + iconX, y + iconY, g_items[ii].icon, isz, isz,
                           0, NULL, DI_NORMAL);
            }
            int lx = x + lblIn, ly = y + g_cell - lblTop;
            RECT lr = { lx, ly, lx + lblW, ly + lblH };
            // 贴片命中只 BitBlt；简单矩形裁剪完整盖住标签带才准落贴片
            if (hov || drag || !LabelTile(dc, ii, &lr, g_items[ii].name,
                    !(g_wallBmp && g_wallShow > 0) && (!clip || (!g_exactClip &&
                    clip->left <= lx && clip->top <= ly &&
                    clip->right >= lx + lblW && clip->bottom >= ly + lblH))))
                DrawText1(dc, g_font, lr, g_items[ii].name, C_TEXT, DT_CENTER | DT_END_ELLIPSIS);
        }
    }
    SelectObject(dc, ob); SelectObject(dc, op);
}

// 背景壁纸：面板绘制与缓存（属于本段，不另开段）
// 等比铺满、居中裁切，再盖一层主题色纱罩——亮照片上白字也能读。
// 纱罩用 1x1 纯色位图 AlphaBlend 拉伸：颜色跟着主题走，换主题不用重新解码。
// 纱罩浓度由设置页“壁纸透出”决定（g_wallShow 0..100）：透出 0% 整块盖住，100% 全露
#define WALL_MAX_PX  1600        // 常驻位图长边上限（物理像素）：4000px 原图缩到 1600，内存 64MB→7MB

typedef BOOL (WINAPI *PFN_AlphaBlend)(HDC, int, int, int, int, HDC, int, int, int, int, BLENDFUNCTION);

// msimg32 延迟加载：没设壁纸就永远不碰它（导入表里也就没有这一项）
static PFN_AlphaBlend AlphaBlendProc(void)
{
    static FARPROC p;
    if (!p) {
        HMODULE m = LoadLibraryW(L"msimg32.dll");
        if (m) p = GetProcAddress(m, "AlphaBlend");
    }
    return (PFN_AlphaBlend)p;
}

static HDC s_veilDC;             // 1x1 纯色纱罩：合成壁纸缓存时铺满整块

// 壁纸+纱罩合成缓存：窗口内容每帧重画，但底板（缩放后的壁纸与半透明纱罩）只在
// 尺寸/透出度/主题底色变化时重算。拖动透出条或透明渐变时，省掉每帧 StretchBlt 和 AlphaBlend
static HDC     s_wallCacheDC;
static HBITMAP s_wallCacheBmp;
static int     s_wallCacheShow;
static COLORREF s_wallCacheBG;

static void DropWallCache(void)
{
    if (s_wallCacheDC) { DeleteDC(s_wallCacheDC); s_wallCacheDC = NULL; }
    if (s_wallCacheBmp) { DeleteObject(s_wallCacheBmp); s_wallCacheBmp = NULL; }
}

static BOOL BuildWallCache(void)
{
    HDC scr = GetDC(g_hwnd);
    HDC dc = CreateCompatibleDC(scr);
    HBITMAP bmp = CreateCompatibleBitmap(scr, g_cw, g_ch);
    ReleaseDC(g_hwnd, scr);
    if (!dc || !bmp) { if (dc) DeleteDC(dc); if (bmp) DeleteObject(bmp); return FALSE; }
    SelectObject(dc, bmp);
    s_wallCacheDC = dc;
    s_wallCacheBmp = bmp;
    s_wallCacheShow = -1;
    return TRUE;
}

static void DrawWall(HDC dc)
{
    // PaintWindow 已先填底色：透出 0% 时无需缩放壁纸或创建纱罩 DC。
    if (!g_wallBmp || g_cw <= 0 || g_ch <= 0 || g_wallShow <= 0) return;
    int sw = g_wallW, sh = g_wallH, sx = 0, sy = 0;
    // 源矩形按面板宽高比裁中间一条：图不被拉变形（长整数：超大图也不溢出）
    if ((long long)sw * g_ch > (long long)sh * g_cw) {
        sw = (int)((long long)sh * g_cw / g_ch); sx = (g_wallW - sw) / 2;
    } else {
        sh = (int)((long long)sw * g_ch / g_cw); sy = (g_wallH - sh) / 2;
    }
    SetStretchBltMode(dc, HALFTONE);      // 缩图不用最近邻：照片会满屏锯齿
    StretchBlt(dc, 0, 0, g_cw, g_ch, g_wallDC, sx, sy, sw, sh, SRCCOPY);
    SetStretchBltMode(dc, COLORONCOLOR);  // 还原，别把模式漏给同一 DC 后面的绘制

    if (g_wallShow >= 100) return;
    PFN_AlphaBlend blend = AlphaBlendProc();
    if (!blend) return;                   // 没有 msimg32：原图直接用，不要纱罩
    if (!s_veilDC) {
        HDC mdc = CreateCompatibleDC(NULL);
        HBITMAP one = CreateBitmap(1, 1, 1, 32, NULL);
        if (!mdc || !one) { if (mdc) DeleteDC(mdc); if (one) DeleteObject(one); return; }
        SelectObject(mdc, one);
        s_veilDC = mdc;
    }
    SetPixelV(s_veilDC, 0, 0, C_BG);
    BLENDFUNCTION bf = { AC_SRC_OVER, 0, (BYTE)((100 - g_wallShow) * 255 / 100), 0 };
    blend(dc, 0, 0, g_cw, g_ch, s_veilDC, 0, 0, 1, 1, bf);
}

static void PaintWall(HDC dc)
{
    if (!g_wallBmp || g_wallShow <= 0) return;   // 0 尺寸时 Build 必败，交 DrawWall 的尺寸门槛拦下
    if (!s_wallCacheDC && !BuildWallCache()) { DrawWall(dc); return; }   // 建不起缓存：直绘兜底
    if (s_wallCacheShow != g_wallShow || s_wallCacheBG != C_BG) {
        DrawWall(s_wallCacheDC);
        s_wallCacheShow = g_wallShow;
        s_wallCacheBG = C_BG;
    }
    BitBlt(dc, 0, 0, g_cw, g_ch, s_wallCacheDC, 0, 0, SRCCOPY);
}

// clip = 双缓冲路径的更新区（就是 memDC 当前的裁剪区，WM_PAINT 直接传入，
// 不必每次绘制再 GetClipBox 问一遍）；NULL = 直绘兜底，全画
static void PaintWindow(HDC dc, const RECT *clip)
{
    RECT rc = { 0, 0, g_cw, g_ch };
    FillRect(dc, &rc, g_brBG);           // DC 带裁剪时本条只碰脏区
    PaintWall(dc);                       // 底板换成壁纸（无壁纸时就是上面那条底色）
    RECT sr = { 0, 0, g_sideW, g_ch };
    RECT tr = { 0, 0, g_cw, g_titleH };
    RECT gr = { g_sideW, g_titleH, g_cw, g_ch };
    g_paintClip = clip;
    if (PaintHit(dc, &sr)) PaintSidebar(dc);
    if (PaintHit(dc, &tr)) PaintTitle(dc);
    if (PaintHit(dc, &gr)) PaintGrid(dc, clip);
    // 窗口外缘 1px 圆角描边：暗色面板在任意桌面上都有清晰边界。
    // 只在脏区触及四缘时画（内部悬停重绘不碰它），空心刷只描边不填底
    if (!clip || clip->left <= 0 || clip->top <= 0 ||
        clip->right >= g_cw || clip->bottom >= g_ch) {
        DrawRoundFill(dc, rc, GetStockObject(NULL_BRUSH), g_penLine, WIN_RADIUS);
    }
}

// ---------------------------------------------------------------- 对话框
// comdlg32 手写延迟加载：“浏览”/“选色”才用到。/DELAYLOAD 要拖 delayimp 与 load
// config 依赖，自己 LoadLibrary 更干净——导入表上也彻底没有 comdlg32 这一项。
// 抛回 NULL 就是给调用方的降级信号（按钮置灰），不弹错
static FARPROC LazyProc(FARPROC *slot, const char *name)
{
    if (!*slot) {
        HMODULE h = LoadLibraryW(L"comdlg32.dll");
        if (h) *slot = GetProcAddress(h, name);
    }
    return *slot;
}

typedef BOOL (WINAPI *PFN_GetOpenFileNameW)(LPOPENFILENAMEW);
typedef DWORD (WINAPI *PFN_CommDlgExtendedError)(void);

static PFN_GetOpenFileNameW GetOpenFileProc(void)
{
    static FARPROC p;
    return (PFN_GetOpenFileNameW)LazyProc(&p, "GetOpenFileNameW");
}

// 背景壁纸：解码（供设置页与它自己的选图命令用）
// 走 GDI+ 扁平 API，只在真设了壁纸时才拉 gdiplus.dll 并取函数：导入表上不多一项，
// 系统没这层也不影响启动，只是壁纸设不上。
typedef struct { UINT32 version; FARPROC debug; ULONG_PTR sup1, sup2; } GpStart;   // GdiplusStartupInput 的形状
typedef int (WINAPI *PFN_GpStartup)(ULONG_PTR *, const GpStart *, void *);
typedef int (WINAPI *PFN_GpOpen)(const WCHAR *, void **);
typedef int (WINAPI *PFN_GpDim)(void *, UINT *);
typedef int (WINAPI *PFN_GpToBitmap)(void *, HBITMAP *, UINT);
typedef int (WINAPI *PFN_GpThumb)(void *, UINT, UINT, void **, void *, void *);
typedef int (WINAPI *PFN_GpDispose)(void *);

static HMODULE s_gp;

// 首次调用拉起 GDI+ 并留下模块句柄（token 不回收：进程退出时一块儿没）
static FARPROC GpProc(const char *name)
{
    if (!s_gp) {
        HMODULE h = LoadLibraryW(L"gdiplus.dll");
        if (!h) return NULL;
        PFN_GpStartup start = (PFN_GpStartup)GetProcAddress(h, "GdiplusStartup");
        GpStart in;
        ULONG_PTR token;
        ZeroMemory(&in, sizeof in);
        in.version = 1;
        if (!start || start(&token, &in, NULL) != 0) { FreeLibrary(h); return NULL; }
        s_gp = h;
    }
    return GetProcAddress(s_gp, name);
}

// 按 g_wall 重新解码；空路径 = 清掉壁纸（算成功）。失败时不留下半张图
static BOOL LoadWall(void)
{
    DropWallCache();
    if (g_wallDC) { DeleteDC(g_wallDC); g_wallDC = NULL; }
    if (g_wallBmp) { DeleteObject(g_wallBmp); g_wallBmp = NULL; }
    g_wallW = g_wallH = 0;
    if (!g_wall[0]) return TRUE;

    PFN_GpOpen    open    = (PFN_GpOpen)GpProc("GdipCreateBitmapFromFile");
    PFN_GpDim     width   = (PFN_GpDim)GpProc("GdipGetImageWidth");
    PFN_GpDim     height  = (PFN_GpDim)GpProc("GdipGetImageHeight");
    PFN_GpToBitmap toBmp  = (PFN_GpToBitmap)GpProc("GdipCreateHBITMAPFromBitmap");
    PFN_GpThumb   thumb   = (PFN_GpThumb)GpProc("GdipGetImageThumbnail");
    PFN_GpDispose dispose = (PFN_GpDispose)GpProc("GdipDisposeImage");
    if (!open || !width || !height || !toBmp || !dispose) return FALSE;

    void *img = NULL;
    if (open(g_wall, &img) != 0 || !img) return FALSE;   // 文件没了/格式不认
    UINT w = 0, h = 0;
    HBITMAP bmp = NULL;
    if (width(img, &w) == 0 && height(img, &h) == 0 && w && h) {
        // 长边超 WALL_MAX_PX 先等比缩：只为降低常驻占用（W*H*4 字节）。
        // 画到面板上本来就是缩小，先缩一次看不出来；缩不了就照原图用，别把壁纸弄丢
        void *scaled = NULL;   // 不能叫 small：Windows 头里有 #define small char
        if (thumb && (w > WALL_MAX_PX || h > WALL_MAX_PX)) {
            UINT tw = WALL_MAX_PX, th = WALL_MAX_PX;
            if (w >= h) th = (UINT)((unsigned long long)h * WALL_MAX_PX / w);
            else        tw = (UINT)((unsigned long long)w * WALL_MAX_PX / h);
            if (tw && th && thumb(img, tw, th, &scaled, NULL, NULL) == 0 && scaled) { w = tw; h = th; }
            else scaled = NULL;
        }
        // 带透明的 PNG 把空洞铺成面板底色，而不是默认一块黑
        UINT argb = ((UINT)GetRValue(C_BG) << 16) | ((UINT)GetGValue(C_BG) << 8) | GetBValue(C_BG);
        toBmp(scaled ? scaled : img, &bmp, argb);
        if (scaled) dispose(scaled);
    }
    dispose(img);
    HDC mdc = bmp ? CreateCompatibleDC(NULL) : NULL;
    if (!mdc) { if (bmp) DeleteObject(bmp); return FALSE; }
    SelectObject(mdc, bmp);
    g_wallDC = mdc; g_wallBmp = bmp; g_wallW = (int)w; g_wallH = (int)h;
    return TRUE;
}

// 字段/输入框容量：RunDialog 的 n 必须 ≤ 它。以前这个 10 在四处各写一遍（两个数组、
// 拷贝循环的上界），而 g_dlg.n 反倒没夹：谁传个 11 进来，建控件/取值/校验三个循环
// 都按 11 跑，写穿栈。R111 跑 /analyze 的 C6385 就是这条的自动告警
#define DLG_MAX_FIELDS 10

typedef struct {
    HWND     hwnd;
    DlgField f[DLG_MAX_FIELDS];
    int      n;
    HWND     ed[DLG_MAX_FIELDS];
    BOOL     ok;
    BOOL     settings;                // TRUE = 设置页（控件现建，字段表不用）
    int      dlgW, rowH, labW, titleH, browseW;
} DlgCtx;

static DlgCtx g_dlg;      // 模态小窗（属性/重命名/取色/热键捕获）共用
static DlgCtx g_set;      // 设置页独立上下文：非模态，可与模态窗并存

// noinline：不把三目复制进七个 DlgProc，省约 0.6KB 文本；全在对话框冷路径调用
__declspec(noinline) static DlgCtx *DlgCtxOf(HWND h)
{
    return (g_set.hwnd && h == g_set.hwnd) ? &g_set : &g_dlg;
}

// 取色器：与浏览框同一套延迟加载
typedef BOOL (WINAPI *PFN_ChooseColorW)(LPCHOOSECOLORW);
static PFN_ChooseColorW GetChooseColorProc(void)
{
    static FARPROC p;
    return (PFN_ChooseColorW)LazyProc(&p, "ChooseColorW");
}

// 颜色字段：手输 RRGGBB 或点「选色...」走系统取色器，两条路写同一格式。
// 取色器从当前值起步（手输不合法就从中灰起），取消则编辑框原样不动
static void PickColor(HWND owner, HWND edit)
{
    WCHAR txt[32];
    COLORREF cur = RGB(0x80, 0x80, 0x80);
    GetWindowTextW(edit, txt, 32);
    ParseHexColor(txt, &cur);
    static COLORREF cust[16];          // 自定义色块跨次保留，跟系统取色器一致
    CHOOSECOLORW cc;
    ZeroMemory(&cc, sizeof cc);
    cc.lStructSize = sizeof cc;
    cc.hwndOwner = owner;
    cc.rgbResult = cur;
    cc.lpCustColors = cust;
    cc.Flags = CC_RGBINIT | CC_FULLOPEN | CC_ANYCOLOR;
    PFN_ChooseColorW fn = GetChooseColorProc();
    if (!fn || !fn(&cc)) return;
    wfmt(txt, ACNT(txt), L"%06llX", (unsigned long long)RgbToHex(cc.rgbResult));
    SetWindowTextW(edit, txt);
}

static BOOL PickPath(HWND owner, WCHAR *file, DWORD cch, DWORD flags, const WCHAR *filter)
{
    OPENFILENAMEW of;
    ZeroMemory(&of, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = owner;
    of.lpstrFilter = filter ? filter
                            : L"程序和快捷方式\0*.exe;*.lnk;*.bat;*.cmd\0所有文件\0*.*\0\0";
    of.lpstrFile = file;
    BOOL multi = (flags & OFN_ALLOWMULTISELECT) != 0;
    of.nMaxFile = multi ? cch - 1 : cch;
    if (multi) of.lpstrTitle = L"添加文件（可多选）";
    // 启动条目会继承当前目录，文件选择器不能改变它。
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR | flags;
    PFN_GetOpenFileNameW fn = GetOpenFileProc();
    if (!fn) return FALSE;
    if (!fn(&of)) {
        static FARPROC errorProc;
        PFN_CommDlgExtendedError error = (PFN_CommDlgExtendedError)LazyProc(&errorProc, "CommDlgExtendedError");
        if (error && error() == FNERR_BUFFERTOOSMALL) Notify(L"选择过多，请分批添加");
        return FALSE;
    }
    if (multi) {
        // 单选的文件名在第一段内。用预留的一字符补齐双零，忽略缓冲区尾部。
        size_t len = wlen_(file);
        if (of.nFileOffset <= len) file[len + 1] = 0;
    }
    return TRUE;
}

static void BrowseForFile(HWND edit)
{
    WCHAR file[MAX_PATH] = L"";
    GetWindowTextW(edit, file, MAX_PATH);
    if (PickPath(g_dlg.hwnd, file, ACNT(file), 0, NULL)) SetWindowTextW(edit, file);
}

// 小窗的建窗骨架：居中于宿主 → 建窗 → 圆角外形（与主面板同一视觉语言，系统裁剪，
// 子控件都内缩在区域内）。模态小窗（RunModal）与常驻的设置页只差「建完之后做什么」，
// 所以建窗这一段只有这一个实现。建窗失败返回 NULL
static HWND CreateCenteredPopup(HWND owner, const WCHAR *cls, const WCHAR *title,
                                int w, int h, void *param)
{
    RECT or_;
    GetWindowRect(owner, &or_);
    int x = or_.left + ((or_.right - or_.left) - w) / 2;
    int y = or_.top + ((or_.bottom - or_.top) - h) / 2;
    // owner 自己就在边上（贴边停靠 + 小面板）时，按它居中算出来的框会有一截落在工作区
    // 外：1536x816 上实测设置页右下各出界 79px/94px，底部那排按钮点不到。收进 owner
    // 中心所在显示器的工作区（工作区比框还小时只能收窄——那种分辨率下整页本来就装不下）
    RECT wa;
    POINT c = { x + w / 2, y + h / 2 };
    if (WorkAreaAt(c, MONITOR_DEFAULTTONEAREST, &wa)) {
        RECT fit = FitRectToWorkArea(wa, x, y, w, h);
        x = fit.left; y = fit.top;
        w = fit.right - fit.left; h = fit.bottom - fit.top;
    }
    HWND dlg = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_CONTROLPARENT,
                               cls, title, WS_POPUP | WS_CLIPCHILDREN,
                               x, y, w, h, owner, NULL, g_inst, param);
    if (!dlg) return NULL;
    SetWindowRgn(dlg, CreateRoundRectRgn(0, 0, w + 1, h + 1, WIN_RADIUS, WIN_RADIUS), TRUE);
    return dlg;
}

// 模态消息读取的唯一入口：GetMessageW 返回 0 时 WM_QUIT 不会进入循环体。
// 主窗已销毁才把退出消息交给外层消息泵，模态窗口正常关闭不能结束整个进程。
static int ModalGetMessage(MSG *msg)
{
    int result = GetMessageW(msg, NULL, 0, 0);
    if (result == 0 && !IsWindow(g_hwnd)) PostQuitMessage((int)msg->wParam);
    return result;
}

// 模态小窗的公共骨架：建窗 → 置前 → 禁用宿主 → 自己的消息循环 → 恢复宿主。
// 属性框与热键捕获框只差窗口类、尺寸、是否走 IsDialogMessage
//（对话框要 Tab/方向键导航，捕获框自己吃 WM_KEYDOWN）
// 模态期置 g_dlgOpen：心跳冻结自动隐藏、shell 调用回避，面板不会在窗下溜走
static HWND RunModal(HWND owner, const WCHAR *cls, const WCHAR *title,
                     int w, int h, BOOL tabNav)
{
    HWND dlg = CreateCenteredPopup(owner, cls, title, w, h, NULL);
    if (!dlg) return NULL;

    g_dlgOpen = TRUE;
    ShowWindow(dlg, SW_SHOW);
    ForceForeground(dlg);
    EnableWindow(owner, FALSE);          // 等价于 DisableWindow（SDK 未声明后者）
    // 另一扇窗也要禁：主面板与设置页可以同时在屏上，只遮 owner 时那一扇照样能点。
    // 而属性框/外观框/热键框写的是打开那一刻的整份配置快照，落地时会把它在这段
    // 时间里改的东西整片覆写（外观框改主题 → 设置页刚调好的缩放/钉住悄悄回退）。
    HWND other = (owner == g_hwnd) ? g_set.hwnd : g_hwnd;
    if (other && other != owner && IsWindow(other)) EnableWindow(other, FALSE);
    MSG msg;
    while (ModalGetMessage(&msg) > 0) {
        if (!tabNav || !IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    if (other && other != owner && IsWindow(other)) EnableWindow(other, TRUE);
    g_dlgOpen = FALSE;
    return dlg;
}

// 属性框/重命名框共用：模态小窗（IsDialogMessage 处理 Tab/方向键），
// 关闭后由调用方读 g_dlg.ok 决定是否应用。字段值直接写回调用方的缓冲
static BOOL RunDialog(HWND owner, const WCHAR *title, const DlgField *f, int n)
{
    ZeroMemory(&g_dlg, sizeof g_dlg);
    // 先夹计数再拷：只夹拷贝循环而 g_dlg.n 照旧，建控件/取值/校验三个循环都还按原 n 跑
    if (n > DLG_MAX_FIELDS) n = DLG_MAX_FIELDS;
    for (int i = 0; i < n; i++) g_dlg.f[i] = f[i];
    g_dlg.n = n;
    g_dlg.dlgW   = S_(540);
    g_dlg.titleH = TITLEBAR_H;
    g_dlg.rowH   = S_(32);
    g_dlg.labW   = DLG_LABEL_W;
    g_dlg.browseW = S_(86);

    int dlgH = g_dlg.titleH + DLG_PAD_TOP + n * g_dlg.rowH + DLG_GAP_BTN + DLG_BTN_H + DLG_PAD;
    // 对话框窗口类已在 wWinMain 注册一次，这里不再重复注册
    g_dlg.hwnd = RunModal(owner, DLG_CLASS, title, g_dlg.dlgW, dlgH, TRUE);
    if (!g_dlg.hwnd) return FALSE;
    BOOL ok = g_dlg.ok;
    g_dlg.hwnd = NULL;
    return ok;
}

// 模态框和设置页的子控件都用同一正文字体。仅设置页按钮需要额外跟踪悬停。
static HWND DlgControl(HWND h, const WCHAR *cls, const WCHAR *txt, DWORD style,
                       int x, int y, int w, int ht, int id)
{
    HWND child = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                                 x, y, w, ht, h, (HMENU)(INT_PTR)id, g_inst, NULL);
    if (child) SendMessageW(child, WM_SETFONT, (WPARAM)g_font, TRUE);
    return child;
}

static HWND DlgButton(HWND h, const WCHAR *txt, int x, int y, int w, int ht, int id)
{
    return DlgControl(h, L"BUTTON", txt, WS_TABSTOP | BS_OWNERDRAW, x, y, w, ht, id);
}

// ---------------------------------------------------------------- 设置页
// 即时生效的开关页：没有确定/取消语义，改一项落一项，关闭按钮只是走人。
// 控件全部自绘：选择项是胶囊、布尔项是滑动开关，与主窗同一视觉语言
static int     s_dlgHot;      // 悬停中的控件 ID（0=无）
static WNDPROC s_btnProc;     // 子类化前的按钮过程（所有按钮共用系统过程）

// 滑杆几何：绘制与命中判定共用一套。轨道两端各留旋钮半径，右端 S_(40) 给百分比读数
static RECT SliderTrack(const RECT *r)
{
    int kr = S_(9);
    RECT t;
    t.left   = r->left + kr;
    t.right  = r->right - S_(40) - kr;
    t.top    = (r->top + r->bottom) / 2 - S_(4);
    t.bottom = t.top + S_(8);
    return t;
}

// 拖动和方向键共用：夹取、立刻生效。连续手势不落盘，交给心跳防抖
static void SetWallShow(HWND h, int v)
{
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    if (v == g_wallShow) return;
    g_wallShow = v;
    g_cfgDirty = TRUE;
    InvalidateRect(h, NULL, FALSE);           // 滑杆自己
    InvalidateRect(g_hwnd, NULL, FALSE);      // 面板跟着变
}

static void WallShowDrag(HWND h, int x)
{
    RECT r;
    GetClientRect(h, &r);
    RECT t = SliderTrack(&r);
    int span = t.right - t.left;
    if (span > 0) SetWallShow(h, (x - t.left) * 100 / span);
}

// 悬停反馈：owner-draw 按钮自己收鼠标消息，父窗看不到；子类化后记下悬停 ID，
// 重绘时提亮。离开用 TrackMouseEvent 收尾
static LRESULT CALLBACK SettingsBtnProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int id = GetDlgCtrlID(h);
    // 滑杆：按下就左键捕获，拖动到位值跟着走；方向键 ±5。不能放过按下，
    // 否则按钮会当成一次点击（不需要 BN_CLICKED）
    if (id == IDS_WALL_SHOW) {
        if (m == WM_LBUTTONDOWN) {
            SetFocus(h);
            SetCapture(h);
            WallShowDrag(h, GET_X_LPARAM(l));
            return 0;
        }
        if (m == WM_MOUSEMOVE && GetCapture() == h) {
            WallShowDrag(h, GET_X_LPARAM(l));
            return 0;
        }
        if (m == WM_LBUTTONUP && GetCapture() == h) {
            ReleaseCapture();
            return 0;
        }
        if (m == WM_KEYDOWN) {
            int d = w == VK_LEFT ? -5 : w == VK_RIGHT ? 5 : 0;
            if (d) { SetWallShow(h, g_wallShow + d); return 0; }
        }
    }
    if (m == WM_MOUSEMOVE) {
        if (s_dlgHot != id) {
            HWND old = GetDlgItem(GetParent(h), s_dlgHot);
            s_dlgHot = id;
            if (old && old != h) InvalidateRect(old, NULL, FALSE);
            InvalidateRect(h, NULL, FALSE);
        }
        TRACKMOUSEEVENT t = { sizeof t, TME_LEAVE, h, 0 };
        TrackMouseEvent(&t);
    } else if (m == WM_MOUSELEAVE) {
        if (s_dlgHot == id) s_dlgHot = 0;
        InvalidateRect(h, NULL, FALSE);
    } else if (m == WM_ERASEBKGND) {
        return 1;                 // 底色由 WM_DRAWITEM 自己铺：别让系统先刷默认黑白底
    }
    return s_btnProc ? CallWindowProcW(s_btnProc, h, m, w, l)
                     : DefWindowProcW(h, m, w, l);
}

static void SettingsBtn(HWND h, const WCHAR *txt, int x, int y, int w, int ht, int id)
{
    HWND b = DlgButton(h, txt, x, y, w, ht, id);
    if (b) {
        WNDPROC old = (WNDPROC)SetWindowLongPtrW(b, GWLP_WNDPROC, (LONG_PTR)SettingsBtnProc);
        if (!s_btnProc) s_btnProc = old;
    }
}

// 设置页控件绘制：按控件 ID 分派（选择胶囊 / 滑动开关 / 文字胶囊）
static void DrawSettingsItem(const DRAWITEMSTRUCT *di)
{
    HDC dc = di->hDC;
    RECT r = di->rcItem;
    int  id = (int)di->CtlID;
    BOOL hov = (s_dlgHot == id);
    BOOL prs = (di->itemState & ODS_SELECTED) != 0;
    WCHAR txt[128] = L"";
    GetWindowTextW(di->hwndItem, txt, 128);
    FillRect(dc, &r, g_brPanel);     // 自绘按钮先铺满对话框底色：圆角外的角不露系统底

    if (id == IDS_PIN || id == IDS_AUTOSTART || id == IDS_GRIDLINES) {
        BOOL on = id == IDS_PIN ? g_pinned : id == IDS_AUTOSTART ? g_autostart : !g_gridLines;
        int sh = S_(20), top = (r.bottom - sh) / 2;
        RECT track = { r.right - S_(36), top, r.right, top + sh };
        DrawRoundFill(dc, track, on ? g_brAccent : hov ? g_brCellHi : g_brLine,
                      on ? g_penAccent : g_penLine, 0);
        int x = on ? track.right - sh : track.left;
        RECT knob = { x, top, x + sh, top + sh };
        InflateRect(&knob, -S_(2), -S_(2));
        DrawRoundFill(dc, knob, on ? g_brWhite : g_brPinOff, GetStockObject(NULL_PEN), 0);
        DrawText1(dc, g_font, r, txt, C_TEXT, DT_LEFT);
    } else if (id == IDS_WALL_SHOW) {
        // 滑杆：轨道 + 已选段 + 圆旋钮，右端百分比读数
        RECT t = SliderTrack(&r);
        RECT bar = { t.left, t.top, t.right, t.bottom };
        int cy = (r.top + r.bottom) / 2, kr = S_(9);
        DrawRoundFill(dc, bar, g_brCell, GetStockObject(NULL_PEN), 0);
        int cx = t.left + (t.right - t.left) * g_wallShow / 100;
        RECT fill = { t.left, t.top, cx, t.bottom };
        if (cx > t.left) DrawRoundFill(dc, fill, g_brAccent, GetStockObject(NULL_PEN), 0);
        RECT knob = { cx - kr, cy - kr, cx + kr, cy + kr };
        DrawRoundFill(dc, knob, g_brWhite, g_penAccent, kr * 2);   // 角直径=边长：圆旋钮
        WCHAR v[8];
        wfmt(v, ACNT(v), L"%d%%", g_wallShow);
        RECT tr = { t.right, r.top, r.right, r.bottom };
        DrawText1(dc, g_font, tr, v, C_DIM, DT_RIGHT);
    } else {
        // 预设、贴边和普通按钮共用轮廓。选中的预设按强调色亮度选择文字颜色。
        BOOL on = id == IDS_THEME_DARK + g_theme || id == IDS_DOCK_OFF + g_dock;
        BOOL off = (di->itemState & ODS_DISABLED) != 0;
        HBRUSH bg = prs ? g_brBtnPress : hov ? g_brCellHi : g_brCell;
        HPEN edge = hov || on ? g_penAccent : g_penLine;
        COLORREF color = C_TEXT;
        if (on) {
            bg = g_brAccent;
            color = IsDarkColor(C_ACCENT) ? C_ON_ACCENT : RGB(0, 0, 0);
        } else if (off) {
            bg = g_brPanel;
            edge = GetStockObject(NULL_PEN);
            color = C_DIM;
        }
        DrawRoundFill(dc, r, bg, edge, S_(12));
        DrawText1(dc, g_font, r, txt, color, DT_CENTER | DT_END_ELLIPSIS);
    }

    // 键盘焦点虚线框：Tab 导航时看得见当前停在哪个控件
    if (di->itemState & ODS_FOCUS) {
        RECT fr = r;
        InflateRect(&fr, -S_(3), -S_(3));
        DrawFocusRect(dc, &fr);
    }
}

// 设置页数值行：改完把中间那一格同步过去（STATIC 不会自己跟着变量走）
static void StepValue(HWND h, int id, int v)
{
    WCHAR t[8];
    wfmt(t, ACNT(t), id == IDS_OPACITY_VAL ? L"%d%%" : L"%d px", v);
    SetWindowTextW(GetDlgItem(h, id), t);
}

// 首次建页和后续刷新用同一组读数与边界。
static void RefreshStepValues(HWND h)
{
    StepValue(h, IDS_OPACITY_VAL, g_opacity);
    StepValue(h, IDS_CELL_VAL, g_cellBase);
    EnableWindow(GetDlgItem(h, IDS_OPACITY_DEC), g_opacity > OPACITY_MIN);
    EnableWindow(GetDlgItem(h, IDS_OPACITY_INC), g_opacity < OPACITY_MAX);
    EnableWindow(GetDlgItem(h, IDS_CELL_DEC),    g_cellBase > CELL_BASE_MIN);
    EnableWindow(GetDlgItem(h, IDS_CELL_INC),    g_cellBase < CELL_BASE_MAX);
    // 壁纸行：按钮上直接显示当前文件名，没设就只留提示语、清除置灰
    HWND wall = GetDlgItem(h, IDS_WALL);
    if (wall) {
        const WCHAR *label = L"选择图片…";
        const WCHAR *slash = wrchr_(g_wall, L'\\');
        if (g_wall[0]) label = slash ? slash + 1 : g_wall;
        SetWindowTextW(wall, label);
        InvalidateRect(wall, NULL, FALSE);
        EnableWindow(GetDlgItem(h, IDS_WALL_CLEAR), g_wall[0] != 0);
        EnableWindow(GetDlgItem(h, IDS_WALL_SHOW),  g_wall[0] != 0);   // 没壁纸就没有“透出”可调
    }
}

static int SettingsHeight(const DlgCtx *c, BOOL expanded)
{
    int rows = SET_MAIN_ROWS + (expanded ? SET_MORE_ROWS : 0);
    return c->titleH + 2 * SET_MARGIN + rows * c->rowH;
}

// 按展开后的总行数分配空间，折叠只改变窗口高度，常用项的位置固定。
static HWND CreateSettingsDialog(void)
{
    DlgCtx *c = &g_set;
    ZeroMemory(c, sizeof *c);
    c->settings = TRUE;
    c->dlgW = S_(440);
    c->titleH = S_(46);
    c->rowH = S_(44);

    RECT owner, wa;
    if (!GetWindowRect(g_hwnd, &owner)) return NULL;
    POINT center = { (owner.left + owner.right) / 2, (owner.top + owner.bottom) / 2 };
    if (WorkAreaAt(center, MONITOR_DEFAULTTONEAREST, &wa)) {
        int room = wa.bottom - wa.top - c->titleH - 2 * SET_MARGIN;
        int row = room / (SET_MAIN_ROWS + SET_MORE_ROWS);
        if (row < c->rowH) c->rowH = row;
        if (wa.right - wa.left < c->dlgW) c->dlgW = wa.right - wa.left;
    }
    HWND page = CreateCenteredPopup(g_hwnd, DLG_CLASS, L"设置", c->dlgW, SettingsHeight(c, FALSE), c);
    return page;
}

// 高级项按原生 Tab 顺序紧跟展开按钮。隐藏控件同时把它们移出键盘导航。
static void ShowAdvanced(HWND h, BOOL expanded)
{
    HWND more = GetDlgItem(h, IDS_ADVANCED);
    if (!more) return;
    SetWindowTextW(more, expanded ? L"收起高级设置  ∧" : L"高级设置  ∨");
    for (HWND child = GetWindow(more, GW_HWNDNEXT); child; child = GetWindow(child, GW_HWNDNEXT))
        ShowWindow(child, expanded ? SW_SHOWNA : SW_HIDE);
}

static void ToggleAdvanced(HWND h)
{
    DlgCtx *c = DlgCtxOf(h);
    BOOL expanded = !IsWindowVisible(GetDlgItem(h, IDS_DOCK_OFF));
    RECT wr, wa;
    GetWindowRect(h, &wr);
    POINT center = { (wr.left + wr.right) / 2, (wr.top + wr.bottom) / 2 };
    if (!WorkAreaAt(center, MONITOR_DEFAULTTONEAREST, &wa)) return;
    RECT fit = FitRectToWorkArea(wa, wr.left, wr.top, c->dlgW, SettingsHeight(c, expanded));
    int width = fit.right - fit.left, height = fit.bottom - fit.top;
    // 只上屏一帧：改尺寸、换区域、显隐高级项的中间态一律不重画。否则 SetWindowPos 之后、
    // 新区域和高级项都还没到位的那一帧会被 DWM 合成出去——窗里会闪一下旧内容
    // （60fps 录屏实测：一次点击上屏两帧，第二帧是没画过的旧画面）。
    // 隐藏页不走这套：WM_SETREDRAW(TRUE) 与 RDW_UPDATENOW 都会把隐藏窗口置上 WS_VISIBLE
    // （实测 0x86000000 → 0x96000000），探针里同步摆一次布局就把整页弹出来了。
    BOOL onScreen = IsWindowVisible(h);
    if (onScreen) SendMessageW(h, WM_SETREDRAW, FALSE, 0);
    BOOL ok = SetWindowPos(h, NULL, fit.left, fit.top, width, height,
                           SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW) != 0;
    if (ok) {
        SetWindowRgn(h, CreateRoundRectRgn(0, 0, width + 1, height + 1, WIN_RADIUS, WIN_RADIUS), FALSE);
        SetFocus(GetDlgItem(h, IDS_ADVANCED));
        ShowAdvanced(h, expanded);
    }
    if (!onScreen) return;
    SendMessageW(h, WM_SETREDRAW, TRUE, 0);   // 失败也要放开，否则整页永久冻住
    if (!ok) return;
    RedrawWindow(h, NULL, NULL, RDW_INVALIDATE | RDW_ERASE | RDW_UPDATENOW | RDW_ALLCHILDREN);
}

static void SettingsLabel(HWND h, const WCHAR *label, int y, int ht)
{
    DlgControl(h, L"STATIC", label, SS_LEFT | SS_CENTERIMAGE, SET_PAD, y, S_(86), ht, 0);
}

static void SettingsStep(HWND h, int y, int ht, int right, int dec, int value, int inc)
{
    SettingsBtn(h, L"−", right - S_(132), y, SET_BTN_H, ht, dec);
    DlgControl(h, L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE, right - S_(102), y, S_(72), ht, value);
    SettingsBtn(h, L"+", right - SET_BTN_H, y, SET_BTN_H, ht, inc);
}

static void CreateSettingsPage(HWND h)
{
    DlgCtx *c = DlgCtxOf(h);
    s_dlgHot = 0;
    int right = c->dlgW - SET_PAD;
    int width = right - SET_PAD;
    // 先收紧行间留白，空间再小时给相邻按钮留出分界。
    int ht = c->rowH - S_(2);
    if (ht > SET_BTN_H) ht = SET_BTN_H;
    int y = c->titleH + SET_MARGIN + (c->rowH - ht) / 2;
    SettingsBtn(h, L"关闭", right - S_(60), (c->titleH - SET_BTN_H) / 2, S_(60), SET_BTN_H, DLG_CANCEL);

    SettingsLabel(h, L"主题", y, ht);
    SettingsBtn(h, L"深色", right - S_(244), y, S_(76), ht, IDS_THEME_DARK);
    SettingsBtn(h, L"浅色", right - S_(160), y, S_(76), ht, IDS_THEME_LIGHT);
    SettingsBtn(h, L"自定义…", right - S_(76), y, S_(76), ht, IDS_THEME_CUSTOM);
    y += c->rowH;
    SettingsLabel(h, L"背景壁纸", y, ht);
    SettingsBtn(h, L"选择图片…", right - S_(194), y, S_(110), ht, IDS_WALL);
    SettingsBtn(h, L"清除", right - S_(76), y, S_(76), ht, IDS_WALL_CLEAR);
    y += c->rowH;
    SettingsLabel(h, L"壁纸透出", y, ht);
    SettingsBtn(h, L"", SET_PAD + S_(94), y, right - SET_PAD - S_(94), ht, IDS_WALL_SHOW);
    y += c->rowH;
    SettingsBtn(h, L"简洁模式", SET_PAD, y, width, ht, IDS_GRIDLINES);
    y += c->rowH;
    SettingsLabel(h, L"格子大小", y, ht);
    SettingsStep(h, y, ht, right, IDS_CELL_DEC, IDS_CELL_VAL, IDS_CELL_INC);
    y += c->rowH;
    SettingsBtn(h, L"置顶窗口", SET_PAD, y, width, ht, IDS_PIN);
    y += c->rowH;
    SettingsLabel(h, L"唤醒快捷键", y, ht);
    WCHAR key[64];
    HotkeyName(key, ACNT(key));
    SettingsBtn(h, key, right - S_(244), y, S_(244), ht, IDS_HOTKEY);
    y += c->rowH;
    SettingsBtn(h, L"高级设置  ∨", SET_PAD, y, width, ht, IDS_ADVANCED);

    y += c->rowH;
    SettingsLabel(h, L"贴边唤出", y, ht);
    static const WCHAR *docks[] = { L"关闭", L"上", L"左", L"右", L"下" };
    for (int i = 0; i < ACNT(docks); i++)
        SettingsBtn(h, docks[i], right - S_(244 - 50 * i), y, S_(44), ht, IDS_DOCK_OFF + i);
    y += c->rowH;
    SettingsBtn(h, L"开机自动启动", SET_PAD, y, width, ht, IDS_AUTOSTART);
    y += c->rowH;
    SettingsLabel(h, L"不透明度", y, ht);
    SettingsStep(h, y, ht, right, IDS_OPACITY_DEC, IDS_OPACITY_VAL, IDS_OPACITY_INC);
    ShowAdvanced(h, FALSE);
    RefreshStepValues(h);
}

// 主题/换色后，子控件也要按新配色重绘（它们各自缓存了背景/文字色）
static void InvalidateDlgChildren(HWND h)
{
    for (HWND c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
        InvalidateRect(c, NULL, FALSE);
}

// 外部（标题栏钉子/托盘等）改了状态：让设置页的开关跟着刷新
static void RefreshSettings(void)
{
    if (g_set.hwnd && IsWindow(g_set.hwnd)) {
        RefreshStepValues(g_set.hwnd);
        InvalidateRect(g_set.hwnd, NULL, FALSE);
        InvalidateDlgChildren(g_set.hwnd);
    }
}

// 设置落地后的统一收尾：主题/透明度/自定义色改完必须三件事一起做——重建 GDI、
// 落盘、刷新设置页读数。少一件就是「界面没变」或「重启后回到旧值」，别再手写
static void CommitSettings(void)
{
    ApplyTheme();
    SaveConfig();
    RefreshSettings();
}

// 应用格子缩放（Ctrl+滚轮）：重算列数、按新尺寸重载图标、钳制滚动、整窗重绘。
// 落盘防抖：连续缩放手势只写一次配置（由 TIMER_HIDE 心跳代劳）
static BOOL ApplyCellBase(BOOL increase)
{
    int v = ClampCellBase(g_cellBase + (increase ? 4 : -4));
    if (v == g_cellBase) return FALSE;
    g_cellBase = v;
    UpdateCell();
    // 图标尺寸变了要按新尺寸重解析，但 Ctrl+滚轮是连续手势：每格都丢等于每格
    // 重解析一屏图标（~15ms/次，连拨十几格就是几百毫秒的卡顿）。改成手势停稳
    // 150ms 后一次性丢——期间的旧图标由 DrawIconEx 缩到新尺寸，只差 1~2px
    SetTimer(g_hwnd, TIMER_ICONS, 150, NULL);   // 连续拨动会不断重置，只在停稳后触发
    ClampScroll();
    RefreshHoverView();       // 布局变了，刷新当前条目的标题
    InvalidateRect(g_hwnd, NULL, FALSE);
    g_cfgDirty = TRUE;        // 缩放是连续操作：落盘交给心跳防抖，别每格滚轮都写文件
    RefreshSettings();        // 设置页开着时“格子大小”读数跟着走
    return TRUE;
}

// 置顶开关：标题栏图钉点击与托盘菜单共用。置顶 = 常驻不自动隐藏 + HWND_TOPMOST
static void TogglePin(void)
{
    g_pinned = !g_pinned;
    SetWindowPos(g_hwnd, g_pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SaveConfig();
    UpdateHoverText();
    InvalidateBtn(BTN_PIN);
    InvalidateTitleText();
    UpdateTrayTip();      // 托盘提示里的“置顶”标记跟着变
    RefreshSettings();
}

static void CloseSettings(void)
{
    if (g_set.hwnd && IsWindow(g_set.hwnd))
        DestroyWindow(g_set.hwnd);     // WM_DESTROY 里清句柄
}

// ---------------------------------------------------------------- 对话框：消息处理
// 与主窗同一风格：每条消息一个小函数，DlgProc 只做分发

// 壁纸的可选格式：GDI+ 自带的解码器；其他格式落到“所有文件”里也能试
static const WCHAR kImgFilter[] =
    L"图片\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff\0所有文件\0*.*\0\0";

// 设置页即时生效：改一项落一项，对话框不关闭
static void HandleSettingsCommand(HWND h, int id, int code)
{
    if (code != BN_CLICKED) return;
    switch (id) {
    case IDS_ADVANCED:
        ToggleAdvanced(h);
        break;
    case IDS_THEME_DARK:
    case IDS_THEME_LIGHT:
        SetThemePreset(id == IDS_THEME_DARK ? THEME_DARK : THEME_LIGHT);
        break;
    case IDS_THEME_CUSTOM: {
        // 设置页非模态：取色框以设置页为 owner（模态于它），关掉后设置页仍在
        ShowAppearanceDialog(h);
        break;
    }
    case IDS_PIN:
        TogglePin();
        break;
    case IDS_AUTOSTART:
        ToggleAutostart();
        break;
    case IDS_GRIDLINES:
        g_gridLines = !g_gridLines;
        SaveConfig();
        InvalidateRect(h, NULL, FALSE);
        InvalidateRect(GetDlgItem(h, IDS_GRIDLINES), NULL, FALSE);
        InvalidateRect(g_hwnd, NULL, FALSE);     // 主面板网格立即重绘
        break;
    case IDS_WALL: {
        WCHAR file[MAX_PATH];
        wcpy(file, ACNT(file), g_wall);
        if (!PickPath(h, file, ACNT(file), 0, kImgFilter)) break;
        WCHAR old[MAX_PATH];
        wcpy(old, ACNT(old), g_wall);
        wcpy(g_wall, ACNT(g_wall), file);
        if (!LoadWall()) {
            wcpy(g_wall, ACNT(g_wall), old);     // 解不开：留下原来那张，别变成半白
            LoadWall();
            Notify(L"这张图解不开（PNG/JPEG/BMP/GIF/TIFF 才行）");
            break;
        }
        SaveConfig();
        InvalidateRect(g_hwnd, NULL, FALSE);
        RefreshStepValues(h);
        break;
    }
    case IDS_WALL_CLEAR:
        if (!g_wall[0]) break;
        g_wall[0] = 0;
        LoadWall();                              // 空路径＝释放位图，回到主题底色
        SaveConfig();
        InvalidateRect(g_hwnd, NULL, FALSE);
        RefreshStepValues(h);
        break;
    case IDS_OPACITY_DEC:
    case IDS_OPACITY_INC: {
        int v = g_opacity + (id == IDS_OPACITY_INC ? 5 : -5);
        v = ClampOpacity(v);                     // 与 ini 读取同钳制
        if (v == g_opacity) break;               // 碰上下限：不写盘、不闪结果
        g_opacity = v;
        CommitSettings();                        // 稳态 alpha 收敛 + 落盘 + 读数/按钮态
        break;
    }
    case IDS_CELL_DEC:
    case IDS_CELL_INC:
        if (ApplyCellBase(id == IDS_CELL_INC)) SaveConfig();   // 按钮单次提交，滚轮连续输入由心跳保存
        break;
    case IDS_DOCK_OFF: case IDS_DOCK_TOP: case IDS_DOCK_LEFT: case IDS_DOCK_RIGHT:
    case IDS_DOCK_BOTTOM:
        g_dock = id - IDS_DOCK_OFF;
        SaveConfig();
        for (int i = 0; i <= DOCK_BOTTOM; i++)
            InvalidateRect(GetDlgItem(h, IDS_DOCK_OFF + i), NULL, FALSE);
        break;
    case IDS_HOTKEY: {
        // 失败要退回旧值：不然接下来任何一次 SaveConfig（置顶/透明度/拖面板…）
        // 会把没生效的组合写进 ini，下次启动就没热键了
        UINT om = g_hotMods, ov = g_hotVk;
        UINT nm = om, nv = ov;
        if (!RunHotkeyCapture(h, &nm, &nv)) break;
        g_hotMods = nm; g_hotVk = nv;
        if (ApplyHotkey(g_hwnd)) {           // 注册成功=新组合生效（旧组合已被撤掉）
            g_hotOk = TRUE;
            SaveConfig();
            WCHAR buf[64];
            HotkeyName(buf, ACNT(buf));
            SetWindowTextW(GetDlgItem(h, IDS_HOTKEY), buf);
            InvalidateRect(GetDlgItem(h, IDS_HOTKEY), NULL, FALSE);
        } else {
            g_hotMods = om; g_hotVk = ov;
            // 先撤后注之间被别人抢走的窗口极小，但真丢了得说实话：菜单还显示着原键
            g_hotOk = ApplyHotkey(g_hwnd);
            Notify(g_hotOk ? L"该组合已被其他程序占用，已保留原快捷键"
                           : L"原快捷键也已被其他程序占用，请重新设置");
        }
        break;
    }
    }
}

static void OnDlgCreate(HWND h)
{
    DlgCtx *c = DlgCtxOf(h);
    if (c->settings) { CreateSettingsPage(h); return; }
    int y = c->titleH + DLG_PAD_TOP;
    for (int i = 0; i < c->n; i++) {
        DlgControl(h, L"STATIC", c->f[i].label, SS_RIGHT, S_(12), y + S_(4), c->labW - S_(8), S_(18), 2000 + i);
        int ex = S_(16) + c->labW;
        int ew = c->dlgW - ex - DLG_PAD - (c->f[i].mode ? c->browseW + S_(6) : 0);
        HWND ed = DlgControl(h, L"EDIT", c->f[i].buf, WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL,
                             ex, y, ew, S_(23), ID_EDIT_BASE + i);
        // 编辑框默认吃 32767 个字符，而字段只有 cch 那么长：超出部分在 OK 时被
        // GetWindowTextW 静默截断（名称 47 字、参数 191 字）。把上限压到字段容量，
        // 超了当场就不接受输入——看得见的拒绝，好过看不见的丢字
        SendMessageW(ed, EM_SETLIMITTEXT, (WPARAM)(c->f[i].cch - 1), 0);
        c->ed[i] = ed;
        if (c->f[i].mode) {
            DlgButton(h, c->f[i].mode == 2 ? L"选色..." : L"浏览(&B)...",
                      c->dlgW - DLG_PAD - c->browseW, y, c->browseW, S_(23), DLG_BROWSE + i);
        }
        y += c->rowH;
    }
    int bw = S_(84), bh = DLG_BTN_H;
    int by = c->titleH + DLG_PAD_TOP + c->n * c->rowH + DLG_GAP_BTN;
    // 恢复默认：只有带颜色字段的框（外观设置）才建，属性/重命名框不该有
    BOOL hasColor = FALSE;
    for (int i = 0; i < c->n; i++) if (c->f[i].mode == 2) hasColor = TRUE;
    if (hasColor) DlgButton(h, L"恢复默认", DLG_PAD, by, S_(96), bh, DLG_RESET);
    HWND ok = DlgButton(h, L"确定", c->dlgW - DLG_PAD - bw * 2 - S_(8), by, bw, bh, DLG_OK);
    DlgButton(h, L"取消", c->dlgW - DLG_PAD - bw, by, bw, bh, DLG_CANCEL);
    // owner-draw 不吃 BS_DEFPUSHBUTTON 样式：默认钮改由 DM_SETDEFID 指定，
    // IsDialogMessage 的回车触发认它（绘制态主按钮另按 CtlID 判，ODS_DEFAULT
    // 对纯 owner-draw 不一定置位）
    SendMessageW(h, DM_SETDEFID, DLG_OK, 0);
    SetFocus(c->n > 0 ? c->ed[0] : ok);
    if (c->n > 0) SendMessageW(c->ed[0], EM_SETSEL, 0, -1);
}

// 「恢复默认」：按当前预设的标准配色回填编辑框（自定义主题回暗色基准），
// 不透明度归 100。只改编辑框内容，仍需按确定才落盘——与手输同一语义
static void DlgResetColors(DlgCtx *c)
{
    const Palette *p = PresetPalette(g_theme);
    WCHAR t[16];
    int k = 0;
    for (int i = 0, n = (int)_countof(kPalKeys); i < n && k < c->n; i++) {
        if (!kPalKeys[i].label) continue;
        wfmt(t, ACNT(t), L"%06llX",
             (unsigned long long)RgbToHex(*(const COLORREF *)((const BYTE *)p + kPalKeys[i].off)));
        SetWindowTextW(c->ed[k++], t);
    }
    if (k < c->n) SetWindowTextW(c->ed[k], L"100");   // 第 8 栏：不透明度归 100
}

// 通用对话框（属性/重命名/外观）的自绘按钮：与设置页同一套“圆角底 + 居中文字”，
// 只有半径不同（对话框按钮是 6px 圆角，不是胶囊）
static void OnDlgDrawItem(const DRAWITEMSTRUCT *di)
{
    if (DlgCtxOf(GetParent(di->hwndItem))->settings) { DrawSettingsItem(di); return; }
    BOOL sel   = (di->itemState & ODS_SELECTED) != 0;
    BOOL def   = (di->CtlID == DLG_OK);   // 主按钮恒为确定：ODS_DEFAULT 对纯 owner-draw 不一定置位
    BOOL focus = (di->itemState & ODS_FOCUS) != 0;
    DrawRoundFill(di->hDC, di->rcItem, sel ? g_brBtnPress : (def ? g_brAccent : g_brCell),
                  focus ? g_penAccent : g_penLine, S_(6));
    WCHAR txt[64];
    GetWindowTextW(di->hwndItem, txt, 64);
    RECT r = di->rcItem;
    InflateRect(&r, -S_(4), 0);           // 左右留白：文字贴边不好看
    DrawText1(di->hDC, g_font, r, txt, C_TEXT, DT_CENTER);
}

static void OnDlgCommand(HWND h, WPARAM w)
{
    DlgCtx *c = DlgCtxOf(h);
    int id = LOWORD(w), code = HIWORD(w);
    if (id == DLG_OK || id == DLG_CANCEL) {
        if (id == DLG_OK) {
            // 上界写成本地常量：RunDialog 已经在入口夹过 n，但分析器/读者都无法从一个
            // 结构体字段推出来；这里再查一次，越界就不可能落地在这个循环里
            for (int i = 0; i < c->n && i < DLG_MAX_FIELDS; i++)
                GetWindowTextW(c->ed[i], c->f[i].buf, c->f[i].cch);
            c->ok = TRUE;
        }
        DestroyWindow(h);
        return;
    }
    if (c->settings) { HandleSettingsCommand(h, id, code); return; }
    if (code == BN_CLICKED && id == DLG_RESET) { DlgResetColors(c); return; }
    // 只在按钮真正被点击时打开浏览框（否则输入框的 EN_* 通知会误触发）
    if (code == BN_CLICKED && id >= DLG_BROWSE && id < DLG_BROWSE + c->n) {
        int i = id - DLG_BROWSE;
        if (i < DLG_MAX_FIELDS) {        // 同上：id 来自消息参数，范围得在这里当场收住
            if (c->f[i].mode == 1) BrowseForFile(c->ed[i]);
            else if (c->f[i].mode == 2) PickColor(h, c->ed[i]);
        }
    }
}

static void OnDlgPaint(HWND h)
{
    DlgCtx *c = DlgCtxOf(h);
    PAINTSTRUCT ps;
    HDC dc = BeginPaint(h, &ps);
    RECT rc;
    GetClientRect(h, &rc);
    FillRect(dc, &rc, g_brPanel);
    RECT sep = { 0, c->titleH, rc.right, c->titleH + 1 };
    FillRect(dc, &sep, g_brLine);
    RECT tr = { c->settings ? SET_PAD : DLG_PAD, 0, rc.right - DLG_PAD, c->titleH };
    WCHAR ttl[64] = L"";
    GetWindowTextW(h, ttl, 64);
    DrawText1(dc, g_fontT, tr, ttl, C_TEXT, DT_LEFT | DT_END_ELLIPSIS);
    // 外缘 1px 描边：圆角窗体在浅色桌面上也有清晰边界
    DrawRoundFill(dc, rc, GetStockObject(NULL_BRUSH), g_penLine, WIN_RADIUS);
    EndPaint(h, &ps);
}

// 标题栏整条都是拖动命中区；客户区其余部分转交默认过程（控件命中）
static LRESULT OnDlgNcHitTest(HWND h, LPARAM l)
{
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    ScreenToClient(h, &p);
    if (p.y < DlgCtxOf(h)->titleH) return HTCAPTION;
    return 0;
}

// ---------------------------------------------------------------- 对话框：分发
static LRESULT CALLBACK DlgProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    // 设置页在 CreateWindowEx 期间就要认领上下文（WM_CREATE 早于句柄返回）：
    // lpCreateParams == &g_set 即设置页；模态小窗一律传 NULL
    case WM_CREATE:            if (((CREATESTRUCT *)l)->lpCreateParams == &g_set)
                                   g_set.hwnd = h;
                               OnDlgCreate(h);                     return 0;
    case WM_COMMAND:           OnDlgCommand(h, w);                 return 0;
    case WM_CLOSE:             DestroyWindow(h);                   return 0;
    // 模态小窗靠 WM_QUIT 退出自己的消息循环；设置页是非模态（共用主循环），
    // 这里绝不能 PostQuitMessage——那会把整个程序关掉
    case WM_DESTROY:           if (h == g_set.hwnd) { g_set.hwnd = NULL; return 0; }
                               PostQuitMessage(0);                 return 0;
    case WM_ERASEBKGND:      { RECT rc; GetClientRect(h, &rc);
                               FillRect((HDC)w, &rc, g_brPanel);  return 1; }
    case WM_PAINT:             OnDlgPaint(h);                      return 0;
    case WM_DRAWITEM:          OnDlgDrawItem((const DRAWITEMSTRUCT *)l); return TRUE;
    case WM_CTLCOLORSTATIC:  { SetBkMode((HDC)w, TRANSPARENT);
                               SetTextColor((HDC)w, h == g_set.hwnd ? C_TEXT : C_DIM);
                                                     return (LRESULT)g_brPanel; }
    case WM_CTLCOLOREDIT:      SetTextColor((HDC)w, C_TEXT);
                               SetBkColor((HDC)w, C_CELL);
                                                     return (LRESULT)g_brCell;
    case WM_CTLCOLORBTN:
    case WM_CTLCOLORDLG:       SetTextColor((HDC)w, C_TEXT);
                               SetBkColor((HDC)w, C_PANEL);
                                                     return (LRESULT)g_brPanel;
    case WM_NCHITTEST:       { LRESULT ht = OnDlgNcHitTest(h, l);
                               if (ht) return ht; }              break;
    default:                                                            break;
    }
    return DefWindowProcW(h, m, w, l);
}
// 设置页入口：标题栏齿轮、托盘「设置...」、WM_COMMAND 三处共用。
// 非模态：打开期间主面板照常可用（点格子启动/切组/拖放），设置页只是同屏常驻
static void ShowSettingsDialog(void)
{
    if (g_dlgOpen) return;                     // 模态在开：不在模态循环里再开一个设置页
    if (g_set.hwnd && IsWindow(g_set.hwnd)) {   // 已开着：抬到前面即可
        SetForegroundWindow(g_set.hwnd);
        return;
    }
    // 自启以 HKCU Run 键为准：别处（任务管理器/注册表）改过也当场反映。
    // 读回来就当场同步托盘提示：它是同一状态的另一张脸，不同步就会出现「胶囊灭着、
    // 提示里写着自启」这种两套说法，直到下次切组/改置顶才自愈
    WCHAR rp[CMD_MAX];                          // Run 值里装的是命令行：按命令行容量收
    g_autostart = QueryAutostart(rp, ACNT(rp));
    UpdateTrayTip();

    HWND page = CreateSettingsDialog();
    if (!page) return;
    ShowWindow(page, SW_SHOW);
    ForceForeground(page);
}

// ---------------------------------------------------------------- 外观设置
static void SetThemePreset(int preset)
{
    if (preset != THEME_CUSTOM && g_theme == preset) return;   // 已在该预设：无需重写盘
    g_theme = preset;
    g_pal = *PresetPalette(preset);
    CommitSettings();
}

// 自定义外观：七个核心色 + 不透明度。颜色按 RRGGBB 手填，任一项非法整单拒绝；
// 未列出的派生色按基色混合，保证自定义主题内部自洽。颜色没动则只调透明度，
// 不把预设改写为自定义
static void ShowAppearanceDialog(HWND owner)
{
    if (g_dlgOpen) return;             // 模态已在开：建窗期间的派发不能再叠一层
    // 行数由 SSOT 派生：kPalKeys 里带 label 的条数决定行数，末行留给不透明度。
    // 以前这里写死 9，而循环上界是 _countof(kPalKeys)=16——给第 9 个颜色添个标签
    // 就写穿 buf[9]/off[9]/f[9]（/analyze 的 C6001 指的正是这里）。
    // 容量没法编译期算（“带 label 的条数”不是常量表达式），所以运行时拒绝——
    // 不能靠 RunDialog 的夹取兑成静默截断：少一行不给提示，比越界更难查
    WCHAR buf[_countof(kPalKeys) + 1][8];
    size_t off[_countof(kPalKeys) + 1];
    DlgField f[_countof(kPalKeys) + 1];
    int n = 0;
    for (int i = 0, m = (int)_countof(kPalKeys); i < m; i++) {
        if (!kPalKeys[i].label) continue;
        off[n] = kPalKeys[i].off;
        wfmt(buf[n], ACNT(buf[n]), L"%06llX",
             (unsigned long long)RgbToHex(*(COLORREF *)((BYTE *)&g_pal + off[n])));
        f[n] = (DlgField){ kPalKeys[i].label, buf[n], 8, 2 };
        n++;
    }
    if (n + 1 > DLG_MAX_FIELDS) {     // +1 = 不透明度那一行
        Notify(L"外观设置：颜色项超出对话框行数");
        return;
    }
    int iOpacity = n;
    wfmt(buf[n], ACNT(buf[n]), L"%d", g_opacity);
    f[n] = (DlgField){ L"不透明度:", buf[n], ACNT(buf[n]), 0 };   // 数字不是颜色：保留键盘输入
    n++;
    if (!RunDialog(owner, L"外观设置（颜色按 RRGGBB，可带 #）", f, n)) return;

    Palette np = g_pal;                     // 先写副本：任一项非法整单拒绝
    for (int i = 0; i < iOpacity; i++) {
        if (!ParseHexColor(buf[i], (COLORREF *)((BYTE *)&np + off[i]))) {
            Notify(L"颜色格式应为 RRGGBB（6 位十六进制）");
            return;
        }
    }
    int op = wToI(buf[iOpacity]);
    if (ClampOpacity(op) != op) {
        NotifyFmt(L"不透明度应为 %d-%d", OPACITY_MIN, OPACITY_MAX);
        return;
    }

    BOOL colorsSame = TRUE;
    for (int i = 0; i < iOpacity; i++)
        if (*(COLORREF *)((BYTE *)&np + off[i]) != *(COLORREF *)((BYTE *)&g_pal + off[i]))
            colorsSame = FALSE;
    if (!colorsSame) {
        g_pal = np;
        PaletteDerive(&g_pal);
        g_theme = THEME_CUSTOM;
    }
    g_opacity = op;
    CommitSettings();
    Notify(L"外观已应用");
}

// ---------------------------------------------------------------- 开机自启
// HKCU 的 Run 键是唯一事实源：启动时读一次供菜单勾选，切换时直接写/删，
// 不镜像进 claunch.ini——避免两处状态互相不一致。HKCU 无需管理员权限
#define RUN_KEY L"Software\\Microsoft\\Windows\\CurrentVersion\\Run"

// 注册表里的值是不可信输入（别的程序也会写 Run 键）：认类型、认长度、缺 NUL 就补。
// 不做这些时，一个 REG_DWORD 或没带结尾 0 的旧项会变成「看起来读到了路径」。
static BOOL RegValueToPath(const void *data, DWORD cb, DWORD type, WCHAR *out, int cch)
{
    if (!data || cch < 1) return FALSE;
    if (type != REG_SZ && type != REG_EXPAND_SZ) return FALSE;   // 不认识的类型一律不信
    if (cb % sizeof(WCHAR) || cb < sizeof(WCHAR)) return FALSE;  // 长度不是整字数
    int n = (int)(cb / sizeof(WCHAR));
    if (n > cch) return FALSE;                                  // 装不下就不猜
    for (int i = 0; i < n; i++) out[i] = ((const WCHAR *)data)[i];
    if (out[n - 1] != 0) {                                       // 存的时候没带结尾 0
        if (n >= cch) return FALSE;                              // 补不进去就当无效
        out[n] = 0;
    }
    return out[0] != 0;
}

// 读出自启项登记的路径（无该项返回 FALSE）。容量按写入上限（引号+全路径+NUL）给足
static BOOL QueryAutostart(WCHAR *pathOut, int cch)
{
    if (!pathOut || cch <= 0) return FALSE;      // 防御：NULL 目标在 RegQueryValueExW 之后必崩
    pathOut[0] = 0;
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_READ, &k) != ERROR_SUCCESS)
        return FALSE;
    DWORD cb = (DWORD)cch * sizeof(WCHAR), type = 0;
    LONG r = RegQueryValueExW(k, APPNAME, NULL, &type, (BYTE *)pathOut, &cb);
    RegCloseKey(k);
    return r == ERROR_SUCCESS && RegValueToPath(pathOut, cb, type, pathOut, cch);
}

// 返回是否切换成功（失败时菜单勾选保持不变）
static BOOL SetAutostart(BOOL on)
{
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RUN_KEY, 0, KEY_WRITE, &k) != ERROR_SUCCESS)
        return FALSE;
    LONG r;
    if (on) {
        WCHAR path[MAX_PATH], cmd[CMD_MAX];
        SelfPath(path, ACNT(path));
        // 与启动共用同一份引号规则（路径可含空格）；装不下就别写半截注册表值
        if (CmdLine(cmd, ACNT(cmd), path, L""))
            r = RegSetValueExW(k, APPNAME, 0, REG_SZ, (const BYTE *)cmd,
                               (DWORD)(wlen_(cmd) + 1) * sizeof(WCHAR));
        else
            r = ERROR_INVALID_PARAMETER;
    } else {
        r = RegDeleteValueW(k, APPNAME);
        if (r == ERROR_FILE_NOT_FOUND) r = ERROR_SUCCESS;   // 本来就没有：算成功
    }
    RegCloseKey(k);
    return r == ERROR_SUCCESS;
}

static void ToggleAutostart(void)
{
    if (SetAutostart(!g_autostart)) {
        g_autostart = !g_autostart;
        UpdateTrayTip();      // 托盘提示里的“自启”标记跟着变
        RefreshSettings();
        NotifyFmt(L"开机自启动已%s", g_autostart ? L"开启" : L"关闭");
    } else {
        Notify(L"自启动设置失败（注册表被占用？）");   // 失败不能一声不响
    }
}

// 开机自启初始化：读状态供菜单勾选；登记的路径与当前 exe 不一致
// （程序被移动/重装到别处）就地重写，免得登录时静默失效
static void InitAutostart(void)
{
    WCHAR runPath[CMD_MAX] = L"";               // 同 ShowSettingsDialog：按命令行容量收
    g_autostart = QueryAutostart(runPath, ACNT(runPath));
    if (!g_autostart) return;
    WCHAR *q = runPath;                       // 写入时加了引号，比对前剥掉
    if (*q == L'"') { q++; WCHAR *e = wchr_(q, L'"'); if (e) *e = 0; }
    WCHAR self[MAX_PATH];
    SelfPath(self, ACNT(self));
    if (wcmp_(q, self) != 0) SetAutostart(TRUE);
}

// ---------------------------------------------------------------- 托盘
// 只缓存 Shell 已接受的图标和提示。失败后保留旧值，下次刷新仍能检测到差异。
static NOTIFYICONDATAW s_tray;
static int s_traySize;

static BOOL TrayAvailable(void)
{
    return s_tray.hIcon != NULL;
}

// 组装托盘提示：当前分组 + 激活的开关（全关时退化）。开关状态一目了然，
// 不用每次都右键开菜单看勾选；分组名让悬停一眼知道面板停在哪组。
// 静默启动已是唯一行为（配置可手工改），不再是“开关”所以不进提示
static void BuildTrayTip(WCHAR *out, int cch)
{
    const WCHAR *grp = (g_curGroup >= 0 && g_curGroup < g_nGroups)
                     ? g_groups[g_curGroup].name : L"";
    // 顺序拼装，分隔符随项走：原实现先攒 flags 再四分支 swprintf，
    // 六条格式串里有一半是重复的
    wcpy(out, cch, L"桌面格子");
    if (grp[0]) { wcat(out, cch, L"["); wcat(out, cch, grp); wcat(out, cch, L"]"); }
    if (g_pinned)    wcat(out, cch, L" — 置顶");
    if (g_autostart) wcat(out, cch, L" — 自启");
    wcat(out, cch, L" — 单击显示，右键菜单");
}

// 开关变化后刷新托盘提示（无托盘图标时是空操作；只改 tip，不动图标/回调）。
// 数据变更走 SyncAndSave 已覆盖；这里剩下置顶/自启两条不经过数据收尾的路径。
// 文本未变就不打扰 shell——重算比 NIM_MODIFY 便宜得多
static void UpdateTrayTip(void)
{
    if (!TrayAvailable()) return;
    NOTIFYICONDATAW next = s_tray;
    BuildTrayTip(next.szTip, ACNT(next.szTip));
    if (!wcmp_(next.szTip, s_tray.szTip)) return;
    next.uFlags = NIF_TIP | NIF_SHOWTIP;
    if (Shell_NotifyIconW(NIM_MODIFY, &next))
        wcpy(s_tray.szTip, ACNT(s_tray.szTip), next.szTip);
}

// 托盘图标按系统要求的尺寸绘制。
static HICON MakeTrayIcon(int sz)
{
    IconCanvas cv;
    if (!CanvasBegin(&cv, sz)) return NULL;

    RECT all = { 0, 0, sz, sz };
    HBRUSH bg = CreateSolidBrush(C_BG);
    FillRect(cv.dc, &all, bg);
    DeleteObject(bg);

    // 2x2 格子：左上角染强调色做品牌识别，其余浅色
    int pad = sz / 6, gap = sz / 10;
    int cw = (sz - pad * 2 - gap) / 2;
    HBRUSH fg = CreateSolidBrush(C_TEXT);
    HBRUSH ac = CreateSolidBrush(C_ACCENT);
    for (int i = 0; i < 2; i++)
        for (int j = 0; j < 2; j++) {
            RECT r = { pad + j * (cw + gap), pad + i * (cw + gap),
                       pad + j * (cw + gap) + cw, pad + i * (cw + gap) + cw };
            FillRect(cv.dc, &r, (i == 0 && j == 0) ? ac : fg);
        }
    DeleteObject(fg);
    DeleteObject(ac);

    // 圆角外挖空：keep 区之外的像素 alpha 清 0（RGB 保留，只动 alpha 字节）
    HRGN rgn = CreateRoundRectRgn(0, 0, sz + 1, sz + 1, sz / 3, sz / 3);
    HICON ico = CanvasEnd(&cv, sz, rgn);
    if (rgn) DeleteObject(rgn);
    return ico;
}

// 一次性气球（热键占用等异常）：不告知的话用户只会觉得"按了没反应"。
// V4 下 uTimeout 由系统接管，仍给值兜底
static void TrayBalloon(const WCHAR *text)
{
    if (!TrayAvailable()) return;
    NOTIFYICONDATAW nid = s_tray;               // 结构拷贝：cbSize/hWnd/uID 等照旧
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;               // 信息级：不发声不闪烁
    wcpy(nid.szInfo, ACNT(nid.szInfo), text);
    nid.uTimeout = 8000;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void TrayAdd(void)
{
    NOTIFYICONDATAW next;
    ZeroMemory(&next, sizeof next);
    next.cbSize = sizeof next;
    next.hWnd = g_hwnd;
    next.uID = TRAY_ID;
    next.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    next.uCallbackMessage = WM_TRAY;
    BOOL existing = TrayAvailable();
    int size = existing ? s_traySize : GetSystemMetrics(SM_CYSMICON);
    next.hIcon = existing ? s_tray.hIcon : MakeTrayIcon(size);
    if (!next.hIcon) return;
    BuildTrayTip(next.szTip, ACNT(next.szTip));
    // 资源管理器重启或重复通知时可能已有同名图标，允许修改回退。
    if (!Shell_NotifyIconW(NIM_ADD, &next) && !Shell_NotifyIconW(NIM_MODIFY, &next)) {
        if (!existing) DestroyIcon(next.hIcon);
        return;
    }
    next.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &next);
    s_tray = next;
    s_traySize = size;
}

static void RefreshTrayIcon(void)
{
    if (!TrayAvailable()) return;
    int size = GetSystemMetrics(SM_CYSMICON);
    if (size == s_traySize) return;
    NOTIFYICONDATAW next = s_tray;
    next.hIcon = MakeTrayIcon(size);
    if (!next.hIcon) return;
    next.uFlags = NIF_ICON;
    if (!Shell_NotifyIconW(NIM_MODIFY, &next)) {
        DestroyIcon(next.hIcon);
        return;
    }
    DestroyIcon(s_tray.hIcon);
    s_tray.hIcon = next.hIcon;
    s_traySize = size;
}

static void TrayRemove(void)
{
    if (!TrayAvailable()) return;
    Shell_NotifyIconW(NIM_DELETE, &s_tray);
    DestroyIcon(s_tray.hIcon);
    ZeroMemory(&s_tray, sizeof s_tray);
    s_traySize = 0;
}

// ---------------------------------------------------------------- 热键捕获
// 模态小窗：按下“Ctrl/Alt 之一 + 主键”即录用，Esc（无修饰）取消。
// 修饰键先按后松都常见——主键到达那一刻读实时修饰状态即当前组合。
// Win 组合天然设不出（只读 Ctrl/Alt/Shift 三个键的实时状态）
static UINT g_capMods, g_capVk;
static BOOL  g_capOk;
static BOOL  g_capWarn;   // 刚才按的那个组合不能给（见 HotkeyRisky）：提示行转红字

// 实时修饰键状态（捕获框预览用）
static UINT LiveMods(void)
{
    UINT mods = 0;
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) mods |= MOD_CONTROL;
    if (GetAsyncKeyState(VK_MENU) & 0x8000)    mods |= MOD_ALT;
    if (GetAsyncKeyState(VK_SHIFT) & 0x8000)   mods |= MOD_SHIFT;
    return mods;
}

static LRESULT CALLBACK CapProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    switch (m) {
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:       // Alt+Tab/Alt+F4 这类系统键走 SYS 消息，漏了就“按了没反应”
    {
        UINT mods = LiveMods();
        UINT vk = (UINT)w;
        if (vk == VK_ESCAPE && !mods) { g_capOk = FALSE; DestroyWindow(h); return 0; }
        if (IsModVk(vk)) { g_capWarn = FALSE; InvalidateRect(h, NULL, FALSE); return 0; }   // 修饰键：刷新预览
        if (!HotkeyOk(mods, vk)) return 0;   // 裸字母/功能键不收（规则见 HotkeyOk）
        // 会用得别人没法用的组合：不录用、不关窗，把提示行说清楚（沉默的「按了没反
        // 应」比拒绝本身更难懂）
        if (HotkeyRisky(mods, vk)) { g_capWarn = TRUE; InvalidateRect(h, NULL, FALSE); return 0; }
        g_capMods = mods; g_capVk = vk; g_capOk = TRUE;
        DestroyWindow(h);
        return 0;
    }
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (IsModVk((UINT)w)) { g_capWarn = FALSE; InvalidateRect(h, NULL, FALSE); }   // 松修饰键：预览回退
        return 0;
    case WM_CLOSE:   DestroyWindow(h);   return 0;
    case WM_DESTROY: PostQuitMessage(0); return 0;
    case WM_ERASEBKGND: { RECT rc; GetClientRect(h, &rc);
                          FillRect((HDC)w, &rc, g_brPanel); return 1; }
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT rc;
        GetClientRect(h, &rc);
        RECT tr0 = { S_(20), S_(14), rc.right - S_(20), S_(38) };
        WCHAR cur[80];
        HotkeyName(cur, ACNT(cur));
        WCHAR line0[96];
        wfmt(line0, ACNT(line0), L"当前唤醒快捷键：%s", cur);
        DrawText1(dc, g_font, tr0, line0, C_DIM, DT_LEFT);
        // 预览行：实时修饰键 + 省略号（主键未按）——按着修饰键就能看到
        // 将要录用的组合，不用盲按
        UINT mods = LiveMods();
        WCHAR prev[48], pv[24];
        ModsName(pv, ACNT(pv), mods);
        if (pv[0]) wfmt(prev, ACNT(prev), L"%s…", pv);
        else       wcpy(prev, ACNT(prev), L"（等待按键）");
        RECT tr1 = { S_(20), S_(44), rc.right - S_(20), S_(76) };
        DrawText1(dc, g_font, tr1, prev, C_TEXT, DT_LEFT);
        RECT tr2 = { S_(20), S_(88), rc.right - S_(20), S_(112) };
        if (g_capWarn)
            DrawText1(dc, g_font, tr2, L"这个组合各程序常用（复制/粘贴/关闭）：换一个", C_CLOSE, DT_LEFT);
        else
            DrawText1(dc, g_font, tr2, L"需要包含 Ctrl 或 Alt；按 Esc 取消", C_DIM, DT_LEFT);
        EndPaint(h, &ps);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

// 捕获新组合；成功写回 *mods/*vk（模态骨架与 RunDialog 同一套，只是不走
// IsDialogMessage——按键由 CapProc 自己判定）
static BOOL RunHotkeyCapture(HWND owner, UINT *mods, UINT *vk)
{
    g_capOk = FALSE;
    g_capWarn = FALSE;
    if (!RunModal(owner, CAP_CLASS, L"设置唤醒快捷键", S_(380), S_(132), FALSE))
        return FALSE;
    if (g_capOk) { *mods = g_capMods; *vk = g_capVk; }
    return g_capOk;
}

// ---------------------------------------------------------------- 菜单
// 新建分组：先弹命名框（预填默认名），取消=不建；清空=回落默认名。
// 建出来再"重命名分组"要多点一次右键，创建这一步直接把名字定了
static void NewGroup(void)
{
    if (g_nGroups >= MAX_GROUPS) {             // 预检：别弹了框再静默失败
        NotifyFmt(L"分组已满（最多 %d 个）", MAX_GROUPS);
        return;
    }
    WCHAR name[CCH_GROUP_NAME];
    wfmt(name, ACNT(name), L"新分组%d", g_nGroups + 1);
    DlgField f[1] = { { L"名称(N):", name, ACNT(name), 0 } };
    if (!RunDialog(g_hwnd, L"新建分组", f, ACNT(f))) return;
    if (!name[0]) wfmt(name, ACNT(name), L"新分组%d", g_nGroups + 1);
    UndoPush();                              // 建组是可撤回的：不压栈 Ctrl+Z 会撤掉上一次
    int ni = AddGroup(name);
    if (ni < 0) return;
    SelectGroup(ni);      // 切过去：滚动位/侧栏可见性/悬停/卡片全套收尾
                        // （新建组 appended 在末尾，EnsureGroupVisible 保证选中行看得见）
    SaveConfig();
}

// 四个菜单弹出前的动作完全一样，收拢一处。用 ForceForeground 而非裸
// SetForegroundWindow——输入队列没挂反时菜单会秒关，像没反应
static int PopupAt(HMENU m)
{
    POINT p;
    GetCursorPos(&p);
    ForceForeground(g_hwnd);
    g_menuOpen = TRUE;                 // 模态循环里 WM_TIMER 照派：心跳 shell 调用回避
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, p.x, p.y, 0, g_hwnd, NULL);
    g_menuOpen = FALSE;
    DestroyMenu(m);
    return cmd;
}

// 无上下文的菜单命令只在这里落一次：托盘/标题栏菜单的 TrackPopupMenu 返回值和外部
// WM_COMMAND 都走它，所以「退出前弹确认」这类改动只有一个落点。带上下文的（格子/
// 分组菜单要目标下标）留在各自菜单里——它们不是全局命令
static BOOL RunCommand(UINT id)
{
    switch (id) {
    case IDM_TRAY_SHOW:    ShowLauncher();                          return TRUE;
    case IDM_SETTINGS:     ShowSettingsDialog();                    return TRUE;
    case IDM_SWEEP:        SweepCmd();                               return TRUE;
    case IDM_THEME_DARK:   SetThemePreset(THEME_DARK);              return TRUE;
    case IDM_THEME_LIGHT:  SetThemePreset(THEME_LIGHT);             return TRUE;
    case IDM_THEME_CUSTOM: ShowAppearanceDialog(g_hwnd);            return TRUE;
    case IDM_UNDO:         UndoCmd();                               return TRUE;
    case IDM_REDO:         RedoCmd();                               return TRUE;
    case IDM_EXIT:         DestroyWindow(g_hwnd);                   return TRUE;
    default:                                                        return FALSE;
    }
}

// 托盘菜单只留入口与退出：开关类设置统一收敛到设置页（标题栏齿轮 /「设置...」）
static void TrayShowMenu(void)
{
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, IDM_TRAY_SHOW, L"显示主面板");
    AppendMenuW(m, MF_STRING, IDM_SETTINGS, L"设置...");
    AppendMenuW(m, MF_STRING, IDM_SWEEP, L"清理失效项");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"退出程序");
    RunCommand(PopupAt(m));
}

// Explorer 单选返回完整路径，多选返回目录和双零结尾的文件名列表。
// 先检查整批，再从指定位置依次填空格，已有程序保留原位。
static void AddSelectedFiles(int vi, const WCHAR *files)
{
    WCHAR path[MAX_PATH];
    size_t dirLen = wlen_(files);
    const WCHAR *names = files + dirLen + 1;
    size_t prefix = 0;
    if (*names) {
        if (dirLen >= MAX_PATH - 1) { Notify(L"路径过长，未添加"); return; }
        wcpy(path, ACNT(path), files);
        prefix = dirLen;
        if (path[prefix - 1] != L'\\') path[prefix++] = L'\\';
    } else names = files;

    int count = 0;
    for (const WCHAR *p = names; *p; p += wlen_(p) + 1) {
        if (prefix + wlen_(p) >= MAX_PATH) { Notify(L"路径过长，未添加"); return; }
        count++;
    }
    int available = MAX_ITEMS - g_nItems;
    int slots = ViewCount();
    for (int i = vi; i < slots; i++)
        if (IsBlank(ItemAtView(i))) available++;
    if (count > available) { NotifyFmt(L"空位不足，可添加 %d 项", available); return; }
    // 指定位置前的补位会挤掉文件时，沿用单选的末尾追加规则。
    if (vi > slots && vi - slots + count > available) vi = slots;

    UndoPush();
    for (const WCHAR *p = names; *p; p += wlen_(p) + 1) {
        while (vi < slots && !IsBlank(ItemAtView(vi))) vi++;
        int ii = ReserveSlot(vi++, -1);
        DropIcon(ii);
        wcpy(path + prefix, ACNT(path) - (int)prefix, p);
        ItemSetText(&g_items[ii], L"", path, NULL, NULL);
    }
    SlotOpRefresh();
}

// 空组按钮和空格菜单共用选择器。取消或关闭主窗都不写入条目。
static void PickFileAt(int vi)
{
    const DWORD cch = (MAX_ITEMS + 1) * MAX_PATH;
    WCHAR *files = (WCHAR *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, cch * sizeof(WCHAR));
    if (!files) { Notify(L"内存不足"); return; }
    g_dlgOpen = TRUE;
    BOOL selected = PickPath(g_hwnd, files, cch, OFN_NODEREFERENCELINKS | OFN_ALLOWMULTISELECT, NULL);
    g_dlgOpen = FALSE;
    if (selected && *files && IsWindow(g_hwnd)) AddSelectedFiles(vi, files);
    HeapFree(GetProcessHeap(), 0, files);
}

// 子菜单创建或挂接失败时，操作仍可从主菜单直接选择。
static HMENU MoreMenu(HMENU menu)
{
    HMENU more = CreatePopupMenu();
    if (!more) return menu;
    if (AppendMenuW(menu, MF_POPUP, (UINT_PTR)more, L"更多操作")) return more;
    DestroyMenu(more);
    return menu;
}

// 格子右键菜单：有程序的格子给启动/属性等；空格也给槽位菜单（插入/删除）。
// 菜单按视图位 vi 打开——插入/删除是槽位级操作，作用于可见格位
static void ShowCellMenu(int vi)
{
    int ii = ItemAtView(vi);
    BOOL hasItem = ii >= 0 && ii < g_nItems && !IsBlank(ii);   // 上界写死：SAL 也认的显式边界
    // shell 虚拟项（回收站/此电脑）：没有文件位置可去，提权打开也无意义：
    // 这两个菜单项对它不诚实，直接不出现
    BOOL virt = hasItem && IsVirtualPath(g_items[ii].path);
    HMENU m = CreatePopupMenu();
    if (hasItem) {
        AppendMenuW(m, MF_STRING, IDM_LAUNCH, L"打开");
        if (!virt) AppendMenuW(m, MF_STRING, IDM_LOC, L"打开文件位置");
        AppendMenuW(m, MF_STRING, IDM_PROPS, L"格子属性(&P)...");
        AppendMenuW(m, MF_STRING, IDM_CLR_SLOT, L"清空格子\tDel");
    } else {
        AppendMenuW(m, MF_STRING, IDM_ADD_FILE, L"添加文件…");
    }
    if (ii >= 0) {
        HMENU more = MoreMenu(m);
        if (hasItem && !virt) AppendMenuW(more, MF_STRING, IDM_ADMIN, L"以管理员身份运行");
        AppendMenuW(more, MF_STRING, IDM_INS_SLOT, L"在此插入格子");
        AppendMenuW(more, MF_STRING, IDM_DEL_SLOT, L"删除格子");
    }
    if (g_undoN || g_redoN) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (g_undoN) AppendMenuW(m, MF_STRING, IDM_UNDO, L"撤销(&U)\tCtrl+Z");
    if (g_redoN) AppendMenuW(m, MF_STRING, IDM_REDO, L"重做(&R)\tCtrl+Y");
    int cmd = PopupAt(m);
    if (!cmd) return;
    // 指针重解析：悬停可能已失效（删组/删格后旧下标），进 switch 前把
    // 条目指针定死，后续读 path / 对话框原地编辑都走它——NULL 分支
    // 即是"没有条目"的菜单项。属性对话框要原地改字段：指针非 const
    Item *it = (ii >= 0 && ii < g_nItems) ? &g_items[ii] : NULL;
    if (RunCommand(cmd)) return;          // 全局命令（撤销）与其它菜单同一张表
    switch (cmd) {
    case IDM_LAUNCH: Launch(ii, FALSE); break;      // Launch 自带下标边界守卫
    case IDM_ADMIN:  Launch(ii, TRUE); break;
    case IDM_LOC:    if (it) OpenLocation(it->path); break;
    case IDM_ADD_FILE: PickFileAt(vi); break;
    case IDM_INS_SLOT: InsertSlotAt(vi); break;
    case IDM_DEL_SLOT: DeleteSlotAt(vi); break;
    case IDM_CLR_SLOT: ClearSlotAt(vi); break;
    case IDM_PROPS: if (it) {
        WCHAR oldPath[MAX_PATH];
        wcpy(oldPath, ACNT(oldPath), it->path);
        // 改副本、确认才落地（同分组重命名）：模态框直接写条目字段，取消就白压一层栈，
        // 压栈又赶在改动之前。落地走 ItemSetText——相对路径收敛与空名兜底只在它那里
        Item tmp = *it;
        DlgField f[4] = {
            { L"名称(N):",     tmp.name, ACNT(tmp.name), 0 },
            { L"文件名(F):",   tmp.path, ACNT(tmp.path), 1 },
            { L"参数(P):",     tmp.args, ACNT(tmp.args), 0 },
            { L"工具提示(T):", tmp.tip,  ACNT(tmp.tip),  0 },
        };
        if (RunDialog(g_hwnd, L"格子属性", f, ACNT(f))) {
            UndoPush();
            ItemSetText(it, tmp.name, tmp.path, tmp.args, tmp.tip);
            if (wcmp_(oldPath, it->path))   // 目标变了：丢掉旧图标，绘制时按新目标重载
                DropIcon(ii);
            ViewDirty();                    // 名字/提示/路径都可能改了：过滤视图必须重建（与粘贴路径同一协议）
            SyncAndSave();
        }
        break;
    }
    default: break;
    }
}

static void ShowGroupMenu(int gi)
{
    HMENU m = CreatePopupMenu();
    if (gi >= 0 && gi < g_nGroups) {    // 分组完全用户自治：任意行都可改名/删除（首组同理）
        AppendMenuW(m, MF_STRING, IDM_GRP_RENAME, L"重命名分组");
        AppendMenuW(m, MF_STRING, IDM_GRP_SORT, L"按名称整理");
        AppendMenuW(m, MF_STRING, IDM_GRP_DEL, L"删除该分组");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING, IDM_GRP_NEW, L"新建分组");
    int cmd = PopupAt(m);
    if (cmd == IDM_GRP_RENAME && gi >= 0 && gi < g_nGroups) {
        // 改副本、确认才落地：模态框直接写分组名字的话，「先压栈」就压在了改动之前，
        // 不压栈则重命名永远不可撤销（Ctrl+Z 会越过它去撤上一次）
        WCHAR nm[CCH_GROUP_NAME];
        wcpy(nm, ACNT(nm), g_groups[gi].name);
        DlgField f[1] = { { L"名称(N):", nm, ACNT(nm), 0 } };
        if (RunDialog(g_hwnd, L"重命名分组", f, ACNT(f))) {
            UndoPush();
            GroupSetName(gi, nm);
            SyncAndSave();
        }
    } else if (cmd == IDM_GRP_SORT) {
        SortGroupByName(gi);
    } else if (cmd == IDM_GRP_DEL) {
        DeleteGroup(gi);
    } else if (cmd == IDM_GRP_NEW) {
        NewGroup();
    }
}

// 标题栏右键菜单：置顶已并入图钉开关（按钮/托盘菜单），平时只有退出；
// 有可撤销操作时临时加一项——删组之后格子不在手下，这里是最顺手的撤销入口
static void ShowTitleMenu(void)
{
    HMENU m = CreatePopupMenu();
    // 两项各自独立判断：撤销到底后 g_undoN==0 而 g_redoN==1，把重做嵌在撤销里就没入口了
    if (g_undoN) AppendMenuW(m, MF_STRING, IDM_UNDO, L"撤销(&U)\tCtrl+Z");
    if (g_redoN) AppendMenuW(m, MF_STRING, IDM_REDO, L"重做(&R)\tCtrl+Y");
    if (g_undoN || g_redoN) AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    AppendMenuW(m, MF_STRING, IDM_EXIT, L"退出程序");
    RunCommand(PopupAt(m));
}

// ---------------------------------------------------------------- 全局双击唤醒
static ULONGLONG s_lastClick = 0;
static POINT  s_lastPt = { 0, 0 };
static BOOL   s_dragInRect;     // 拖动光标是否在面板静置区内（只报“从区外进入”的沿口）
static volatile LONG64 s_lastMoveAt;  // 钩子线程发布，UI 定时器经 DragIsStill 读取
static BOOL   s_edgeIn;         // 光标是否已报过贴边候选（本线程私有：进沿口只报一次）
static BOOL   s_lbtnDown;       // 左键按住的本地镜像：钩子自己看得到按下/抬起，
                                // 移动事件里就不必再问 GetAsyncKeyState
static DWORD s_dblClick;      // 双击间隔/双击容差：钩子线程启动时读一次——
static int    s_dblX, s_dblY; // 全局输入路径上每次点击都问，不值当

// 桌面 ListView 的命中测试消息（不引 commctrl.h，按消息编号直接定义）
#ifndef LVM_FIRST
#define LVM_FIRST 0x1000
#endif
#define LVM_SUBITEMHITTEST (LVM_FIRST + 57)

// 从“光标下的窗口”沿父链找桌面 ListView：图标由 SysListView32 自绘，
// WindowFromPoint 落在图标上和落在空白上返回同一个窗口，只能靠它命中测试。
static HWND DesktopListViewFrom(HWND h)
{
    for (HWND w = h; w; w = GetParent(w)) {
        WCHAR cls[64];
        GetClassNameW(w, cls, 64);
        if (!wcmp_(cls, L"SysListView32")) return w;
        if (!wcmp_(cls, L"SHELLDLL_DefView"))
            return FindWindowExW(w, NULL, L"SysListView32", NULL);
    }
    return NULL;
}

// 跨进程命中测试：LVHITTESTINFO 必须放在目标进程的内存里，
// 裸 SendMessage 传指针跨进程是未定义行为。命中测试能跑通时按实际结果判定
// （图标上不唤醒）；跑不通时（新版 Windows 对 explorer 加固，跨进程内存
// 分配/读写被拒）无法区分图标与空白——按空白处理照常唤醒：宁可偶在双击
// 图标时多弹一次面板，也不让桌面双击唤醒整体失效。
static BOOL PointHitsDesktopIcon(HWND lv, POINT ptScr)
{
    struct { POINT pt; UINT flags; int iItem; int iSubItem; } hi;
    ZeroMemory(&hi, sizeof hi);
    hi.pt = ptScr;
    ScreenToClient(lv, &hi.pt);       // ListView 客户坐标
    hi.flags = 0; hi.iItem = -1; hi.iSubItem = -1;

    DWORD pid = 0;
    GetWindowThreadProcessId(lv, &pid);
    if (!pid) return FALSE;
    HANDLE hp = OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ |
                            PROCESS_VM_WRITE | PROCESS_QUERY_INFORMATION, FALSE, pid);
    if (!hp) return FALSE;
    BOOL hit = FALSE;                 // 测不了 = 按空白（唤醒），不是按图标
    void *rm = VirtualAllocEx(hp, NULL, sizeof hi, MEM_COMMIT, PAGE_READWRITE);
    if (rm && WriteProcessMemory(hp, rm, &hi, sizeof hi, NULL)) {
        DWORD_PTR res = 0;
        if (SendMessageTimeoutW(lv, LVM_SUBITEMHITTEST, 0, (LPARAM)rm,
                                SMTO_ABORTIFHUNG, 120, &res) &&
            ReadProcessMemory(hp, rm, &hi, sizeof hi, NULL))
            hit = (hi.iItem != -1);   // 未命中任何图标 = 桌面空白
    }
    if (rm) VirtualFreeEx(hp, rm, 0, MEM_RELEASE);
    CloseHandle(hp);
    return hit;
}

static BOOL IsDesktopPoint(POINT pt)
{
    HWND h = WindowFromPoint(pt);
    if (!h) return FALSE;
    HWND root = GetAncestor(h, GA_ROOT);
    if (!root) return FALSE;
    WCHAR cls[64];
    GetClassNameW(root, cls, 64);
    if (wcmp_(cls, L"Progman") && wcmp_(cls, L"WorkerW")) return FALSE;

    // 桌面图标和桌面空白的根窗口都是 Progman/WorkerW，过不了上面的检查只是说明
    // “在桌面上”。双击桌面图标是要启动程序，不能顺带唤醒面板——再拿落点在桌面
    // ListView 上做一次图标命中测试，命中图标就不是空白。
    HWND lv = DesktopListViewFrom(h);
    if (lv) return !PointHitsDesktopIcon(lv, pt);
    return TRUE;    // 拿不到 ListView（深度定制桌面）：维持旧行为
}

// 双击唤醒候选：钩子回调跑在全局输入路径上，这里只做时序判断。
// WindowFromPoint 是跳线程窗口调用，被查窗口卡死会拖住整个系统的鼠标输入，
// 所以“点的是不是桌面”放到 UI 线程再确认（WM_APP_WAKE_CAND）
static void HookButtonDown(MSLLHOOKSTRUCT *p)
{
    s_lbtnDown = TRUE;
    // 起点已在静置区内 = 在面板位置底下选东西，不是从外面拖进来。
    // 不记这一笔，隐藏面板压着的任何选区拖动都会被当成“进入”而误唤醒
    RECT wr;
    GetWindowRect(g_hwnd, &wr);
    s_dragInRect = PtInRect(&wr, p->pt) != 0;
    ULONGLONG now = GetTickCount64();
    int dx = p->pt.x - s_lastPt.x, dy = p->pt.y - s_lastPt.y;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    BOOL dbl = s_lastClick && (now - s_lastClick) <= s_dblClick
               && dx <= s_dblX && dy <= s_dblY;
    if (dbl && !IsWindowVisible(g_hwnd) && !g_dlgOpen)
        PostMessageW(g_hwnd, WM_APP_WAKE_CAND, 0,
                     MAKELPARAM((WORD)p->pt.x, (WORD)p->pt.y));
    s_lastClick = now;
    s_lastPt = p->pt;
}

// 左键是否真按着：本地镜像 + 真实状态兜底。WH_MOUSE_LL 在 UAC 安全桌面上收不到事件
// （本程序自己就有 runas 启动路径），漏掉一次 WM_LBUTTONUP 就把镜像永久钉在 TRUE——
// 贴边掀出与拖放掀出整条链失灵到下一次真实点击。镜像 FALSE 时不查（系统里最频繁的
// 就是没按键的移动）；镜像 TRUE 时一次 GetAsyncKeyState 只在拖动进行中有代价。
static BOOL LBtnHeld(void)
{
    if (!s_lbtnDown) return FALSE;
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) return TRUE;
    s_lbtnDown = FALSE;              // 镜像过期：抬起事件丢了
    return FALSE;
}

// 拖放唤醒：按住左键拖动、光标从区外进入面板静置区（面板隐藏时）——就地弹回
// 面板（WM_APP_DRAGWAKE → SW_SHOWNA 不抢拖放源的前台），让落点重新可投递。
// 只在进入沿口发一次；普通移动/悬停零打扰。没按左键的移动是系统里最频繁的
// 事件：先看本地镜像直接走掉，省掉 IsWindowVisible + GetAsyncKeyState 两次内核查询
static void HookDragWake(MSLLHOOKSTRUCT *p)
{
    if (!LBtnHeld()) {
        s_dragInRect = FALSE;
    } else if (!g_dlgOpen && !g_dock && !IsWindowVisible(g_hwnd)) {
        // 贴边停靠时静置区即屏幕边缘那条：拖选/拖放高频路过，误唤醒成灾——
        // 停用静置区弹回，唤出统一交给触边（WM_APP_EDGEEWAKE）
        InterlockedExchange64(&s_lastMoveAt, (LONG64)GetTickCount64());
        RECT r;
        GetWindowRect(g_hwnd, &r);          // 窗口管理器查询不发消息，UI 线程卡死也不拖累钩子
        BOOL inside = PtInRect(&r, p->pt) != 0;
        if (inside && !s_dragInRect)
            PostMessageW(g_hwnd, WM_APP_DRAGWAKE, 0, 0);
        s_dragInRect = inside;
    } else {
        s_dragInRect = FALSE;
    }
}

// 先取移动时间再读当前时间，避免两次读之间有新移动时无符号差值回绕。
static BOOL DragIsStill(void)
{
    ULONGLONG last = (ULONGLONG)InterlockedCompareExchange64(&s_lastMoveAt, 0, 0);
    return GetTickCount64() - last >= DRAG_STILL_MS;
}

// 触边唤出（贴边停靠）：光标贴上停靠边、避开两角的窄沿口时报一次候选
// （WM_APP_EDGEEWAKE），UI 线程确认可见性/模态后再停靠弹出。GetMonitorInfoW
// 同 GetWindowRect 是窗口管理器查询不发消息，不拖累全局输入；进出沿口做状态机
// （s_edgeIn 本线程私有）：贴边悬停不重复报，离开 EDGE_RELEASE 才重新武装——
// 防沿口抖动时面板反复弹。这里不为“每条移动查一次工作区”加缓存：实测查询
// 42ns、整个稳态回调 54ns（tmp/wacost.c），而系统投递一次 LL 钩子本身约 6µs——
// 缓存把 0.7% 换成跨屏/任务栏高度变化时的一块缓存失效逻辑，亏
static void HookEdgeWake(MSLLHOOKSTRUCT *p)
{
    if (!g_dock || LBtnHeld() || g_dlgOpen || IsWindowVisible(g_hwnd)) return;
    RECT wa;
    if (!WorkAreaAt(p->pt, MONITOR_DEFAULTTONEAREST, &wa)) return;
    BOOL in = FALSE, out = FALSE;
    if (g_dock == DOCK_TOP) {
        in  = p->pt.y <= wa.top + EDGE_TOUCH
              && p->pt.x >= wa.left + EDGE_INSET && p->pt.x <= wa.right - EDGE_INSET;
        out = p->pt.y > wa.top + EDGE_RELEASE;
    } else if (g_dock == DOCK_LEFT) {
        in  = p->pt.x <= wa.left + EDGE_TOUCH
              && p->pt.y >= wa.top + EDGE_INSET && p->pt.y <= wa.bottom - EDGE_INSET;
        out = p->pt.x > wa.left + EDGE_RELEASE;
    } else if (g_dock == DOCK_RIGHT) {
        in  = p->pt.x >= wa.right - EDGE_TOUCH
              && p->pt.y >= wa.top + EDGE_INSET && p->pt.y <= wa.bottom - EDGE_INSET;
        out = p->pt.x < wa.right - EDGE_RELEASE;
    } else if (g_dock == DOCK_BOTTOM) {
        in  = p->pt.y >= wa.bottom - EDGE_TOUCH
              && p->pt.x >= wa.left + EDGE_INSET && p->pt.x <= wa.right - EDGE_INSET;
        out = p->pt.y < wa.bottom - EDGE_RELEASE;
    }
    if (in && !s_edgeIn) {
        s_edgeIn = TRUE;
        PostMessageW(g_hwnd, WM_APP_EDGEEWAKE, 0,
                     MAKELPARAM((WORD)p->pt.x, (WORD)p->pt.y));
    } else if (out) {
        s_edgeIn = FALSE;
    }
}

// 滚轮接管：条件收到最窄，缺一不可：面板可见、置顶（这一像素确实属于面板）、
// 对话框没开、面板无焦点。全局钩子只要有丝毫越界就会偷走其他窗口的滚动——
// 绝不能碰的红线。不置顶时光标底下归谁谁滚。返回 TRUE = 这一格归面板，吞掉
static BOOL HookWheel(MSLLHOOKSTRUCT *p)
{
    if (!IsWindowVisible(g_hwnd) || !g_pinned || g_dlgOpen || GetForegroundWindow() == g_hwnd)
        return FALSE;
    RECT r;
    GetWindowRect(g_hwnd, &r);
    if (!PtInRect(&r, p->pt)) return FALSE;
    POINT c = p->pt;
    ScreenToClient(g_hwnd, &c);
    // 与 WM_MOUSEWHEEL 共用 wParam 布局。按发生时的 Ctrl 状态处理排队中的滚轮事件。
    WORD keys = (GetAsyncKeyState(VK_CONTROL) & 0x8000) ? MK_CONTROL : 0;
    PostMessageW(g_hwnd, WM_APP_WHEEL, MAKEWPARAM(keys, HIWORD(p->mouseData)), MAKELPARAM(c.x, c.y));
    return TRUE;
}

static LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    // 跨线程读 UI 态（g_hwnd/g_dlgOpen/IsWindowVisible）：按构造无害——
    // g_hwnd 在本线程创建前就已赋值（WM_CREATE 先于 CreateThread），
    // g_dlgOpen 是对齐的 BOOL，IsWindowVisible 是
    // 窗口管理器的内核态读取。最坏情况是慢一拍（晚一个事件才看到状态
    // 变化），不产生错误动作。静置时长通过 DragIsStill 跨线程核对
    if (nCode == HC_ACTION) {
        if (wParam == WM_LBUTTONDOWN) {
            HookButtonDown((MSLLHOOKSTRUCT *)lParam);
        } else if (wParam == WM_LBUTTONUP) {
            s_lbtnDown = FALSE;
        } else if (wParam == WM_MOUSEMOVE) {
            HookDragWake((MSLLHOOKSTRUCT *)lParam);
            HookEdgeWake((MSLLHOOKSTRUCT *)lParam);
        } else if (wParam == WM_MOUSEWHEEL && HookWheel((MSLLHOOKSTRUCT *)lParam)) {
            return 1;               // 确认这一格归面板，才吞
        }
    }
    return CallNextHookEx(NULL, nCode, wParam, lParam);
}

// LL 钩子装在专用线程上：UI 线程忙绘制/菜单时回调照常即时触发，
// 否则快速滚动时回调超时被系统跳过，滚轮就丢了。
static DWORD WINAPI HookThread(LPVOID arg)
{
    UNREF(arg);
    s_dblClick = GetDoubleClickTime();
    s_dblX = GetSystemMetrics(SM_CXDOUBLECLK);   // 双击容差就是这两个指标；
    s_dblY = GetSystemMetrics(SM_CYDOUBLECLK);   // 原用 SM_C*DLGFRAME（边框宽）是张冠李戴
    // 左键状态的初值：程序可能在用户已经按住左键时启动，此后钩子只看得见
    // 后续的按下/抬起，这里补一次真实状态，拖放唤醒才不会漏掉这一场拖动
    s_lbtnDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    MSG msg;
    // 先建线程消息队列：OnDestroy 的 PostThreadMessage(WM_QUIT) 才有地方落，
    // 没队列时它静默失败，退出只能退化成等满 1s 超时（而且线程退不了，
    // 底下的 Unhook 也就不执行）。所以队列必须在装钩之前建好
    PeekMessageW(&msg, NULL, WM_USER, WM_USER, PM_NOREMOVE);
    g_hook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, NULL, 0);
    if (!g_hook) PostMessageW(g_hwnd, WM_APP_HOOKFAIL, 0, 0);   // 装不上：整条唤醒链是死的，得报
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    if (g_hook) { UnhookWindowsHookEx(g_hook); g_hook = NULL; }
    return 0;
}

// ---------------------------------------------------------------- 唤醒快捷键
static void ModsName(WCHAR *out, int cch, UINT mods)
{
    out[0] = 0;
    if (mods & MOD_CONTROL) wcat(out, cch, L"Ctrl+");
    if (mods & MOD_ALT)     wcat(out, cch, L"Alt+");
    if (mods & MOD_SHIFT)   wcat(out, cch, L"Shift+");
}

// 键名直接放在表内，最长的 PageDown 连同结束符共 9 个宽字符。
static const struct { WORD vk; WCHAR name[9]; } VK_NAMES[] = {
    { VK_SPACE,  L"空格" },   { VK_RETURN, L"回车" },
    { VK_TAB,    L"Tab" },    { VK_INSERT, L"Insert" },
    { VK_DELETE, L"Delete" }, { VK_HOME,   L"Home" },
    { VK_END,    L"End" },    { VK_PRIOR,  L"PageUp" },
    { VK_NEXT,   L"PageDown" },
    { VK_LEFT,   L"←" },      { VK_RIGHT,  L"→" },
    { VK_UP,     L"↑" },      { VK_DOWN,   L"↓" },
};

static void HotkeyName(WCHAR *out, int cch)
{
    ModsName(out, cch, g_hotMods);
    int n = (int)wlen_(out);
    UINT vk = g_hotVk;
    if ((vk >= 'A' && vk <= 'Z') || (vk >= '0' && vk <= '9')) {
        if (n + 1 < cch) { out[n] = (WCHAR)vk; out[n + 1] = 0; }
    } else if (vk >= VK_F1 && vk <= VK_F24) {
        wfmt(out + n, cch - n, L"F%u", vk - VK_F1 + 1);
    } else {
        UINT i = 0;
        while (i < _countof(VK_NAMES) && VK_NAMES[i].vk != vk) i++;
        if (i < _countof(VK_NAMES)) wcat(out, cch, VK_NAMES[i].name);
        else                        wfmt(out + n, cch - n, L"0x%02llX", (unsigned long long)vk);
    }
}

// 注册/更换唤醒快捷键。实测（tmp/hotkeyrepl.c）：同一 (hwnd, HOTKEY_ID) 重复
// 注册是“叠加”不是替换——A 之后注册 C，两个都还生效，A 继续占着系统、也继续
// 能唤醒本程序。所以先撤再注；UnregisterHotKey 按 id 撤，撤掉的正是上一组合。
// 冲突时注册失败，调用方把旧组合注回。
static BOOL ApplyHotkey(HWND h)
{
    UnregisterHotKey(h, HOTKEY_ID);
    return RegisterHotKey(h, HOTKEY_ID, g_hotMods | MOD_NOREPEAT, g_hotVk);
}

// ---------------------------------------------------------------- 窗口过程：消息处理
// 每条消息一个小函数，WndProc 只做分发；顺序与 switch 分发表一致
static void OnCreate(HWND h)
{
    g_hwnd = h;
    MakeFontsAndBrushes();
    SetWindowPos(h, g_pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    ApplyDwmTheme(h);       // 首次显示前就把标题栏/圆角对齐主题（此后由 ApplyTheme 跟）
    // 隐藏期窗口属性落在 0：否则 OnCreate 就在窗口上写满 255，首次唤醒会被
    // StartFadeIn 的「已满不重淡」判据当成已显示，硬弹出来——后续每次唤醒都淡入，
    // 唯独开机后第一按不淡，观感就是「透明度在乱搞」
    g_alpha = 0;
    ApplyAlpha();
    DragAcceptFiles(h, TRUE);
    g_hookH = CreateThread(NULL, 0, HookThread, NULL, 0, &g_hookTid);
    SetTimer(h, TIMER_HIDE, HEARTBEAT_MS, NULL);
    // 托盘图标
    g_msgTaskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    TrayAdd();
    // 热键要在托盘图标之后申请：失败的气球得有条任何能显示（之前 TrayAdd 在后，
    // 被占用的提示静默丢掉，用户只看到“热键没反应”）
    if (!ApplyHotkey(h)) {
        WCHAR t[40], msg[128];
        HotkeyName(t, ACNT(t));
        wfmt(msg, ACNT(msg), L"唤醒快捷键 %s 被其他程序占用：请从托盘菜单更换，或改用托盘/桌面双击唤醒", t);
        Notify(msg);
    } else {
        g_hotOk = TRUE;
    }
    if (g_firstRun) {
        WCHAR t[40], msg[160];
        HotkeyName(t, ACNT(t));
        wfmt(msg, ACNT(msg), L"claunch 已驻留托盘：单击图标显示面板，%s 随时唤醒，双击桌面空白也可以", t);
        Notify(msg);
    }
}

static void OnSize(HWND h, LPARAM l)
{
    g_cw = LOWORD(l);
    g_ch = HIWORD(l);
    UpdateCell();       // 横向铺满的正方格宽随窗口变化
    // 隐藏窗口尺寸变化时通常不会重绘，最终尺寸由 OnPaint 按需创建缓冲。
    ReleaseMemBuffer();
    int rad = WIN_RADIUS;
    HRGN rgn = CreateRoundRectRgn(0, 0, g_cw + 1, g_ch + 1, rad, rad);
    if (rgn) SetWindowRgn(h, rgn, TRUE);
    ClampScroll();
    ClampGrpScroll();
    RefreshHoverView();
    InvalidateRect(h, NULL, FALSE);
}

// WS_POPUP 无边框：手动给边缘 6px 命中区，窗口才能拉伸。
// 不在边缘返回 0（HTNOWHERE），调用方转交 DefWindowProc。
static LRESULT OnNcHitTest(HWND h, LPARAM l)
{
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    ScreenToClient(h, &p);
    int mg = S_(6);
    BOOL lft = p.x < mg, rgt = p.x >= g_cw - mg, top = p.y < mg, bot = p.y >= g_ch - mg;
    if (top && lft) return HTTOPLEFT;
    if (top && rgt) return HTTOPRIGHT;
    if (bot && lft) return HTBOTTOMLEFT;
    if (bot && rgt) return HTBOTTOMRIGHT;
    if (lft) return HTLEFT;
    if (rgt) return HTRIGHT;
    if (top) return HTTOP;
    if (bot) return HTBOTTOM;
    return 0;
}

static void OnDpiChanged(HWND h, WPARAM w, LPARAM l)
{
    g_dpi = LOWORD(w);
    ScaleMetrics();
    MakeFontsAndBrushes();
    // 列数/格宽/标题按钮矩形只在 WM_SIZE 里算：跨屏后像素尺寸不变的 DPI 切换
    // 不会发 WM_SIZE，栅格就会用旧间距排到底、右侧对不齐
    UpdateCell();
    // 行高与侧栏行高也都随 DPI 变了，滚位却还是旧的：上面那条「像素尺寸不变就不发
    // WM_SIZE」的路径同样绕过了 OnSize 里的收钳，滚到中段时换屏＝滚过尾部，格子
    // 整排画到标题栏上方、尾部露出一片空白（与 R68 删组那处同一个病）
    ClampScroll();
    ClampGrpScroll();
    // 图标尺寸 = S_(格基)×3/7 随 DPI 变：缓存图标不丢就会被拉伸到新尺寸（发虚），
    // 与 ApplyCellBase 同一处理——丢掉，随后那次绘制按新 DPI 重载
    DropAllIcons();
    RefreshTrayIcon();
    RECT r;
    if (g_applySavedRect) {
        // 首次 DPI 切换：配置里记的是物理像素，必须以它为准，
        // 否则采纳系统建议矩形会让窗口每次启动都缩小（1/1.25）。
        g_applySavedRect = FALSE;
        r.left = g_savedX;
        r.top = g_savedY;
        r.right = g_savedX + g_savedW;
        r.bottom = g_savedY + g_savedH;
    } else {
        r = *(RECT *)l;
    }
    // 系统建议矩形来自目标显示器，但在任务栏变化、显示器拔插或异常缩放时
    // 可能暂时越出工作区。与唤醒、停靠和弹窗共用同一收边口径。
    POINT center = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    RECT wa;
    if (WorkAreaAt(center, MONITOR_DEFAULTTONEAREST, &wa))
        r = FitRectToWorkArea(wa, r.left, r.top, r.right - r.left, r.bottom - r.top);
    SetWindowPos(h, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static void OnPaint(HWND h)
{
    PAINTSTRUCT ps;
    BOOL vis = IsWindowVisible(h);
    // 多块失效（标题栏 + 两个格子 + 侧栏）的更新区不是矩形：
    // ps.rcPaint 只是外接框。先取真实区域，BeginPaint 验证后就没有了
    if (!g_updRgn) g_updRgn = CreateRectRgn(0, 0, 0, 0);
    int rgnType = g_updRgn ? GetUpdateRgn(h, g_updRgn, FALSE) : ERROR;
    HDC dc = BeginPaint(h, &ps);
    // 自愈：缓存的 g_cw/g_ch 与真实客户区不一致（DPI 切换/跨屏等路径丢过
    // WM_SIZE）时，绘制前补一次 OnSize 同步——布局永远贴着真实客户区，
    // 最后一列不再被窗口边缘切断。同步后 InvalidateRect 会再排一次干净的重绘
    RECT crc;
    GetClientRect(h, &crc);
    if (crc.right != g_cw || crc.bottom != g_ch) OnSize(h, MAKELPARAM(crc.right, crc.bottom));
    // 隐藏窗没有可画的内容：Windows 会给不可见的层面板发
    // WM_PAINT——整段跳过（图标/shell 管线/离屏缓冲全不碰），一次省
    // ~16MB 工作集 + ~50 GDI。唤醒后窗口可见，照常全量绘制
    if (vis) {
        EnsureMemBuffer(h);      // 隐藏期间缓冲已释放：唤醒后首绘前重建
        if (!g_memDC) {
            PaintWindow(dc, NULL);       // 缓冲不可用：直绘兜底，无裁剪全画
        } else if (g_memFresh || rgnType != NULLREGION) {
            RECT rc = ps.rcPaint;
            BOOL full = g_memFresh ||
                        (rgnType == SIMPLEREGION && rc.left <= 0 && rc.top <= 0 &&
                         rc.right >= g_cw && rc.bottom >= g_ch);
            if (g_memFresh) {
                rc = (RECT){ 0, 0, g_cw, g_ch };   // 新缓冲整幅画满，屏幕仍按更新区上屏
                g_memFresh = FALSE;
            }
            // 只有非整窗才裁剪缓冲：复杂更新区按真实形状，简单矩形四次求交；
            // 整窗保持默认裁剪，RectVisible 才不会被旧裁剪误导，贴片也才允许捕获
            g_exactClip = !full && rgnType == COMPLEXREGION;
            SelectClipRgn(g_memDC, g_exactClip ? g_updRgn : NULL);
            if (!full && !g_exactClip)
                IntersectClipRect(g_memDC, rc.left, rc.top, rc.right, rc.bottom);
            PaintWindow(g_memDC, full ? NULL : &rc);
            SelectClipRgn(g_memDC, NULL);
            BitBlt(dc, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                   g_memDC, rc.left, rc.top, SRCCOPY);
        }
    }
    EndPaint(h, &ps);
}

// 边缘自动滚动的方向（纯函数，探针直接测）：光标在区域上下边带内才算。横向超界
// 不算——拖出面板左右边界是取消手势，不该带着视图跑
static int EdgeScrollDir(POINT p, RECT rc, int band)
{
    if (p.x < rc.left || p.x >= rc.right) return 0;
    if (p.y < rc.top + band) return -1;
    if (p.y >= rc.bottom - band) return 1;
    return 0;
}

// 内部拖动的边缘自动滚动：方向或目标区变了才（重）发表，0 停表。
// 格子排序与分组重排共用 TIMER_DRAGSCROLL（与外部 OLE 拖放错开用，不可能同时在跑）
static void DragAutoScroll(HWND h, POINT p)
{
    BOOL grp = (g_pressGroup >= 0 && g_dragGroup);
    BOOL cell = (g_pressCell >= 0 && g_dragging);
    if (!grp && !cell) return;
    RECT rc;
    int side = 1;                              // 拖条目到侧栏时同样要能滚分组列表
    if (!grp && InGridColumn(p)) {
        side = 0;
        rc.left = g_sideW; rc.top = g_titleH; rc.right = g_cw; rc.bottom = g_ch;
    } else {
        rc.left = 0; rc.top = g_titleH; rc.right = g_sideW; rc.bottom = g_titleH + SidebarViewH();
    }
    int dir = EdgeScrollDir(p, rc, S_(24));
    g_dragAutoPt = p;
    if (dir == g_dragAutoDir && side == g_dragAutoSide) return;
    g_dragAutoDir = dir;
    g_dragAutoSide = side;
    if (dir) SetTimer(h, TIMER_DRAGSCROLL, 30, NULL);
    else     KillTimer(h, TIMER_DRAGSCROLL);
}

// TIMER_DRAGSCROLL 的内部拖动分支：滚一格（侧栏一行）/ 一小段（格子），滚不动即停表
// （光标不动就不会再需要，停表比空转 30ms 一拍便宜）。滚完按最后光标位置复算落点，
// 高亮才跟得上内容位移
static void InternalDragScroll(HWND h)
{
    if (g_pressGroup < 0 && g_pressCell < 0) {   // 收尾丢了（松手在窗口外）：就地停
        g_dragAutoDir = 0;
        KillTimer(h, TIMER_DRAGSCROLL);
        return;
    }
    int old = g_dragAutoSide ? g_grpScroll : g_scroll;
    if (g_dragAutoSide) { g_grpScroll += g_dragAutoDir * g_grpH; ClampGrpScroll(); }
    else                { g_scroll    += g_dragAutoDir * S_(28); ClampScroll(); }
    if ((g_dragAutoSide ? g_grpScroll : g_scroll) == old) {   // 到顶/到底：停表
        g_dragAutoDir = 0;
        KillTimer(h, TIMER_DRAGSCROLL);
        return;
    }
    POINT p = g_dragAutoPt;
    RECT r;
    if (g_dragAutoSide) {
        r.left = 0; r.top = g_titleH; r.right = g_sideW; r.bottom = g_ch;
        int ng = GroupAt(p);
        if (ng >= 0 && ng != g_dropGroup) {   // 行间隙/首尾外侧：保持上一个目标（同拖动时的粘性）
            InvalidateGroups(g_dropGroup, ng);
            g_dropGroup = ng;
        }
    } else {
        r.left = g_sideW; r.top = g_titleH; r.right = g_cw; r.bottom = g_ch;
        SetDropCell(SlotAt(p), InGridArea(p));
        SetDropGroup(DropGroupAt(p));
    }
    InvalidateRect(h, &r, FALSE);
}

// 格子/分组的按下-拖动-抬起状态机：两套拖动各三拍（按下记起点、
// 过阈值进拖动、抬起落定），外加焦点环跟随。悬停检测兜底收尾
static void OnMouseMove(HWND h, LPARAM l)
{
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    g_entered = TRUE;                      // 光标在面板上：此后移出即快速隐藏
    if (g_pressCell >= 0) {                 // 拖动排序进行中
        if (!g_dragging) {
            // 拖动排序按视图序号操作：过滤中的视图是子集，序号含义不同，
            // 先清过滤回全量再拖，落点高亮才和用户看到的一致
            if (PastDragThreshold(p, g_pressPt)) {
                int ii = ItemAtView(g_pressCell);   // 过滤视图里按下的条目
                ClearFilter();
                // 过滤清掉后视图从子集变全量，视图序号整体位移：把按下格重锚到同一条目
                // 在新视图里的序号。搜索是跨分组的，按下的条目可能根本不在当前组的
                // 视图里——重锚必然失败，那就**取消这次拖动**：留着过滤子集的序号
                // 接着拖，抬起时换/捶的就是另一个条目，而且跟着落盘
                int anchor = -1;
                for (int v = 0; ii >= 0 && v < ViewCount(); v++)
                    if (ItemAtView(v) == ii) { anchor = v; break; }
                g_dragging = (anchor >= 0);
                g_pressCell = anchor;               // 重锚失败则 -1：抬起既不启动也不拖动
                if (g_dragging) {
                    g_dropCell = g_pressCell;
                    g_dropIn = TRUE;
                    InvalidateCell(g_pressCell);
                } else {
                    ReleaseCapture();              // 按下时 SetCapture 过，取消得配对
                }
            }
        }
        if (g_dragging) {
            // 落点即槽位序号：CellAt 的间隙拒绝会被紧随的 SlotAt 兜底抵消
            // （原两段式等价于一次 SlotAt），这里一次算清
            SetDropCell(SlotAt(p), InGridArea(p));
            // 拖到侧栏分组行 = 落组目标（与外部拖放落组同款语义）：行上高亮，
            // 抬起把条目移入该组。进侧栏时上面 SlotAt 已把格子落点清掉
            SetDropGroup(DropGroupAt(p));
        }
    }
    if (g_pressGroup >= 0) {                 // 侧栏分组重排进行中
        if (!g_dragGroup && PastDragThreshold(p, g_pressPt)) {
            g_dragGroup = TRUE;
            g_dropGroup = g_pressGroup;
            InvalidateGroup(g_pressGroup);
        }
        if (g_dragGroup) {
            int ng = GroupAt(p);
            // 行间隙/首行上方/末行下方 GroupAt=-1：保持上一个目标行（粘性）——
            // 向上拖出首行上方是自然的“移到最顶”手势，不能把目标冲掉
            if (ng >= 0 && ng != g_dropGroup) {
                InvalidateGroups(g_dropGroup, ng);   // 行区间一个外接矩形
                g_dropGroup = ng;
            }
        }
    }
    DragAutoScroll(h, p);            // 停在边缘就持续滚（分组多了才拖得到远处）
    int oc = g_hoverCell, og = g_hoverGroup, ob = g_hoverBtn;
    BOOL txtChg = HoverFromPoint(p);
    if (oc != g_hoverCell || og != g_hoverGroup || ob != g_hoverBtn) {
        g_flashAt = 0;                    // 悬停目标变了：新意图 supersede 启动反馈
        RefreshHoverSpots(oc, og, txtChg);
    }
    if (!g_tracking) {
        TRACKMOUSEEVENT tme;
        ZeroMemory(&tme, sizeof tme);
        tme.cbSize = sizeof tme;
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = h;
        g_tracking = TrackMouseEvent(&tme);
    }
}

static void OnMouseLeave(void)
{
    g_tracking = FALSE;
    g_outSince = GetTickCount64();   // 精确移出时刻：下一拍心跳即可触发隐藏
    int pb = g_pressBtn;
    g_pressBtn = 0;     // 光标离开：按压态作废（按下中移出窗口很常见）
    int oc = g_hoverCell, og = g_hoverGroup, ob = g_hoverBtn;
    g_hoverCell = g_hoverGroup = -1;
    g_hoverBtn = 0;
    RefreshHoverSpots(oc, og, UpdateHoverText());
    InvalidateBtn(ob);
    InvalidateBtn(pb);
}

static void OnLButtonDown(HWND h, LPARAM l)
{
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    int oc = g_hoverCell, og = g_hoverGroup;
    RefreshHoverSpots(oc, og, HoverFromPoint(p));
    if (g_hoverBtn == BTN_SEARCH) {
        g_flashAt = 0;
        if (g_filter[0] || g_searchInput) ClearFilter();
        else {
            g_searchInput = TRUE;
            InvalidateBtn(BTN_SEARCH);
            InvalidateTitleText();
        }
        return;
    }
    if (g_searchInput && !g_filter[0]) ClearFilter();
    // 按下即入按压态（胶囊底深一档）——动作仍即时生效，这只是触感
    if (g_hoverBtn) { g_pressBtn = g_hoverBtn; InvalidateBtn(g_pressBtn); }
    if (g_hoverBtn == BTN_CLOSE) { CloseToTray(); return; }
    if (g_hoverBtn == BTN_PIN) { TogglePin(); return; }
    if (g_hoverBtn == BTN_SET) {
        // 模态框会吃掉随后的抬起：先清按压态，免得齿轮留按下底
        g_pressBtn = 0;
        InvalidateBtn(BTN_SET);
        ShowSettingsDialog();
        return;
    }
    if (g_hoverGroup == GUIDE_HOVER) {
        if (g_filter[0]) ClearFilter();
        else PickFileAt(0);
        return;
    }
    if (g_hoverGroup == GROUP_ADD_HOVER) {
        NewGroup();
        return;
    }
    if (g_hoverGroup >= 0) {
        if (g_hoverGroup == g_curGroup && !g_filter[0]) {
            // 非搜索时点当前组回顶，搜索时点分组回到该组原位。
            if (g_scroll || g_scrollTo) {
                g_scroll = 0;
                g_scrollTo = 0;             // 回顶是明确意图：瞬时，不滑
                ClampScroll();
                InvalidateRect(h, NULL, FALSE);
                RefreshHoverView();      // 回顶后这个下标里换了条目
            }
        } else {
            SelectGroup(g_hoverGroup);   // 切组：滚动位记忆/恢复与滚轮切组同一路径
        }
        // 任意分组行按下即记住起点（重排）。SelectGroup 不动 g_hoverGroup，无需重验
        g_pressGroup = g_hoverGroup;
        g_pressPt = p;
        g_dragGroup = FALSE;
        g_dropGroup = -1;
        SetCapture(h);
        return;
    }
    if (g_hoverCell >= 0) {
        int ii = ItemAtView(g_hoverCell);
        if (ii >= 0 && !IsBlank(ii)) {
            // 按下先不启动：原地抬起才是启动，拖过阈值是排序（见抬起落定）
            g_pressCell = g_hoverCell;
            g_pressPt = p;
            g_dragging = FALSE;
            DropClear();
            SetCapture(h);
            return;
        }
    }
    ReleaseCapture();
    POINT sp = p;                           // NC 消息要屏幕坐标，否则拖动瞬移
    ClientToScreen(h, &sp);
    SendMessageW(h, WM_NCLBUTTONDOWN, HTCAPTION, MAKELPARAM(sp.x, sp.y));
}

// 返回是否消费（TRUE=有按下态在管）；都不在管时转交 DefWindowProc
static BOOL OnLButtonUp(void)
{
    if (g_pressBtn) {                 // 按钮抬起：按压态收头
        int pb = g_pressBtn;
        g_pressBtn = 0;
        InvalidateBtn(pb);
    }
    if (g_pressGroup >= 0) {               // 侧栏分组重排落定（未拖动时按下已完成选中，无需处理）
        int from = g_pressGroup, to = g_dropGroup;
        BOOL wasDrag = g_dragGroup;
        DragGroupEnd();
        ReleaseCapture();
        if (wasDrag && to >= 0 && to != from) MoveGroup(from, to);
        return TRUE;
    }
    if (g_pressCell < 0) return FALSE;
    int from = g_pressCell, to = g_dropCell;
    BOOL inGrid = g_dropIn, wasDrag = g_dragging;
    int toGrp = g_dropGrp;
    DragEnd();
    ReleaseCapture();
    if (!wasDrag) {
        LaunchView(from);
    } else if (toGrp >= 0) {               // 拖到侧栏分组行抬起：条目换组（外部落组同款语义）
        if (!MoveItemToGroup(ItemAtView(from), toGrp)) {
            InvalidateCell(from);          // 原组落回：只擦源格与目标行高亮
            InvalidateGroup(toGrp);
        }
    } else if (inGrid) {
        to = SwapSlots(from, to);
        InvalidateCell(from);
        InvalidateCell(to);
        RefreshHoverView();  // 互换后同一悬停格对应的条目变了
    } else {
        InvalidateCell(from);            // 拖出格子区：取消，抹掉源/落点高亮
        if (to >= 0 && to != from) InvalidateCell(to);
    }
    return TRUE;
}

static void OnCaptureLost(void)
{
    if (g_pressCell >= 0) {
        int a = g_pressCell;
        DragEnd();
        InvalidateCell(a);                    // 互换模型下高亮只有源/落点两格，逐格擦
    }
    if (g_pressGroup >= 0) DragGroupEnd();
    DropClear();    // 外部拖放悬停只亮落点、没有按下态：捕获被夺时一并擦掉
}

static void OnRButtonUp(LPARAM l)
{
    if (g_searchInput && !g_filter[0]) ClearFilter();
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    int oc = g_hoverCell, og = g_hoverGroup;
    RefreshHoverSpots(oc, og, HoverFromPoint(p));
    int cell = CellAt(p);         // 引导覆盖的占位格仍保留右键菜单
    if (cell >= 0) ShowCellMenu(cell);
    else if (g_hoverGroup == GROUP_ADD_HOVER) NewGroup();
    else if (!g_filter[0] && InGridArea(p)) {
        // 尚未写入的格子也能添加。格间缝隙不能命中已有条目。
        int slot = AddSlotAt(p);
        if (slot >= 0) ShowCellMenu(slot);
    } else if (g_hoverGroup >= 0) {
        ShowGroupMenu(g_hoverGroup);
    } else if (InSidebar(p)) {
        ShowGroupMenu(-1);            // 侧边栏空白处（列表下方）：只给“新建分组”
    } else if (g_hoverBtn || p.y < g_titleH) {
        ShowTitleMenu();
    }
}

// 滚轮：Ctrl+滚轮缩放格子。普通滚轮分区处理——格子上先滚内容（三行一拍走缓动）、
// 到头再切组；侧栏列表装不下时先滚列表；标题栏上维持切组；搜索中结果跨组，
// 切组语义不明：只滚不切，到头停住
static void OnWheel(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int d = GET_WHEEL_DELTA_WPARAM(w);
    if (!d) return;
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    if (m != WM_APP_WHEEL) ScreenToClient(h, &p);   // WM_MOUSEWHEEL 的 lParam 是屏幕坐标
    if (LOWORD(w) & MK_CONTROL) {
        ApplyCellBase(d > 0);
        return;
    }
    if (InSidebar(p)) {
        // 侧栏：分组列表装得下时维持切组语义，装不下先滚列表（一行一拍）
        if (SidebarContentH() > SidebarViewH()) {
            g_grpScroll += d > 0 ? -g_grpH : g_grpH;
            ClampGrpScroll();
            InvalidateSidebar();
            return;
        }
    } else if (InGridArea(p)) {
        int maxS = ScrollMax();     // 格子区：内容超过一屏先滚格子，到头再切组
        if (maxS > 0 && (d > 0 ? g_scrollTo > 0 : g_scrollTo < maxS)) {
            int step = WHEEL_ROWS * RowPitch();
            ScrollTo(g_scrollTo + (d > 0 ? -step : step));
            return;
        }
    }
    if (g_filter[0]) return;    // 搜索结果跨组：切组语义不明，到头停住
    int gi = g_curGroup + (d > 0 ? -1 : 1);
    if (gi < 0) gi = g_nGroups - 1;
    if (gi >= g_nGroups) gi = 0;
    SelectGroup(gi);
}

static void OnKeyDown(WPARAM w)
{
    if (w == VK_ESCAPE) {                       // 搜索中：第一次 Esc 清过滤词，再按才隐藏
        // 拖动进行中：Esc 只取消这次拖动。这条必须先于下面的守卫分支——
        // 否则会启动淡出而鼠标还按着、捕获还在，拖动照旧继续，松手照样换位
        if (g_pressCell >= 0 || g_pressGroup >= 0) {
            OnCaptureLost();                    // 与捕获被夺同一套收尾：按下态/落点/高亮
            ReleaseCapture();
            return;
        }
        if (g_filter[0] || g_searchInput) ClearFilter();
        else BeginHide(TRUE);
        return;
    }
    if (g_dlgOpen || g_pressCell >= 0) return;   // 对话框/拖动排序进行中：不抢键
    // 等待首字时只接收 WM_CHAR，数字、回车和删除键都不能操作鼠标下的程序。
    if (g_searchInput && !g_filter[0]) return;
    if ((w == 'C' || w == 'V') && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) {
        // Ctrl+C/V：复制悬停格 / 粘贴到悬停格（空格也填），无悬停格则追加
        ClipItem ci;
        if (w == 'C') {
            int ii = ItemAtView(g_hoverCell);
            if (ii >= 0 && !IsBlank(ii)) {
                ItemToClip(&g_items[ii], &ci);
                if (ClipSet(&ci))              // 剪贴板被占用则不反馈（用户重试即可）
                    NotifyFmt(L"已复制: %s", g_items[ii].name);
            }
            return;
        }
        if (!ClipGet(&ci)) { Notify(L"剪贴板没有可粘贴的内容"); return; }
        BOOL ok = PasteItem(g_hoverCell, &ci);
        if (ok) NotifyFmt(L"已粘贴: %s", ci.name);
        return;
    }
    if ((w == 'Z' || w == 'Y') && (GetAsyncKeyState(VK_CONTROL) & 0x8000)) {
        if (w == 'Z') UndoCmd(); else RedoCmd();   // Ctrl+Z 撤销 / Ctrl+Y 重做
        return;
    }
    if (w >= '1' && w <= '9' && !g_filter[0] &&
        !(GetAsyncKeyState(VK_CONTROL) & 0x8000)) {   // 数字键：启动当前组第 N 格（Ctrl 修饰留给复制，过滤中归搜索）
        LaunchView((int)(w - '1'));
        return;
    }
    if (w == VK_RETURN) {                           // 回车：启动悬停格；搜索中悬停失效=最优匹配
        int v = g_hoverCell;
        if (g_filter[0] && (v < 0 || v >= ViewCount())) v = 0;
        LaunchView(v);
        return;
    }
    if (w == VK_DELETE && !g_filter[0] && g_hoverCell >= 0) {   // Del：清空悬停格（槽位保留，右键菜单同款）
        int ii = ItemAtView(g_hoverCell);
        if (ii >= 0 && !IsBlank(ii)) {
            ClearSlotAt(g_hoverCell);
            Notify(L"已清空（Ctrl+Z 撤销）");
        }
        return;
    }
    int target = NavigationTarget(w, g_hoverCell);
    if (target < 0) return;
    int oldCell = g_hoverCell, oldGroup = g_hoverGroup, oldBtn = g_hoverBtn;
    g_hoverCell = target;
    g_hoverGroup = -1;
    g_hoverBtn = 0;
    BOOL moved = ScrollCellIntoView(target);
    RefreshHoverSpots(oldCell, oldGroup, UpdateHoverText());
    InvalidateBtn(oldBtn);
    InvalidateBtn(g_pressBtn);
    if (moved) InvalidateRect(g_hwnd, NULL, FALSE);
}

// Windows WM_KEYDOWN 的 bit 30 表示这次是按住期间的自动重复；启动类按键忽略重复，
// 避免慢启动/慢 Shell 让消息排队超过 LaunchView 的时间防抖后再次启动。
static BOOL IsAutoRepeatLaunchKey(WPARAM key, LPARAM state)
{
    return (state & 0x40000000) && (key == VK_RETURN || (key >= '1' && key <= '9'));
}

// 可打印字符 → 搜索过滤（退格删字符，Esc 清空）。主窗 IME 已断开，
// 中文命名只能用 ASCII 搜——换输入法链的 30MB 不值
static void OnChar(WPARAM w)
{
    if (g_dlgOpen || g_pressCell >= 0) return;
    if (w == 0x08) {                              // 退格：删一个字符
        int n = (int)wlen_(g_filter);
        if (n <= 0) return;
        // WM_CHAR 逐码元送：补充平面字（emoji、Ext-B 汉字）占两个码元，退格得整个删掉，
        // 否则留下一个孤立代理——界面上是个方块，用户得按两次才删净
        if (n >= 2 && g_filter[n - 1] >= 0xDC00 && g_filter[n - 1] <= 0xDFFF &&
            g_filter[n - 2] >= 0xD800 && g_filter[n - 2] <= 0xDBFF) n--;
        g_filter[n - 1] = 0;
        ApplyFilter();
        return;
    }
    if (w < 32) return;                         // 其余控制字符不管
    if (w >= '1' && w <= '9' && !g_filter[0] && !g_searchInput) return;
    int n = (int)wlen_(g_filter);
    if (n >= 20 || (n == 19 && w >= 0xD800 && w <= 0xDBFF)) return;   // 满了；或最后一位放不下整对（截在代理中间同上）
    if (!n) RememberGroupScroll();
    g_filter[n++] = (WCHAR)w;
    g_filter[n] = 0;
    g_flashAt = 0;                                // 开始打字：搜索 supersede 启动反馈
    ApplyFilter();
}

// ---------------------------------------------------------------- 拖放
// 文件走 CF_HDROP（老 WM_DROPFILES 协议与 OLE 拿到的是同一种 HDROP 句柄）；
// 回收站/此电脑等虚拟项只有 CFSTR_SHELLIDLIST（PIDL），必须 OLE。两路共用
// 同一套落位核心（DropBegin/DropApply/DropFinish），落点语义完全一致
typedef struct {
    WCHAR text[ACNT(g_filter)];
    int scroll, hover;
} DropFilter;

typedef struct {
    int slot, group, applied;
    BOOL undoable;            // 快照失败时保留内存不足提示，避免引导用户撤销更早的操作
    BYTE placed[MAX_ITEMS];   // 记录实际写入的下标，覆盖、补位和追加都可能发生在同一批
    DropFilter filter;
} DropCtx;

// OLE 在拖入时已回到组内。落放时只记录本次真正暂存的结果页。
static void SuspendDropFilter(DropFilter *saved)
{
    wcpy(saved->text, ACNT(saved->text), g_filter);
    saved->scroll = g_scrollTo;
    saved->hover = g_hoverCell;
    ClearFilter();
}

static void RestoreDropFilter(const DropFilter *saved)
{
    if (!saved->text[0]) return;
    wcpy(g_filter, ACNT(g_filter), saved->text);
    ViewDirty();
    g_scroll = g_scrollTo = saved->scroll;
    ClampScroll();
    g_hoverCell = saved->hover;
    RefreshHoverView();
    InvalidateRect(g_hwnd, NULL, FALSE);
}

static void DropBegin(DropCtx *c, POINT p)
{
    SuspendDropFilter(&c->filter);
    c->group = GroupAt(p);
    c->slot = c->group >= 0 ? -1 : SlotAt(p);
    c->applied = 0;
    ZeroMemory(c->placed, sizeof c->placed);
}

// 文件与 shell 项只在这里计数，跳过的输入不占格位。先确认能写，再为整批压一次栈。
static void DropApply(DropCtx *c, const WCHAR *path, const WCHAR *name)
{
    int vi = c->slot < 0 ? -1 : c->slot + c->applied;
    if (!path || !path[0] || wlen_(path) >= MAX_PATH) return;
    if (g_nItems >= MAX_ITEMS && ItemAtView(vi) < 0) return;
    if (!c->applied) c->undoable = UndoPush();
    int ii = ReserveSlot(vi, c->group);
    if (ii < 0) return;
    DropIcon(ii);
    // 目录以反斜杠结尾时，显示名取原始绝对路径，入库路径再由 ItemSetText 相对化。
    WCHAR label[ACNT(g_items[ii].name)];
    if (!name || !name[0]) {
        NameFromPath(path, label, ACNT(label));
        name = label;
    }
    ItemSetText(&g_items[ii], name, path, NULL, NULL);
    c->placed[ii] = TRUE;
    c->applied++;
}

// 整批落位后再比较，避免把后续会被覆盖的旧条目算进来。
static BOOL DropHasDuplicate(const DropCtx *c)
{
    // 保存下标加一，0 为空。容量是格子上限的两倍，线性探测总能遇到空位。
    int seen[MAX_ITEMS * 2] = {0};
    for (int i = 0; i < g_nItems; ++i) {
        const Item *item = &g_items[i];
        if (!item->path[0]) continue;
        unsigned hash = item->group;
        for (const WCHAR *p = item->path; *p; ++p) hash = hash * 31 + LowW(*p);
        unsigned slot = hash % ACNT(seen);
        while (seen[slot]) {
            int j = seen[slot] - 1;
            if ((c->placed[i] || c->placed[j]) && item->group == g_items[j].group &&
                SameTextI(item->path, g_items[j].path)) return TRUE;
            slot = (slot + 1) % ACNT(seen);
        }
        seen[slot] = i + 1;
    }
    return FALSE;
}

static int DropFinish(HWND h, const DropCtx *c)
{
    if (!c->applied) {
        RestoreDropFilter(&c->filter);
        return 0;
    }
    if (c->undoable && DropHasDuplicate(c)) Notify(L"组内有重复项，Ctrl+Z 撤销");
    ViewDirty();
    if (c->group >= 0) {
        SwitchGroup(c->group);
        SyncAndSave();
        return c->applied;
    }
    SaveConfig();
    ClampScroll();
    RefreshHoverView();  // 落点那格可能换了目标
    int end = c->slot + c->applied;
    if (c->slot < 0 || end > ViewCount()) InvalidateRect(h, NULL, FALSE);
    else InvalidateCells(c->slot, end - 1);
    return c->applied;
}

// CF_HDROP 落放核心。OLE 拿到的 HDROP 不经 DragFinish——释放归
// ReleaseStgMedium；WM_DROPFILES 路径由 OnDropFiles 收尾。
// nf 由调用方给（两路调用前都已问过一次，不再重复问）
static int HandleDroppedFiles(HWND h, HDROP hd, POINT p, UINT nf)
{
    if (!nf) return 0;
    // 超上限不能截断完事：截掉的条目源会当已搬走，原件直接删（Shift 拖 = MOVE）
    BOOL over = nf > (UINT)MAX_ITEMS;
    if (over) nf = MAX_ITEMS;
    DropCtx c;
    DropBegin(&c, p);
    for (UINT k = 0; k < nf; k++) {
        WCHAR path[MAX_PATH];
        // 超长路径记不下：截断后的字符串指向别的文件，宁可不收（下面报不成功）
        if (DragQueryFileW(hd, k, NULL, 0) >= MAX_PATH) continue;
        if (!DragQueryFileW(hd, k, path, MAX_PATH)) continue;
        DropApply(&c, path, NULL);
    }
    int applied = DropFinish(h, &c);
    if (over) NotifyFmt(L"一次最多收 %d 个，其余未收", MAX_ITEMS);
    return applied;
}

static void OnDropFiles(HWND h, WPARAM w)
{
    HDROP hd = (HDROP)w;
    UINT nf = DragQueryFileW(hd, 0xFFFFFFFF, NULL, 0);
    if (nf > 0) {
        POINT p;
        // DragQueryPoint 给的是本窗客户坐标；拿不到（少数拖放路径）就退回光标位置
        if (!DragQueryPoint(hd, &p)) {
            GetCursorPos(&p);
            ScreenToClient(h, &p);
        }
        HandleDroppedFiles(h, hd, p, nf);
    }
    DragFinish(hd);
}

// ---------------------------------------------------------------- OLE 拖放
// CIDA 里 aoffset[0] 是父文件夹 PIDL、其后是相对条目。全 PIDL = 两者拼接
//（桌面拖放时父 PIDL 为空，拼出来就是条目自身）。资源管理器同款逻辑
static UINT PidlLen(LPCITEMIDLIST p)       // 含终结符的总字节数
{
    UINT n = 0;
    if (p) while (p->mkid.cb) {
        n += p->mkid.cb;
        p = (LPCITEMIDLIST)((const BYTE *)p + p->mkid.cb);
    }
    return n + (UINT)sizeof(p->mkid.cb);
}

// a（可空）去终结符 + b（含终结符）→ 新分配的全 PIDL（CoTaskMemAlloc，调用方 CoTaskMemFree）
static LPITEMIDLIST PidlJoin(LPCITEMIDLIST a, LPCITEMIDLIST b)
{
    UINT la = a ? PidlLen(a) - (UINT)sizeof(a->mkid.cb) : 0;
    UINT lb = PidlLen(b);
    LPITEMIDLIST p = (LPITEMIDLIST)CoTaskMemAlloc(la + lb);
    if (!p) return NULL;
    if (la) memcpy(p, a, la);
    memcpy((BYTE *)p + la, b, lb);
    return p;
}

// CFSTR_SHELLIDLIST 落放：文件系统项取路径；取不到的是虚拟项（回收站…），
// 存桌面绝对解析名（"::{CLSID}"，ShellExecuteW 认它可直接启动），显示名
// 另取（"回收站"）——解析名推不出可读名。返回落位的条目数
static BOOL PidlTermIn(const BYTE *b, const BYTE *end)   // 链必须在 [b, end) 内碰到 0 终结符
{
    while (b + 2 <= end) {
        WORD cb;
        memcpy(&cb, b, sizeof cb);   // PIDL 不保证对齐
        if (!cb) return TRUE;
        b += cb;
    }
    return FALSE;
}

static int HandleShellIdList(HWND h, IDataObject *d, POINT p)
{
    FORMATETC ft = { (CLIPFORMAT)g_cfShellIdList, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med;
    if (FAILED(IDataObject_GetData(d, &ft, &med))) return 0;
    int applied = 0;
    CIDA *cid = (CIDA *)GlobalLock(med.hGlobal);
    SIZE_T gsz = cid ? GlobalSize(med.hGlobal) : 0;
    // 尺寸防御：cidl 不越上限，aoffset[0..cidl] 全体在分配内（否则 k 递增时
    // 读 aoffset[k] 本身就越界），偏移比较升 64 位防 UINT 回绕；根 PIDL 还必须在
    // 分配内终结——aoffset 只管起点，链每步可跳 64KB，断链逃出去就是任意读
    const BYTE *base = (const BYTE *)cid, *end = base + gsz;
    if (cid && gsz >= sizeof(CIDA) && cid->cidl <= MAX_ITEMS &&
        (SIZE_T)cid->aoffset[0] + 2 <= gsz &&
        gsz >= sizeof(CIDA) + 4 * (SIZE_T)cid->cidl &&
        PidlTermIn(base + cid->aoffset[0], end)) {
        DropCtx c;
        DropBegin(&c, p);
        for (UINT k = 1; k <= cid->cidl; k++) {
            if ((SIZE_T)cid->aoffset[k] + 2 > gsz) break;           // 越界防御
            if (!PidlTermIn(base + cid->aoffset[k], end)) break;    // 断链防御
            LPITEMIDLIST full = PidlJoin(
                (LPCITEMIDLIST)((const BYTE *)cid + cid->aoffset[0]),
                (LPCITEMIDLIST)((const BYTE *)cid + cid->aoffset[k]));
            if (!full) continue;
            WCHAR path[MAX_PATH];
            if (SHGetPathFromIDListW(full, path) && path[0]) {
                DropApply(&c, path, NULL);
            } else {
                PWSTR parse = NULL, disp = NULL;
                if (SUCCEEDED(SHGetNameFromIDList(full, SIGDN_DESKTOPABSOLUTEPARSING, &parse))) {
                    SHGetNameFromIDList(full, SIGDN_NORMALDISPLAY, &disp);
                    DropApply(&c, parse, disp);
                    CoTaskMemFree(disp);
                    CoTaskMemFree(parse);
                }
            }
            CoTaskMemFree(full);
        }
        applied = DropFinish(h, &c);
    }
    // 解锁只有这一处：ReleaseStgMedium 的 GlobalFree 对加锁块无效，漏解就是整块泄漏。
    // 从前它在「合法数据」与「防御分支」各写一遍，新增分支时少写一次就是泄漏
    if (cid) GlobalUnlock(med.hGlobal);
    // 尺寸/锁定防御分支：不合法数据静默丢弃（applied 保持 0），无收尾副作用
    ReleaseStgMedium(&med);
    return applied;
}

// 外部拖放悬停：落点格高亮与内部排序拖动同源（g_dropCell/g_dropIn 同款
// 更新与失效）；光标在侧栏则高亮分组行（落组目标）。光标捕获在拖放源，
// 本窗只收 DragOver 的屏幕坐标
static void OleUpdateOver(POINTL ptl)
{
    POINT p = { ptl.x, ptl.y };
    ScreenToClient(g_hwnd, &p);
    // 侧栏分组行 = 落组目标（与内部拖动用同一把尺）
    SetDropGroup(DropGroupAt(p));
    SetDropCell(SlotAt(p), InGridArea(p));
    // 网格上/下边缘 24px：自动滚动。拖放循环只在光标移动时来拍——
    // 光标停在边缘也要持续滚，靠 TIMER_DRAGSCROLL 自驱；滚动后按最后
    // 光标位置复算落点，高亮才跟得上内容位移
    int dir = 0;
    if (InGridArea(p) && p.y < g_ch) {
        if (p.y < g_titleH + S_(24)) dir = -1;
        else if (p.y >= g_ch - S_(24)) dir = 1;
    }
    g_oleAutoPt.x = ptl.x;
    g_oleAutoPt.y = ptl.y;
    if (dir != g_oleAutoDir) {
        g_oleAutoDir = dir;
        if (dir) SetTimer(g_hwnd, TIMER_DRAGSCROLL, 30, NULL);
        else KillTimer(g_hwnd, TIMER_DRAGSCROLL);
    }
}

static void OleClearOver(void)
{
    DropClear();
    g_oleAutoDir = 0;                  // 拖放结束：自动滚动一并停
    KillTimer(g_hwnd, TIMER_DRAGSCROLL);
}

// 源允许集与目标偏好的交集：回收站这类虚拟项的拖放源可能只允许
// MOVE|LINK（"复制回收站"无意义，shell 会把 COPY 从允许集剔除）——
// 返回不在允许集里的效果会被源端掩成 NONE，光标全程禁止
static DWORD PickEffect(DWORD allowed)
{
    // 只记录路径，绝不回报 MOVE。来源可能按整批移动成功删除原件。
    if (allowed & DROPEFFECT_COPY) return DROPEFFECT_COPY;
    if (allowed & DROPEFFECT_LINK) return DROPEFFECT_LINK;
    return DROPEFFECT_NONE;
}

// 数据对象里有哪种可收格式：文件（CF_HDROP）或 shell 项（SHELLIDLIST）。
// QueryGetData 全落空时再用 GetData 探一次——个别数据对象对查询报不出
// 实际有的格式（懒渲染）。命中即收，medium 立刻还给系统
static BOOL OleAccepts(IDataObject *d)
{
    FORMATETC ft = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    HRESULT q1 = IDataObject_QueryGetData(d, &ft);
    BOOL ok = q1 == S_OK;
    STGMEDIUM med;
    BOOL g1 = FALSE, g2 = FALSE;
    if (!ok && SUCCEEDED(IDataObject_GetData(d, &ft, &med))) {
        g1 = TRUE;                              // 查不到但取得到：懒渲染
        ReleaseStgMedium(&med);
    }
    HRESULT q2 = 0;
    if (g_cfShellIdList) {
        ft.cfFormat = (CLIPFORMAT)g_cfShellIdList;
        q2 = IDataObject_QueryGetData(d, &ft);
        ok = ok || q2 == S_OK;
        if (q2 != S_OK && !g1 && SUCCEEDED(IDataObject_GetData(d, &ft, &med))) {
            g2 = TRUE;
            ReleaseStgMedium(&med);
        }
    }
    return ok || g1 || g2;
}

// 拖入时必须清过滤（否则高亮算的是过滤视图的格位、实际落点算的是全量视图），
// 但那是为了让落点对齐。拖到一半改变主意（Esc / 拖出窗口）就是取消——用户的
// 搜索词得原样还回去，否则“看了一眼又缩手”就把搜索结果弄丢了
static DropFilter s_oleFilter;
static DWORD s_oleEffect;              // 进入时选定的效果，NONE 同时表示没有可收格式

static HRESULT __stdcall DtQueryInterface(IDropTarget *self, REFIID riid, void **out)
{
    // IID_IUnknown / IID_IDropTarget 是 COM ABI 的固定值，自己定义即可（不引
    // uuid.lib）；逐字节比 16 字节与 IsEqualIID 完全等价
    static const IID kIID_IUnknown    = { 0x00000000, 0x0000, 0x0000,
                                          { 0xC0,0,0,0,0,0,0,0x46 } };
    static const IID kIID_IDropTarget = { 0x00000122, 0x0000, 0x0000,
                                          { 0xC0,0,0,0,0,0,0,0x46 } };
    if (out && (memcmp(riid, &kIID_IUnknown, 16) == 0 || memcmp(riid, &kIID_IDropTarget, 16) == 0)) {
        *out = self;
        return S_OK;
    }
    if (out) *out = NULL;
    return E_NOINTERFACE;
}

static ULONG __stdcall DtAddRef(IDropTarget *self)  { UNREF(self); return 2; }
static ULONG __stdcall DtRelease(IDropTarget *self) { UNREF(self); return 2; }

// 拖放悬停期间面板必须稳住：拖放光标进入时若正淡出（移出检测在拖放开始
// 前就动了手），立即就地回满——SW_SHOWNA 不抢拖放源的焦点（前台一抢拖放
// 就断）。完全隐藏的情况走钩子的 WM_APP_DRAGWAKE 唤醒，这里是兜底
static void DragSteadyShow(void)
{
    if (!IsWindowVisible(g_hwnd)) {
        ShowPanel(SW_SHOWNOACTIVATE, FALSE);
    } else if (g_fadeDir < 0) {                    // 淡出中：就地回满，不再眨眼
        g_fadeDir = 0;
        KillTimer(g_hwnd, TIMER_FADE);
        g_alpha = AlphaMax();
        ApplyAlpha();
    }
}

static HRESULT __stdcall DtDragEnter(IDropTarget *self, IDataObject *d, DWORD keys,
                                     POINTL pt, DWORD *ef)
{
    UNREF(self); UNREF(keys);
    g_extDrag = TRUE;                  // 先冻结心跳隐藏，再稳住可见性
    DragSteadyShow();
    s_oleEffect = OleAccepts(d) ? PickEffect(*ef) : DROPEFFECT_NONE;
    *ef = s_oleEffect;
    if (s_oleEffect) {
        // 过滤在拖入时就清掉：DropBegin 也会清，但拖放到那时高亮算的是过滤视图
        // 的格位，实际落点是全量视图的格位——高亮那格里是 A，被覆盖的却是 B
        SuspendDropFilter(&s_oleFilter);
        OleUpdateOver(pt);
    }
    return S_OK;
}

static HRESULT __stdcall DtDragOver(IDropTarget *self, DWORD keys, POINTL pt, DWORD *ef)
{
    UNREF(self); UNREF(keys);
    *ef = s_oleEffect;
    if (s_oleEffect) OleUpdateOver(pt);
    return S_OK;
}

// 取消与整批拒收使用同一退出路径，只有实际写入才消费搜索词。
static void OleFinish(BOOL placed)
{
    g_extDrag = FALSE;
    OleClearOver();
    s_oleEffect = DROPEFFECT_NONE;
    if (!placed) RestoreDropFilter(&s_oleFilter);
    s_oleFilter.text[0] = 0;
}

static HRESULT __stdcall DtDragLeave(IDropTarget *self)
{
    UNREF(self);
    OleFinish(FALSE);
    return S_OK;
}

static int HandleOleDrop(IDataObject *d, POINT p)
{
    FORMATETC ft = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med;
    if (SUCCEEDED(IDataObject_GetData(d, &ft, &med))) {
        HDROP files = (HDROP)med.hGlobal;
        UINT nf = DragQueryFileW(files, 0xFFFFFFFF, NULL, 0);
        int applied = HandleDroppedFiles(g_hwnd, files, p, nf);
        ReleaseStgMedium(&med);
        if (nf) return applied;
        // 虚拟项可以带一个空 HDROP，继续读取 PIDL。
    }
    return g_cfShellIdList ? HandleShellIdList(g_hwnd, d, p) : 0;
}

static HRESULT __stdcall DtDrop(IDropTarget *self, IDataObject *d, DWORD keys,
                                POINTL pt, DWORD *ef)
{
    UNREF(self); UNREF(keys);
    POINT p = { pt.x, pt.y };
    ScreenToClient(g_hwnd, &p);
    DWORD effect = s_oleEffect;
    BOOL placed = effect != DROPEFFECT_NONE && HandleOleDrop(d, p) > 0;
    OleFinish(placed);
    *ef = placed ? effect : DROPEFFECT_NONE;
    return S_OK;
}

// ---------------------------------------------------------------- OLE 生命周期
static BOOL s_dropOn;           // IDropTarget 已注册主窗（销毁时 Revoke）
static BOOL s_oleInit;          // OleInitialize 已成功（销毁时配对 Uninitialize）
// IDropTarget：进程级单例（静态对象，引用计数空转，随进程存活）。
// 只在 Drop/DragEnter 里区分格式，DragOver 只做高亮跟随。
// 注册前安装回调表，回调收到的 self 就是注册的实例。
static IDropTarget g_drop;
static IDropTargetVtbl g_dtVtbl = {
    DtQueryInterface, DtAddRef, DtRelease,
    DtDragEnter, DtDragOver, DtDragLeave, DtDrop,
};

// 注册 OLE 拖放：回收站等虚拟项只有 PIDL 格式，WM_DROPFILES 收不到。
// OleInitialize 失败（COM 不可用）就留在 DragAcceptFiles 老路，功能不倒退
static void InitOleDrop(HWND h)
{
    if (s_oleInit) return;            // 幂等：延迟初始化下每次唤醒都会走到这
    if (FAILED(OleInitialize(NULL))) return;
    s_oleInit = TRUE;
    g_drop.lpVtbl = &g_dtVtbl;
    s_dropOn = SUCCEEDED(RegisterDragDrop(h, &g_drop));
    g_cfShellIdList = RegisterClipboardFormatW(CFSTR_SHELLIDLIST);
}

static void CloseOleDrop(HWND h)
{
    if (s_dropOn) { RevokeDragDrop(h); s_dropOn = FALSE; }
    if (s_oleInit) { s_oleInit = FALSE; OleUninitialize(); }   // Revoke 必须在 Uninitialize 之前
}

// ---------------------------------------------------------------- 窗口过程：生命周期与分发
// TIMER_HIDE 心跳（120ms）：反馈过期收起、配置防抖落盘、自动隐藏判定。
// TIMER_FADE：淡入淡出步进
static void OnTimer(HWND h, WPARAM w)
{
    if (w == TIMER_HIDE) {
        StepHeartbeat(h, g_set.hwnd != NULL);   // 设置页在后面段，开没开由调用侧告知
    } else if (w == TIMER_FADE) {
        StepFade();
    } else if (w == TIMER_DRAGSCROLL) {
        if (g_dragAutoDir) { InternalDragScroll(h); return; }   // 内部拖动优先（两者不会同时在跑）
        // 拖放自动滚动：光标停在网格边缘也持续滚；滚不动（到顶/到底）即停表。
        // 滚动后按最后光标位置复算落点高亮，跟上内容位移
        if (!g_extDrag || !g_oleAutoDir) {
            KillTimer(h, TIMER_DRAGSCROLL);
            g_oleAutoDir = 0;
            return;
        }
        // 拖放源进程被结束后不会再发 DragLeave：左键早松了就自己收尾，
        // 否则 g_extDrag 永远为真——面板再也不自动隐藏，滚动也停不下来
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) {
            g_extDrag = FALSE;
            OleClearOver();
            return;
        }
        int old = g_scroll;
        g_scroll += g_oleAutoDir * S_(28);
        ClampScroll();
        g_scrollTo = g_scroll;         // 拖滚直写：同步缓动终点，避免拉扯
        if (g_scroll == old) {         // 到顶/到底：内容不再位移，停表省空转
            g_oleAutoDir = 0;
            KillTimer(h, TIMER_DRAGSCROLL);
            return;
        }
        RECT gr = { g_sideW, g_titleH, g_cw, g_ch };
        InvalidateRect(h, &gr, FALSE);
        OleUpdateOver((POINTL){ g_oleAutoPt.x, g_oleAutoPt.y });
    } else if (w == TIMER_SCROLL) {
        // 缓动步进：每拍走掉剩余的 1/3（指数缓停），尾程一次落位防小步振荡。
        // 每拍整格区重绘。曾用 ScrollWindowEx 位块平移只画露出条带（省 CPU），
        // 但滚到底部露出条带边缘会累积 1px 残影、静止时可见，遂回退——画面正确优先
        int remain = g_scrollTo - g_scroll;
        if (remain) {
            g_scroll = (remain > -3 && remain < 3) ? g_scrollTo : g_scroll + remain / 3;
            RECT gr = { g_sideW, g_titleH, g_cw, g_ch };
            InvalidateRect(h, &gr, FALSE);
            RefreshHoverView();  // 滚动时更新标题
        }
        if (g_scroll == g_scrollTo) KillTimer(h, TIMER_SCROLL);
    } else if (w == TIMER_ICONS) {
        // 缩放手势停稳：图标尺寸已定，丢掉旧图标，下次绘制按新尺寸重解析
        KillTimer(h, TIMER_ICONS);
        DropAllIcons();
        InvalidateRect(h, NULL, FALSE);
    } else if (w == TIMER_DRAGDWELL) {
        // 静置到点：确认仍在拖放（左键仍按下）、光标仍在静置区内，再就地弹回面板。
        // 中途移出/松手（如拖选文字路过）则什么都不做
        KillTimer(h, TIMER_DRAGDWELL);
        if (IsWindowVisible(h) || g_dlgOpen) return;
        if (!(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) return;
        POINT p; GetCursorPos(&p);
        RECT r; GetWindowRect(h, &r);
        if (!PtInRect(&r, p)) return;
        // 还在动 = 拖选/拖放路过而不是要往面板上放：续期，等真的停下来再判
        if (!DragIsStill()) {
            SetTimer(h, TIMER_DRAGDWELL, 100, NULL);
            return;
        }
        // I 形光标 = 文字拖选（编辑器/浏览器里选字），不是往面板里拖文件
        CURSORINFO ci;
        ZeroMemory(&ci, sizeof ci);
        ci.cbSize = sizeof ci;
        if (GetCursorInfo(&ci) && ci.hCursor == LoadCursorW(NULL, IDC_IBEAM)) return;
        // 就地显示但不抢前台（SW_SHOWNA：前台一抢，拖放源的拖动就断了），位置不动
        ShowPanel(SW_SHOWNA, FALSE);   // SW_SHOWNA：抢了前台拖放就断了
    }
}

static void OnDestroy(HWND h)
{
    // 窗口移动不置脏，销毁时仍须保存最后的矩形。心跳即将停止，失败时再试一次。
    SaveConfig();
    if (g_cfgDirty) SaveConfig();
    TrayRemove();
    CloseOleDrop(h);
    if (g_hookH) {
        PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
        WaitForSingleObject(g_hookH, 1000);
        CloseHandle(g_hookH);
        g_hookH = NULL;
    }
    UnregisterHotKey(h, HOTKEY_ID);
    DropAllIcons();
    ReleaseMemBuffer();   // 先释放可能选入绘制资源的离屏 DC
    ReleaseFonts();
    ReleaseThemeObjects();
    if (g_once) { CloseHandle(g_once); g_once = NULL; }   // 释放单实例互斥体
    g_hwnd = NULL;               // 收尾后的任何回调（定时器/钩子转发）都该变成空操作
    PostQuitMessage(0);
}

// 分发器：一屏读完，逻辑都在上面的处理函数里
static LRESULT CALLBACK WndProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    // 资源管理器重启会广播 TaskbarCreated：托盘图标已丢失，重建
    if (g_msgTaskbarCreated && (UINT)m == g_msgTaskbarCreated) {
        TrayAdd();
        return 0;
    }
    switch (m) {
    // 关机/注销：DefWindowProc 对 WM_ENDSESSION 不落盘——待写配置会随进程
    // 退出丢掉。先写后放行（QUERY 返回 TRUE=允许会话结束）
    case WM_ENDSESSION:      SaveConfig();
    case WM_QUERYENDSESSION:
                               return TRUE;
    case WM_CREATE:            OnCreate(h);                              return 0;
    case WM_SIZE:              OnSize(h, l);                             return 0;
    case WM_GETMINMAXINFO: {   MINMAXINFO *mm = (MINMAXINFO *)l;
                               mm->ptMinTrackSize.x = S_(260);
                               mm->ptMinTrackSize.y = S_(200);          return 0; }
    case WM_NCHITTEST:       { LRESULT ht = OnNcHitTest(h, l);
                               if (ht) return ht; }                    break;
    // 贴边停靠：拖动全程跟手不约束（用户想放哪放哪），松手才吸附停靠边并记忆位置
    case WM_ENTERSIZEMOVE:     g_dockDrag = FALSE;                       return 0;
    case WM_MOVING:
    case WM_SIZING:            g_dockDrag = TRUE;                        break;
    case WM_EXITSIZEMOVE:      SettleDocked();                           return 0;
    case WM_DPICHANGED:        OnDpiChanged(h, w, l);                    return 0;
    // 拔副屏/改分辨率/任务栏挪位：可见面板就地钳回工作区（唤醒路径也会钳，这里补上可见的那段）
    case WM_DISPLAYCHANGE:     if (IsWindowVisible(h)) ClampToWorkArea(); return 0;
    case WM_SETTINGCHANGE:     if (w == SPI_SETWORKAREA && IsWindowVisible(h)) ClampToWorkArea(); return 0;
    case WM_PAINT:             OnPaint(h);                               return 0;
    case WM_ERASEBKGND:                                                  return 1;
    case WM_MOUSEMOVE:         OnMouseMove(h, l);                        return 0;
    case WM_MOUSELEAVE:        OnMouseLeave();                           return 0;
    case WM_LBUTTONDOWN:       OnLButtonDown(h, l);                      return 0;
    case WM_LBUTTONUP:         if (OnLButtonUp())                        return 0;
                               break;
    case WM_CAPTURECHANGED:    OnCaptureLost();                          return 0;
    case WM_RBUTTONUP:         OnRButtonUp(l);                           return 0;
    case WM_APP_WHEEL:
    case WM_MOUSEWHEEL:        OnWheel(h, m, w, l);                      return 0;
    case WM_KEYDOWN:           if (!IsAutoRepeatLaunchKey(w, l)) OnKeyDown(w); return 0;
    case WM_CHAR:              OnChar(w);                                return 0;
    // 输入法：这行挡的是 IME 自己的候选/组字窗，不是按键——实测（tmp/ime2.ps1，中文
    // 布局 0x08040804 下打 zu）改前改后都是标题区 8.33% / 格子区 10.53%，字照常进过滤框。
    // 看起来像“把输入法挡在门外”，其实不是；要改先看 BACKLOG 里 R71 那条实测记录
    case WM_IME_SETCONTEXT:                                              return 0;
    case WM_CLOSE:             CloseToTray();                            return 0;
    // 菜单命令走一张表：托盘/标题栏菜单与外部 WM_COMMAND 共用，行为不可分叉
    case WM_COMMAND:           RunCommand(LOWORD(w));                    return 0;
    case WM_DROPFILES:         OnDropFiles(h, w);                        return 0;
    case WM_TIMER:             OnTimer(h, w);                            return 0;
    // 淡出途中面板仍“可见”（IsWindowVisible 为真）：这时热键是唤回不是再隐藏，
    // 按可见与否判断会把这一按吞掉——面板正在消失，用户感知“按了不显示”
    case WM_HOTKEY:            if (g_dlgOpen) return 0;               // 模态在开：见 RunModal 的 WM_QUIT 注
                               if (IsWindowVisible(h) && g_fadeDir >= 0) BeginHide(TRUE);
                               else ShowLauncher();                      return 0;
    // 托盘图标：左键单击显示面板，右键弹菜单
    case WM_TRAY:            { UINT ev = LOWORD(l);   // NOTIFYICON_VERSION_4：事件在 lParam 低字
                               if (ev == WM_LBUTTONUP || ev == WM_LBUTTONDBLCLK) ShowLauncher();
                               else if (ev == WM_RBUTTONUP || ev == WM_CONTEXTMENU) TrayShowMenu();
                                                                        return 0; }
    case WM_APP_WAKE:          ShowLauncher();                           return 0;
    case WM_APP_HOOKFAIL:      Notify(L"全局鼠标钩子安装失败：桌面双击/拖放唤醒不可用"
                                     L"（托盘与热键不受影响）");                     return 0;
    // 桌面双击唤醒候选：钩子只报时序，这里在 UI 线程确认落点确实是桌面再唤醒
    case WM_APP_WAKE_CAND:   { POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
                               if (!IsWindowVisible(h) && IsDesktopPoint(p)) ShowLauncher();
                                                                        return 0; }
    // 触边候选：钩子只报贴边，这里确认面板确实收着、没有模态挡着再停靠弹出
    case WM_APP_EDGEEWAKE:   { POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
                               if (!IsWindowVisible(h) && !g_dlgOpen && !g_menuOpen
                                   && !g_extDrag && g_dock) ShowDocked(p);
                                                                        return 0; }
    // 拖放唤醒：面板隐藏时拖动光标进入其静置区——先起静置计时，停住够久才弹回。
    // 一进入就弹会把"拖选文字"这类普通拖动也当成拖放（整块面板都是静置区，
    // 拖选路过就误唤醒）；静置判定让普通拖动路过不打扰，真拖文件来放才弹
    case WM_APP_DRAGWAKE:      if (!IsWindowVisible(h) && !g_dlgOpen)
                                   SetTimer(h, TIMER_DRAGDWELL, DRAG_WAKE_DWELL_MS, NULL);
                                                                        return 0;
    case WM_APP_PRELOAD:       {
        // 静默驻留时预热图标：首帧不必等 48 项 × ~5ms 的 Shell 提取（~400ms）。
        // 逐条 PostMessage 而非后台线程：提取结果不跨线程共享，无竞态；
        // 消息在空闲时才派发，用户真唤醒时绘制照旧优先
        int i = (int)w;
        if (i < g_nItems) {
            EnsureIcon(i);
            PostMessageW(h, WM_APP_PRELOAD, i + 1, 0);
        } else TrimWS();       // 预完毕回落工作集：预热不该变成常驻开销
                                                                        return 0; }
    case WM_DESTROY:           OnDestroy(h);                             return 0;
    default:                                                             break;
    }
    return DefWindowProcW(h, m, w, l);
}
// ---------------------------------------------------------------- 崩溃取证
// buildclaunch.bat 的 /MAP 产出 claunch.map（RVA→符号）就是为这里服务的：未处理异常
// 时把指令指针的 RVA 写进 exe 同目录的 claunch_crash.txt，拿 RVA 对 map 一查
// 即得崩溃点函数——单文件工具没有调试器，这是唯一的取证据手段。
// 处理器里只用最朴素的 WinAPI（防二次崩溃），写完交还系统按默认路径终止
// 崩溃处理器里只用栈上的手写拼装：不调 CRT 的格式化（那是整条 printf 链，
// 也是二次崩溃的来源），也不分配
static int PutA(char *d, const char *s)
{
    int n = 0;
    while (s[n]) { d[n] = s[n]; n++; }
    return n;
}

static int HexA(char *d, unsigned long long v, int width)
{
    static const char dig[] = "0123456789ABCDEF";
    char tmp[16];
    int n = 0;
    do { tmp[n++] = dig[v & 15]; v >>= 4; } while (v);
    int w = n > width ? n : width;
    for (int i = 0; i < w; i++) d[i] = (i < w - n) ? '0' : tmp[w - 1 - i];
    return w;
}

static LONG WINAPI CrashFilter(EXCEPTION_POINTERS *ep)
{
    WCHAR path[MAX_PATH];
    SelfPath(path, ACNT(path));
    WCHAR *slash = wrchr_(path, L'\\');
    if (slash) slash[1] = 0;
    wcat(path, ACNT(path), L"claunch_crash.txt");
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD_PTR rva = (DWORD_PTR)ep->ContextRecord->Rip -
                        (DWORD_PTR)GetModuleHandleW(NULL);
        char buf[96];
        int n = 0;
        n += PutA(buf + n, "code=0x");
        n += HexA(buf + n, (unsigned long long)ep->ExceptionRecord->ExceptionCode, 8);
        n += PutA(buf + n, " rva=0x");
        n += HexA(buf + n, (unsigned long long)rva, 0);
        n += PutA(buf + n, "\r\n");
        DWORD w = 0;
        WriteFile(f, buf, (DWORD)n, &w, NULL);
        CloseHandle(f);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

// ---------------------------------------------------------------- 程序入口
static BOOL CALLBACK FindLauncherCb(HWND h, LPARAM lp)
{
    WCHAR cls[64];
    if (!GetClassNameW(h, cls, ACNT(cls)) || wcmp_(cls, APP_CLASS)) return TRUE;
    *(HWND *)lp = h;
    return FALSE;
}

static HWND FindLauncherWindow(void)
{
    HWND hit = NULL;
    EnumWindows(FindLauncherCb, (LPARAM)&hit);
    return hit;
}

// 两个窗口类（主窗/对话框）注册参数完全相同，收拢一处
static ATOM RegClass(const WCHAR *name, WNDPROC proc)
{
    WNDCLASSEXW wc;
    ZeroMemory(&wc, sizeof wc);
    wc.cbSize = sizeof wc;
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = proc;
    wc.hInstance = g_inst;
    wc.hCursor = LoadCursorW(NULL, IDC_ARROW);
    wc.hbrBackground = NULL;
    wc.lpszClassName = name;
    return RegisterClassExW(&wc);
}

// 已有实例接到唤醒：把前台权转给它再发消息（否则它起来也是后台窗口）。
// 启动路径有两处判定要转唤醒，这里只写一遍
static BOOL WakeExistingInstance(void)
{
    HWND exist = FindLauncherWindow();
    if (!exist) return FALSE;
    AllowSetForegroundWindow(ASFW_ANY);          // 本进程握有前台权，转给已有实例
    PostMessageW(exist, WM_APP_WAKE, 0, 0);      // 已有实例：转唤醒
    return TRUE;
}

static int AppMain(HINSTANCE inst)
{
    g_inst = inst;

    // 单实例权威判定：命名互斥体（窗口类检查有 race——同时启动互查不到对方
    // 的窗会双开）。内核保证原子、进程被杀自动释放；Local\ 每会话一个
    g_once = CreateMutexW(NULL, TRUE, L"claunch_single_instance");
    if (g_once && GetLastError() == ERROR_ALREADY_EXISTS) {
        WakeExistingInstance();
        CloseHandle(g_once);
        g_once = NULL;
        return 0;
    }

    // 兜底：手上没被抢的互斥体，但已有窗（无互斥体的旧版本进程）——不能再起一份
    if (WakeExistingInstance()) return 0;

    // 两个导出都取自 user32；取不到模块（不可能发生）则指针留空——
    // 下游全有 NULL 路径（DPI 走默认、图标链跳过 PrivateExtractIconsW）
    HMODULE u32 = GetModuleHandleW(L"user32.dll");
    if (u32) {
        pSetDpi = (PFN_SetProcDpiCtx)
            GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (pSetDpi) pSetDpi((HANDLE)-4);   // PerMonitorV2
        pExtractIcons = (PFN_PrivateExtractIconsW)
            GetProcAddress(u32, "PrivateExtractIconsW");
    }

    HDC scr = GetDC(NULL);
    g_dpi = GetDeviceCaps(scr, LOGPIXELSX);
    ReleaseDC(NULL, scr);

    SetUnhandledExceptionFilter(CrashFilter);   // 崩溃取证：先于一切业务初始化装上

    IniPath();
    ScaleMetrics();
    LoadConfig();
    LoadWall();        // 壁纸解码失败不拦启动：面板退回主题底色，设置页里还能重选
    InitAutostart();   // 开机自启状态以注册表为准（托盘菜单勾选用）；路径过期则自愈重写
    g_clipFmt = RegisterClipboardFormatW(L"ClaunchItem");   // 私有剪贴板格式；失败则 Ctrl+V 只认纯文本

    RegClass(APP_CLASS, WndProc);
    RegClass(DLG_CLASS, DlgProc);   // 对话框类只注册一次（原在 RunDialog 里反复注册）
    RegClass(CAP_CLASS, CapProc);

    g_hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_LAYERED, APP_CLASS, APPNAME, WS_POPUP,
        g_savedX, g_savedY, g_savedW, g_savedH, NULL, NULL, inst, NULL);
    if (!g_hwnd) return 1;

    // 主窗没有输入框：断开 IME——否则窗口一拿焦点，整条输入法链
    // （~30MB）就被拉进进程。属性对话框保持默认 IME，中文输入不受影响
    ImmAssociateContext(g_hwnd, NULL);

    // OLE 拖放刻意不在此初始化（见 InitOleDrop 注释）：静默驻托盘时注册
    // 拖放目标毫无意义，而 OleInitialize 一次性烫入 ~16MB COM 基础设施

    ClampToWorkArea();
    // 静默启动是唯一行为：直接进托盘，停掉移出检测心跳（不可见窗口用不到，
    // 唤醒时 ShowLauncher 重启）；失效清理延到首次唤醒（托盘就绪不等磁盘）
    g_needPrune = TRUE;
    ShowWindow(g_hwnd, SW_HIDE);
    // 图标预热从静默驻留开始：把首次唤醒的 Shell 提取开销提前到用户看不见的时候
    PostMessageW(g_hwnd, WM_APP_PRELOAD, 0, 0);
    KillTimer(g_hwnd, TIMER_HIDE);
    TrimWS();                          // 托盘就绪即回落低位工作集（软调入按需，无感）

    MSG msg;
    int result;
    while ((result = GetMessageW(&msg, NULL, 0, 0)) > 0) {
        // 设置页是非模态的：Tab/方向键导航与 Esc 关闭交给 IsDialogMessage
        if (g_set.hwnd && IsWindow(g_set.hwnd) && IsDialogMessageW(g_set.hwnd, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return result < 0 ? 1 : (int)msg.wParam;
}


// ---------------------------------------------------------------- 无 CRT 入口
// CLAUNCH_NOCRT：不链 CRT（libcmt/ucrt）的入口自举。开关在构建命令行里
// 由 /D CLAUNCH_NOCRT + /NODEFAULTLIB + /ENTRY:wWinMainCRTStartup 打开（见 build.ps1）。
// 少掉的正是 CRT 的启动开销（空 GUI 程序的地板就有 102KB）
#ifndef CLAUNCH_NOCRT
// 链回 CRT 时的入口壳子：CRT 启动后调 wWinMain，我们只做 AppMain 的转发
int WINAPI wWinMain(HINSTANCE a, HINSTANCE b, LPWSTR c, int d)
{
    UNREF(b); UNREF(c); UNREF(d);
    return AppMain(a);
}
#endif

#ifdef CLAUNCH_NOCRT

// /GS 安全 cookie：uCRT 的存储与初始化都不在，自己来。熵用时间戳与栈地址
// 抖动——比 uCRT 的多源熵弱，但比没有强得多
uintptr_t __security_cookie = 0x00002B992DDFA232ULL;

void __cdecl __security_init_cookie(void)   // 签名与 vcruntime.h 一致
{
    uintptr_t c = (uintptr_t)GetTickCount64();
    c ^= (uintptr_t)&c;
    c ^= c >> 32;
    if (c < 0x1000) c |= 0x1000;             // 太小等于没有
    __security_cookie = c;
}

__declspec(noinline) void __security_check_cookie(uintptr_t cookie)
{
    if (cookie != __security_cookie) __fastfail(FAST_FAIL_STACK_COOKIE_CHECK_FAILURE);
}

__declspec(noreturn) void __report_rangecheckfailure(void)
{
    __fastfail(FAST_FAIL_RANGE_CHECK_FAILURE);
}

// __chkstk 与 __GSHandlerCheck 是编译器/汇编侧的桩，见 chkstk.asm

// 入口：没有 CRT，自己取模块句柄；跑完直接 ExitProcess。
// 注意 __security_init_cookie 必须在任何带 cookie 的函数之前跑
void __stdcall wWinMainCRTStartup(void)
{
    __security_init_cookie();
    g_inst = GetModuleHandleW(NULL);
    ExitProcess((UINT)AppMain(g_inst));
}

#endif // CLAUNCH_NOCRT

