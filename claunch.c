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
// LINE_MAX/LINE_BYTES 见下方 SZ_* 容量派生出（要按字段声明算最坏转义后的行长）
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

// 标题栏按钮编码（同 g_hoverBtn / g_pressBtn）：1=钉住 2=关闭 3=设置
#define BTN_PIN         1
#define BTN_CLOSE       2
#define BTN_SET         3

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
#define SET_ROWS            8        // 设置页行数：CreateSettingsPage 与页高必须同步

#define DLG_OK          1
#define DLG_CANCEL      2
#define DLG_RESET       3        // 「恢复默认」：只有带颜色字段的框（外观设置）才建
#define DLG_BROWSE      100      // 浏览按钮：100 + 字段序号
#define ID_EDIT_BASE    1000     // 输入框：1000 + 字段序号
// 注意：输入框与浏览按钮的 ID 段必须分开。输入框会发 EN_* 通知，
// 若与浏览按钮 ID 相同，打开对话框的瞬间就会被当成“点击浏览”而弹出文件选择框。

// 配色（暗色·分层卡片）：背景 deepest，侧栏次之，格子是浮起的小卡片。
// 边框压成低对比细线（只在空格/卡片/分隔处出现），常规格子靠底色差+圆角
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
    COLORREF panel;    // 卡片/对话框底
    COLORREF shadow;   // 卡片假阴影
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

static const Palette kPaletteLight = {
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
static BOOL    g_gridLines = TRUE;  // 格子线条/卡片底：关掉后只留图标与文字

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
#define C_SHADOW    (g_pal.shadow)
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

typedef struct { WCHAR name[48]; } Group;

// 字段宽度只在 Item/Group 里声明一次，其余全部派生。R112 把它提到所有使用者之前：
// ClipItem（剪贴板载荷，在 L311）、快照的三处布局算式（算长/写/读）、行缓冲都靠它。
// 本来就该如此：写死 48/192/96 的第二份副本不会报错，只会默默截断。
#define SZ_ITEM_NAME  ((int)sizeof(((Item *)0)->name))
#define SZ_ITEM_PATH  ((int)sizeof(((Item *)0)->path))
#define SZ_ITEM_ARGS  ((int)sizeof(((Item *)0)->args))
#define SZ_ITEM_TIP   ((int)sizeof(((Item *)0)->tip))
#define SZ_GROUP_NAME ((int)sizeof(((Group *)0)->name))

// UndoPush 的快照布局按字节宽硬编码（name=96 / args=384 / tip=192 / 组名=96）：
// 字段改尺寸这里先炸，别等撤销恢复时静默错位
_Static_assert(sizeof(((Item *)0)->name) == 96 && sizeof(((Item *)0)->args) == 384 &&
               sizeof(((Item *)0)->tip) == 192 && sizeof(((Group *)0)->name) == 96,
               "Item/Group 字段尺寸与 UndoPush 快照布局不一致，需同步快照序列化");

// 剪贴板条目：只含可序列化的文本字段。组号不复制——粘到哪格就入哪组；
// icon/ownIcon/iconTried 是运行期字段，不进剪贴板。
// 四个宽度取自 Item 自己的声明（SZ_* 宏从 Item 派生）：写死 48/192/96 是同一个宽度的
// 第二份副本，Item 一改宽这里就默默截断——复制→粘贴丢字符，谁也不报错。
typedef struct {
    WCHAR name[SZ_ITEM_NAME];
    WCHAR path[SZ_ITEM_PATH];
    WCHAR args[SZ_ITEM_ARGS];
    WCHAR tip[SZ_ITEM_TIP];
} ClipItem;

static Item  g_items[MAX_ITEMS];
static int   g_nItems = 0;
static Group g_groups[MAX_GROUPS];
static int  g_nGroups = 0;

// 当前视图：当前分组条目的全局下标（按序）。条目增删移/换组/切组才失效重建，
// 之后 ViewCount/ItemAtView 都是 O(1) 读表——绘制、悬停、滚轮每帧都走这条路。
static int  g_viewIdx[MAX_ITEMS];
static int  g_viewN = 0;
static int  g_viewEnd = 0;   // 最后一个非空格的后一位：滚动/键盘末界（尾部空格只是落点槽位，不撑范围）
static BOOL g_viewValid = FALSE;

// ---------------------------------------------------------------- 状态
static HINSTANCE g_inst;
static HANDLE    g_once;        // 单实例互斥体：进程生命周期持有，OnDestroy 收
static HWND      g_hwnd;
static int       g_dpi = 96;

static HFONT  g_font, g_fontT;
static HFONT  g_fontIcon;   // 标题栏齿轮字形（Segoe MDL2 Assets；缺失时退回几何绘制）
static HBRUSH g_brBG, g_brSide, g_brCell, g_brCellHi, g_brLine, g_brAccent, g_brAccel, g_brPanel;
static HBRUSH g_brShadow, g_brSideSel;   // 卡片假阴影 / 选中分组胶囊底
static HPEN   g_penLine;              // 格子/卡片边框（1px C_LINE）
static HPEN   g_penAccent;            // 格子悬停/拖动焦点环（1px C_ACCENT）
static HPEN   g_penGlyphW, g_penDimW; // 齿轮环线：悬停亮 / 常态暗（S_(2) 粗）
// 标题栏按钮的图形对象（缓存，见 MakeGdiObjects）：钉住三态填色 +
// 字形提亮 + 两枚按下底。字形全部走填充（多边形/椭圆），不用 pen
static HBRUSH g_brPinOff, g_brPinOn, g_brGlyph, g_brBtnPress, g_brClose, g_brClosePr;
static HBRUSH g_brWhite;              // 强调底上的白色元素（开关旋钮/按键文字底）
static int    g_cw, g_ch;
static HDC    g_memDC;          // 离屏缓冲：WM_SIZE 重建，WM_PAINT 画进去再整体上屏
static HBITMAP g_memBmp;
static BOOL   g_memFresh;       // 缓冲重建后第一帧必须整窗重画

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
static WCHAR g_filter[24];   // 名称搜索过滤词（瞬态，不持久化）：非空时视图只保留名称含它的条目
static int  g_scroll = 0;       // 格子区滚动（像素）：布局权威值，命中/绘制直读
static int  g_scrollTo = 0;     // 滚动缓动终点：滚轮/翻页改它，TIMER_SCROLL 每拍收敛 g_scroll
static int  g_grpScroll = 0;    // 侧栏滚动（像素）
static int  g_scrollMemo[MAX_GROUPS];   // 每个分组各自的格子滚动位：切组时保存/恢复

static int  g_hoverCell = -1, g_hoverGroup = -1, g_hoverBtn = 0; // btn: 1 钉 2 关 3 设置
static WCHAR g_hoverText[80];
static BOOL  g_cardOn = FALSE;  // 悬停小卡片可见（悬停格子/分组时浮在其上方）
static RECT  g_cardRect;        // 卡片区域：悬停目标变化时重算，绘制只读
static WCHAR g_cardText[80];    // 卡片文字：程序名/组名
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
static BOOL g_oleOk;            // 当前 OLE 拖放的数据有可收格式（DragEnter 定，整场有效）
static DWORD g_oleAllow;        // 拖放源允许的效果集合（DragEnter 入参 *ef，整场有效）
static int  g_oleAutoDir;       // 拖放自动滚动方向（-1 上 +1 下，0 停）
static POINT g_oleAutoPt;       // 自动滚动期间复算落点的最后光标（屏幕坐标）
// 内部拖动（格子排序 / 分组重排）的边缘自动滚动：与 OLE 拖放共用 TIMER_DRAGSCROLL。
// 没有它，拖到第 8 行之外就只能松手重来——20 个分组时最后几组永远拖不到顶上
static int  g_dragAutoDir;      // -1 上 +1 下，0 停
static int  g_dragAutoSide;     // 1 = 侧栏分组列表（g_grpScroll），0 = 格子区（g_scroll）
static POINT g_dragAutoPt;      // 最后光标（客户端坐标）：滚动后按它复算落点
static BOOL g_dropOn;           // IDropTarget 已注册主窗（销毁时 Revoke）
static BOOL g_oleInit;          // OleInitialize 已成功（销毁时配对 Uninitialize）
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

// 托盘
static HICON g_trayIcon = NULL;
static int   g_traySz = 0;      // 图标的绘制尺寸：DPI 变化时比对，变了才重建
static UINT  g_msgTaskbarCreated = 0;
static NOTIFYICONDATAW g_nid;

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
static void UndoPush(void);   // MoveGroup 在定义之前用（分组重排也要能 Ctrl+Z）
static void ClampToWorkArea(void);
static void MoveToPoint(POINT pt);
static void BeginHide(BOOL force);
static RECT FitRectToWorkArea(RECT wa, int x, int y, int w, int h);   // ShowDocked 在定义之前用
static void ReleaseMemBuffer(void);   // 双缓冲释放：隐藏即放，唤醒首绘重建
static void InitOleDrop(HWND h);   // 延迟到首次唤醒（见定义处注释：静默态不付 COM 的钱）
static void HotkeyName(WCHAR *out, int cch);   // 唤醒快捷键的可读名（定义在 OnCreate 区）
static void ModsName(WCHAR *out, int cch, UINT mods);   // 仅修饰键部分（捕获框预览用）
static BOOL ApplyHotkey(HWND h);                  // 注册/更换唤醒快捷键（先撤后注）
static void TrayBalloon(const WCHAR *text);       // 一次性气球提示（定义在托盘区）
static void HotkeyRetry(void);                    // 热键失效时补注册（定义在 ShowLauncher 前）
static void SaveConfig(void);
static void Notify(const WCHAR *text);              // 回执唯一通道：面板可见闪标题栏/隐藏走气球（UndoCmd 在它定义前用）
static void NotifyFmt(const WCHAR *fmt, ...);        // 同上，要带数字时用（容量上限）
static int RowPitch(void);                          // UpdateCell 要拿它对齐滚位，定义在后面
static void AlignScrolls(void);                     // 同上：滚位（含切组备忘）一次性对齐到行边界
static BOOL FlashActive(void);                      // 反馈是否仍在屏（心跳判断过期用）
static void InvalidateTitle(void);
static void InvalidateSidebar(void);
static void InvalidateCell(int vi);
static int  Rows(void);
static int  DefaultGroup(void);
static int  TargetGroup(void);
static void UpdateBtnRects(void);
static BOOL  UpdateHoverText(void);
static void RefreshCard(void);
static void RefreshHoverView(void);   // 视图变了：悬停文字与卡片一起重算
static void ClearFilter(void);    // 撤销恢复时清瞬态过滤（定义在过滤区）
static void UpdateTrayTip(void);
static BOOL RunDialog(HWND owner, const WCHAR *title, void *fields, int n);
static void ShowSettingsDialog(void);         // 设置页：标题栏齿轮与托盘「设置...」共用
static void CloseSettings(void);              // 主面板收起/退出时一并关设置页
static void RefreshSettings(void);            // 外部改动状态后刷新设置页控件（缩放/主题落地也走它）
static void SetThemePreset(int preset);
static void ShowAppearanceDialog(HWND owner);  // owner 分层：设置页里再开也不能启用主窗
static void ToggleAutostart(void);
static BOOL QueryAutostart(WCHAR *pathOut, int cch);
static BOOL RunHotkeyCapture(HWND owner, UINT *mods, UINT *vk);
static void ApplyTheme(void);        // 设置落地要重建整套 GDI（定义在资源节）

// 条目/分组数据变化后的统一收尾：悬停文字重算、卡片重锚、整窗重绘、落盘。
// 所有数据变更路径共用这一套收尾，新增写数据的路径也必须走它（定义在条目与分组段）
static void SyncAndSave(void);
// 退出：先落盘再销毁主窗（定义在程序入口段，菜单的“退出”是唯一调用方）
static void ExitApp(void);

// ---------------------------------------------------------------- 工具
// DPI 缩放：96 为基准、四舍五入（与 MulDiv 同语义，正数域逐值等价）。
// 原实现走 MulDiv——一次 kernel32 调用约 30 周期，而 PaintGrid 每格要问 5 次；
// 换成整数算式后 /96 被编译器折成乘移，调用点直接进寄存器
#define S_(v) (((v) * g_dpi + 48) / 96)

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
#define DLG_LABEL_W  S_(100)  // 标签列宽：属性框与设置页共用
// 设置页的顶部内边距比模态框深：模态框只有 1-2 行，10px 才不显空；设置页 8 行
// （SET_ROWS），10px 会让首行顶在标题栏上。shortcut: 两个值不统一，
// 哪天把两页并排看了觉得别扭再合成一个
#define SET_PAD_TOP  S_(16)   // 标题栏下到首行（设置页）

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

// 定长拼接：剩余空间内追加，永不越界
static void wcat(WCHAR *d, int cch, const WCHAR *s)
{
    int n = 0;
    while (n < cch - 1 && d[n]) n++;
    int k = n;
    while (k < cch - 1 && *s) d[k++] = *s++;
    if (k == cch - 1 && *s && k > n && d[k - 1] >= 0xD800 && d[k - 1] <= 0xDBFF) k--;   // 同上：不切代理对
    d[k] = 0;
}

// 按 '|' 切一刀：NUL 掉分隔符、返回后半段（无分隔符返回 NULL）。两个调用族共用：
// 设置页文案「主文案|右侧提示」，配置行 I(n)_名称|路径|组|参数|提示 的字段游走
static WCHAR *SplitField(WCHAR *s)
{
    WCHAR *b = wchr_(s, L'|');
    if (!b) return NULL;
    *b = 0;
    return b + 1;
}

// 大小写不敏感的整串比较，只折叠 ASCII。替代 _wcsicmp——后者走 locale 表
//（nlsdata/lcidtoname 一整条链，几十 KB），而这里的用途只有扩展名比对
// ASCII 大写转小写（只用于比较/匹配）：三个比较器同款，免得三份字符表各自腐烂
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
static const struct { WCHAR ch; WCHAR code[4]; } kEsc[] = {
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

// 大小写不敏感子串查找（ASCII 折叠大小写，CJK 原样比较。不引 shlwapi 的
// StrStrIW——少一个 DLL 依赖，且名称≤47 字符，O(n*m) 可忽略）。返回命中
// 位置，-1 未中
static int FindTextI(const WCHAR *hay, const WCHAR *needle)
{
    if (!needle[0]) return 0;
    for (const WCHAR *p = hay; *p; p++) {
        const WCHAR *a = p, *b = needle;
        while (*b) {
            if (LowW(*a) != LowW(*b)) break;
            a++; b++;
        }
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
// 常用字拼音首字母表（人工维护，~1800 常用字；生僻字不收录=不参与匹配，
// 多音字取最常用读法）。启动建一次 O(1) 映射，搜索零开销、不连输入法
static const WCHAR *PINYIN_GROUPS[26] = {
    L"啊阿哀挨矮蔼爱碍安氨俺岸按案暗昂",                                        // a
    L"八巴扒吧疤拔把靶坝爸罢白百柏摆败拜斑般班颁搬板版办半伴扮拌瓣帮绑榜膀傍包胞雹饱宝保堡报抱暴杯卑悲碑北贝备背倍被辈奔本笨崩绷逼鼻比彼笔鄙币必毕闭辟避臂边编鞭扁便变遍辨辩标彪表别宾滨兵冰丙柄饼并病拨波玻剥播伯驳勃博搏薄补捕不布步部", // b
    L"擦猜才材财裁采彩踩菜参餐残蚕惨灿苍舱藏操草册侧测策层蹭叉差插茶查察岔拆柴缠产铲颤长场常偿厂敞畅唱抄超朝潮吵炒车扯撤尘沉陈趁称撑成呈城诚承乘程惩吃池迟持匙尺齿耻翅赤充冲虫崇重抽仇愁绸稠筹丑臭出初厨除础储处触川穿传船串疮窗床闯创吹炊垂锤春纯蠢戳词慈磁此次刺从丛粗醋促窜催脆翠村存寸错彻", // c
    L"搭达答打大呆歹代带待怠袋戴贷单担丹胆旦但诞弹淡蛋当挡党荡档刀导岛倒蹈到悼盗道稻得德的灯登等凳低堤滴敌笛底抵地帝弟递第颠典点电店垫殿雕吊钓调爹跌叠蝶丁叮盯钉顶订定丢东冬懂动冻栋洞都斗抖陡豆逗督毒读独堵赌杜肚度渡端短段断缎堆队对吨蹲盾顿多夺朵躲舵堕", // d
    L"鹅蛾额恩儿而耳尔饵二",                                                     // e
    L"发罚伐乏阀法帆番翻凡烦繁反返犯泛饭范贩访纺放飞非菲肥废沸费分纷芬坟粉份奋愤粪丰风封疯峰锋蜂逢缝凤奉佛否夫肤孵伏扶服浮符幅福辐抚辅腐父付妇负附复副赋傅富腹覆", // f
    L"该改盖概干甘杆肝赶敢感冈刚钢纲缸岗港杠高糕搞稿告哥胳鸽割歌阁格隔个各给根跟更工弓公功攻供宫恭共贡勾沟钩构购够估姑孤菇古谷股骨鼓固故顾瓜刮挂乖拐怪关观官冠馆管贯惯灌罐光广归龟规硅鬼贵滚棍锅国果过", // g
    L"哈孩海害含寒喊汉汗旱撼憾号毫豪好浩喝禾合何和河核盒贺黑恨横衡恒轰哄烘红洪虹猴吼后厚候乎呼忽狐胡壶湖糊虎互护花华哗滑化划画话怀淮坏欢环缓换唤患荒慌皇黄煌晃谎灰恢挥辉回毁悔汇会绘贿惠慧昏婚浑魂混豁活火伙或货祸很", // h
    L"",                                                                         // i
    L"击机肌鸡积基绩激及吉级即极急疾集籍几己脊计记既济继寂寄加夹佳家嘉甲假价驾架嫁歼坚尖间肩艰兼监检减剪简见件建剑健舰渐践鉴键箭江姜将浆僵疆讲奖匠降酱交郊娇骄胶椒焦角饺脚搅缴叫轿较教阶皆揭接街节杰洁结捷截竭界借届金津紧锦仅尽进近劲晶精经井警净竞竟敬境静镜纠究揪九久酒旧救就舅居局举句巨拒具俱剧惧距聚卷倦决绝觉掘崛军均君俊解辑", // j
    L"开凯慨刊堪砍看康慷扛抗炕考烤靠科棵颗壳咳可渴克刻客课肯垦恳坑空孔恐惧控口叩扣苦库裤酷夸垮挎跨块快宽款狂框况矿亏葵愧溃昆捆困扩阔",           // k
    L"拉啦蜡腊辣来莱赖蓝篮拦栏兰懒烂滥郎狼廊朗浪捞劳牢老涝雷磊蕾累泪类冷厘离梨犁璃理里礼李力历厉立利励例隶粒帘连怜莲联廉镰脸恋练炼良凉梁粮两亮谅辆量撩聊辽疗料列劣烈猎裂邻林临淋琳鳞凛吝灵玲凌铃零龄领岭令溜刘流留浏览柳六龙笼聋楼搂漏露芦炉鲁陆录鹿路驴旅履律虑率绿卵乱掠略抡轮伦论罗萝螺裸落洛骆了", // l
    L"妈抹麻马码骂吗买迈麦卖脉蛮慢漫蔓忙芒盲莽猫毛矛冒贸帽貌么没玫枚眉梅媒煤霉每美门闷们萌蒙盟猛梦弥谜迷米秘蜜密眠绵棉免勉面苗描秒妙庙灭民敏名明鸣命谋模膜摩磨蘑魔末莫墨默亩母墓幕慕木目牧", // m
    L"拿哪内那纳奶耐南男难囊挠脑闹呢嫩能尼泥你拟匿腻年念娘酿鸟尿捏您宁凝牛扭纽农浓弄奴努怒女暖挪诺哦", // n
    L"哦欧鸥",                                                                   // o
    L"怕趴拍排牌派攀盘判叛乓乒胖抛炮袍跑泡陪培赔佩配喷盆朋棚蓬鹏捧碰批披劈皮疲匹屁偏篇骗飘漂瓶品聘平评苹凭屏泼婆破迫魄仆扑铺葡朴普谱",           // p
    L"七妻栖期欺漆齐骑棋旗企乞岂启起气弃汽迄掐恰洽千迁牵铅谦签前钱潜浅遣欠枪呛腔强抢敲桥侨巧切窃亲侵秦勤青轻倾清蜻情晴顷请庆穷丘秋求球区曲驱屈趋取娶去趣圈全权泉拳犬劝缺确却雀群擎器", // q
    L"然燃染攘让饶扰热人仁忍刃认任扔仍日绒荣容融柔肉如儒乳辱入软锐瑞闰润若弱",   // r
    L"撒萨塞赛三伞散桑丧扫嫂色森杀沙纱傻厦筛晒山删闪陕扇善伤商赏上尚捎烧少绍哨蛇舍设社射申伸身深神沈审婶肾甚渗生升声绳圣胜盛剩尸失师诗湿十石时识实拾食蚀史使驶始士氏世市示事侍势视试饰室是适逝释收手守首寿兽受瘦书梳舒疏输蔬熟属鼠数树竖帅双谁水税睡顺瞬说硕丝司私思死肆四寺似饲松耸送诵搜艘苏俗诉肃素速宿塑酸算虽随岁穗孙损笋缩所索锁术", // s
    L"他她它塔踏胎台抬太态泰贪摊滩坛谈痰坦毯叹探炭汤塘堂唐糖躺烫趟掏涛桃逃淘陶讨套特疼腾梯踢提题体剃替天添田甜填挑条跳贴铁帖厅听亭庭停挺通同桐铜童统桶痛头投透秃突图途徒涂土吐兔团推腿退吞屯托拖脱驼妥椭", // t
    L"",                                                                         // u
    L"",                                                                         // v
    L"挖娃瓦袜外弯湾完玩顽挽晚碗万王网往忘旺望危威微为围违唯维伟伪尾纬委卫未位味谓喂温文纹闻稳问翁涡窝我卧握乌污屋无吴五午武伍舞务物误悟",       // w
    L"西吸希析息牺牲悉惜稀溪锡袭席洗系细虾瞎峡狭霞下夏嫌显险现献县线限相香箱乡湘详祥翔享响想向巷象像项削消宵萧硝销小晓校效些歇协邪斜胁写泄卸屑蟹谢心芯信兴星腥刑行形型醒杏姓幸性凶兄胸雄熊休修羞朽秀袖绣锈虚须许序叙绪续宣悬旋选穴学雪血寻巡询循训讯迅新携", // x
    L"压呀押鸦牙芽哑雅亚咽烟淹延严言岩沿盐颜衍掩眼宴艳焰验央秧扬羊阳杨洋养氧痒样妖腰邀摇遥咬药要爷也冶野页叶夜液一衣医依仪宜移遗疑乙已以蚁倚椅义亿忆艺议亦异役译易疫益谊意毅翼因阴音吟银引隐印应英樱鹰迎赢影映拥佣庸永泳勇涌用优忧悠尤由犹油游友有又右幼诱于余鱼娱渔愉逾喻御遇郁育狱浴预域誉愈邮与运云远乐", // y
    L"杂灾栽宰载再在咱攒暂赞脏葬遭糟凿枣早藻皂灶责择泽贼怎增扎渣闸眨诈摘宅窄债寨沾粘盏斩展崭占战站张章涨掌丈帐账障招着找召赵照罩遮折哲者这浙针侦珍真诊枕阵振镇蒸争征挣睁整正证政症之支枝知织脂汁直值职植止只旨址纸指志制治质秩智置中忠终钟肿众种仲周洲州粥轴肘皱骤朱珠株诸竹烛逐主煮嘱住助注贮驻柱祝筑铸抓爪专砖转赚庄桩装壮状撞追准捉拙卓桌浊姿资滋子紫自字宗综棕踪总纵走奏揍租足族阻组祖钻醉最罪尊遵昨左佐作坐座做", // z
};

static unsigned char g_pyMap[0x9FA5 - 0x4E00 + 1];   // 0=无读音，否则 'a'..'z'

static void PyMapInit(void)
{
    for (int l = 0; l < 26; l++)
        for (const WCHAR *p = PINYIN_GROUPS[l]; *p; p++) {
            unsigned c = *p;
            if (c >= 0x4E00 && c <= 0x9FA5 && !g_pyMap[c - 0x4E00])
                g_pyMap[c - 0x4E00] = (unsigned char)('a' + l);
        }
}

static unsigned char PyInitial(WCHAR c)
{
    static BOOL ready = FALSE;
    if (!ready) { PyMapInit(); ready = TRUE; }
    return (c >= 0x4E00 && c <= 0x9FA5) ? g_pyMap[c - 0x4E00] : 0;
}

// 名字的拼音首字母序列：ASCII 原样小写、CJK 查首字母表、其余（符号）跳过。
// “记事本”→jsb、“HP Support Assistant”→hpsupportassistant
static int NameInitials(const WCHAR *name, WCHAR *out, int cch)
{
    int n = 0;
    for (const WCHAR *p = name; *p && n < cch - 1; p++) {
        WCHAR c = *p;
        if (c >= L'A' && c <= L'Z') c += 32;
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

// 搜索打分：前缀 4 > 词首 3 > 名内子串 2 > 拼音首字母 3/2 > 路径子串 1 > 0。
// 词首 = 词分隔符（空格/括号/点/横线/中点…）之后——"HP Support Assistant"
// 输 hp、sa 均为词首；CJK 无词边界，按子串计分
static int MatchScore(const WCHAR *name, const WCHAR *path, const WCHAR *q)
{
    int pos = FindTextI(name, q);
    if (pos >= 0) {
        if (pos == 0) return 4;
        if (IsSepW(name[pos - 1])) return 3;
        return 2;
    }
    // 拼音首字母命中（jsb → 记事本），计分并入词首/子串档
    WCHAR ini[64];
    if (NameInitials(name, ini, ACNT(ini))) {
        int pp = FindTextI(ini, q);
        if (pp == 0) return 3;
        if (pp > 0) return 2;
    }
    return (path[0] && FindTextI(path, q) >= 0) ? 1 : 0;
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
    for (int i = 0; i < MAX_GROUPS; i++) g_scrollMemo[i] = g_scrollMemo[i] / p * p;
}

static int Rows(void)
{
    int r = (g_ch - g_titleH + g_gap) / RowPitch();
    return r < 1 ? 1 : r;
}

// 第 col 列的左缘：格子等宽，余数摊进前 g_gapR 个间隙（每隙 +1px）。
// 横向坐标的唯一来源——绘制/命中/卡片锚点全走这里，不会各算一套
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

// 视图缓存失效：条目增/删/移/换组、切组、删组后调用
static void ViewDirty(void)
{
    g_viewValid = FALSE;
}

static void ViewRebuild(void)
{
    g_viewN = 0;
    if (g_filter[0]) {
        // 搜索模式：跨全部分组的极速匹配，按相关度排序（前缀>词首>子串>路径，
        // 同分保持配置顺序）。≤128 条插入排序，键入速率下零感知
        struct { int idx, score; } hits[MAX_ITEMS];
        int n = 0;
        for (int i = 0; i < g_nItems; i++) {
            int s = MatchScore(g_items[i].name, g_items[i].path, g_filter);
            if (s > 0) { hits[n].idx = i; hits[n].score = s; n++; }
        }
        for (int i = 1; i < n; i++) {
            int idx = hits[i].idx, sc = hits[i].score;
            int j = i - 1;
            while (j >= 0 && hits[j].score < sc) { hits[j + 1] = hits[j]; j--; }
            hits[j + 1].idx = idx; hits[j + 1].score = sc;
        }
        for (int i = 0; i < n; i++) g_viewIdx[g_viewN++] = hits[i].idx;
        g_viewEnd = g_viewN;         // 搜索命中的都是真实条目
    } else {
        int end = 0;
        for (int i = 0; i < g_nItems; i++) {
            if (g_items[i].group != g_curGroup) continue;
            g_viewIdx[g_viewN++] = i;
            if (g_items[i].path[0]) end = g_viewN;
        }
        g_viewEnd = end;
    }
    g_viewValid = TRUE;
}

static int ViewCount(void)
{
    if (!g_viewValid) ViewRebuild();
    return g_viewN;
}

static int ItemAtView(int vi)
{
    if (!g_viewValid) ViewRebuild();
    return (vi >= 0 && vi < g_viewN) ? g_viewIdx[vi] : -1;
}

// 空格：有格位（占视图序号、参与重排）但没有程序路径的条目。
// 配置里记为 I#=||组|||，空路径即空格。空格让"拖到第 N 格就停第 N 格"成为可能。
static BOOL IsBlank(int i)
{
    return i >= 0 && i < g_nItems && !g_items[i].path[0];
}

// 真实条目数（不含空格）
static int RealCount(void)
{
    int n = 0;
    for (int i = 0; i < g_nItems; i++)
        if (g_items[i].path[0]) n++;
    return n;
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

// 格子命中：列/行一次除到位，槽位与整格上界同源算清——这是鼠标移动的
// 最高频路径，省掉多次除法。格子间隙里的点击不算命中（保持原语义）
static int CellAt(POINT p)
{
    int col = HitCol(p);
    if (col < 0) return -1;
    int row = RowAt(p.y);
    int x = ColX(col), y = RowTop(row);
    // 已保证 p.x >= x、p.y >= y（除法取整的构造），只需查右/下边界
    if (p.x >= x + g_cell || p.y >= y + g_cell) return -1;
    int vi = row * g_cols + col;
    return vi < SlotLimit() && vi < ViewCount() ? vi : -1;
}

static int ScrollMax(void)
{
    if (!g_viewValid) ViewRebuild();
    int need = g_viewEnd;        // 只算到最后一个非空条目：尾部空格不撑滚动范围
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

// 侧栏分组列表的虚拟内容高度（行高 + 上下留白）：滚动钳制与滚动条
// 几何必须共用同一算式，否则 thumb 与钳制对不上
static int SidebarContentH(void)
{
    return g_nGroups * g_grpH + g_grpPadY;
}

static void ClampGrpScroll(void)
{
    int content = SidebarContentH();
    int view = g_ch - g_titleH;
    int maxS = content > view ? content - view : 0;
    if (g_grpScroll > maxS) g_grpScroll = maxS;
    if (g_grpScroll < 0) g_grpScroll = 0;
}

// 分组多到装不下时，把指定分组滚进可视区（最小滚动量）
static void EnsureGroupVisible(int gi)
{
    int view = g_ch - g_titleH;
    int top = g_grpPadTop + gi * g_grpH;
    int bottom = top + g_grpH;
    if (top - g_grpScroll < 0) g_grpScroll = top;
    else if (bottom - g_grpScroll > view) g_grpScroll = bottom - view;
    ClampGrpScroll();
}

// 切换到指定分组（点击和滚轮共用）
static void SelectGroup(int gi)
{
    if (gi < 0 || gi >= g_nGroups || gi == g_curGroup) return;
    // 滚动位备忘的写入边界：g_curGroup 理论上恒在 [0, MAX_GROUPS)，
    // 这里再收一道——数组写越界没有第二次机会
    if (g_curGroup >= 0 && g_curGroup < MAX_GROUPS)
        g_scrollMemo[g_curGroup] = g_scroll;    // 记住离开时的滚动位
    g_curGroup = gi;
    ViewDirty();
    g_scroll = g_scrollMemo[gi];            // 恢复目标组上次的滚动位
    g_scrollTo = g_scroll;                  // 切组瞬时定位：缓动不跨组内容
    ClampScroll();                          // 内容可能变了：钳回范围
    EnsureGroupVisible(gi);
    UpdateHoverText();
    InvalidateRect(g_hwnd, NULL, FALSE);   // 标题/侧栏/格子全区都变（原三个分区矩形的并集就是全窗）
    RefreshCard();          // 视图换了：同一悬停格对应的条目可能变了，卡片重锚
    UpdateWindow(g_hwnd);   // 滚轮连发时 WM_PAINT 会被消息饿死，立即同步重绘
    UpdateTrayTip();        // 托盘提示带当前分组名：切组后悬停信息同步
}

static RECT GroupRect(int i)
{
    int top = g_titleH + g_grpPadTop + i * g_grpH - g_grpScroll;
    RECT r = { g_grpPadX, top, g_sideW - g_grpPadX, top + g_grpH - g_grpRowGap };
    return r;
}

static int GroupAt(POINT p)
{
    if (p.x >= g_sideW || p.y < g_titleH) return -1;
    int i = (p.y - (g_titleH + g_grpPadTop) + g_grpScroll) / g_grpH;
    if (i >= 0 && i < g_nGroups) {
        RECT r = GroupRect(i);
        if (p.y >= r.top && p.y < r.bottom) return i;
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

// 标题栏右侧按钮：1=钉住 2=关闭 3=设置（编码同 g_hoverBtn/g_pressBtn）。
// 几何缓存成矩形表，命中/绘制只读——热路径上不做乘除
static RECT g_btnRect[4];     // 下标即按钮编码（0 号位不用）
static int  g_pressBtn = 0;   // 正按下的按钮：纯视觉反馈，动作仍即时生效
static int  g_btnZoneW;       // 按钮集群总宽（三钮+间距+右边距）：标题文字右边界据此避让

static void UpdateBtnRects(void)
{
    int w = S_(28), h = S_(20);
    int y = (g_titleH - h) / 2;
    int x = g_cw - S_(6) - w;                 // 关闭：贴右
    SetRect(&g_btnRect[BTN_CLOSE], x, y, x + w, y + h);
    x -= w + S_(4);                           // 钉住：左边一位
    SetRect(&g_btnRect[BTN_PIN], x, y, x + w, y + h);
    x -= w + S_(4);                           // 设置：最左
    SetRect(&g_btnRect[BTN_SET], x, y, x + w, y + h);
    g_btnZoneW = g_cw - x;                    // 即 3w + 2间隙 + 右边距，少两处 S_
}

static int BtnAt(POINT p)
{
    if (PtInRect(&g_btnRect[BTN_PIN], p)) return BTN_PIN;
    if (PtInRect(&g_btnRect[BTN_CLOSE], p)) return BTN_CLOSE;
    if (PtInRect(&g_btnRect[BTN_SET], p)) return BTN_SET;
    return 0;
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

// 路径存在性检查的安全边界：断连的映射盘（盘符在、网络不通）会让
// GetFileAttributesW 阻塞数秒，而启动修剪与图标加载都在 UI 线程上——
// 只对本地盘做存在性检查；UNC/映射盘/未知类型/URL 一律返回 FALSE
// （跳过），由调用方决定降级策略（修剪=保留条目、图标=走注册表关联链）
static BOOL PathCheckable(const WCHAR *path)
{
    if (path[0] == L'\\' && path[1] == L'\\') return FALSE;   // UNC
    if (wstr_(path, L"://")) return FALSE;                   // URL（http://、steam://…）
    if (path[1] != L':') return TRUE;                        // 相对路径：无盘符
    WCHAR root[4] = { path[0], L':', L'\\', 0 };
    UINT t = GetDriveTypeW(root);             // 查映射表，不产生文件系统 I/O
    return t == DRIVE_FIXED || t == DRIVE_REMOVABLE || t == DRIVE_CDROM;
}

// 扩展名判断：.lnk 检测等处共用（大小写不敏感）
static BOOL HasExt(const WCHAR *path, const WCHAR *ext)
{
    const WCHAR *dot = wrchr_(path, L'.');
    return dot && SameTextI(dot, ext);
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

// shell 命名空间解析名（回收站/此电脑等 = "::{CLSID}"）统一判定：
// 图标状态化（回收站空/满）、无文件位置可去、提权打开无意义
static BOOL IsVirtualPath(const WCHAR *path)
{
    return path[0] == L':' && path[1] == L':';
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
        for (int v = 0; v < ViewCount(); v++)       // 在当前视图里才需局部重绘
            if (ItemAtView(v) == i) { InvalidateCell(v); break; }
    }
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
// 条目/分组数据变化后的统一收尾：悬停文字重算、卡片重锚、整窗重绘、落盘。
// 所有数据变更路径共用这一套收尾，新增写数据的路径也必须走它
static void SyncAndSave(void)
{
    UpdateHoverText();
    RefreshCard();
    UpdateTrayTip();        // 提示文本是状态的派生视图（当前分组名等）：收尾时一并重算
    InvalidateRect(g_hwnd, NULL, FALSE);
    SaveConfig();
}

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

// 条目容量到顶：插入格子 / 粘贴新格两条静默失败共用一句。
// 刻意不放进 AddItemRaw——配置装载也走它，装不下的行另有 .bak 兜底，
// 启动时弹一条「格子已满」是噪音，而用户手动加格子时一声不吭才是缺陷
static void NotifyItemsFull(void)
{
    NotifyFmt(L"格子已满（最多 %d 个）：先删掉一些再加", MAX_ITEMS);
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

static int AddItemByPath(const WCHAR *path, int group)
{
    WCHAR name[48];
    NameFromPath(path, name, ACNT(name));
    return AddItemRaw(name, path, group, NULL, NULL);
}

// 带显示名的条目：虚拟 shell 项（回收站等）的路径是 "::{CLSID}" 解析名，
// NameFromPath 取不出可读名，由拖放方经 SHGetNameFromIDList 显式给名
static int AddNamedItem(const WCHAR *path, const WCHAR *name, int group)
{
    if (name && name[0]) return AddItemRaw(name, path, group, NULL, NULL);
    return AddItemByPath(path, group);
}

// 条目换组的唯一写入口：归属变了，视图缓存就得作废。视图是按组过滤出来的表，
// 先改 group 再读 ViewCount/ItemAtView 会拿到旧成员表；而 SelectGroup 在
// 「拖进的正是当前组」时早退（不换组就不收尾），兜不住这一手——过滤视图下把
// 别组的条目拖到当前组行上正好走这条路（拖完屏幕上还是旧排布）
static void ItemSetGroup(int ii, int group)
{
    if (ii < 0 || ii >= g_nItems) return;
    g_items[ii].group = group;
    ViewDirty();
    // 换组会改变当前组的成员数，而滚动上限是成员数的函数：条目被拖走/删组重编号
    // 后视图变短，旧滚位就悬在内容上方（整屏空白，得自己滚回去才看得见东西）。
    // R64/R68 的规矩在这里同样是“换内容→重算派生”，只是派生的第二样是滚位
    ClampScroll();
}

// 把格子 ii 改指向 path 的新程序：取名、换目标、清参数/提示、丢旧图标。
// 图标不在本函数加载——一律由 PaintGrid 对可见格按需解析：批量拖 50 个
// 文档到屏幕外时，就地加载要同步付 50 次图标链解析（每次 ~0.4-1ms）
static void SetItemTarget(int ii, const WCHAR *path, int group)
{
    WCHAR name[48];
    NameFromPath(path, name, ACNT(name));
    DropIcon(ii);
    ItemSetText(&g_items[ii], name, path, L"", L"");   // 旧参数/提示描述的是旧目标
    ItemSetGroup(ii, group);
}

static void RemoveItemAt(int k)
{
    if (k < 0 || k >= g_nItems) return;
    DropIcon(k);
    if (k + 1 < g_nItems)
        memmove(&g_items[k], &g_items[k + 1], (size_t)(g_nItems - k - 1) * sizeof(Item));
    g_nItems--;
    ViewDirty();
}

// 侧栏分组重排：把第 from 组移到 to 位，中间顺移。
// 条目的 group 编号与被移动组跨越的区间一起平移，当前组跟着走——
// 否则组序变了、条目还挂在旧编号上
static void MoveGroup(int from, int to)
{
    if (from < 0 || to < 0 || from >= g_nGroups || to >= g_nGroups || from == to) return;
    UndoPush();   // 分组顺序与组的归属都在快照里：不压栈，Ctrl+Z 就越过这次重排去撤上一次
    Group tmp = g_groups[from];
    // 滚位备忘录跟着分组走，不跟着行号走。删组那条路已经搬了 memo，这里是同一个
    // 坑的另一半：漏了它，拖动排序后两组就互换了“上次看到哪”，切组时跳到别人的位置
    int memo = g_scrollMemo[from];
    if (from < to) {
        memmove(&g_groups[from], &g_groups[from + 1], (size_t)(to - from) * sizeof(Group));
        memmove(&g_scrollMemo[from], &g_scrollMemo[from + 1],
                (size_t)(to - from) * sizeof g_scrollMemo[0]);
    } else {
        memmove(&g_groups[to + 1], &g_groups[to], (size_t)(from - to) * sizeof(Group));
        memmove(&g_scrollMemo[to + 1], &g_scrollMemo[to],
                (size_t)(from - to) * sizeof g_scrollMemo[0]);
    }
    g_groups[to] = tmp;
    g_scrollMemo[to] = memo;
    for (int i = 0; i < g_nItems; i++) {
        int g = g_items[i].group;
        if (g == from) ItemSetGroup(i, to);
        else if (from < to && g > from && g <= to) ItemSetGroup(i, g - 1);
        else if (from > to && g >= to && g < from) ItemSetGroup(i, g + 1);
    }
    if (g_curGroup == from) g_curGroup = to;
    else if (from < to && g_curGroup > from && g_curGroup <= to) g_curGroup--;
    else if (from > to && g_curGroup >= to && g_curGroup < from) g_curGroup++;
    ViewDirty();
    SyncAndSave();
}

// 把当前视图补齐到至少覆盖 slot 格：不足就在末尾补空格。
// 这样拖到"末尾之外的空格"也能精确落位，前面的格子保持不动。
static void EnsureSlot(int slot)
{
    if (slot < 0) return;
    int g = TargetGroup();
    // 视图计数只读一次：AddItemRaw 每补一格就把视图标脏，循环里再问
    // ViewCount 会触发整表重建——补 n 格是 O(n²)，批量拖放逐文件调用
    // 还要再乘一层。脏标记是懒的：循环里本地计数，收尾一次重建即可
    int have = ViewCount();
    while (have <= slot && g_nItems < MAX_ITEMS) {
        AddItemRaw(L"", L"", g, NULL, NULL);
        have++;
    }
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

// 快照里每段文本的字节数：字段宽只在 Item/Group 里声明一次，这里全部派生（宏定义在
// Item/Group 之后，L302 一带）。三处布局算式（算长 / 写 / 读）共用这些名字，改字段尺寸
// 时不会再有哪一处错位（错位的后果不是报错：读短了就截断，读长了就堆越界）

// 配置文件一行最长多少 WCHAR：写侧缓冲、读侧行缓冲、落盘缓冲的余量全由它派生。
// 三处曾各写 1200/3600/4096 且只靠注释约束——调大任一侧字段上限就会静默截断字段
// （读回的路径/参数损坏），这是数据丢失而不是显示问题。
// 最坏情况：每个字符都落进转义表变成 %XX（3 个 WCHAR）
#define ESC_MAX(n)    ((n) * 3)
#define ITEM_LINE_MAX (ESC_MAX(SZ_ITEM_NAME) + ESC_MAX(SZ_ITEM_PATH) + \
                       ESC_MAX(SZ_ITEM_ARGS) + ESC_MAX(SZ_ITEM_TIP) + 32)   // +32："I128="、4 个 '|'、CRLF
#define LINE_MAX      ITEM_LINE_MAX
#define LINE_BYTES    (LINE_MAX * 3 + 1)   // 同一行的 UTF-8 最坏字节数（中文 3 字节/字）+ 结尾
_Static_assert(ESC_MAX(SZ_ITEM_NAME) + ESC_MAX(SZ_ITEM_PATH) + ESC_MAX(SZ_ITEM_ARGS) +\
               ESC_MAX(SZ_ITEM_TIP) + 32 > ESC_MAX(SZ_GROUP_NAME) + 16, "LINE_MAX 要容得下最宽的一行");

// 当前全量状态的序列化：算长、写、读三处共用 SZ_*，改字段宽不会再有哪一处错位
static BYTE *SnapSave(void)
{
    int nb = 0;
    for (int i = 0; i < g_nItems; i++) if (g_items[i].path[0]) nb++;
    // 布局：3 个 int（nItems/nGroups/curGroup）+ 组名数组 + 每条目 2 字节头
    //（内容标志+组号），非空条目再带 name/path/args/tip 全部文本
    int size = 12 + MAX_GROUPS * 4 + g_nGroups * SZ_GROUP_NAME + g_nItems * 2
             + nb * (SZ_ITEM_NAME + SZ_ITEM_PATH + SZ_ITEM_ARGS + SZ_ITEM_TIP);
    BYTE *base = (BYTE *)HeapAlloc(GetProcessHeap(), 0, (SIZE_T)size);
    if (!base) return NULL;             // 分配失败：本次操作不进撤销，功能降级不影响主流程
    BYTE *w = base;
    *(int *)w = g_nItems;   w += 4;
    *(int *)w = g_nGroups;  w += 4;
    *(int *)w = g_curGroup; w += 4;
    for (int i = 0; i < MAX_GROUPS; i++) { *(int *)w = g_scrollMemo[i]; w += 4; }   // 滚动位也是状态
    for (int i = 0; i < g_nGroups; i++) { memcpy(w, g_groups[i].name, SZ_GROUP_NAME); w += SZ_GROUP_NAME; }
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

static void UndoPush(void)
{
    BYTE *b = SnapSave();
    // 重做历史先断：失败的快照也要断。新的破坏性操作一开，前进方向的旧状态就
    // 无意义了；留着它，Ctrl+Y 会把「刚做的这次操作」整个弹掉（比不能重做更糟）
    SnapDropAll(g_redo, &g_redoN);
    // 分配失败：本次操作不进撤销。沉默的后果是 Ctrl+Z 静默跳过一层、回到更早的
    // 状态——用户会以为“撤销把这个也一起撤了”，必须出声
    if (!b) { Notify(L"内存不足：这次操作没进撤销栈"); return; }
    SnapPush(g_undo, &g_undoN, b);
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
    for (int i = 0; i < MAX_GROUPS; i++) { g_scrollMemo[i] = *(const int *)r; r += 4; }   // 否则撤销后切组会停在邻组的滚动位
    for (int i = 0; i < g_nGroups; i++) { memcpy(g_groups[i].name, r, SZ_GROUP_NAME); r += SZ_GROUP_NAME; }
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
    ClearFilter();          // 状态整体回退：瞬态过滤一并清掉
    ViewDirty();
    // 当前组会被换回来（删组/换组操作后撤销）：滚位、侧栏、悬停、托盘、卡片全得按
    // “刚切到这一组”重投。少了这一投就是一组静默错位——格子沿用上一组的滚位、
    // 侧栏没把这组滚进视野（当前组高亮在屏外）、提示写着别的组名
    if (g_curGroup >= 0 && g_curGroup < MAX_GROUPS) {
        g_scroll   = g_scrollMemo[g_curGroup];
        g_scrollTo = g_scroll;          // 瞬时定位：缓动不跨组内容
    }
    // 快照是行距变之前拍的：备忘里的值可能还是旧行距的整数倍。恢复前先对齐，
    // 否则撤销一次就把“半行滚位”重新栽回来（R88 与 UpdateCell 同一处根因）
    AlignScrolls();
    ClampScroll();
    ClampGrpScroll();
    EnsureGroupVisible(g_curGroup);
    UpdateHoverText();
    RefreshCard();          // 悬停格对应的条目可能整批换了
    UpdateTrayTip();        // 托盘提示带当前分组名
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

// 三种槽位操作共用的收尾：视图重算 + 滚动钳制 + 数据变更统一收尾
static void SlotOpRefresh(void)
{
    ViewDirty();
    ClampScroll();
    SyncAndSave();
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
    ItemSetGroup(pos, g);
    g_nItems++;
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
    RemoveItemAt(at);
    SlotOpRefresh();
}

// 启动时清理失效项目：路径已不存在（含 .lnk 被删）直接移除并写回配置。
// URL（含 ://）不走 GetFileAttributes；UNC/映射盘/未知盘的连通性不可信
// （PathCheckable 统一判定），跳过存在性检查——断连的映射盘宁可留着条目，
// 也不能让启动修剪卡在网络上。空格（空路径）不是失效项：那是用户保留的空位
static BOOL PruneInvalidItems(void)
{
    BOOL removed = FALSE;
    for (int i = 0; i < g_nItems; ) {
        WCHAR abs[MAX_PATH];
        const WCHAR *p = AbsPath(g_items[i].path, abs, ACNT(abs));   // 相对路径不解析会被误判失效删除
        if (!p[0] || !PathCheckable(p)) { i++; continue; }
        // 只修剪本地固定盘：U 盘/光盘没插时盘符还在、文件“不存在”，条目却是真身，
        // 按失效删掉就是不可恢复的数据丢失（下次插上还得重配）
        if (p[1] == L':') {
            WCHAR root[4] = { p[0], L':', L'\\', 0 };
            if (GetDriveTypeW(root) != DRIVE_FIXED) { i++; continue; }
        }
        if (GetFileAttributesW(p) == INVALID_FILE_ATTRIBUTES) {
            if (!removed) UndoPush();      // 整批一次：修剪也能 Ctrl+Z 找回
            RemoveItemAt(i);
            removed = TRUE;
        } else {
            i++;
        }
    }
    if (removed) ClampScroll();
    return removed;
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
    g_scrollMemo[g_nGroups] = 0;   // 新组从顶上开：不清就继承删组顺移留下的尾巴
    return g_nGroups++;
}

static void DeleteGroup(int i)
{
    if (i < 0 || i >= g_nGroups) return;    // 分组完全用户自治：首组也可删（连同其条目）
    UndoPush();
    for (int k = 0; k < g_nItems; ) {
        if (g_items[k].group == i) RemoveItemAt(k);
        else k++;
    }
    if (i + 1 < g_nGroups) {
        memmove(&g_groups[i], &g_groups[i + 1], (size_t)(g_nGroups - i - 1) * sizeof(Group));
        // 滚动位备忘录跟着分组顺移：否则删掉一组后，剩下的组全继承邻组的滚动位置
        memmove(&g_scrollMemo[i], &g_scrollMemo[i + 1],
                (size_t)(MAX_GROUPS - i - 1) * sizeof g_scrollMemo[0]);
    }
    g_nGroups--;
    for (int k = 0; k < g_nItems; k++)
        if (g_items[k].group > i) ItemSetGroup(k, g_items[k].group - 1);
    // 当前组跟着编号平移走：否则删掉前面的组后，视图会莫名跳到别的组
    if (g_curGroup > i) g_curGroup--;
    g_curGroup = ClampGroup(g_curGroup);
    ViewDirty();
    ClampScroll();
    ClampGrpScroll();    // 分组少了：侧栏滚动位也要收（不收就停在越界位，列表整排画到窗上方＝看着像分组全没了）
    RefreshHoverView();  // 视图/分组列表变了：悬停文字与卡片都要重算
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

// 新建分组：先弹命名框（预填默认名），取消=不建；清空=回落默认名。
// 建出来再"重命名分组"要多点一次右键，创建这一步直接把名字定了
static void NewGroup(void)
{
    if (g_nGroups >= MAX_GROUPS) {             // 预检：别弹了框再静默失败
        NotifyFmt(L"分组已满（最多 %d 个）", MAX_GROUPS);
        return;
    }
    WCHAR name[48];
    wfmt(name, ACNT(name), L"新分组%d", g_nGroups + 1);
    DlgField f[1] = { { L"名称(N):", name, ACNT(name), 0 } };
    if (!RunDialog(g_hwnd, L"新建分组", f, 1)) return;
    if (!name[0]) wfmt(name, ACNT(name), L"新分组%d", g_nGroups + 1);
    UndoPush();                              // 建组是可撤回的：不压栈 Ctrl+Z 会撤掉上一次
    int ni = AddGroup(name);
    if (ni < 0) return;
    SelectGroup(ni);      // 切过去：滚动位/侧栏可见性/悬停/卡片全套收尾
                        // （新建组 appended 在末尾，EnsureGroupVisible 保证选中行看得见）
    SaveConfig();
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

// 配置写出走 8KB 暂存：行满即冲、收尾一次冲完（逐行 WriteFile 要 130 次系统调用）
static HANDLE g_outFile;
static BYTE   g_outBuf[8192];
static int    g_outLen;
static BOOL   g_outErr;      // 写过但没写全：半截文件绝不能拿去替换好配置

static void OutFlush(void)
{
    if (!g_outLen) return;
    DWORD w = 0;
    if (!WriteFile(g_outFile, g_outBuf, (DWORD)g_outLen, &w, NULL) || w != (DWORD)g_outLen)
        g_outErr = TRUE;
    g_outLen = 0;
}

static void OutLine(const WCHAR *text)
{
    // 单行最坏 LINE_BYTES 字节；余量不足先冲，别丢行
    if (g_outLen + LINE_BYTES > (int)sizeof g_outBuf) OutFlush();
    int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, (char *)g_outBuf + g_outLen,
                                (int)sizeof g_outBuf - g_outLen, NULL, NULL);
    if (n > 0) g_outLen += n - 1;      // 不写结尾 NUL
}

static void FmtLine(const WCHAR *fmt, ...)
{
    static WCHAR line[LINE_MAX];   // 静态化：行缓冲按最坏转义长度算很大，帧里放不住（会拉 __chkstk）
    va_list ap;
    va_start(ap, fmt);
    wfmtv(line, ACNT(line), fmt, ap);
    va_end(ap);
    OutLine(line);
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

    static WCHAR line[LINE_MAX], section[32] = L"";   // 静态化：同 FmtLine，行缓冲不进帧
    int lines = 0;                                     // 真读到的行数：判断“文件有东西却没读懂”
    int dropped = 0;                                   // 装不下（超 MAX_GROUPS/MAX_ITEMS）的行数
    WCHAR rect[64] = L"";
    // 无配置文件时循环条件直接为假：保持默认分组。这里不能提前 return——
    // 会跳过 SetDefaultRect，首启创建出 0x0 的不可见窗口
    while (r.f != INVALID_HANDLE_VALUE && RdLine(&r, line, ACNT(line))) {
        lines++;
        if (line[0] == L'[') {
            int n = 0;
            for (int i = 1; line[i] && line[i] != L']' && n < 31; i++) section[n++] = line[i];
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
                AddItemRaw(L"", L"", DefaultGroup(), NULL, NULL);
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
        if (IniSibling(bak, ACNT(bak), BAKNAME)) CopyFileW(g_ini, bak, FALSE);
    }
    if (g_nGroups < 1) AddGroup(L"常用");   // 空配置/全删光：兜底建首组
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

static void SaveConfig(void)
{
    if (!g_hwnd) return;
    // 原子写：先写等长换名的 claunch.tmp，成功后 MoveFileEx 原子替换 claunch.ini——
    // 写入中途崩溃/断电不会把配置撕成半截（直接覆盖写会）。
    // 等长替换（claunch.ini→claunch.tmp 同 11 字符），无路径拼接溢出风险
    WCHAR tmp[MAX_PATH];
    if (!IniSibling(tmp, ACNT(tmp), TMPNAME)) return;
    HANDLE f = CreateFileW(tmp, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) { CfgSaveFailed(); return; }   // 建不了临时件：置脏重试
    g_outFile = f;
    g_outLen = 0;
    g_outErr = FALSE;
    static const BYTE bom[3] = { 0xEF, 0xBB, 0xBF };
    DWORD w = 0;
    WriteFile(f, bom, 3, &w, NULL);

    RECT r;
    GetWindowRect(g_hwnd, &r);
    FmtLine(L"# claunch 桌面格子配置 (UTF-8)\r\n");
    FmtLine(L"# Hotkey=<mods> <vk>：唤醒快捷键（mods: 1=Alt 2=Ctrl 4=Shift 可相加；vk=虚拟键码）\r\n");
    FmtLine(L"[Main]\r\n");
    FmtLine(L"Rect=%d %d %d %d\r\n", r.left, r.top,
            r.right - r.left, r.bottom - r.top);
    FmtLine(L"Pinned=%d\r\n", g_pinned ? 1 : 0);
    FmtLine(L"Dock=%d\r\n", g_dock);
    FmtLine(L"DockPos=%d\r\n", g_dockPos);
    FmtLine(L"Hotkey=%u %u\r\n", g_hotMods, g_hotVk);
    FmtLine(L"Group=%d\r\n", g_curGroup);
    FmtLine(L"Cell=%d\r\n", g_cellBase);
    FmtLine(L"[Theme]\r\n");
    FmtLine(L"Preset=%s\r\n", g_theme == THEME_LIGHT ? L"light" :
                             g_theme == THEME_CUSTOM ? L"custom" : L"dark");
    for (int i = 0, n = (int)_countof(kPalKeys); i < n; i++)
        FmtLine(L"%s=%06llX\r\n", kPalKeys[i].key,
                (unsigned long long)RgbToHex(*(COLORREF *)((BYTE *)&g_pal + kPalKeys[i].off)));
    FmtLine(L"Alpha=%d\r\n", g_opacity);
    FmtLine(L"GridLines=%d\r\n", g_gridLines ? 1 : 0);
    FmtLine(L"[Groups]\r\n");
    for (int i = 0; i < g_nGroups; i++) {
        FmtLine(L"G%d=%s\r\n", i, g_groups[i].name);
    }
    FmtLine(L"[Items]\r\n");
    // 条目行五字段：名|路径|组|参数|提示。四个字段必须各有各的缓冲——参数求值
    // 顺序不确定，共用一块就会互相覆盖；用栈上的局部量而非函数静态，省 BSS。
    // 缓冲宽按转义后的最坏长度算（每个字符都可能变成 %XX）
    for (int i = 0; i < g_nItems; i++) {
        WCHAR nm[ESC_MAX(SZ_ITEM_NAME)], tp[ESC_MAX(SZ_ITEM_TIP)];
        WCHAR pa[ESC_MAX(SZ_ITEM_PATH)], ag[ESC_MAX(SZ_ITEM_ARGS)];
        FmtLine(L"I%d=%s|%s|%d|%s|%s\r\n", i,
                EscField(nm, ACNT(nm), g_items[i].name),
                EscField(pa, ACNT(pa), g_items[i].path), g_items[i].group,
                EscField(ag, ACNT(ag), g_items[i].args),
                EscField(tp, ACNT(tp), g_items[i].tip));
    }
    OutFlush();
    BOOL bad = g_outErr || !FlushFileBuffers(f);       // 写到设备：替换前的最后保障
    CloseHandle(f);
    // 替换失败（极少：旧 ini 被外部短暂独占）→ 删临时件、旧配置原封不动、
    // 保留 dirty 让下个心跳重试
    // 替换也要求落到盘：WRITE_THROUGH 让目录项同步完成，断电不会停在“旧的没新、新的没名”
    if (bad || !MoveFileExW(tmp, g_ini, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp);
        CfgSaveFailed();   // 落盘失败：置脏重试，并且告诉用户这次没写成
        return;
    }
    g_cfgDirty = FALSE;   // 磁盘已与内存一致
    g_cfgWarned = FALSE;  // 写成功一次，下次再失败重新解释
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
static void ApplyCellBase(int v)
{
    v = ClampCellBase(v);
    if (v == g_cellBase) return;
    g_cellBase = v;
    UpdateCell();
    // 图标尺寸变了要按新尺寸重解析，但 Ctrl+滚轮是连续手势：每格都丢等于每格
    // 重解析一屏图标（~15ms/次，连拨十几格就是几百毫秒的卡顿）。改成手势停稳
    // 150ms 后一次性丢——期间的旧图标由 DrawIconEx 缩到新尺寸，只差 1~2px
    SetTimer(g_hwnd, TIMER_ICONS, 150, NULL);   // 连续拨动会不断重置，只在停稳后触发
    ClampScroll();
    RefreshHoverView();       // 布局变了：下标含义跟着变，文字与卡片重算
    InvalidateRect(g_hwnd, NULL, FALSE);
    g_cfgDirty = TRUE;        // 缩放是连续操作：落盘交给心跳防抖，别每格滚轮都写文件
    RefreshSettings();        // 设置页开着时“格子大小”读数跟着走
}

// ---------------------------------------------------------------- 剪贴板
// 双格式：私有格式存全字段（本程序自识别），另附一份 CF_UNICODETEXT 路径，
// 复制出来的内容也能粘到别的程序里。粘贴目标：悬停格（空格也填），
// 没有悬停格就追加到当前组
static void ItemToClip(const Item *it, ClipItem *ci)
{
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

// 粘进指定格：替换全部文本字段、丢掉旧图标；组号不变（粘到哪格就入哪组）。
// 同 SetItemTarget：不就地加载，图标由随后那次绘制按需加载
static void PasteItemAt(int ii, const ClipItem *ci)
{
    UndoPush();    // 覆盖写：被替换的原内容进撤销
    ItemSetText(&g_items[ii], ci->name, ci->path, ci->args, ci->tip);   // 组号不变：粘到哪格入哪组
    DropIcon(ii);
    ViewDirty();                     // 名字可能变了：过滤视图要重建
    SyncAndSave();
}

// 追加为新条目到当前组（分组被删光时兜底建“常用”）
// 返回是否真落地：调用方无条件回一句「已粘贴」，曾在满格时给没发生的事盖章
static BOOL PasteItemNew(const ClipItem *ci)
{
    int g = TargetGroup();
    if (AddItemRaw(ci->name, ci->path, g, ci->args, ci->tip) < 0) {
        NotifyItemsFull();
        return FALSE;
    }
    ClampScroll();
    SyncAndSave();
    return TRUE;
}

// ---------------------------------------------------------------- 显示/隐藏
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

// 窗口不透明度唯一写入口：g_alpha 是状态的唯一所有者，窗口只是它的渲染。
// 从前 6 处各写一遍 SetLayeredWindowAttributes，其中两处还各自算 AlphaMax()，
// 于是「状态里是 0、窗口上是满不透明」（OnCreate）这种不一致能悄悄活下来
static void ApplyAlpha(void)
{
    SetLayeredWindowAttributes(g_hwnd, 0, (BYTE)g_alpha, LWA_ALPHA);
}

// 淡入就位（唤醒与首启共用）：透明度从 0 起、淡入定时器启动、移出宽限清零
static void StartFadeIn(void)
{
    // 已完整显示（淡入已走完：g_fadeDir==0 且可见）时再唤一次不该回到全透明重淡一遗——
    // 托盘左键连点/二次启动都会打到这里，看得见地闪一下
    if (IsWindowVisible(g_hwnd) && g_fadeDir == 0) return;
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

// 静默启动延后的失效清理：任一唤醒路径（面板/拖放唤醒）首次执行一次。
// 非静默启动不走这里——启动时就地清完（见 wWinMain）。
// 外部拖放悬停中跳过：清理会挪动视图序号，光标下的落点会跳
static void WakePrune(void)
{
    if (!g_needPrune || g_extDrag) return;
    g_needPrune = FALSE;
    if (PruneInvalidItems()) SaveConfig();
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
// 顺序：热键自愈（可能弹气球）→ 注册拖放目标（可被命中前就位）→ 失效清理（最后做，
// 它可能 SaveConfig，落在其他前置都跑完之后才不丢它们的写入）。
static void ShowPanel(DWORD cmd, BOOL activate)
{
    HotkeyRetry();
    InitOleDrop(g_hwnd);
    WakePrune();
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
    RECT wr = FitRectToWorkArea(wa, x, y, w, h);   // 兜底：面板不小于工作区时收进来
    SetWindowPos(g_hwnd, NULL, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    ShowPanel(SW_SHOWNOACTIVATE, FALSE);   // 不用 SHOWNA：Win+D 最小化后它拉不回来
}

static void BeginHide(BOOL force)
{
    if (!force && g_pinned) return;
    CloseSettings();        // 主面板要收起：设置页一并收，避免孤立悬浮
    g_pressBtn = 0;         // 隐藏时按压态一并作废，重新唤回不留残影
    g_fadeDir = -1;
    SetTimer(g_hwnd, TIMER_FADE, 12, NULL);
}

// 关闭按钮 / WM_CLOSE：有托盘图标时只隐藏到托盘，托盘图标不可用才真正退出。
// 「关掉主窗」只有这一条路径（标题栏叉、WM_CLOSE）；卸载式的退出走 ExitApp
static void CloseToTray(void)
{
    SaveConfig();
    if (g_trayIcon) BeginHide(TRUE);
    else DestroyWindow(g_hwnd);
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
    if (g_flashAt && !FlashActive()) { g_flashAt = 0; InvalidateTitle(); }   // 反馈过期：收起
    if (g_cfgDirty) { g_cfgDirty = FALSE; SaveConfig(); }   // 待落盘的配置（缩放防抖）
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
            if (g_cfgDirty) { g_cfgDirty = FALSE; SaveConfig(); }   // 心跳将停：待落盘的立即落
            TrimWS();
        } else {
            ApplyAlpha();
        }
    }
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
    RECT wr = FitRectToWorkArea(wa, cur.left, cur.top,
                                cur.right - cur.left, cur.bottom - cur.top);
    SetWindowPos(g_hwnd, NULL, wr.left, wr.top,
                 wr.right - wr.left, wr.bottom - wr.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

static void MoveToPoint(POINT pt)
{
    RECT wa;
    if (!WorkAreaAt(pt, MONITOR_DEFAULTTOPRIMARY, &wa)) return;
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    // 以光标为中心，再收进该显示器工作区（拖到边上时被推回可视区内）
    RECT wr = FitRectToWorkArea(wa, pt.x - w / 2, pt.y - h / 2, w, h);
    SetWindowPos(g_hwnd, NULL, wr.left, wr.top, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
}
// 离松手点最近的那条工作区边（DOCK_SNAP 内），垂直于边的一侧贴齐，沿边位置取用户
// 松手处并记忆（DockPos=）——拖到哪条边就贴哪条，配置里的 Dock= 跟着改，不必先去
// 设置页选边。纯点击不开拖动循环里的移动：热键呼出的临时位置不会被误吸走
static void SettleDocked(void)
{
    if (!g_dock || !g_dockDrag || !IsWindowVisible(g_hwnd)) return;
    RECT cur;
    GetWindowRect(g_hwnd, &cur);
    POINT c = { (cur.left + cur.right) / 2, (cur.top + cur.bottom) / 2 };
    RECT wa;
    if (!WorkAreaAt(c, MONITOR_DEFAULTTONEAREST, &wa)) return;
    int w = cur.right - cur.left, h = cur.bottom - cur.top;
    int od = g_dock, bd = DOCK_SNAP;
    if (cur.top    - wa.top    < bd) { bd = cur.top - wa.top;            g_dock = DOCK_TOP; }
    if (wa.bottom - cur.bottom < bd) { bd = wa.bottom - cur.bottom;      g_dock = DOCK_BOTTOM; }
    if (cur.left   - wa.left   < bd) { bd = cur.left - wa.left;          g_dock = DOCK_LEFT; }
    if (wa.right  - cur.right  < bd) {                                  g_dock = DOCK_RIGHT; }
    int x = cur.left, y = cur.top;
    if (g_dock == DOCK_TOP)         y = wa.top;
    else if (g_dock == DOCK_BOTTOM) y = wa.bottom - h;
    else if (g_dock == DOCK_LEFT)   x = wa.left;
    else                            x = wa.right - w;
    RECT wr = FitRectToWorkArea(wa, x, y, w, h);   // 兜底：松手点太偏/面板超大时收进工作区
    SetWindowPos(g_hwnd, NULL, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
    BOOL hor = (g_dock == DOCK_TOP || g_dock == DOCK_BOTTOM);
    int pos = hor ? wr.left - wa.left : wr.top - wa.top;
    if (pos != g_dockPos || g_dock != od) {
        g_dockPos = pos; SaveConfig();
        RefreshSettings();      // 设置页开着时五枚「贴边唤出」胶囊跟着走
    }
}

// ---------------------------------------------------------------- 资源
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

static void MakeFonts(void)
{
    LOGFONTW lf;
    if (g_font)  { DeleteObject(g_font);  g_font  = NULL; }
    if (g_fontT) { DeleteObject(g_fontT); g_fontT = NULL; }
    if (g_fontIcon) { DeleteObject(g_fontIcon); g_fontIcon = NULL; }
    ZeroMemory(&lf, sizeof lf);
    lf.lfQuality = CLEARTYPE_QUALITY;
    wcpy(lf.lfFaceName, LF_FACESIZE, L"Segoe UI");
    lf.lfHeight = -MulDiv(9, g_dpi, 72);
    lf.lfWeight = FW_NORMAL;
    g_font = CreateFontIndirectW(&lf);
    lf.lfHeight = -MulDiv(11, g_dpi, 72);
    lf.lfWeight = FW_SEMIBOLD;
    g_fontT = CreateFontIndirectW(&lf);

    // 齿轮字形：MDL2 的 E713 是标准设置图标；字体不存在时系统会静默替换，
    // 用 GetTextFaceW 验明正身，拿不到就保持 NULL（绘制端有几何兜底）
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

static void MakeBrushes(void)
{
    if (g_brBG) {            // 主题切换要整体换色：先删旧再建新
        HBRUSH olds[] = { g_brBG, g_brSide, g_brCell, g_brCellHi, g_brLine,
                          g_brAccent, g_brAccel, g_brPanel, g_brShadow, g_brSideSel };
        for (int i = 0; i < 10; i++) DeleteObject(olds[i]);
    }
    g_brBG     = CreateSolidBrush(C_BG);
    g_brSide   = CreateSolidBrush(C_SIDE);
    g_brCell   = CreateSolidBrush(C_CELL);
    g_brCellHi = CreateSolidBrush(C_CELL_HI);
    g_brLine   = CreateSolidBrush(C_LINE);
    g_brAccent = CreateSolidBrush(C_ACCENT);
    g_brAccel  = CreateSolidBrush(C_ACCEL);
    g_brPanel  = CreateSolidBrush(C_PANEL);
    g_brShadow = CreateSolidBrush(C_SHADOW);
    g_brSideSel = CreateSolidBrush(C_SIDE_SEL);
}

// 标题栏按钮与格子边框的 GDI 对象：颜色固定，DPI 变化时整套重建
// （画一帧建一套再销毁是纯 churn）
static void MakeGdiObjects(void)
{
    if (g_brPinOff)   { DeleteObject(g_brPinOff);   g_brPinOff = NULL; }
    if (g_brPinOn)    { DeleteObject(g_brPinOn);    g_brPinOn = NULL; }
    if (g_brGlyph)    { DeleteObject(g_brGlyph);    g_brGlyph = NULL; }
    if (g_brBtnPress) { DeleteObject(g_brBtnPress); g_brBtnPress = NULL; }
    if (g_brClose)    { DeleteObject(g_brClose);    g_brClose = NULL; }
    if (g_brClosePr)  { DeleteObject(g_brClosePr);  g_brClosePr = NULL; }
    if (g_brWhite)    { DeleteObject(g_brWhite);    g_brWhite = NULL; }
    if (g_penLine)    { DeleteObject(g_penLine);    g_penLine = NULL; }
    if (g_penAccent)  { DeleteObject(g_penAccent);  g_penAccent = NULL; }
    if (g_penGlyphW)  { DeleteObject(g_penGlyphW);  g_penGlyphW = NULL; }
    if (g_penDimW)    { DeleteObject(g_penDimW);    g_penDimW = NULL; }
    g_penLine    = CreatePen(PS_SOLID, 1, C_LINE);
    g_penAccent  = CreatePen(PS_SOLID, 1, C_ACCENT);   // 格子悬停/拖动焦点环
    g_penGlyphW  = CreatePen(PS_SOLID, S_(2), C_TEXT); // 齿轮环线·悬停亮
    g_penDimW    = CreatePen(PS_SOLID, S_(2), C_DIM);  // 齿轮环线·常态暗
    g_brPinOff   = CreateSolidBrush(C_DIM);       // 钉住·未置顶
    g_brPinOn    = CreateSolidBrush(C_ACCENT);    // 钉住·已置顶
    g_brGlyph    = CreateSolidBrush(C_TEXT);      // 字形·悬停提亮
    g_brBtnPress = CreateSolidBrush(C_BTN_PR);    // 钉住·按下底
    g_brClose    = CreateSolidBrush(C_CLOSE);     // 关闭·悬停底
    g_brClosePr  = CreateSolidBrush(C_CLOSE_PR);  // 关闭·按下底
    g_brWhite    = CreateSolidBrush(C_ON_ACCENT);   // 强调底上的白元素
}

static void MakeFontsAndBrushes(void)
{
    MakeFonts();
    MakeBrushes();
    MakeGdiObjects();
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
    BOOL dark = (GetRValue(C_BG) * 30 + GetGValue(C_BG) * 59 +
                 GetBValue(C_BG) * 11) / 100 < 128;
    fn(h, DWMWA_DARK_MODE, &dark, sizeof dark);
    int corner = DWMWCP_ROUND;      // 属性未知的旧系统直接失败返回，下面不检查
    fn(h, DWMWA_CORNER_PREF, &corner, sizeof corner);
}

// 主题落地：GDI 整套重建 + 稳态不透明度收敛 + 整窗重绘。
// 只在菜单/模态对话框回调里调用——此时没有绘制在途，删旧建新安全
static void ApplyTheme(void)
{
    MakeBrushes();
    MakeGdiObjects();
    g_flashColor = C_TEXT;
    ApplyDwmTheme(g_hwnd);
    if (IsWindowVisible(g_hwnd) && g_fadeDir == 0) {
        g_alpha = AlphaMax();
        ApplyAlpha();
    }
    InvalidateRect(g_hwnd, NULL, FALSE);
}

// ---------------------------------------------------------------- 悬停文字
// 设置悬停文字（顺带置激活态），返回是否有变化——没变就不重绘标题栏。
// 比较放在写入前，调用方不必拷旧文字来对比（超长按显示的前 79 字符比）
static BOOL SetHover(const WCHAR *s, BOOL active)
{
    BOOL chg = active != g_hoverActive || wcmp_(s, g_hoverText) != 0;
    wcpy(g_hoverText, ACNT(g_hoverText), s);
    g_hoverActive = active;
    return chg;
}

// 刷新悬停文字，返回是否变化（没变就不重绘标题栏）
static BOOL UpdateHoverText(void)
{
    if (g_hoverCell >= 0) {
        int ii = ItemAtView(g_hoverCell);
        if (ii >= 0) {
            if (IsBlank(ii)) return SetHover(L"空位：把程序拖进来", TRUE);
            const Item *it = &g_items[ii];
            if (g_filter[0]) {
                // 搜索中卡片：名字 + 所属分组——跨组搜索时用户需要知道条目住哪组
                WCHAR txt[96];
                wfmt(txt, ACNT(txt), L"%s · %s", it->name, g_groups[it->group].name);
                return SetHover(txt, TRUE);
            }
            return SetHover(it->tip[0] ? it->tip : it->name, TRUE);
        }
    }
    if (g_hoverGroup >= 0 && g_hoverGroup < g_nGroups)   // 删组后下标可能已失效（同 UpdateCard 那句）
        return SetHover(g_groups[g_hoverGroup].name, TRUE);
    switch (g_hoverBtn) {
    case 1: return SetHover(g_pinned ? L"取消置顶" : L"置顶窗口", TRUE);
    case 2: return SetHover(L"退出", TRUE);
    }
    if (RealCount() == 0) return SetHover(L"把程序拖进格子里", FALSE);
    return SetHover(g_groups[g_curGroup].name, FALSE);   // 闲时显示当前分组
}

// 返回悬停是否变化。鼠标在同一个格子上滑动是最高频事件：CellAt 一次算清
// 列/行/槽位（两除），与旧悬停比较后直接早退——不再单设"整格矩形包含"快路径
static BOOL HoverFromPoint(POINT p)
{
    int nc = CellAt(p);
    int ng = (nc >= 0) ? -1 : GroupAt(p);
    // 按钮只在标题栏里：光标在标题栏以下时连 BtnAt 都不必问
    // （格子间隙里移动也会走到这，省两次 PtInRect）
    int nb = (nc >= 0 || ng >= 0 || p.y >= g_titleH) ? 0 : BtnAt(p);
    if (nc == g_hoverCell && ng == g_hoverGroup && nb == g_hoverBtn)
        return FALSE;
    g_hoverCell = nc; g_hoverGroup = ng; g_hoverBtn = nb;
    return UpdateHoverText();
}

// ---------------------------------------------------------------- 悬停小卡片
// 悬停目标旁浮出卡片（类工具提示）。锚定悬停目标而非光标：锚光标每帧
// 重算+重绘；锚目标只在悬停变化时算一次，绘制阶段只读缓存、零分配
static void UpdateCard(void)
{
    const WCHAR *txt = NULL;
    RECT anc = { 0, 0, 0, 0 };                 // 锚点：悬停目标矩形
    if (g_hoverCell >= 0) {
        int ii = ItemAtView(g_hoverCell);
        if (ii >= 0 && !IsBlank(ii)) { txt = g_items[ii].name; anc = CellRect(g_hoverCell); }
    } else if (g_hoverGroup >= 0 && g_hoverGroup < g_nGroups) {   // 删组后下标可能已失效
        txt = g_groups[g_hoverGroup].name;
        anc = GroupRect(g_hoverGroup);
    }
    if (!txt || !txt[0]) { g_cardOn = FALSE; return; }   // 空格/空白/按钮不出卡片

    HDC dc = GetDC(g_hwnd);
    if (!dc) { g_cardOn = FALSE; return; }
    HFONT old = (HFONT)SelectObject(dc, g_font);
    RECT tr = { 0, 0, 0, 0 };
    DrawTextW(dc, txt, -1, &tr, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    ReleaseDC(g_hwnd, dc);

    int w = tr.right - tr.left + S_(16);
    int h = tr.bottom - tr.top + S_(8);
    if (w > g_cw - S_(8)) w = g_cw - S_(8);     // 超长名：收窄 + DT_END_ELLIPSIS
    // 上/下/左/右四个候选位置，完全放得下的里面取剩余空间最大的；
    // 一个都放不下（窗口被拉到极小）时也取空间最大的方向，交给钳制兜底
    int gap  = S_(4);
    int minX = S_(4), minY = g_titleH;              // 边界：不遮标题栏、不出窗口
    int maxX = g_cw - S_(4), maxY = g_ch - S_(4);
    int cx = (anc.left + anc.right) / 2, cy = (anc.top + anc.bottom) / 2;
    int X[4] = { cx - w / 2,        cx - w / 2,        anc.right + gap, anc.left - gap - w };
    int Y[4] = { anc.top - gap - h, anc.bottom + gap,  cy - h / 2,      cy - h / 2 };
    int nd[4] = { h, h, w, w };                     // 上下占高 h，左右占宽 w
    int sp[4] = { anc.top - minY, maxY - anc.bottom, maxX - anc.right, anc.left - minX };
    int pick = 0;
    for (int i = 1; i < 4; i++) {
        BOOL ifit = sp[i] >= nd[i], pfit = sp[pick] >= nd[pick];
        if (ifit && !pfit) pick = i;                         // 这个放得下、已选中的放不下
        else if (ifit == pfit && sp[i] > sp[pick]) pick = i;  // 都放得下/都放不下：空间大的优先
    }
    int x = X[pick], y = Y[pick];
    if (x < minX) x = minX;
    if (x + w > maxX) x = maxX - w;
    if (y < minY) y = minY;
    if (y + h > maxY) y = maxY - h;
    wcpy(g_cardText, ACNT(g_cardText), txt);
    g_cardRect.left = x; g_cardRect.top = y;
    g_cardRect.right = x + w; g_cardRect.bottom = y + h;
    g_cardOn = TRUE;
}

// 悬停目标/视图/名称/滚动变化后刷新：擦除旧卡片区域，重算并弄脏新区域
static void RefreshCard(void)
{
    if (g_cardOn) { InvalidateRect(g_hwnd, &g_cardRect, FALSE); g_cardOn = FALSE; }
    UpdateCard();
    if (g_cardOn) InvalidateRect(g_hwnd, &g_cardRect, FALSE);
}

// 视图变了（滚动位/格子大小/窗口尺寸/组列表）但悬停下标没变：悬停托管的两样——
// 标题栏文字与悬停卡片——讲的是“这个下标里现在是谁”，必须一起重算。曾有多处
// 只刷了卡片：文字一直停在旧条目名上，回车启动的却是新条目（不变量 45）
static void RefreshHoverView(void)
{
    if (UpdateHoverText()) InvalidateTitle();
    RefreshCard();
}

// 悬停目标变化后的统一刷新（鼠标移动/键盘导航共用）：重绘旧/新格、侧栏、标题、卡片。
// ob（按钮悬停）不参与绘制——按钮没有悬停高亮，故不收
static void RefreshHoverSpots(int oc, int og, BOOL txtChg)
{
    InvalidateCell(oc);
    InvalidateCell(g_hoverCell);
    if (og != g_hoverGroup) InvalidateSidebar();   // 悬停行换了才擦侧栏
    if (txtChg) InvalidateTitle();   // 文字没变的悬停切换不碰标题栏
    RefreshCard();                   // 小卡片跟着悬停目标（内部含擦除旧区域）
}

// 搜索过滤词变化后：重建视图、钳制滚动、刷新悬停与整窗重绘。
// 键入是人类速率，全窗重绘可接受；悬停格在新视图里可能已换人，卡片/文字都要重算
static void ApplyFilter(void)
{
    ViewDirty();
    ClampScroll();
    UpdateHoverText();
    InvalidateRect(g_hwnd, NULL, FALSE);
    RefreshCard();
}

static void ClearFilter(void)
{
    if (!g_filter[0]) return;
    g_filter[0] = 0;
    ApplyFilter();
}

// ---------------------------------------------------------------- 绘制
// 单行文字的唯一入口：字体/颜色走形参，恒透明底 + 垂直居中 + 单行 + 不改 & 前缀，
// 调用方只补对齐与省略号。这四件套散在十几处写过，漏一件就是白底或换行
static void DrawText1(HDC dc, HFONT f, RECT r, const WCHAR *txt, COLORREF col, UINT flags)
{
    HFONT old = (HFONT)SelectObject(dc, f);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, col);
    DrawTextW(dc, txt, -1, &r, flags | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
}

// 字体沿用 PaintWindow 已选好的 g_font，这里只设文字色
static void DrawCard(HDC dc)
{
    RECT r = g_cardRect;
    int rad = S_(12);                      // 与格子圆角同一档，卡片/格子不出现两种弧度
    int sh  = S_(3);                       // 假阴影偏移：面板内缩于卡矩形，阴影落在右下，
    RECT panel  = { r.left, r.top, r.right - sh, r.bottom - sh };   // 全程不越 g_cardRect——
    RECT shadow = { r.left + sh, r.top + sh, r.right, r.bottom };   // 失效区/锚定几何都不用改
    HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH ob = (HBRUSH)SelectObject(dc, g_brShadow);
    RoundRect(dc, shadow.left, shadow.top, shadow.right, shadow.bottom, rad, rad);
    SelectObject(dc, g_penLine);
    SelectObject(dc, g_brPanel);
    RoundRect(dc, panel.left, panel.top, panel.right, panel.bottom, rad, rad);   // 填充+边框一枚
    SelectObject(dc, op); SelectObject(dc, ob);
    SetTextColor(dc, C_TEXT);
    DrawText1(dc, g_font, panel, g_cardText, C_TEXT, DT_CENTER | DT_END_ELLIPSIS);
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

// 重绘单个分组行（侧栏重排的落点高亮擦除用）
static void InvalidateGroup(int gi)
{
    if (gi < 0) return;
    RECT r = GroupRect(gi);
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
    if (g_dropCell >= 0 && nc >= 0) InvalidateCells(g_dropCell, nc);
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

static void InvalidateTitle(void)
{
    RECT r = { 0, 0, g_cw, g_titleH };
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 侧栏整段失效（悬停行/选中行变化）：InvalidateTitle/InvalidateCell/InvalidateGroup 同族
static void InvalidateSidebar(void)
{
    RECT r = { 0, 0, g_sideW, g_ch };
    InvalidateRect(g_hwnd, &r, FALSE);
}

// 标题栏闪现一条消息 FLASH_MS（时间戳驱动，不占新定时器；过期重绘由 TIMER_HIDE 顺带做）
// 绘制原语：通道选择不在这里（见 Notify），所以它只有 Notify 一个调用点。
static void FlashMsg(const WCHAR *text)
{
    wcpy(g_flashText, ACNT(g_flashText), text);
    g_flashColor = C_TEXT;       // 通用反馈中性色；FlashLaunch 随后按结果覆写
    g_flashAt = GetTickCount64();
    InvalidateTitle();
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
    // 同一格 600ms 内只启一次：键盘自动重复 30ms 一发，而面板要等新进程抢焦点
    // （或移出自动隐藏）才收起，这中间能发好几发——实测按住回车 400ms 开了 4 次。
    // 换格不受影响（自己做完一步就换一格的节奏不会被它逮），也就不会阻碍
    // “方向键选下一个再回车”这类连续操作
    static ULONGLONG lastAt; static int lastVi = -1;
    ULONGLONG now = GetTickCount64();
    if (vi == lastVi && now - lastAt < 600) return;
    lastVi = vi; lastAt = now;
    int ii = ItemAtView(vi);
    if (ii >= 0 && !IsBlank(ii))
        FlashLaunch(Launch(ii, FALSE), g_items[ii].name);
}

// 置顶开关：标题栏图钉点击与托盘菜单共用。置顶 = 常驻不自动隐藏 + HWND_TOPMOST
static void TogglePin(void)
{
    g_pinned = !g_pinned;
    SetWindowPos(g_hwnd, g_pinned ? HWND_TOPMOST : HWND_NOTOPMOST,
                 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    SaveConfig();
    UpdateHoverText();
    InvalidateTitle();
    UpdateTrayTip();      // 托盘提示里的“置顶”标记跟着变
    RefreshSettings();
}

// ---------------------------------------------------------------- 标题栏按钮图形
// 视觉语言：全 GDI 原生图形，无位图资源，随 S_() 缩放。悬停/按下底色是
// 胶囊形（关闭键悬停转标题栏惯例暗红）；× 用两段 45° 旋转矩形——GDI 线帽
// 是方的，斜线不用多边形会阶梯；钉住是地图钉剪影，色即状态（暗=未置顶）

// 45° 粗描边：以 (cx,cy) 为中心、方向 (sx,sy)（各 ∈ {-1,1}）、长 len 粗 th 的
// 一根斜“胶囊”。th 与 len 都是 DPI 缩放后传入的。
// 1/√2 用 Q8 定点（181/256 = 0.70703，误差 1e-4，最长 40px 的线也只差 0.004px）：
// 整条绘制路径不碰浮点——窗口过程里的 double 会把浮点支持和整套数学表拖进镜像
static void Stroke45(HDC dc, int cx, int cy, int sx, int sy, int len, int th)
{
    const int dl = (181 * len + 256) >> 9;   // 沿线半长分量（四舍五入，同 Rnd）
    const int dt = (181 * th + 256) >> 9;    // 垂线半粗分量（th ≥ 2，不会退化成 0）
    const int ax = sx * dl, ay = sy * dl;    // 沿线向量
    const int bx = -sy * dt, by = sx * dt;   // 垂线向量
    POINT q[4] = {
        { cx + ax + bx, cy + ay + by },
        { cx + ax - bx, cy + ay - by },
        { cx - ax - bx, cy - ay - by },
        { cx - ax + bx, cy - ay + by },
    };
    Polygon(dc, q, 4);
}

// 关闭 ×：常态暗、悬停亮（底色由 PaintTitleButtons 给）
static void DrawCloseGlyph(HDC dc, RECT r, HBRUSH br)
{
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    HBRUSH ob = (HBRUSH)SelectObject(dc, br);
    Stroke45(dc, cx, cy, -1, -1, S_(10), S_(2));
    Stroke45(dc, cx, cy, +1, -1, S_(10), S_(2));
    SelectObject(dc, ob);
}

// 钉住：地图钉剪影。钉尾三角形的底边埋进圆头里，两段填充视觉上成一整枚
static void DrawPinGlyph(HDC dc, RECT r, HBRUSH br)
{
    int cx = (r.left + r.right) / 2;
    int cy = (r.top + r.bottom) / 2 - S_(1);
    int rad = S_(4);
    HBRUSH ob = (HBRUSH)SelectObject(dc, br);
    Ellipse(dc, cx - rad, cy - rad, cx + rad, cy + rad);
    POINT tail[3] = {
        { cx - rad + S_(1), cy + rad - S_(2) },
        { cx + rad - S_(1), cy + rad - S_(2) },
        { cx, cy + rad + S_(5) },
    };
    Polygon(dc, tail, 3);
    SelectObject(dc, ob);
}

// 设置：优先用 MDL2 的齿轮字形（E713，专业图标语言）；字体缺失时退回
// 几何齿轮——粗笔描中空圆环、八颗短齿压在环缘
static void DrawGearGlyph(HDC dc, RECT r, HBRUSH br, HPEN pen, COLORREF col)
{
    if (g_fontIcon) {
        DrawText1(dc, g_fontIcon, r, L"\xE713", col, DT_CENTER);
        return;
    }
    int cx = (r.left + r.right) / 2, cy = (r.top + r.bottom) / 2;
    int R  = S_(4);                 // 环半径
    int th = S_(2);                 // 齿宽（与环线同宽）
    int tl = S_(2);                 // 齿长
    // 四颗正交齿
    RECT teeth[4] = {
        { cx - th / 2, cy - R - tl, cx - th / 2 + th, cy - R + 1 },
        { cx - th / 2, cy + R - 1,  cx - th / 2 + th, cy + R + tl },
        { cx - R - tl, cy - th / 2, cx - R + 1,       cy - th / 2 + th },
        { cx + R - 1,  cy - th / 2, cx + R + tl,      cy - th / 2 + th },
    };
    for (int i = 0; i < 4; i++) FillRect(dc, &teeth[i], br);
    // 四颗对角齿：复用 45° 胶囊
    HBRUSH ob = (HBRUSH)SelectObject(dc, br);
    int d = (R * 3) / 4;
    Stroke45(dc, cx - d, cy - d, -1, -1, tl, th);
    Stroke45(dc, cx + d, cy - d, +1, -1, tl, th);
    Stroke45(dc, cx - d, cy + d, -1, +1, tl, th);
    Stroke45(dc, cx + d, cy + d, +1, +1, tl, th);
    // 中空圆环：NULL 画刷 + 粗笔
    SelectObject(dc, GetStockObject(NULL_BRUSH));
    HPEN op = (HPEN)SelectObject(dc, pen);
    Ellipse(dc, cx - R, cy - R, cx + R, cy + R);
    SelectObject(dc, op);
    SelectObject(dc, ob);
}

// 按钮一览：悬停/按下胶囊底 + 字形。状态判定集中在同一个循环里，
// PaintTitle 只发一次调用；三枚钮同构，只是字形不同
static void PaintTitleButtons(HDC dc)
{
    for (int b = BTN_PIN; b <= BTN_SET; b++) {
        RECT r = g_btnRect[b];
        BOOL hov = (g_hoverBtn == b), prs = (g_pressBtn == b);
        if (hov || prs) {
            HBRUSH bg = prs ? (b == BTN_CLOSE ? g_brClosePr : g_brBtnPress)
                            : (b == BTN_CLOSE ? g_brClose : g_brCellHi);
            RECT pill = r;
            InflateRect(&pill, -S_(1), -S_(1));
            int rad = (pill.bottom - pill.top) / 2;   // 半高半径 = 全胶囊
            HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
            HBRUSH ob = (HBRUSH)SelectObject(dc, bg);
            RoundRect(dc, pill.left, pill.top, pill.right, pill.bottom, rad, rad);
            SelectObject(dc, op); SelectObject(dc, ob);
        }
        HBRUSH glyph;
        if (b == BTN_CLOSE)
            glyph = hov ? g_brGlyph : g_brPinOff;              // × ：暗 / 亮
        else if (b == BTN_PIN)
            glyph = hov ? g_brGlyph : (g_pinned ? g_brPinOn : g_brPinOff);
        else
            glyph = hov ? g_brGlyph : g_brPinOff;
        if (b == BTN_CLOSE)      DrawCloseGlyph(dc, r, glyph);
        else if (b == BTN_PIN)   DrawPinGlyph(dc, r, glyph);
        else                     DrawGearGlyph(dc, r, glyph, hov ? g_penGlyphW : g_penDimW,
                                               hov ? C_TEXT : C_DIM);
    }
}

static void PaintSidebar(HDC dc, const RECT *clip)
{
    RECT sr = { 0, 0, g_sideW, g_ch };
    FillRect(dc, &sr, g_brSide);
    RECT ln = { g_sideW - 1, 0, g_sideW, g_ch };
    FillRect(dc, &ln, g_brLine);

    RECT hit;
    const int pad = S_(4);
    for (int i = 0; i < g_nGroups; i++) {
        RECT r = GroupRect(i);
        if (r.bottom < g_titleH || r.top > g_ch) continue;
        if (clip && !IntersectRect(&hit, &r, clip)) continue;   // 行不在脏区：整行跳过
        BOOL sel = (i == g_curGroup), hov = (i == g_hoverGroup);
        // 选中/悬停行画成内缩圆角胶囊（选中绿调淡底、悬停格色浅底）——
        // 行与行之间留出呼吸，侧栏不再是一块整板
        RECT pill = r;
        InflateRect(&pill, -S_(1), -S_(2));
        if (sel || hov) {
            HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
            HBRUSH ob = (HBRUSH)SelectObject(dc, sel ? g_brSideSel : g_brCell);
            RoundRect(dc, pill.left, pill.top, pill.right, pill.bottom, S_(8), S_(8));
            SelectObject(dc, op); SelectObject(dc, ob);
        }
        // 选中行左侧圆头竖指示条，文字让开它
        if (sel) {
            int bh = (pill.bottom - pill.top) * 3 / 5;
            int cy = (pill.top + pill.bottom) / 2;
            RECT bar = { pill.left + S_(3), cy - bh / 2,
                         pill.left + S_(3) + g_grpSelBar, cy + bh / 2 };
            HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
            HBRUSH ob = (HBRUSH)SelectObject(dc, g_brAccel);
            RoundRect(dc, bar.left, bar.top, bar.right, bar.bottom, g_grpSelBar, g_grpSelBar);
            SelectObject(dc, op); SelectObject(dc, ob);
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

    // 分组超出可视高度时，右侧画一个细滚动条，让“可以滚”看得见
    int content = SidebarContentH();
    int view = g_ch - g_titleH;
    if (content > view) {
        int trackTop = g_titleH + S_(4);
        int trackH = view - S_(8);
        int thumbH = trackH * view / content;
        if (thumbH < S_(20)) thumbH = S_(20);
        if (thumbH > trackH) thumbH = trackH;
        int maxS = content - view;
        int thumbY = trackTop + (maxS > 0 ? (trackH - thumbH) * g_grpScroll / maxS : 0);
        RECT th = { g_sideW - S_(6), thumbY, g_sideW - S_(3), thumbY + thumbH };
        HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
        HBRUSH ob = (HBRUSH)SelectObject(dc, g_brLine);
        RoundRect(dc, th.left, th.top, th.right, th.bottom, S_(3), S_(3));   // 圆头细条
        SelectObject(dc, op); SelectObject(dc, ob);
    }
}

static void PaintTitle(HDC dc)
{
    RECT ttl = { g_sideW + S_(8), 0, g_cw - g_btnZoneW - S_(8), g_titleH };
    if (FlashActive()) {
        // 启动反馈优先：刚点过启动，先让用户看到结果（悬停/搜索都让位）
        DrawText1(dc, g_fontT, ttl, g_flashText, g_flashColor, DT_CENTER | DT_END_ELLIPSIS);
    } else if (g_filter[0]) {
        // 搜索中：标题栏让位给过滤词（左对齐 + 命中数），悬停详情看小卡片
        WCHAR txt[64];
        wfmt(txt, ACNT(txt), L"搜索: %s (%d·全部分组)", g_filter, ViewCount());
        DrawText1(dc, g_fontT, ttl, txt, C_TEXT, DT_LEFT | DT_END_ELLIPSIS);
    } else {
        DrawText1(dc, g_fontT, ttl, g_hoverText, g_hoverActive ? C_TEXT : C_DIM,
                  DT_CENTER | DT_END_ELLIPSIS);
    }
    PaintTitleButtons(dc);    // 钉住/关闭：悬停底、按下底、字形
    // 标题栏底部 1px 分隔线：与侧栏右边线连贯，把头部与内容区从视觉上分开
    RECT ln = { 0, g_titleH - 1, g_cw, g_titleH };
    FillRect(dc, &ln, g_brLine);
}

static void PaintGrid(HDC dc, const RECT *clip)
{
    const int isz    = IconSize();
    const int n      = ViewCount();               // 一次定表：循环里直读 g_viewIdx
    const int limit  = n > g_slots ? n : g_slots;
    const int rad0   = g_cell / 2 - 1;
    const int rad    = rad0 > S_(12) ? S_(12) : rad0;   // 圆角上限 8→12：默认格宽下约 17%，看得出的柔和
    // 每格要用的缩放量全部提到循环外：每格 5 次 S_、两次除法
    const int lblIn  = S_(2), lblH = S_(14), lblBot = S_(3);
    const int lblTop = lblH + lblBot;             // 标签带从格底往上：lblH 高 + 底部 lblBot
    const int iconX  = (g_cell - isz) / 2;        // 图标在格内的相对位置
    const int iconY  = (g_cell - lblTop - isz) / 2;   // 图标居中于标签带以上（预留量就是标签带本身）
    // 常规格子是无边卡片：NULL_PEN + 格色一枚 RoundRect 搞定，间隙即分隔。
    // 空格 recess 成背景色凹洞 + 低对比细框（看得出是可落位的槽）；悬停/拖动
    // 换 accent 边 + 提亮底。pen/brush 循环外只选一次普通态，少数焦点态/空格
    // 才临时换对象再还原——密集绘制路径不为美化加每格间接层
    HPEN   op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
    HBRUSH ob = (HBRUSH)SelectObject(dc, g_brCell);
    // 例外：手写字体/颜色四件套——密集绘制路径不为每个格子加一次 SelectObject。
    // 它只在格子标签这一处，与不变量 16 的其它点等价
    SetTextColor(dc, C_TEXT);            // 所有格子的标签同色：循环外设一次
    RECT hit;
    for (int row = 0; row * g_cols < limit && row * g_cols < SlotLimit(); row++) {   // 上界是内容坐标下的可视带，不是屏幕容量 g_slots
        int y = RowTop(row);
        if (y >= g_ch) break;                       // 整行在可视区下方
        if (y + g_cell <= g_titleH) continue;       // 整行已滚出上方
        int vi = row * g_cols;
        for (int col = 0; col < g_cols; col++, vi++) {
            int x = ColX(col);
            RECT r = { x, y, x + g_cell, y + g_cell };
            // 脏区剔除：悬停/拖动时只脏 1~2 格，与更新区不相交的整格连 GDI 调用都不发
            if (clip && !IntersectRect(&hit, &r, clip)) continue;
            int ii = vi < n ? g_viewIdx[vi] : -1;   // 视图表直读：省掉脏检查与边界重验
            BOOL empty = (ii < 0 || !g_items[ii].path[0]);
            BOOL hov = (vi == g_hoverCell) && ii >= 0;
            // 拖动标示两路共用：内部排序（g_dragging）与外部 OLE 拖放（g_extDrag，
            // 无按下格概念）互斥，任一激活时落点格画常规底 + accent 边
            BOOL drag = (g_dragging && (vi == g_pressCell ||
                                        (g_dropIn && vi == g_dropCell && vi != g_pressCell)))
                     || (g_extDrag && g_dropIn && vi == g_dropCell);
            if (hov || drag) {          // 焦点态：accent 边 + 提亮底（悬停）/常规底（拖动标示）
                SelectObject(dc, g_penAccent);
                SelectObject(dc, hov ? g_brCellHi : g_brCell);
                RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
                SelectObject(dc, GetStockObject(NULL_PEN));
                SelectObject(dc, g_brCell);
            } else if (!g_gridLines) { // 网格隐去：卡片/凹洞都不画，空格完全隐形
                if (empty) continue;
            } else if (empty) {         // 空格：背景色凹洞 + 低对比细框，无图标/名字
                SelectObject(dc, g_penLine);
                SelectObject(dc, g_brBG);
                RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
                SelectObject(dc, GetStockObject(NULL_PEN));
                SelectObject(dc, g_brCell);
                continue;
            } else {                    // 常规无边卡片：对象已是普通态，直接一枚 RoundRect
                RoundRect(dc, r.left, r.top, r.right, r.bottom, rad, rad);
            }
            // 空槽到此为止：它没有图标/名字，而 ii 此时是 -1（槽位在视图条目之外）——
            // 往下走就是 g_items[-1] 越界读写。外部拖放在空槽上悬停即可触发
            if (empty) continue;
            if (!g_items[ii].iconTried) EnsureIcon(ii);     // 已解析的格子省一次调用
            // 滚动露出条带只切到格子的一段：图标/文字各自与脏区不相交就跳过，
            // 省掉 GDI 裁剪前的字形整形/图标解码开销（整格重绘时两判定恒真）
            if (g_items[ii].icon) {
                RECT ir = { x + iconX, y + iconY, x + iconX + isz, y + iconY + isz };
                if (!clip || IntersectRect(&hit, &ir, clip))
                    DrawIconEx(dc, x + iconX, y + iconY, g_items[ii].icon, isz, isz,
                               0, NULL, DI_NORMAL);
            }
            RECT lr = { x + lblIn, y + g_cell - lblTop,
                        x + g_cell - lblIn, y + g_cell - lblBot };
            // 例外：格子标签也手写四件套——每格一次 SelectObject 不值得，文字色循环外已设
            if (!clip || IntersectRect(&hit, &lr, clip))
                DrawTextW(dc, g_items[ii].name, -1, &lr,
                          DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        }
    }
    SelectObject(dc, ob); SelectObject(dc, op);
}

// clip = 双缓冲路径的更新区（就是 memDC 当前的裁剪区，WM_PAINT 直接传入，
// 不必每次绘制再 GetClipBox 问一遍）；NULL = 直绘兜底，全画
static void PaintWindow(HDC dc, const RECT *clip)
{
    RECT rc = { 0, 0, g_cw, g_ch };
    FillRect(dc, &rc, g_brBG);           // DC 带裁剪时本条只碰脏区
    // 例外：三个绘制段共用同一正文字体/透明背景，选一次就够——各段自绘文字（如格子
    // 标签）直接用，不各自 SelectObject；单行文字仍然走 DrawText1（它自己选/还原）
    HFONT old = (HFONT)SelectObject(dc, g_font);
    SetBkMode(dc, TRANSPARENT);

    RECT hit;
    RECT sr = { 0, 0, g_sideW, g_ch };
    RECT tr = { 0, 0, g_cw, g_titleH };
    RECT gr = { g_sideW, g_titleH, g_cw, g_ch };
    if (!clip || IntersectRect(&hit, &sr, clip)) PaintSidebar(dc, clip);
    if (!clip || IntersectRect(&hit, &tr, clip)) PaintTitle(dc);
    if (!clip || IntersectRect(&hit, &gr, clip)) PaintGrid(dc, clip);
    // 小卡片最后画：压在侧栏/标题/格子之上；脏区不碰卡片时整段跳过
    if (g_cardOn && (!clip || IntersectRect(&hit, &g_cardRect, clip))) DrawCard(dc);
    // 窗口外缘 1px 圆角描边：暗色面板在任意桌面上都有清晰边界。
    // 只在脏区触及四缘时画（内部悬停重绘不碰它），空心刷只描边不填底
    if (!clip || clip->left <= 0 || clip->top <= 0 ||
        clip->right >= g_cw || clip->bottom >= g_ch) {
        HPEN op = (HPEN)SelectObject(dc, g_penLine);
        HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
        RoundRect(dc, 0, 0, g_cw, g_ch, WIN_RADIUS, WIN_RADIUS);   // 外框比内部元素大一档，嵌套才不咬边
        SelectObject(dc, op); SelectObject(dc, ob);
    }
    SelectObject(dc, old);
}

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

static PFN_GetOpenFileNameW GetOpenFileProc(void)
{
    static FARPROC p;
    return (PFN_GetOpenFileNameW)LazyProc(&p, "GetOpenFileNameW");
}

// ---------------------------------------------------------------- 对话框
// 字段/输入框容量：RunDialog 的 n 必须 ≤ 它。以前这个 10 在四处各写一遍（两个数组、
// 拷贝循环的上界），而 g_dlg.n 反倒没夹：谁传个 11 进来，建控件/取值/校验三个循环
// 都按 11 跑，写穿栈。R111 跑 /analyze 的 C6385 就是这条的自动告警
#define DLG_MAX_FIELDS 10

typedef struct {
    HWND     hwnd;
    WCHAR    title[64];
    DlgField f[DLG_MAX_FIELDS];
    int      n;
    HWND     ed[DLG_MAX_FIELDS];
    BOOL     ok;
    BOOL     settings;                // TRUE = 设置页（控件现建，字段表不用）
    int      dlgW, rowH, labW, titleH, browseW;
} DlgCtx;

static DlgCtx g_dlg;      // 模态小窗（属性/重命名/取色/热键捕获）共用
static DlgCtx g_set;      // 设置页独立上下文：非模态，可与模态窗并存

static DlgCtx *DlgCtxOf(HWND h)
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

static void BrowseForFile(HWND edit)
{
    WCHAR file[MAX_PATH] = L"";
    GetWindowTextW(edit, file, MAX_PATH);
    OPENFILENAMEW of;
    ZeroMemory(&of, sizeof of);
    of.lStructSize = sizeof of;
    of.hwndOwner = g_dlg.hwnd;
    of.lpstrFilter = L"程序\0*.exe;*.lnk;*.bat;*.cmd\0所有文件\0*.*\0\0";
    of.lpstrFile = file;
    of.nMaxFile = MAX_PATH;
    // OFN_NOCHANGEDIR：浏览对话框默认会把进程当前目录改成用户看过的目录，
    // 而无工作目录的条目直启时 lpCurrentDirectory=NULL（继承我们的 CWD）——
    // 不拦这一下，浏览过一次之后所有启动的 CWD 都漂了
    of.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_EXPLORER | OFN_NOCHANGEDIR;
    PFN_GetOpenFileNameW fn = GetOpenFileProc();
    if (fn && fn(&of)) SetWindowTextW(edit, file);
}

// ---------------------------------------------------------------- 设置页
// 即时生效的开关页：没有确定/取消语义，改一项落一项，关闭按钮只是走人。
// 控件全部自绘：选择项是胶囊、布尔项是滑动开关，与主窗同一视觉语言
static int     s_dlgHot;      // 悬停中的控件 ID（0=无）
static WNDPROC s_btnProc;     // 子类化前的按钮过程（所有按钮共用系统过程）

// 悬停反馈：owner-draw 按钮自己收鼠标消息，父窗看不到；子类化后记下悬停 ID，
// 重绘时提亮。离开用 TrackMouseEvent 收尾
static LRESULT CALLBACK SettingsBtnProc(HWND h, UINT m, WPARAM w, LPARAM l)
{
    int id = GetDlgCtrlID(h);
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

static HWND SettingsCtl(HWND h, const WCHAR *cls, const WCHAR *txt, DWORD style,
                        int x, int y, int w, int ht, int id)
{
    HWND c = CreateWindowExW(0, cls, txt, WS_CHILD | WS_VISIBLE | style,
                             x, y, w, ht, h, (HMENU)(INT_PTR)id, g_inst, NULL);
    if (c) SendMessageW(c, WM_SETFONT, (WPARAM)g_font, TRUE);
    return c;
}

static HWND SettingsBtn(HWND h, const WCHAR *txt, int x, int y, int w, int ht, int id)
{
    HWND b = SettingsCtl(h, L"BUTTON", txt, WS_TABSTOP | BS_OWNERDRAW, x, y, w, ht, id);
    if (b) {
        WNDPROC old = (WNDPROC)SetWindowLongPtrW(b, GWLP_WNDPROC, (LONG_PTR)SettingsBtnProc);
        if (!s_btnProc) s_btnProc = old;
    }
    return b;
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

    switch (id) {
    case IDS_THEME_DARK:
    case IDS_THEME_LIGHT:
    case IDS_DOCK_OFF: case IDS_DOCK_TOP: case IDS_DOCK_LEFT: case IDS_DOCK_RIGHT:
    case IDS_DOCK_BOTTOM: {
        BOOL on;
        if (id == IDS_THEME_DARK || id == IDS_THEME_LIGHT)
            on = g_theme == (id == IDS_THEME_DARK ? THEME_DARK : THEME_LIGHT);
        else
            on = g_dock == id - IDS_DOCK_OFF;
        DrawRoundFill(dc, r, on ? g_brAccent : prs ? g_brBtnPress : hov ? g_brCellHi : g_brCell,
                      on ? g_penAccent : g_penLine, 0);
        DrawText1(dc, g_font, r, txt, on ? C_ON_ACCENT : hov ? C_TEXT : C_DIM, DT_CENTER);
        break;
    }
    case IDS_PIN:
    case IDS_AUTOSTART:
    case IDS_GRIDLINES: {
        BOOL on = (id == IDS_PIN) ? g_pinned : (id == IDS_AUTOSTART) ? g_autostart : g_gridLines;
        int sw = S_(34), sh = S_(20);
        int top = r.top + (r.bottom - r.top - sh) / 2;
        RECT tr = { r.left, top, r.left + sw, top + sh };
        DrawRoundFill(dc, tr, on ? g_brAccent : hov ? g_brCellHi : g_brLine,
                      on ? g_penAccent : g_penLine, 0);
        int kr = sh / 2 - S_(2);
        int kx = on ? tr.right - sh / 2 : tr.left + sh / 2;
        HBRUSH ob = (HBRUSH)SelectObject(dc, on ? g_brWhite : g_brPinOff);
        HPEN op = (HPEN)SelectObject(dc, GetStockObject(NULL_PEN));
        Ellipse(dc, kx - kr, top + sh / 2 - kr, kx + kr, top + sh / 2 + kr);
        SelectObject(dc, op); SelectObject(dc, ob);

        WCHAR *hint = SplitField(txt);
        // 例外：量宽与画字必须同一字体，DrawText1 用完就还原字体，量不到
        HFONT old = (HFONT)SelectObject(dc, g_font);
        SetBkMode(dc, TRANSPARENT);
        RECT lr = { tr.right + S_(10), r.top, r.right, r.bottom };
        SetTextColor(dc, C_TEXT);
        DrawTextW(dc, txt, -1, &lr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        if (hint && hint[0]) {
            SIZE sz;
            GetTextExtentPoint32W(dc, txt, (int)wlen_(txt), &sz);
            RECT hr = lr;
            hr.left += sz.cx + S_(8);
            SetTextColor(dc, C_DIM);
            DrawTextW(dc, hint, -1, &hr, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        }
        SelectObject(dc, old);
        break;
    }
    case DLG_CANCEL:                  // 关闭 = 主按钮，强调色底
        DrawRoundFill(dc, r, g_brAccent, g_penAccent, 0);
        DrawText1(dc, g_font, r, txt, C_ON_ACCENT, DT_CENTER);
        break;
    case IDS_HOTKEY: {                // 键名左对齐 + 右侧提示
        DrawRoundFill(dc, r, prs ? g_brBtnPress : hov ? g_brCellHi : g_brCell,
                      hov ? g_penAccent : g_penLine, 0);
        WCHAR *hint = SplitField(txt);
        RECT lr = r;
        InflateRect(&lr, -S_(12), 0);
        DrawText1(dc, g_font, lr, txt, C_TEXT, DT_LEFT);
        if (hint && hint[0]) DrawText1(dc, g_font, lr, hint, C_DIM, DT_RIGHT);
        break;
    }
    default: {                        // 「颜色与透明度...」等普通胶囊
        // 自定义主题生效时点亮：否则外观行深色/浅色都不亮，看不出当前是哪套色
        BOOL on = (id == IDS_THEME_CUSTOM && g_theme == THEME_CUSTOM);
        BOOL off = (di->itemState & ODS_DISABLED) != 0;   // 数值行碰边界：按钮看起来就该点不动
        // 禁用 = 面板色无边框：比格子色凹一档，且少了描边，两套主题下都读得出“点不动”
        HPEN bp = off ? (HPEN)GetStockObject(NULL_PEN) : (on || hov) ? g_penAccent : g_penLine;
        DrawRoundFill(dc, r, off ? g_brPanel : prs ? g_brBtnPress : hov ? g_brCellHi : g_brCell, bp, 0);
        DrawText1(dc, g_font, r, txt, off ? C_DIM : on ? C_ACCEL : C_TEXT, DT_CENTER);
        break;
    }
    }
    // 键盘焦点虚线框：Tab 导航时看得见当前停在哪个控件
    if (di->itemState & ODS_FOCUS) {
        RECT fr = r;
        InflateRect(&fr, -S_(3), -S_(3));
        DrawFocusRect(dc, &fr);
    }
}

// 数值行两侧按钮的可用态：到边界就禁掉（点不动的按钮比“点了没反应”好懂）
static void StepLimits(HWND h)
{
    EnableWindow(GetDlgItem(h, IDS_OPACITY_DEC), g_opacity > OPACITY_MIN);
    EnableWindow(GetDlgItem(h, IDS_OPACITY_INC), g_opacity < OPACITY_MAX);
    EnableWindow(GetDlgItem(h, IDS_CELL_DEC),    g_cellBase > CELL_BASE_MIN);
    EnableWindow(GetDlgItem(h, IDS_CELL_INC),    g_cellBase < CELL_BASE_MAX);
}

// 一行的右对齐标签：左缘、右内缩、文字高三处几何只写在这一个函数里；
// 设置页 8 行与模态框逐行共用（两边的 ly 由各自的节奏算）
static HWND RowLabel(HWND h, const WCHAR *text, int ly, int labW, int id)
{
    return SettingsCtl(h, L"STATIC", text, SS_RIGHT, S_(12), ly, labW - S_(8), S_(18), id);
}

static void CreateSettingsPage(HWND h)
{
    DlgCtx *c = DlgCtxOf(h);
    s_dlgHot = 0;
    int labW = c->labW;
    int cx = S_(16) + labW;                  // 控件列起点
    int rowH = c->rowH;
    int chipH = S_(26);
    int y = c->titleH + S_(16);
    int ly = y + (chipH - S_(18)) / 2;       // 文本标签与胶囊垂直居中对齐
    WCHAR key[64], t[40];

    // 行1：外观 = 两枚选择胶囊 + 取色入口
    RowLabel(h, L"外观:", ly, labW, 0);
    SettingsBtn(h, L"深色", cx, y, S_(72), chipH, IDS_THEME_DARK);
    SettingsBtn(h, L"浅色", cx + S_(80), y, S_(72), chipH, IDS_THEME_LIGHT);
    SettingsBtn(h, L"颜色与透明度...", cx + S_(168), y, S_(176), chipH, IDS_THEME_CUSTOM);
    y += rowH; ly += rowH;

    // 行2：置顶（开关 + 文案在同一自绘控件里）
    RowLabel(h, L"窗口:", ly, labW, 0);
    SettingsBtn(h, L"置顶窗口", cx, y, S_(200), chipH, IDS_PIN);
    y += rowH; ly += rowH;

    // 行3：格子线条（关掉后整个网格隐去，只留图标与文字）
    RowLabel(h, L"格子:", ly, labW, 0);
    SettingsBtn(h, L"显示格子线条|关闭后只留图标", cx, y, S_(300), chipH, IDS_GRIDLINES);
    y += rowH; ly += rowH;

    // 行3：贴边唤出（五选一胶囊：四条边都能贴）
    RowLabel(h, L"贴边唤出:", ly, labW, 0);
    static const WCHAR *docks[5] = { L"不贴边", L"贴上沿", L"贴左沿", L"贴右沿", L"贴下沿" };
    for (int i = 0; i < 5; i++)
        SettingsBtn(h, docks[i], cx + i * S_(72), y, S_(66), chipH, IDS_DOCK_OFF + i);   // 五枚要收窄：66+72=138 步进，整行仍在页内
    y += rowH; ly += rowH;

    // 行4：唤醒快捷键（键名 + 右侧“点击修改”）
    RowLabel(h, L"唤醒键:", ly, labW, 0);
    HotkeyName(t, ACNT(t));
    wfmt(key, ACNT(key), L"%s|点击修改", t);
    SettingsBtn(h, key, cx, y, S_(220), chipH, IDS_HOTKEY);
    y += rowH; ly += rowH;

    // 行5：开机自启动
    RowLabel(h, L"启动:", ly, labW, 0);
    SettingsBtn(h, L"开机自启动|下次开机生效", cx, y, S_(300), chipH, IDS_AUTOSTART);
    y += rowH; ly += rowH;

    // 行6：不透明度（Ctrl+滚轮不管这个，取色框里还要手输 30..100）
    RowLabel(h, L"不透明度:", ly, labW, 0);
    SettingsBtn(h, L"-", cx, y, S_(30), chipH, IDS_OPACITY_DEC);
    wfmt(t, ACNT(t), L"%d", g_opacity);
    SettingsCtl(h, L"STATIC", t, SS_CENTER | SS_CENTERIMAGE, cx + S_(34), y, S_(46), chipH, IDS_OPACITY_VAL);
    SettingsBtn(h, L"+", cx + S_(84), y, S_(30), chipH, IDS_OPACITY_INC);
    y += rowH; ly += rowH;

    // 行7：格子大小（与 Ctrl+滚轮同一函数，只是这里才可发现）
    RowLabel(h, L"格子大小:", ly, labW, 0);
    SettingsBtn(h, L"-", cx, y, S_(30), chipH, IDS_CELL_DEC);
    wfmt(t, ACNT(t), L"%d", g_cellBase);
    SettingsCtl(h, L"STATIC", t, SS_CENTER | SS_CENTERIMAGE, cx + S_(34), y, S_(46), chipH, IDS_CELL_VAL);
    SettingsBtn(h, L"+", cx + S_(84), y, S_(30), chipH, IDS_CELL_INC);

    // 关闭：主按钮
    int by = c->titleH + SET_PAD_TOP + SET_ROWS * c->rowH + DLG_GAP_BTN;
    SettingsBtn(h, L"关闭", c->dlgW - S_(16) - S_(96), by, S_(96), S_(32), DLG_CANCEL);
    StepLimits(h);
}

// 主题/换色后，子控件也要按新配色重绘（它们各自缓存了背景/文字色）
static void InvalidateDlgChildren(HWND h)
{
    for (HWND c = GetWindow(h, GW_CHILD); c; c = GetWindow(c, GW_HWNDNEXT))
        InvalidateRect(c, NULL, FALSE);
}

// 设置页数值行：改完把中间那一格同步过去（STATIC 不会自己跟着变量走）
static void StepValue(HWND h, int id, int v)
{
    WCHAR t[8];
    wfmt(t, ACNT(t), L"%d", v);
    SetWindowTextW(GetDlgItem(h, id), t);
}

// 设置页即时生效：改一项落一项，对话框不关闭
static void HandleSettingsCommand(HWND h, int id, int code)
{
    if (code != BN_CLICKED) return;
    switch (id) {
    case IDS_THEME_DARK:
    case IDS_THEME_LIGHT:
        SetThemePreset(id == IDS_THEME_DARK ? THEME_DARK : THEME_LIGHT);
        InvalidateRect(h, NULL, FALSE);   // 对话框底色跟着换
        InvalidateDlgChildren(h);         // 胶囊选中态 / 文字色
        break;
    case IDS_THEME_CUSTOM: {
        // 设置页非模态：取色框以设置页为 owner（模态于它），关掉后设置页仍在
        ShowAppearanceDialog(h);
        InvalidateRect(h, NULL, FALSE);
        InvalidateDlgChildren(h);
        break;
    }
    case IDS_PIN:
        TogglePin();
        InvalidateRect(GetDlgItem(h, IDS_PIN), NULL, FALSE);
        break;
    case IDS_AUTOSTART:
        ToggleAutostart();
        InvalidateRect(GetDlgItem(h, IDS_AUTOSTART), NULL, FALSE);
        break;
    case IDS_GRIDLINES:
        g_gridLines = !g_gridLines;
        SaveConfig();
        InvalidateRect(h, NULL, FALSE);
        InvalidateRect(GetDlgItem(h, IDS_GRIDLINES), NULL, FALSE);
        InvalidateRect(g_hwnd, NULL, FALSE);     // 主面板网格立即重绘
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
    case IDS_CELL_INC: {
        int before = g_cellBase;
        ApplyCellBase(g_cellBase + (id == IDS_CELL_INC ? 4 : -4));   // 与 Ctrl+滚轮同一步长
        if (g_cellBase == before) break;
        SaveConfig();                            // ApplyCellBase 只置脏位，面板关掉前不落盘
        break;
    }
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
            WCHAR t[40], buf[64];
            HotkeyName(t, ACNT(t));
            wfmt(buf, ACNT(buf), L"%s|点击修改", t);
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

// ---------------------------------------------------------------- 对话框：消息处理
// 与主窗同一风格：每条消息一个小函数，DlgProc 只做分发

static void OnDlgCreate(HWND h)
{
    DlgCtx *c = DlgCtxOf(h);
    if (c->settings) { CreateSettingsPage(h); return; }
    int y = c->titleH + DLG_PAD_TOP;
    for (int i = 0; i < c->n; i++) {
        RowLabel(h, c->f[i].label, y + S_(4), c->labW, 2000 + i);
        int ex = S_(16) + c->labW;
        int ew = c->dlgW - ex - DLG_PAD - (c->f[i].mode ? c->browseW + S_(6) : 0);
        HWND ed = CreateWindowExW(0, L"EDIT", c->f[i].buf,
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_GROUP | ES_AUTOHSCROLL,
                                  ex, y, ew, S_(23), h,
                                  (HMENU)(INT_PTR)(ID_EDIT_BASE + i), g_inst, NULL);
        SendMessageW(ed, WM_SETFONT, (WPARAM)g_font, TRUE);
        // 编辑框默认吃 32767 个字符，而字段只有 cch 那么长：超出部分在 OK 时被
        // GetWindowTextW 静默截断（名称 47 字、参数 191 字）。把上限压到字段容量，
        // 超了当场就不接受输入——看得见的拒绝，好过看不见的丢字
        SendMessageW(ed, EM_SETLIMITTEXT, (WPARAM)(c->f[i].cch - 1), 0);
        c->ed[i] = ed;
        if (c->f[i].mode) {
            HWND b = CreateWindowExW(0, L"BUTTON",
                                     c->f[i].mode == 2 ? L"选色..." : L"浏览(&B)...",
                                     WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                     c->dlgW - DLG_PAD - c->browseW, y, c->browseW, S_(23),
                                     h, (HMENU)(INT_PTR)(DLG_BROWSE + i), g_inst, NULL);
            SendMessageW(b, WM_SETFONT, (WPARAM)g_font, TRUE);
        }
        y += c->rowH;
    }
    int bw = S_(84), bh = DLG_BTN_H;
    int by = c->titleH + DLG_PAD_TOP + c->n * c->rowH + DLG_GAP_BTN;
    // 恢复默认：只有带颜色字段的框（外观设置）才建，属性/重命名框不该有
    BOOL hasColor = FALSE;
    for (int i = 0; i < c->n; i++) if (c->f[i].mode == 2) hasColor = TRUE;
    if (hasColor) {
        HWND rst = CreateWindowExW(0, L"BUTTON", L"恢复默认",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                   DLG_PAD, by, S_(96), bh, h,
                                   (HMENU)(INT_PTR)DLG_RESET, g_inst, NULL);
        SendMessageW(rst, WM_SETFONT, (WPARAM)g_font, TRUE);
    }
    HWND ok = CreateWindowExW(0, L"BUTTON", L"确定",
                              WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                              c->dlgW - DLG_PAD - bw * 2 - S_(8), by, bw, bh,
                              h, (HMENU)(INT_PTR)DLG_OK, g_inst, NULL);
    HWND cancel = CreateWindowExW(0, L"BUTTON", L"取消",
                                  WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_OWNERDRAW,
                                  c->dlgW - DLG_PAD - bw, by, bw, bh,
                                  h, (HMENU)(INT_PTR)DLG_CANCEL, g_inst, NULL);
    SendMessageW(ok, WM_SETFONT, (WPARAM)g_font, TRUE);
    SendMessageW(cancel, WM_SETFONT, (WPARAM)g_font, TRUE);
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
    RECT tr = { S_(14), 0, rc.right - S_(14), c->titleH };
    WCHAR ttl[64] = L"";
    GetWindowTextW(h, ttl, 64);
    DrawText1(dc, g_fontT, tr, ttl, C_TEXT, DT_LEFT | DT_END_ELLIPSIS);
    // 外缘 1px 描边：圆角窗体在浅色桌面上也有清晰边界
    HPEN op = (HPEN)SelectObject(dc, g_penLine);
    HBRUSH ob = (HBRUSH)SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, 0, 0, rc.right, rc.bottom, WIN_RADIUS, WIN_RADIUS);
    SelectObject(dc, op); SelectObject(dc, ob);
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
    case WM_CTLCOLORSTATIC:  { int cid = GetDlgCtrlID((HWND)l);
                               SetBkMode((HDC)w, TRANSPARENT);
                               // 数值行的读数用正文色：和标签同色就看不出“这是当前值”
                               SetTextColor((HDC)w, (cid == IDS_OPACITY_VAL || cid == IDS_CELL_VAL) ? C_TEXT : C_DIM);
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
    while (GetMessageW(&msg, NULL, 0, 0)) {
        // 模态期间主窗被销毁（托盘「退出」）→ 这条 WM_QUIT 属于进程，转发出去再退。
        // 不转发则外层循环永远等不到退出消息，留下无窗无托盘的僵尸进程
        if (msg.message == WM_QUIT) {
            if (!IsWindow(g_hwnd)) PostQuitMessage((int)msg.wParam);
            break;
        }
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
static BOOL RunDialog(HWND owner, const WCHAR *title, void *fields, int n)
{
    DlgField *f = (DlgField *)fields;
    ZeroMemory(&g_dlg, sizeof g_dlg);
    // 先夹计数再拷：只夹拷贝循环而 g_dlg.n 照旧，建控件/取值/校验三个循环都还按原 n 跑
    if (n > DLG_MAX_FIELDS) n = DLG_MAX_FIELDS;
    for (int i = 0; i < n; i++) g_dlg.f[i] = f[i];
    g_dlg.n = n;
    wcpy(g_dlg.title, ACNT(g_dlg.title), title);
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

    DlgCtx *c = &g_set;
    ZeroMemory(c, sizeof *c);
    wcpy(c->title, ACNT(c->title), L"设置");
    c->dlgW    = S_(540);
    c->titleH  = TITLEBAR_H;
    c->rowH    = S_(40);
    c->labW    = DLG_LABEL_W;
    c->settings = TRUE;
    int dlgH = c->titleH + SET_PAD_TOP + SET_ROWS * c->rowH + DLG_GAP_BTN + S_(32) + S_(16);

    c->hwnd = CreateCenteredPopup(g_hwnd, DLG_CLASS, c->title, c->dlgW, dlgH, &g_set);
    if (!c->hwnd) return;
    ShowWindow(c->hwnd, SW_SHOW);
    ForceForeground(c->hwnd);
}

static void CloseSettings(void)
{
    if (g_set.hwnd && IsWindow(g_set.hwnd))
        DestroyWindow(g_set.hwnd);     // WM_DESTROY 里清句柄
}

// 外部（标题栏钉子/托盘等）改了状态：让设置页的开关跟着刷新
static void RefreshSettings(void)
{
    if (g_set.hwnd && IsWindow(g_set.hwnd)) {
        // 读数不会自己跟着变量走：外观框里改完不透明度，页上的数字得同步
        StepValue(g_set.hwnd, IDS_OPACITY_VAL, g_opacity);
        StepValue(g_set.hwnd, IDS_CELL_VAL, g_cellBase);
        StepLimits(g_set.hwnd);       // 尺寸可能被 Ctrl+滚轮顶到边界，按钮可用态跟着变
        InvalidateRect(g_set.hwnd, NULL, FALSE);
        InvalidateDlgChildren(g_set.hwnd);
    }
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
        Notify(L"外观设置：颜色项超过对话框能放下的行数（要加颜色得先改 DLG_MAX_FIELDS）");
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
// 运行时画一个 2x2 格子图标：不必引入 .ico 资源，保持单文件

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
    if (!g_trayIcon) return;
    WCHAR tip[64];
    BuildTrayTip(tip, ACNT(tip));
    if (!wcmp_(tip, g_nid.szTip)) return;
    wcpy(g_nid.szTip, ACNT(g_nid.szTip), tip);
    // NIF_SHOWTIP 不能省：NOTIFYICON_VERSION_4 行为下不带它，shell 存下
    // szTip 却不弹悬停提示——鼠标浮动到托盘图标上什么都没有
    g_nid.uFlags = NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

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
    if (!g_trayIcon) return;
    NOTIFYICONDATAW nid = g_nid;               // 结构拷贝：cbSize/hWnd/uID 等照旧
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;               // 信息级：不发声不闪烁
    wcpy(nid.szInfo, ACNT(nid.szInfo), text);
    nid.uTimeout = 8000;
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

static void TrayAdd(void)
{
    if (!g_trayIcon) {
        g_traySz = GetSystemMetrics(SM_CYSMICON);
        g_trayIcon = MakeTrayIcon(g_traySz);
    }
    if (!g_trayIcon) return;

    ZeroMemory(&g_nid, sizeof g_nid);
    g_nid.cbSize = sizeof g_nid;
    g_nid.hWnd = g_hwnd;
    g_nid.uID = TRAY_ID;
    // NIF_SHOWTIP 与 NIF_TIP 必须同时给：V4 行为下只给 NIF_TIP 的话，
    // szTip 存得进去但悬停时不弹提示（鼠标浮动托盘什么都没有）
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    g_nid.uCallbackMessage = WM_TRAY;
    g_nid.hIcon = g_trayIcon;
    BuildTrayTip(g_nid.szTip, ACNT(g_nid.szTip));
    // NIM_ADD 失败=图标已存在（Explorer 没重启但 TaskbarCreated 误报、
    // 或重复添加）：静默失败会让托盘里什么都没有，回落 NIM_MODIFY 刷内容
    if (!Shell_NotifyIconW(NIM_ADD, &g_nid))
        Shell_NotifyIconW(NIM_MODIFY, &g_nid);
    g_nid.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &g_nid);
}

static void TrayRemove(void)
{
    NOTIFYICONDATAW nid;
    ZeroMemory(&nid, sizeof nid);
    nid.cbSize = sizeof nid;
    nid.hWnd = g_hwnd;
    nid.uID = TRAY_ID;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    if (g_trayIcon) { DestroyIcon(g_trayIcon); g_trayIcon = NULL; }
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
    case IDM_EXIT:         ExitApp();                               return TRUE;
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
        if (!virt) {
            AppendMenuW(m, MF_STRING, IDM_ADMIN, L"以管理员身份运行");
            AppendMenuW(m, MF_STRING, IDM_LOC, L"打开文件位置");
        }
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING, IDM_INS_SLOT, L"在此插入格子");
    AppendMenuW(m, MF_STRING, IDM_DEL_SLOT, L"删除格子");
    if (hasItem) AppendMenuW(m, MF_STRING, IDM_CLR_SLOT, L"清空格子");
    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    if (g_undoN) AppendMenuW(m, MF_STRING, IDM_UNDO, L"撤销(&U)\tCtrl+Z");
    if (g_redoN) AppendMenuW(m, MF_STRING, IDM_REDO, L"重做(&R)\tCtrl+Y");
    if (hasItem) AppendMenuW(m, MF_STRING, IDM_PROPS, L"格子属性(&P)...");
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
        if (RunDialog(g_hwnd, L"格子属性", f, 4)) {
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
        AppendMenuW(m, MF_STRING, IDM_GRP_DEL, L"删除该分组");
        AppendMenuW(m, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(m, MF_STRING, IDM_GRP_NEW, L"新建分组");
    int cmd = PopupAt(m);
    if (cmd == IDM_GRP_RENAME && gi >= 0 && gi < g_nGroups) {
        // 改副本、确认才落地：模态框直接写分组名字的话，「先压栈」就压在了改动之前，
        // 不压栈则重命名永远不可撤销（Ctrl+Z 会越过它去撤上一次）
        WCHAR nm[SZ_GROUP_NAME];
        wcpy(nm, ACNT(nm), g_groups[gi].name);
        DlgField f[1] = { { L"名称(N):", nm, ACNT(nm), 0 } };
        if (RunDialog(g_hwnd, L"重命名分组", f, 1)) {
            UndoPush();
            GroupSetName(gi, nm);
            SyncAndSave();
        }
    } else if (cmd == IDM_GRP_DEL) {
        DeleteGroup(gi);
        SyncAndSave();       // 悬停行可能随删组失效：统一收尾重算（原手滚缺 UpdateHoverText）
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
static ULONGLONG s_lastMoveAt;  // 最近一次按住左键的移动时刻：UI 线程定时器读（x64 对齐 64 位读原子）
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
        s_lastMoveAt = GetTickCount64();   // 定时器据此要求“停住”才唤醒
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
    int d = (short)HIWORD(p->mouseData);
    PostMessageW(g_hwnd, WM_APP_WHEEL, (WPARAM)(short)d, MAKELPARAM(c.x, c.y));
    return TRUE;
}

static LRESULT CALLBACK MouseProc(int nCode, WPARAM wParam, LPARAM lParam)
{
    // 跨线程读 UI 态（g_hwnd/g_dlgOpen/IsWindowVisible）：按构造无害——
    // g_hwnd 在本线程创建前就已赋值（WM_CREATE 先于 CreateThread），
    // g_dlgOpen 是单字节标志（x86 对齐读写不可撕裂），IsWindowVisible 是
    // 窗口管理器的内核态读取。最坏情况是慢一拍（晚一个事件才看到状态
    // 变化），不产生错误动作。s_* 全是本线程私有，不共享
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
    while (GetMessageW(&msg, NULL, 0, 0)) {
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

// 特殊主键的可读名：查表比 15 个 case 短，也免了每次调用的分支链
static const struct { UINT vk; const WCHAR *name; } VK_NAMES[] = {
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
    g_alpha = AlphaMax();   // 状态与窗口一致：显示与否由 ShowWindow/淡入决定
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

// 离屏双缓冲：隐藏即释放（~2MB commit，挂托盘时纯占窝），
// 首绘/尺寸变化时惰性重建（OnSize 必重建保尺寸配对，OnPaint 兜底）
static void ReleaseMemBuffer(void)
{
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

static void OnSize(HWND h, LPARAM l)
{
    g_cw = LOWORD(l);
    g_ch = HIWORD(l);
    UpdateCell();       // 横向铺满的正方格宽随窗口变化
    // 离屏缓冲按新尺寸重建：先放旧的再惰性建新的（失败则 OnPaint 直绘兜底）
    ReleaseMemBuffer();
    EnsureMemBuffer(h);
    int rad = WIN_RADIUS;
    HRGN rgn = CreateRoundRectRgn(0, 0, g_cw + 1, g_ch + 1, rad, rad);
    if (rgn) SetWindowRgn(h, rgn, TRUE);
    ClampScroll();
    ClampGrpScroll();
    RefreshHoverView();  // 尺寸变了：布局重排，文字与卡片一起重锚
    InvalidateRect(h, NULL, FALSE);
}

// WS_POPUP 无边框：手动给边缘 6px 命中区，窗口才能拉伸。
// 不在边缘返回 0（HTNOWHERE），调用方转交 DefWindowProc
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
    // 托盘图标同理：shell 按任务栏所在显示器的 DPI 要图标，尺寸变了不重建
    // 就被拉伸发虚（多显示器跨屏场景）
    if (g_trayIcon) {
        int tsz = GetSystemMetrics(SM_CYSMICON);
        if (tsz != g_traySz) {
            DestroyIcon(g_trayIcon);
            g_trayIcon = MakeTrayIcon(tsz);
            if (g_trayIcon) {
                g_traySz = tsz;
                g_nid.hIcon = g_trayIcon;
                g_nid.uFlags = NIF_ICON;
                Shell_NotifyIconW(NIM_MODIFY, &g_nid);
            }
        }
    }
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
    SetWindowPos(h, NULL, r.left, r.top, r.right - r.left, r.bottom - r.top,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

static void OnPaint(HWND h)
{
    PAINTSTRUCT ps;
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
    if (IsWindowVisible(h)) {
        EnsureMemBuffer(h);      // 隐藏期间缓冲已释放：唤醒后首绘前重建
        if (!g_memDC) {
            PaintWindow(dc, NULL);       // 缓冲不可用：直绘兜底，无裁剪全画
        } else {
            // 只重画更新区域：整窗重画会拖垮消息队列（悬停文字/右键跟着卡）。
            // 上屏的永远是同帧刚画过的 rc——缓冲其余部分保持上一帧、与屏幕一致
            RECT rc = ps.rcPaint;
            if (g_memFresh) { rc.left = 0; rc.top = 0; rc.right = g_cw; rc.bottom = g_ch; }
            // 裁剪走 IntersectClipRect：memDC 每次画完都 SelectClipRgn(NULL)
            // 复位成整幅位图（WM_SIZE 重建时也是全新 DC），起始裁剪即全图，
            // 四次矩形求交等价于替换裁剪区，但省掉每次绘制一次 GDI 区域对象
            // 的创建+销毁——WM_PAINT 是悬停/拖动/滚动每条热路径的终点
            IntersectClipRect(g_memDC, rc.left, rc.top, rc.right, rc.bottom);
            PaintWindow(g_memDC, &rc);     // 裁剪区即 rc：直接传，省一次 GetClipBox
            SelectClipRgn(g_memDC, NULL);
            BitBlt(dc, rc.left, rc.top, rc.right - rc.left, rc.bottom - rc.top,
                   g_memDC, rc.left, rc.top, SRCCOPY);
            g_memFresh = FALSE;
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
        rc.left = 0; rc.top = g_titleH; rc.right = g_sideW; rc.bottom = g_ch;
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
    g_pressBtn = 0;     // 光标离开：按压态作废（按下中移出窗口很常见）
    int oc = g_hoverCell, og = g_hoverGroup;
    g_hoverCell = g_hoverGroup = -1;
    g_hoverBtn = 0;
    RefreshHoverSpots(oc, og, UpdateHoverText());   // 收起小卡片、擦旧格/侧栏/标题
}

static void OnLButtonDown(HWND h, LPARAM l)
{
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    HoverFromPoint(p);
    RefreshCard();      // 悬停可能瞬变（如唤醒后首次点击），卡片同步
    // 按下即入按压态（胶囊底深一档）——动作仍即时生效，这只是触感
    if (g_hoverBtn) { g_pressBtn = g_hoverBtn; InvalidateTitle(); }
    if (g_hoverBtn == BTN_CLOSE) { CloseToTray(); return; }
    if (g_hoverBtn == BTN_PIN) { TogglePin(); return; }
    if (g_hoverBtn == BTN_SET) {
        // 模态框会吃掉随后的抬起：先清按压态，免得齿轮留按下底
        g_pressBtn = 0;
        InvalidateTitle();
        ShowSettingsDialog();
        return;
    }
    if (g_hoverGroup >= 0) {
        if (g_hoverGroup == g_curGroup) {
            // 点当前组 = 回到顶部（既有行为）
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
        g_pressBtn = 0;
        InvalidateTitle();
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
        int fi = ItemAtView(from);
        if (fi >= 0 && toGrp != g_items[fi].group) {
            UndoPush();
            ItemSetGroup(fi, toGrp);
            SelectGroup(toGrp);            // 视图跟过去：拖到哪组看哪组（内部含全套收尾）
            for (int v = 0; v < ViewCount(); v++)   // 条目新位置滚进可视区，落在哪看得见
                if (ItemAtView(v) == fi) { ScrollCellIntoView(v); break; }
            // SelectGroup 在「拖进的正是当前组」时早退（不换组就不收尾），
            // 而这一拖恰是内容换了：统一收尾靠它兜住
            SyncAndSave();
        } else {
            InvalidateCell(from);          // 原组落回：只擦源格与目标行高亮
            InvalidateGroup(toGrp);
        }
    } else if (inGrid) {
        int n = ViewCount();
        if (to < 0) to = n - 1;            // 落点解析不出格位（拖到网格下方空白）：排到末尾
        if (to >= n) {                     // 落点在末尾之外的空格：补齐空格再落
            EnsureSlot(to);
            n = ViewCount();
            if (to >= n) to = n - 1;
        }
        if (to != from && to >= 0) {
            int fi = ItemAtView(from), ti = ItemAtView(to);
            if (fi >= 0 && ti >= 0) {
                UndoPush();    // 互换是整格覆盖写：不压栈，Ctrl+Z 就越过这次排布去撤上一次
                // 槽位模型：落点（空格或程序）与源互换——拖谁跟谁换，其余格子原位不动
                Item tmp = g_items[fi];
                g_items[fi] = g_items[ti];
                g_items[ti] = tmp;
                SaveConfig();
            }
            ClampScroll();
            ViewDirty();
        }
        InvalidateCell(from);
        InvalidateCell(to);
        RefreshHoverView();  // 互换后同一悬停格对应的条目变了（文字与卡片一起）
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
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    HoverFromPoint(p);
    RefreshCard();
    if (g_hoverCell >= 0) ShowCellMenu(g_hoverCell);   // 空格也给槽位菜单（插入/删除）
    else if (g_hoverGroup >= 0) {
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
    int d = (m == WM_APP_WHEEL) ? (int)(short)w : (int)GET_WHEEL_DELTA_WPARAM(w);
    POINT p = { GET_X_LPARAM(l), GET_Y_LPARAM(l) };
    if (m != WM_APP_WHEEL) ScreenToClient(h, &p);   // WM_MOUSEWHEEL 的 lParam 是屏幕坐标
    if (GetAsyncKeyState(VK_CONTROL) & 0x8000) {
        ApplyCellBase(g_cellBase + (d > 0 ? 4 : -4));
        return;
    }
    if (InSidebar(p)) {
        // 侧栏：分组列表装得下时维持切组语义，装不下先滚列表（一行一拍）
        if (SidebarContentH() > g_ch - g_titleH) {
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
        if (g_filter[0]) ClearFilter();
        else BeginHide(TRUE);
        return;
    }
    if (g_dlgOpen || g_pressCell >= 0) return;   // 对话框/拖动排序进行中：不抢键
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
        int ii = ItemAtView(g_hoverCell);
        // 悬停在最后一个条目之后的空格：补齐到该格再粘贴（拖放走 EnsureSlot，同款）
        if (ii < 0 && g_hoverCell >= 0) { EnsureSlot(g_hoverCell); ii = ItemAtView(g_hoverCell); }
        BOOL ok = TRUE;
        if (ii >= 0) PasteItemAt(ii, &ci);
        else ok = PasteItemNew(&ci);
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
    int n = ViewCount();                            // 方向键：移动悬停高亮（与鼠标悬停同一套状态/重绘）
    if (n <= 0) return;
    int oh = g_hoverCell;                           // 旧悬停：无悬停时是 -1，重绘要按它撤高亮
    BOOL fresh = (oh < 0 || oh >= n);                // 还没有悬停（热键唤出时鼠标常常在别处）
    int c = oh;
    if (fresh) c = 0;                               // 悬停失效时从第一格起
    // 键盘悬停末界：内容末格与当前滚动下的可视末格取大者。滚动范围不再为
    // 尾部空格延伸，键盘也不能停到既无内容又滚不到的空格上
    int visLast = SlotLimit() - 1;                  // 当前滚动下屏幕末格（内容坐标）
    if (visLast > n - 1) visLast = n - 1;
    int contentLast = (g_viewEnd ? g_viewEnd : n) - 1;
    int navMax = contentLast > visLast ? contentLast : visLast;
    // Home/End/PageUp/PageDown：跳到首末格或翻整页（顺带把目标行滚进
    // 可视区——键盘导航没有"光标带着视图走"就等于跳丢）
    if (w == VK_HOME || w == VK_END || w == VK_PRIOR || w == VK_NEXT) {
        int page = g_slots;                         // 翻页步长＝一屏格数（g_slots 已按整行取整）
        int nc = c;
        if (w == VK_HOME)             nc = 0;
        else if (w == VK_END)         nc = n - 1;
        else if (w == VK_PRIOR)       nc = c - page;
        else                          nc = c + page;
        if (nc < 0) nc = 0;
        if (nc > navMax) nc = navMax;
        int og = g_hoverGroup;
        BOOL moved = ScrollCellIntoView(nc);
        g_hoverCell = nc; g_hoverGroup = -1; g_hoverBtn = 0;
        RefreshHoverSpots(c, og, UpdateHoverText());
        if (moved) InvalidateRect(g_hwnd, NULL, FALSE);   // 滚动量变了才整窗重绘
        return;
    }
    int nc = c;
    switch (w) {
    case VK_LEFT:  nc = c - 1;      break;
    case VK_RIGHT: nc = c + 1;      break;
    case VK_UP:    nc = c - g_cols; break;
    case VK_DOWN:  nc = c + g_cols; break;
    default: return;
    }
    // 无悬停时这一下只负责把高亮建起来，不再多走一格：否则左/上会算成 -1 撞上
    // 越界返回（按了没反应），右/下还会跳过第 0 格，回车（启动悬停格）永远没目标
    if (fresh) nc = 0;
    if (nc < 0 || nc > navMax) return;
    int og = g_hoverGroup;
    g_hoverCell = nc; g_hoverGroup = -1; g_hoverBtn = 0;
    // 与 Home/End/翻页同一句：光标带着视图走。漏了这句时，条目超过一屏后
    // 按 ↓ 能把高亮推到屏幕外——看不见高亮在动，回车却启动一个看不见的条目
    BOOL moved = ScrollCellIntoView(nc);
    RefreshHoverSpots(oh, og, UpdateHoverText());
    if (moved) InvalidateRect(g_hwnd, NULL, FALSE);   // 滚动量变了才整窗重绘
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
    if (w >= '1' && w <= '9' && !g_filter[0]) return;   // 空过滤时数字键归 WM_KEYDOWN 快速启动
    int n = (int)wlen_(g_filter);
    if (n >= 20 || (n == 19 && w >= 0xD800 && w <= 0xDBFF)) return;   // 满了；或最后一位放不下整对（截在代理中间同上）
    g_filter[n++] = (WCHAR)w;
    g_filter[n] = 0;
    g_flashAt = 0;                                // 开始打字：搜索 supersede 启动反馈
    ApplyFilter();
}

// ---------------------------------------------------------------- 拖放
// 文件走 CF_HDROP（老 WM_DROPFILES 协议与 OLE 拿到的是同一种 HDROP 句柄）；
// 回收站/此电脑等虚拟项只有 CFSTR_SHELLIDLIST（PIDL），必须 OLE。两路共用
// 同一套落位核心（DropBegin/DropApply/DropFinish），落点语义完全一致
typedef struct { int slot, g, lo, hi; BOOL pushed; } DropCtx;

// 拖放前置：清过滤（落点按全量视图的格位算，补的空格不过滤）、算落点槽位、定目标组。
// 空格不在这里补：整批里真能落几条得落的时候才知道，预先算过两次（CF_HDROP 数长度、
// SHELLIDLIST 数结构），两次都算错过——一次漏算把格子撑出来吃光 MAX_ITEMS 预算，
// 一次把坏 CIDA 当成了能收。补空格与压撤销都在 DropApply 里按条发生
static void DropBegin(DropCtx *c, POINT p)
{
    c->lo = c->hi = -1;                // 受影响的格子区间（局部重绘用）
    c->pushed = FALSE;                 // 撤销栈在第一次真落位时才压：绝不收的整批不占层
    ClearFilter();
    // 拖到侧栏分组行=直接追加进该组（含首组）
    int gi = GroupAt(p);
    if (gi >= 0) {
        c->slot = -1;
        c->g = gi;
        return;
    }
    // 必须用 SlotAt：空格也是合法落点。CellAt 只匹配已有条目，
    // 拖到空格返回 -1 会被当成“落到网格外”直接追加到列表末尾——
    // 光标明明停在空格上，格子却没有任何变化。
    c->slot = SlotAt(p);
    c->g = TargetGroup();
}

// 单个拖入目标的落位：网格外=追加末尾；落点已占用→换上新目标；
// 空格→填入该空位（落哪格停哪格）。多文件自落点依次排开。
// 返回「这条真落位了」：条目满时追加也会失败，而调用方拿它决定要不要报 DROPFECT_COPY
// （报错就是 COPY，源端（Shift 拖 = MOVE）会把原文件删掉）
static BOOL DropApply(DropCtx *c, int k, const WCHAR *path, const WCHAR *name)
{
    if (c->slot < 0 && g_nItems >= MAX_ITEMS) return FALSE;   // 连末尾都满了：这条没落位
    if (!c->pushed) { UndoPush(); c->pushed = TRUE; }         // 第一次真落位才压栈
    if (c->slot < 0) return AddNamedItem(path, name, c->g) >= 0;
    int s = c->slot + k;
    EnsureSlot(s);
    if (c->lo < 0) c->lo = c->hi = s;      // 记下受影响的格子范围
    else { if (s < c->lo) c->lo = s; if (s > c->hi) c->hi = s; }
    int ii = ItemAtView(s);
    if (ii >= 0) {
        SetItemTarget(ii, path, c->g);
        if (name && name[0]) wcpy(g_items[ii].name, ACNT(g_items[ii].name), name);
        return TRUE;
    }
    // 条目数爆满兜底：落不进目标格就追加到末尾
    BOOL placed = AddNamedItem(path, name, c->g) >= 0;
    c->lo = c->hi = -1;                    // 落到了列表末尾而非该格：区间作废，收尾整窗重绘
    c->slot = -1;                          // 后续文件同走追加（否则重绘区间又指向不存在的格）
    return placed;                         // 连末尾都满：这条没落位，得让调用方知道
}

// 拖放收尾：视图/配置/滚动/卡片统一同步，落点区间局部重绘
static void DropFinish(HWND h, const DropCtx *c)
{
    ViewDirty();                           // 替换可能改了条目分组
    // 落点分组必须对用户可见：拖到别的分组行上落下时，视图跟过去——
    // 否则用户看到的就是“拖了没反应”。落到当前组时 SelectGroup 内部早退
    if (c->g >= 0 && c->g != g_curGroup) SelectGroup(c->g);
    SaveConfig();
    ClampScroll();
    RefreshHoverView();                    // 落点那格可能换了目标：文字与卡片一起刷（只刷卡片会把标题停在旧条目名上）
    if (c->lo < 0) {
        InvalidateRect(h, NULL, FALSE);    // 拖到网格外：追加到末尾，整窗重绘
    } else {
        InvalidateCells(c->lo, c->hi);     // 只重绘落点区间
    }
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
    int applied = 0;
    for (UINT k = 0; k < nf; k++) {
        WCHAR path[MAX_PATH];
        // 超长路径记不下：截断后的字符串指向别的文件，宁可不收（下面报不成功）
        if (DragQueryFileW(hd, k, NULL, 0) >= MAX_PATH) continue;
        if (!DragQueryFileW(hd, k, path, MAX_PATH)) continue;
        if (DropApply(&c, (int)k, path, NULL)) applied++;   // 只数真落位的：报多了源端会删文件
    }
    DropFinish(h, &c);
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
        // 先数一遍“循环真会走的条数”：DropBegin 按条数把落点前的空格一次补齐，
        // 一条都收不下就不能开路——补出来的是看不见的空占位条目，每条都吃一格
        // MAX_ITEMS 预算（CF_HDROP 那条路同一个坑，R106 修过）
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
                DropApply(&c, (int)k - 1, path, NULL);
                applied++;
            } else {
                PWSTR parse = NULL, disp = NULL;
                if (SUCCEEDED(SHGetNameFromIDList(full, SIGDN_DESKTOPABSOLUTEPARSING, &parse))) {
                    WCHAR name[48] = L"";
                    if (SUCCEEDED(SHGetNameFromIDList(full, SIGDN_NORMALDISPLAY, &disp))) {
                        wcpy(name, ACNT(name), disp);
                        CoTaskMemFree(disp);
                    }
                    // 空名回落 NameFromPath；没落位就不报效果（报多了源端会删文件）
                    if (DropApply(&c, (int)k - 1, parse, name)) applied++;
                    CoTaskMemFree(parse);
                }
            }
            CoTaskMemFree(full);
        }
        if (c.pushed) DropFinish(h, &c);   // 一条都没落位（坏 CIDA）：不写配置也不重绘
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
    // LINK 排在 MOVE 前：Ctrl+Shift 拖（源允许 {MOVE,LINK}）时按链接处理，
    // 源不删原件——报 MOVE 就真把用户的原件搬走了
    if (allowed & DROPEFFECT_COPY) return DROPEFFECT_COPY;
    if (allowed & DROPEFFECT_LINK) return DROPEFFECT_LINK;
    if (allowed & DROPEFFECT_MOVE) return DROPEFFECT_MOVE;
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

// IDropTarget：进程级单例（静态对象，引用计数空转，随进程存活）。
// 只在 Drop/DragEnter 里区分格式，DragOver 只做高亮跟随。
// QI 里要返回自己，对象先占位声明，lpVtbl 由下方 vtbl 定义后、注册前填好
static IDropTarget g_drop;
// 拖入时必须清过滤（否则高亮算的是过滤视图的格位、实际落点算的是全量视图），
// 但那是为了让落点对齐。拖到一半改变主意（Esc / 拖出窗口）就是取消——用户的
// 搜索词得原样还回去，否则“看了一眼又缩手”就把搜索结果弄丢了
static WCHAR g_oleFilter[24];
static BOOL  g_oleFilterSaved;

static HRESULT __stdcall DtQueryInterface(IDropTarget *self, REFIID riid, void **out)
{
    UNREF(self);
    // IID_IUnknown / IID_IDropTarget 是 COM ABI 的固定值，自己定义即可（不引
    // uuid.lib）；逐字节比 16 字节与 IsEqualIID 完全等价
    static const IID kIID_IUnknown    = { 0x00000000, 0x0000, 0x0000,
                                          { 0xC0,0,0,0,0,0,0,0x46 } };
    static const IID kIID_IDropTarget = { 0x00000122, 0x0000, 0x0000,
                                          { 0xC0,0,0,0,0,0,0,0x46 } };
    if (out && (memcmp(riid, &kIID_IUnknown, 16) == 0 || memcmp(riid, &kIID_IDropTarget, 16) == 0)) {
        *out = (void *)&g_drop;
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
    g_oleOk = OleAccepts(d);
    g_oleAllow = *ef;                  // 源允许集：返回值必须落在它的子集里
    *ef = g_oleOk ? PickEffect(g_oleAllow) : DROPEFFECT_NONE;
    if (g_oleOk) {
        // 过滤在拖入时就清掉：DropBegin 也会清，但拖放到那时高亮算的是过滤视图
        // 的格位，实际落点是全量视图的格位——高亮那格里是 A，被覆盖的却是 B
        if (g_filter[0] && !g_oleFilterSaved) {
            wcpy(g_oleFilter, ACNT(g_oleFilter), g_filter);
            g_oleFilterSaved = TRUE;
        }
        ClearFilter();
        OleUpdateOver(pt);
    }
    return S_OK;
}

static HRESULT __stdcall DtDragOver(IDropTarget *self, DWORD keys, POINTL pt, DWORD *ef)
{
    UNREF(self); UNREF(keys);
    *ef = g_oleOk ? PickEffect(g_oleAllow) : DROPEFFECT_NONE;
    if (g_oleOk) OleUpdateOver(pt);
    return S_OK;
}

static HRESULT __stdcall DtDragLeave(IDropTarget *self)
{
    UNREF(self);
    g_extDrag = FALSE;
    OleClearOver();
    // 没落位的 DragLeave 就是“取消”：把拖入时收起的搜索词还回去
    if (g_oleFilterSaved) {
        g_oleFilterSaved = FALSE;
        wcpy(g_filter, ACNT(g_filter), g_oleFilter);
        ApplyFilter();
    }
    return S_OK;
}

static HRESULT __stdcall DtDrop(IDropTarget *self, IDataObject *d, DWORD keys,
                                POINTL pt, DWORD *ef)
{
    UNREF(self); UNREF(keys);
    *ef = DROPEFFECT_NONE;
    g_extDrag = FALSE;
    g_oleFilterSaved = FALSE;          // 真落了位：过滤保持清空（用户已经动手了）
    OleClearOver();
    POINT p = { pt.x, pt.y };
    ScreenToClient(g_hwnd, &p);
    FORMATETC ft = { CF_HDROP, NULL, DVASPECT_CONTENT, -1, TYMED_HGLOBAL };
    STGMEDIUM med;
    if (SUCCEEDED(IDataObject_GetData(d, &ft, &med))) {
        UINT nf = DragQueryFileW((HDROP)med.hGlobal, 0xFFFFFFFF, NULL, 0);
        if (nf > 0) {
            // 一个都没落位（路径超长/全读失败）绝不能报成功：源按 MOVE 处理会删原件
            if (HandleDroppedFiles(g_hwnd, (HDROP)med.hGlobal, p, nf))
                *ef = PickEffect(g_oleAllow);
            ReleaseStgMedium(&med);
            return S_OK;
        }
        // 关键：虚拟项（回收站等）的数据对象可能挂一个"零文件"的合法
        // HDROP——不能当成功收场，必须落到 SHELLIDLIST 路线拿 PIDL
        ReleaseStgMedium(&med);
    }
    if (g_cfShellIdList) {
        if (HandleShellIdList(g_hwnd, d, p))      // 同一套：没落位就不报效果
            *ef = PickEffect(g_oleAllow);
    }
    return S_OK;
}

static IDropTargetVtbl g_dtVtbl = {
    DtQueryInterface, DtAddRef, DtRelease,
    DtDragEnter, DtDragOver, DtDragLeave, DtDrop,
};

// 注册 OLE 拖放：回收站等虚拟项只有 PIDL 格式，WM_DROPFILES 收不到。
// OleInitialize 失败（COM 不可用）就留在 DragAcceptFiles 老路，功能不倒退
static void InitOleDrop(HWND h)
{
    if (g_oleInit) return;            // 幂等：延迟初始化下每次唤醒都会走到这
    if (FAILED(OleInitialize(NULL))) return;
    g_oleInit = TRUE;
    g_drop.lpVtbl = &g_dtVtbl;
    g_dropOn = SUCCEEDED(RegisterDragDrop(h, &g_drop));
    g_cfShellIdList = RegisterClipboardFormatW(CFSTR_SHELLIDLIST);
}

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
            RefreshHoverView();  // 内容在光标下滑走了：文字与卡片都得跟着换人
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
        if (GetTickCount64() - s_lastMoveAt < DRAG_STILL_MS) {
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
    SaveConfig();
    TrayRemove();
    if (g_dropOn) { RevokeDragDrop(h); g_dropOn = FALSE; }
    if (g_oleInit) { g_oleInit = FALSE; OleUninitialize(); }   // Revoke 必须在 Uninitialize 之前
    if (g_hookH) {
        PostThreadMessageW(g_hookTid, WM_QUIT, 0, 0);
        WaitForSingleObject(g_hookH, 1000);
        CloseHandle(g_hookH);
        g_hookH = NULL;
    }
    UnregisterHotKey(h, HOTKEY_ID);
    DropAllIcons();
    // GDI 对象收尾：数组一遍过
    HGDIOBJ objs[] = {
        g_font, g_fontT, g_fontIcon,
        g_brBG, g_brSide, g_brCell, g_brCellHi, g_brLine,
        g_brAccent, g_brAccel, g_brPanel,
        g_brPinOff, g_brPinOn, g_brGlyph, g_brBtnPress, g_brClose, g_brClosePr, g_brWhite,
        g_penLine, g_penAccent, g_penGlyphW, g_penDimW,
    };
    for (size_t i = 0; i < _countof(objs); i++)
        if (objs[i]) DeleteObject(objs[i]);
    ReleaseMemBuffer();           // 双缓冲：与 OnSize/OnPaint 的创建路径配对
    if (g_trayIcon) { DestroyIcon(g_trayIcon); g_trayIcon = NULL; }
    if (g_once) { CloseHandle(g_once); g_once = NULL; }   // 释放单实例互斥体
    g_hwnd = NULL;               // 收尾后的任何回调（定时器/钩子转发）都该变成空操作
    PostQuitMessage(0);
}

// ---------------------------------------------------------------- 窗口过程：分发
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
    case WM_KEYDOWN:           OnKeyDown(w);                             return 0;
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
static void ExitApp(void)
{
    SaveConfig();
    DestroyWindow(g_hwnd);
}

static HWND g_searchHit = NULL;

static BOOL CALLBACK FindLauncherCb(HWND h, LPARAM lp)
{
    WCHAR cls[64];
    UNREF(lp);
    GetClassNameW(h, cls, 64);
    if (!wcmp_(cls, APP_CLASS)) { g_searchHit = h; return FALSE; }
    return TRUE;
}

static HWND FindLauncherWindow(void)
{
    g_searchHit = NULL;
    EnumWindows(FindLauncherCb, 0);
    return g_searchHit;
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
    ReleaseMemBuffer();                // 双缓冲 ~2MB 从未被画过：直接放
    TrimWS();                          // 托盘就绪即回落低位工作集（软调入按需，无感）

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0)) {
        // 设置页是非模态的：Tab/方向键导航与 Esc 关闭交给 IsDialogMessage
        if (g_set.hwnd && IsWindow(g_set.hwnd) && IsDialogMessageW(g_set.hwnd, &msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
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

