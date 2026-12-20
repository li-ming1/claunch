// tests/clipcachetest.c — R163/R165 整格贴片缓存的裁剪准入：简单矩形完整盖住整格才冷建表，
// 整片网格失效（滚动）与单格裁剪仍逐像素等于整窗重绘；切进整格内部的窄条与精确更新区
// 冷态不得建表，但已有整格贴片可在复杂/精确裁剪下安全命中（目标 DC 裁剪），结果仍与整窗一致。
#define UNICODE
#define _UNICODE
#define _CRT_SECURE_NO_WARNINGS
#define wWinMain claunch_app_wWinMain
#include "../claunch.c"
#include <stdio.h>
#include <string.h>

static int g_bad;
static void Chk(BOOL ok, const char *what)
{
    if (!ok) { printf("FAIL %s\n", what); ++g_bad; }
}

static HDC MakeTarget(HBITMAP *pbmp, void **pbits)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = 600;
    bi.bmiHeader.biHeight = -400;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    HDC dc = CreateCompatibleDC(NULL);
    HBITMAP bmp = CreateDIBSection(NULL, &bi, DIB_RGB_COLORS, pbits, NULL, 0);
    if (!dc || !bmp) return NULL;
    SelectObject(dc, bmp);
    *pbmp = bmp;
    return dc;
}

static void FillNoise(void *bits)
{
    BYTE *p = (BYTE *)bits;
    for (int i = 0; i < 600 * 400 * 4; i++) p[i] = (BYTE)(0xA5 + i);
}

static void PaintFull(HDC dc, int scroll)
{
    g_scroll = scroll;
    SelectClipRgn(dc, NULL);
    PaintWindow(dc, NULL);
    GdiFlush();
}

static void PaintClip(HDC dc, const RECT *clip, BOOL exact)
{
    SelectClipRgn(dc, NULL);
    IntersectClipRect(dc, clip->left, clip->top, clip->right, clip->bottom);
    g_exactClip = exact;
    PaintWindow(dc, clip);
    g_exactClip = FALSE;
    SelectClipRgn(dc, NULL);
    GdiFlush();
}

static int DiffIn(const void *a, const void *b, RECT r)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    int n = 0;
    for (int py = r.top; py < r.bottom; py++)
        for (int px = r.left; px < r.right; px++)
            if (((x[py * 600 + px] ^ y[py * 600 + px]) & 0x00FFFFFFu) != 0) ++n;
    return n;
}

int main(void)
{
    g_inst = GetModuleHandleW(NULL);
    g_nItems = 0; g_nGroups = 1; g_curGroup = 0; g_filter[0] = 0;
    wcpy(g_groups[0].name, 48, L"分组");
    for (int i = 0; i < 40; i++) {
        WCHAR name[48] = L"项目文档-";
        WCHAR d[8];
        int n = 0, v = i;
        if (!v) d[n++] = L'0';
        while (v > 0) { d[n++] = (WCHAR)(L'0' + v % 10); v /= 10; }
        WCHAR rev[8];
        for (int k = 0; k < n; k++) rev[k] = d[n - 1 - k];
        rev[n] = 0;
        wcat(name, 48, rev);
        AddItemRaw(name, L"C:\\Program Files\\Example\\tool.exe", 0, L"", NULL);
        if (g_nItems > 0) g_items[g_nItems - 1].iconTried = TRUE;
    }
    g_dpi = 96; g_cw = 600; g_ch = 400; g_cellBase = 72;
    g_pal = *PresetPalette(0);
    ScaleMetrics(); MakeFontsAndBrushes();
    g_gridLines = TRUE;
    UpdateCell(); ViewDirty(); ClampScroll(); ClampGrpScroll();
    g_hoverCell = -1; g_hoverGroup = -1; g_hoverBtn = -1;

    HBITMAP bmLive = NULL, bmFull = NULL;
    void *bitsLive = NULL, *bitsFull = NULL;
    HDC dcLive = MakeTarget(&bmLive, &bitsLive);
    HDC dcFull = MakeTarget(&bmFull, &bitsFull);
    if (!dcLive || !dcFull) { printf("FAIL alloc DIB\n"); return 1; }
    static BYTE full0[600 * 400 * 4], full1[600 * 400 * 4];
    RECT grid = { g_sideW, g_titleH, g_cw, g_ch };
    int step = RowPitch();

    // 整窗首绘会建表；之后滚一行，用简单网格矩形裁剪重绘，缓存仍可整块命中
    g_scroll = 0;
    PaintFull(dcFull, 0);
    memcpy(full0, bitsFull, sizeof full0);
    Chk(s_ctDC && s_ctBmp, "full paint builds cell atlas");
    PaintFull(dcFull, step);
    memcpy(full1, bitsFull, sizeof full1);
    DropCellCache();
    FillNoise(bitsLive);
    PaintClip(dcLive, &grid, FALSE);
    Chk(s_ctDC && s_ctBmp, "whole-grid simple clip builds cell tiles");
    Chk(DiffIn(bitsLive, full1, grid) == 0, "whole-grid simple clip equals full paint");

    // 简单矩形只盖住一个整格：冷态也允许建表，且该格仍与整窗逐像素一致
    DropCellCache();
    FillNoise(bitsLive);
    RECT one = CellRect(g_cols);   // g_scroll 已滚一行，取当前首行第一格
    PaintClip(dcLive, &one, FALSE);
    Chk(s_ctDC && s_ctBmp, "full-cell simple clip builds cell tile");
    Chk(DiffIn(bitsLive, full1, one) == 0, "full-cell simple clip equals full paint");

    // 复杂/精确裁剪冷态不建表；已有整格贴片时仍可安全命中（目标 DC 裁剪）
    int lblIn = S_(2), lblH = S_(14), lblBot = S_(3);
    int lx = ColX(0) + lblIn, ly = g_cell - (lblH + lblBot);
    RECT cut = { lx + 2, ly + 2, lx + 8, ly + 8 };
    FillNoise(bitsLive);
    PaintClip(dcLive, &cut, TRUE);
    Chk(s_ctDC && s_ctBmp, "exact clip reuses existing cell tile");
    Chk(DiffIn(bitsLive, full1, cut) == 0, "exact clip hit equals full paint");

    // 裁剪只切入标签带的一小块：简单矩形没整盖格子，冷态不得建表
    PaintFull(dcFull, 0);
    memcpy(full0, bitsFull, sizeof full0);
    DropCellCache();
    FillNoise(bitsLive);
    PaintClip(dcLive, &cut, FALSE);
    Chk(!s_ctDC && !s_ctBmp, "partial label clip refuses cold cell tile");
    Chk(DiffIn(bitsLive, full0, cut) == 0, "partial label clip equals full paint");

    // 精确更新区即使形状是整片网格，冷态也不得借简单矩形缓存（克隆旧视口会串图）
    DropCellCache();
    FillNoise(bitsLive);
    PaintClip(dcLive, &grid, TRUE);
    Chk(!s_ctDC && !s_ctBmp, "exact clip refuses cold cell tile");
    Chk(DiffIn(bitsLive, full0, grid) == 0, "exact clip equals full paint");

    // 拒绝后简单整格裁剪仍应恢复建表与命中
    DropCellCache();
    FillNoise(bitsLive);
    PaintClip(dcLive, &grid, FALSE);
    Chk(s_ctDC && s_ctBmp, "later grid clip builds cell tiles");
    Chk(DiffIn(bitsLive, full0, grid) == 0, "later grid clip equals full paint");

    DropCellCache();
    ReleaseThemeObjects();
    ReleaseFonts();
    DeleteObject(bmLive); DeleteDC(dcLive);
    DeleteObject(bmFull); DeleteDC(dcFull);
    if (g_bad) { printf("FAIL clipcachetest: %d\n", g_bad); return 1; }
    printf("PASS clipcachetest\n");
    return 0;
}
