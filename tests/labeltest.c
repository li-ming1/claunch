// tests/labeltest.c — R163 整格贴片缓存（CellTile）的失效契约。
// CellTile 命中直接 BitBlt 整格像素；任何漏掉的键都会显示旧名字/旧图标/旧主题。
// 这里用独立 DIB 检查：文字、图标身份、像素位置（ClearType 相位）、资源换代、
// 格子尺寸、图集槽位隔离与同余顶替、隐藏释放后的 GDI 句柄。冷拒绝不得建表或动目标。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define wWinMain claunch_probe_wWinMain
#include "../claunch.c"
#include <stdio.h>
#include <string.h>

#define TW 176
#define TH 96
#define PIX (TW * TH * 4)
#define CY 12
#define CELL0 64
#define CELL1 56
#define NOISE RGB(7, 9, 13)

static HDC      g_dc;
static HBITMAP  g_bmp;
static HGDIOBJ  g_oldBmp;
static void    *g_bits;
static BYTE     g_exp[PIX], g_snap[PIX], g_noise[PIX];
static BYTE     g_keep[4][PIX];
static int      g_checks, g_bad;

static void Chk(BOOL ok, const char *what)
{
    ++g_checks;
    if (!ok) {
        if (g_bad < 20) printf("FAIL %s\n", what);
        ++g_bad;
    }
}

static DWORD PixVal(COLORREF c)
{
    return ((DWORD)(c >> 16) & 0xFFu) | ((DWORD)c & 0xFF00u) |
           (((DWORD)c & 0xFFu) << 16);
}

static void FillAll(COLORREF c)
{
    DWORD *q = (DWORD *)g_bits, v = PixVal(c) | 0xFF000000u;
    for (int i = 0; i < TW * TH; i++) q[i] = v;
    GdiFlush();
}

static void Shot(BYTE *dst)
{
    GdiFlush();
    memcpy(dst, g_bits, PIX);
}

static int Same(const BYTE *a, const BYTE *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    for (int i = 0; i < TW * TH; i++)
        if (((x[i] ^ y[i]) & 0x00FFFFFFu) != 0) return 0;
    return 1;
}

static void SetItem(int ii, const WCHAR *txt, HICON ic)
{
    wcpy(g_items[ii].name, ACNT(g_items[ii].name), txt);
    g_items[ii].icon = ic;
}

static BOOL CallTile(int ii, int x, BOOL put)
{
    RECT r = { x, CY, x + g_cell, CY + g_cell };
    BOOL ok = CellTile(g_dc, ii, &r, put);
    GdiFlush();
    return ok;
}

// 只画目标格：底色 + 左上标记块 + 正文；标记块让“旧底色/旧格”一眼可辨
static void PaintCell(int x, COLORREF bg, COLORREF mark, const WCHAR *txt, COLORREF fg)
{
    DWORD *q = (DWORD *)g_bits;
    DWORD bv = PixVal(bg) | 0xFF000000u, mv = PixVal(mark) | 0xFF000000u;
    for (int row = 0; row < g_cell; row++)
        for (int col = 0; col < g_cell; col++)
            q[(CY + row) * TW + x + col] = (col < 12 && row < 12) ? mv : bv;
    GdiFlush();
    RECT tr = { x + 4, CY + g_cell - 22, x + g_cell - 4, CY + g_cell - 5 };
    DrawText1(g_dc, g_font, tr, txt, fg, DT_CENTER | DT_END_ELLIPSIS);
    GdiFlush();
}

static void MustMiss(int ii, int x, const char *what)
{
    FillAll(NOISE);
    Shot(g_noise);
    BOOL hit = CallTile(ii, x, FALSE);
    Shot(g_snap);
    Chk(!hit, what);
    Chk(Same(g_snap, g_noise), "miss leaves target untouched");
}

static void PaintAndCapture(int ii, int x, COLORREF bg, COLORREF mark,
                            const WCHAR *txt, COLORREF fg)
{
    FillAll(NOISE);
    PaintCell(x, bg, mark, txt, fg);
    Shot(g_exp);
    Chk(CallTile(ii, x, TRUE), "put stores tile");
}

static void ExpectHit(int ii, int x, const char *what)
{
    FillAll(NOISE);
    Chk(CallTile(ii, x, FALSE), what);
    Shot(g_snap);
    Chk(Same(g_snap, g_exp), "hit reproduces full cell pixels");
}

static BOOL InitTarget(void)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = TW;
    bi.bmiHeader.biHeight = -TH;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    g_dc = CreateCompatibleDC(NULL);
    if (!g_dc) return FALSE;
    g_bmp = CreateDIBSection(g_dc, &bi, DIB_RGB_COLORS, &g_bits, NULL, 0);
    if (!g_bmp || !g_bits) return FALSE;
    g_oldBmp = SelectObject(g_dc, g_bmp);
    return TRUE;
}

static int Cleanup(int rc)
{
    DropCellCache();
    ReleaseThemeObjects();
    ReleaseFonts();
    if (g_dc && g_bmp && g_oldBmp) SelectObject(g_dc, g_oldBmp);
    if (g_bmp) { DeleteObject(g_bmp); g_bmp = NULL; }
    if (g_dc) { DeleteDC(g_dc); g_dc = NULL; }
    return rc;
}

int main(void)
{
    if (!InitTarget()) { printf("labeltest: cannot create DIB\n"); return Cleanup(1); }
    g_slots = 20;                       // CellTile 按视口槽数取整到 16 倍数 → 32 槽
    g_cell = CELL0;
    g_gridLines = TRUE;
    g_pal = *PresetPalette(0);
    MakeFontsAndBrushes();
    DropCellCache();
    if (!g_font) { printf("labeltest: cannot create font\n"); return Cleanup(1); }

    const COLORREF c1 = RGB(34, 38, 48), c2 = RGB(84, 116, 170);
    const COLORREF m1 = RGB(220, 90, 70), m2 = RGB(90, 200, 120);
    const COLORREF f1 = RGB(240, 242, 246), f2 = RGB(250, 230, 140);
    const HICON i1 = (HICON)(UINT_PTR)0x1110, i2 = (HICON)(UINT_PTR)0x2220;
    const WCHAR *t0 = L"Alpha", *t1 = L"Beta";

    // 1) 冷缓存 put=FALSE：不得建表，不得动目标
    SetItem(0, t0, i1);
    Chk(!CallTile(0, 8, FALSE), "cold put=false refuses");
    Chk(!s_ctDC && !s_ctBmp && s_ctCell == 0 && s_ctN == 0, "cold refusal creates no atlas");

    // 2) put=TRUE 建表并捕获整格；命中只搬像素
    PaintAndCapture(0, 8, c1, m1, t0, f1);
    Chk(s_ctDC && s_ctBmp && s_ctCell == CELL0 && s_ctN == 32, "atlas slots = 16 multiple");
    ExpectHit(0, 8, "warm hit");

    // 3) 改名：不得复用旧文字贴片
    SetItem(0, t1, i1);
    MustMiss(0, 8, "text change invalidates");
    PaintAndCapture(0, 8, c1, m2, t1, f1);
    ExpectHit(0, 8, "hit after text rebuild");

    // 4) 图标身份变化：句柄不同即失效
    SetItem(0, t1, i2);
    MustMiss(0, 8, "icon change invalidates");
    PaintAndCapture(0, 8, c2, m1, t1, f2);
    ExpectHit(0, 8, "hit after icon rebuild");

    // 5) 同一条目换列：贴片存的是该列 ClearType 相位，位置不同不得复用
    SetItem(0, t1, i2);
    MustMiss(0, 72, "x change invalidates");
    PaintAndCapture(0, 72, c2, m1, t1, f2);
    ExpectHit(0, 72, "hit at new x");
    MustMiss(0, 8, "old x invalidates");
    PaintAndCapture(0, 8, c2, m1, t1, f2);

    // 6) 主题换代：MakeThemeObjects 推进 g_themeGen，旧贴片整批失效
    UINT g0 = g_themeGen;
    g_pal = *PresetPalette(1);
    MakeThemeObjects();
    Chk(g_themeGen != g0, "theme rebuild bumps epoch");
    MustMiss(0, 8, "theme change invalidates");
    PaintAndCapture(0, 8, RGB(245, 245, 248), m2, t1, RGB(30, 30, 35));
    ExpectHit(0, 8, "hit after theme rebuild");

    // 7) 网格线模式：产品由设置开关推进代数
    g_gridLines = !g_gridLines;
    ++g_themeGen;
    MustMiss(0, 8, "grid style change invalidates");
    PaintAndCapture(0, 8, c1, m1, t1, f1);

    // 8) 格子尺寸变化：put=false 拒绝，put=true 丢弃重建图集
    g_cell = CELL1;
    MustMiss(0, 8, "cell size change misses");
    PaintAndCapture(0, 8, c1, m1, t1, f1);
    Chk(s_ctCell == CELL1 && s_ctN == 32, "resize rebuilds atlas");
    ExpectHit(0, 8, "hit after resize");
    g_cell = CELL0;
    MustMiss(0, 8, "restore size misses");
    PaintAndCapture(0, 8, c1, m1, t1, f1);
    Chk(s_ctCell == CELL0, "restored size rebuilds");

    // 9) 槽位隔离与同余顶替：32 槽时 ii=0 与 ii=32 共用槽，但键不符必须回退
    DropCellCache();
    SetItem(0, L"Slot zero", i1);
    SetItem(1, L"Slot one", i1);
    SetItem(31, L"Slot 31", i1);
    PaintAndCapture(0, 8, RGB(40, 44, 52), m1, L"Slot zero", f1);
    memcpy(g_keep[0], g_bits, PIX);
    Shot(g_exp);
    PaintAndCapture(1, 72, RGB(50, 60, 70), m2, L"Slot one", f2);
    memcpy(g_keep[1], g_bits, PIX);
    PaintAndCapture(31, 8, RGB(70, 50, 60), m1, L"Slot 31", f1);
    memcpy(g_keep[2], g_bits, PIX);
    FillAll(NOISE); Chk(CallTile(0, 8, FALSE), "slot0 hit"); Shot(g_snap); Chk(Same(g_snap, g_keep[0]), "slot0 pixels");
    FillAll(NOISE); Chk(CallTile(1, 72, FALSE), "slot1 hit"); Shot(g_snap); Chk(Same(g_snap, g_keep[1]), "slot1 pixels");
    FillAll(NOISE); Chk(CallTile(31, 8, FALSE), "slot31 hit"); Shot(g_snap); Chk(Same(g_snap, g_keep[2]), "slot31 pixels");

    // ii=32 顶替槽 0 后，ii=0 不得误用；重画后才恢复
    SetItem(32, L"Wrap 32", i2);
    PaintAndCapture(32, 8, RGB(80, 80, 40), m2, L"Wrap 32", f2);
    SetItem(0, L"Slot zero", i1);
    MustMiss(0, 8, "same-slot wrap invalidates");
    PaintAndCapture(0, 8, RGB(40, 44, 52), m1, L"Slot zero", f1);
    ExpectHit(0, 8, "slot0 restored after wrap");
    PaintAndCapture(32, 8, RGB(80, 80, 40), m2, L"Wrap 32", f2);
    ExpectHit(32, 8, "slot32 hit after rewrap");

    // 10) 槽数上限 512：g_slots 再大也只建 512 槽图集
    g_slots = 600;
    DropCellCache();
    SetItem(0, L"Cap", i1);
    PaintAndCapture(0, 8, c1, m1, L"Cap", f1);
    Chk(s_ctN == 512, "slot count caps at 512");
    g_slots = 20;

    // 11) 释放换代与 GDI 句柄：隐藏/重建后不得泄漏
    DropCellCache();
    UINT g1 = g_themeGen;
    DropCellCache();
    Chk(g_themeGen != g1, "drop bumps epoch");
    DWORD gdi0 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    for (int k = 0; k < 64; k++) {
        SetItem(0, t0, i1);
        PaintAndCapture(0, 8, c1, m1, t0, f1);
        DropCellCache();
    }
    DWORD gdi1 = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
    Chk(gdi1 <= gdi0, "drop releases atlas GDI handles");
    Chk(!s_ctDC && !s_ctBmp && s_ctCell == 0 && s_ctN == 0, "drop resets atlas state");

    if (g_bad) {
        printf("FAIL labeltest: %d/%d\n", g_bad, g_checks);
        return Cleanup(1);
    }
    printf("labeltest: %d checks green\n", g_checks);
    return Cleanup(0);
}
