// tests/labeltest.c — R151 标签贴片缓存（LabelTile）的失效契约。
// 缓存命中会直接 BitBlt 旧像素；任何漏掉的键都会显示旧名字/旧主题。
// 这里用独立 DIB 反复冷算作对照：文字、网格线、尺寸、换代、换肤重建、
// 槽位复用（512 同余顶替）与隐藏释放后的 GDI 句柄都要逐像素/逐个对齐。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_probe_wWinMain
#include "../claunch.c"
#include <stdio.h>

#define TW 128
#define TH 40
#define PIX (TW * TH * 4)
#define TX 9
#define TY 5
#define LW 96
#define LH 16

static HDC      g_dc;
static HBITMAP  g_bmp;
static HGDIOBJ  g_oldBmp;
static void    *g_bits;
static BYTE     g_snap[PIX], g_tmp[PIX], g_solid[PIX], g_exp[PIX], g_exp2[PIX];
static BYTE     g_keep[4][PIX];
static int      g_checks, g_bad;

static const COLORREF BG0 = RGB(22, 24, 30), FG0 = RGB(232, 234, 238), CELL0 = RGB(38, 42, 50);
static const COLORREF BG1 = RGB(48, 30, 62), FG1 = RGB(250, 210, 60), CELL1 = RGB(70, 60, 110);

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
    return ((DWORD)(c >> 16) & 0xFFu) | ((DWORD)c & 0xFF00u) | (((DWORD)c & 0xFFu) << 16);
}

static void FillBytes(void *p, COLORREF c)
{
    DWORD *q = (DWORD *)p, v = PixVal(c) | 0xFF000000u;
    for (int i = 0; i < TW * TH; i++) q[i] = v;
    GdiFlush();
}

static void FillTarget(COLORREF c) { FillBytes(g_bits, c); }

static void Shot(BYTE *dst)
{
    GdiFlush();
    memcpy(dst, g_bits, PIX);
}

static int RgbSame(const BYTE *a, const BYTE *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    for (int i = 0; i < TW * TH; i++)
        if (((x[i] ^ y[i]) & 0x00FFFFFFu) != 0) return 0;
    return 1;
}

static int RgbDiff(const BYTE *a, const BYTE *b)
{
    const DWORD *x = (const DWORD *)a, *y = (const DWORD *)b;
    int n = 0;
    for (int i = 0; i < TW * TH; i++)
        if (((x[i] ^ y[i]) & 0x00FFFFFFu) != 0) ++n;
    return n;
}

static BOOL Draw(const WCHAR *txt, int ii, BOOL allow, int w, int h)
{
    RECT lr = { TX, TY, TX + w, TY + h };
    BOOL r = LabelTile(g_dc, ii, &lr, txt, allow);
    GdiFlush();
    return r;
}

static void Pal(COLORREF bg, COLORREF fg, COLORREF cell, BOOL lines)
{
    BOOL changed = (g_pal.bg != bg || g_pal.text != fg || g_pal.cell != cell);
    g_pal.bg = bg;
    g_pal.text = fg;
    g_pal.cell = cell;
    g_gridLines = lines;
    if (changed) MakeThemeObjects();   // 真换肤路径：重建画刷并换代贴片
}

static BOOL InitTarget(void)
{
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = TW;
    bi.bmiHeader.biHeight = -TH;      // top-down：g_bits 的第 0 行就是屏幕顶行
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

static BOOL InitFont(void)
{
    g_font = CreateFontW(-12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                         DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                         DEFAULT_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    return g_font != NULL;
}

static int Cleanup(int rc)
{
    DropLabelCache();
    ReleaseThemeObjects();
    if (g_font) { DeleteObject(g_font); g_font = NULL; }
    if (g_dc && g_bmp && g_oldBmp) SelectObject(g_dc, g_oldBmp);
    if (g_bmp) { DeleteObject(g_bmp); g_bmp = NULL; }
    if (g_dc) { DeleteDC(g_dc); g_dc = NULL; }
    return rc;
}

// 在当前调色/网格线下重新冷算一份基准，不主动 Drop：若键漏验，返回值会和旧贴片相同。
static void WarmBase(COLORREF bg, COLORREF fg, COLORREF cell, BOOL lines,
                     COLORREF fill, const char *what)
{
    Pal(bg, fg, cell, lines);
    FillTarget(fill);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), what);
    Shot(g_snap);
}

// 换肤色/切网格线后不得复用旧图；live 与随后冷算一致，且确实变了样。
static void KeyCase(const char *what, COLORREF bg, COLORREF fg, COLORREF cell,
                    BOOL lines, COLORREF fill, const BYTE *base)
{
    Pal(bg, fg, cell, lines);
    FillTarget(fill);
    BOOL live = Draw(L"Alpha", 0, TRUE, LW, LH);
    Shot(g_snap);
    DropLabelCache();
    FillTarget(fill);
    BOOL cold = Draw(L"Alpha", 0, TRUE, LW, LH);
    Shot(g_tmp);
    Chk(live && cold, what);
    Chk(RgbSame(g_snap, g_tmp), what);
    Chk(!RgbSame(g_snap, base), what);
}

static void RestoreS0(const char *what)
{
    WarmBase(BG0, FG0, CELL0, TRUE, CELL0, what);
    Chk(RgbSame(g_snap, g_exp), what);
}

int main(void)
{
    if (!InitTarget() || !InitFont()) {
        printf("labeltest: cannot create DIB/font\n");
        return Cleanup(1);
    }

    // 1) 冷缓存 + allow=FALSE：不得建表，不得动目标
    Pal(BG0, FG0, CELL0, TRUE);
    FillTarget(CELL0);
    DropLabelCache();
    Chk(!Draw(L"Alpha", 0, FALSE, LW, LH), "cold !allow refuses");
    Shot(g_snap);
    FillBytes(g_solid, CELL0);
    Chk(RgbSame(g_snap, g_solid), "cold !allow leaves target untouched");
    Chk(!s_lblDC && !s_lblBmp && s_lblW == 0 && s_lblH == 0, "cold !allow creates no sheet");

    // 2) 冷建表：保存基线 E0，并确认真的有字
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "cold allow builds");
    Shot(g_exp);
    Chk(s_lblDC && s_lblBmp && s_lblW == LW && s_lblH == LH, "sheet matches label geometry");
    Chk(RgbDiff(g_exp, g_solid) > 0, "cold label has visible text");

    // 3) 命中覆盖整块标签区（含背景），区外目标保持原样；allow=FALSE 不影响命中
    FillTarget(BG1);
    Chk(Draw(L"Alpha", 0, FALSE, LW, LH), "warm hit served with !allow");
    Shot(g_snap);
    {
        const BYTE *a = g_snap + (TY * TW + TX) * 4;
        const BYTE *b = g_exp + (TY * TW + TX) * 4;
        int ok = 1;
        for (int y = 0; y < LH && ok; y++) {
            const DWORD *pa = (const DWORD *)(a + y * TW * 4);
            const DWORD *pb = (const DWORD *)(b + y * TW * 4);
            for (int x = 0; x < LW; x++)
                if (((pa[x] ^ pb[x]) & 0x00FFFFFFu) != 0) { ok = 0; break; }
        }
        Chk(ok, "hit restores cached label rect");
        DWORD p0 = ((DWORD *)g_snap)[0], e0 = PixVal(BG1);
        Chk(((p0 ^ e0) & 0x00FFFFFFu) == 0, "hit leaves outside pixels alone");
    }

    // 4) 键不匹配但 allow=FALSE：拒绝重建且保留旧贴片；allow=TRUE 才更新
    FillTarget(BG1);
    Chk(!Draw(L"Beta", 0, FALSE, LW, LH), "mismatched text !allow refuses");
    Shot(g_snap);
    FillBytes(g_solid, BG1);
    Chk(RgbSame(g_snap, g_solid), "mismatched text !allow leaves target untouched");
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, FALSE, LW, LH), "old tile still hits after refused rebuild");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_exp), "old tile intact after refused rebuild");

    FillTarget(CELL0);
    Chk(Draw(L"Beta", 0, TRUE, LW, LH), "changed text rebuilds");
    Shot(g_snap);
    Chk(!RgbSame(g_snap, g_exp), "changed text changes pixels");
    FillBytes(g_solid, CELL0);
    Chk(RgbDiff(g_snap, g_solid) > 0, "changed text visible");
    {
        BYTE beta[PIX];
        memcpy(beta, g_snap, PIX);
        DropLabelCache();
        FillTarget(CELL0);
        Chk(Draw(L"Beta", 0, TRUE, LW, LH), "cold Beta builds");
        Shot(g_tmp);
        Chk(RgbSame(beta, g_tmp), "live Beta equals cold Beta");
    }
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "Alpha rebuilds after Beta");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_exp), "Alpha restored equals cold E0");

    // 5) 换肤/网格线失效：文字色、卡片色、网格线、底色。每个改动都必须与冷算一致
    KeyCase("fg key invalidation", BG0, FG1, CELL0, TRUE, CELL0, g_exp);
    RestoreS0("restore after fg case");
    KeyCase("cell key invalidation", BG0, FG0, CELL1, TRUE, CELL1, g_exp);
    RestoreS0("restore after cell case");
    KeyCase("lines key invalidation", BG0, FG0, CELL0, FALSE, BG0, g_exp);
    RestoreS0("restore after lines case");

    // 底色在 lines=FALSE 时直接露出：单独建一份该状态基准
    DropLabelCache();
    Pal(BG0, FG0, CELL0, FALSE);
    FillTarget(BG0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "warm lines-off base");
    Shot(g_exp2);
    KeyCase("bg key invalidation", BG1, FG0, CELL0, FALSE, BG1, g_exp2);
    Pal(BG0, FG0, CELL0, FALSE);
    FillTarget(BG0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "restore lines-off base");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_exp2), "restore lines-off equals cold");
    RestoreS0("restore S0 after lines-off");

    // 6) 标签尺寸变化：旧表作废并按新尺寸重建；改回旧尺寸时 allow=FALSE 必须拒绝
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, 80, 14), "new label dims rebuild");
    Shot(g_tmp);
    Chk(s_lblW == 80 && s_lblH == 14, "sheet geometry follows new dims");
    Chk(!RgbSame(g_tmp, g_exp), "new dims output differs");
    DropLabelCache();
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, 80, 14), "cold new dims build");
    Shot(g_snap);
    Chk(RgbSame(g_tmp, g_snap), "live new dims equals cold");
    FillTarget(CELL0);
    Chk(!Draw(L"Alpha", 0, FALSE, LW, LH), "old dims refuses with !allow");
    Shot(g_snap);
    FillBytes(g_solid, CELL0);
    Chk(RgbSame(g_snap, g_solid), "old dims refusal leaves target untouched");
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "old dims rebuild");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_exp), "old dims equals base E0");

    // 7) 隐藏释放使整表换代；连续调用安全；重建后仍与 E0 一致
    ReleaseMemBuffer();
    Chk(!s_lblDC && !s_lblBmp && s_lblW == 0 && s_lblH == 0, "ReleaseMemBuffer drops label cache");
    Pal(BG0, FG0, CELL0, TRUE);
    FillTarget(BG1);
    Chk(Draw(L"Other", 1, TRUE, LW, LH), "after drop rebuilds another slot");
    FillTarget(CELL0);
    Chk(!Draw(L"Alpha", 0, FALSE, LW, LH), "after drop old entry refuses even with sheet rebuilt");
    Shot(g_snap);
    FillBytes(g_solid, CELL0);
    Chk(RgbSame(g_snap, g_solid), "after drop stale refusal leaves target untouched");
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "after drop rebuilds");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_exp), "after drop equals base E0");
    DropLabelCache();
    DropLabelCache();
    Chk(!s_lblDC && !s_lblBmp, "double DropLabelCache is safe");
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "rebuild after double drop");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_exp), "after double drop equals base E0");

    // 8) 512 槽直映：不同槽互不覆盖，且各槽保存的是自己的底图
    DropLabelCache();
    Pal(BG0, FG0, CELL0, TRUE);
    {
        const int ids[4] = { 0, 1, 2, 511 };
        WCHAR txt[4][32];
        COLORREF fills[4];
        for (int k = 0; k < 4; k++) {
            swprintf(txt[k], 32, L"slot-%d", ids[k]);
            fills[k] = RGB(30 + k * 17, 40 + k * 11, 50 + k * 7);
            FillTarget(fills[k]);
            Chk(Draw(txt[k], ids[k], TRUE, LW, LH), "slot warm");
            Shot(g_keep[k]);
            FillBytes(g_solid, fills[k]);
            Chk(RgbDiff(g_keep[k], g_solid) > 0, "slot text visible");
        }
        for (int k = 0; k < 4; k++) {
            FillTarget(fills[k]);
            Chk(Draw(txt[k], ids[k], FALSE, LW, LH), "slot hit");
            Shot(g_snap);
            Chk(RgbSame(g_snap, g_keep[k]), "slot hit pixels");
        }
    }

    // 9) 同余序号（0 与 512）共用同一条目：异名必须顶替，旧名不得再命中
    FillTarget(CELL0);
    Chk(Draw(L"wrap-A", 0, TRUE, LW, LH), "wrap A builds");
    Shot(g_keep[0]);
    FillTarget(CELL0);
    Chk(Draw(L"wrap-B", 512, TRUE, LW, LH), "wrap B builds same slot");
    Shot(g_keep[1]);
    Chk(!RgbSame(g_keep[0], g_keep[1]), "wrap B replaced wrap A pixels");
    FillTarget(CELL0);
    Chk(Draw(L"wrap-B", 512, FALSE, LW, LH), "wrap B hits");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_keep[1]), "wrap B hit pixels");
    FillTarget(CELL0);
    Chk(!Draw(L"wrap-A", 0, FALSE, LW, LH), "wrap A evicted by residue collision");
    Shot(g_snap);
    FillBytes(g_solid, CELL0);
    Chk(RgbSame(g_snap, g_solid), "evicted wrap A refusal leaves fill");
    FillTarget(CELL0);
    Chk(Draw(L"wrap-A", 0, TRUE, LW, LH), "wrap A rebuilds");
    Shot(g_snap);
    Chk(RgbSame(g_snap, g_keep[0]), "wrap A rebuilt pixels");

    // 10) 建表/释放循环不泄漏 GDI 句柄（先热身，避免字体链接缓存算进来）
    DropLabelCache();
    Pal(BG0, FG0, CELL0, TRUE);
    FillTarget(CELL0);
    Chk(Draw(L"Alpha", 0, TRUE, LW, LH), "warm before GDI count");
    DropLabelCache();
    {
        DWORD before = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        int built = 1;
        for (int i = 0; i < 64; i++) {
            FillTarget(CELL0);
            if (!Draw(L"Alpha", 0, TRUE, LW, LH)) { built = 0; break; }
            DropLabelCache();
        }
        DWORD after = GetGuiResources(GetCurrentProcess(), GR_GDIOBJECTS);
        Chk(built, "64 cache cycles built");
        Chk(before > 0 && after == before, "64 cache cycles leak no GDI handles");
        if (after != before) printf("GDI handles: before=%lu after=%lu\n", before, after);
    }

    if (g_bad) {
        printf("labeltest: %d/%d FAILED\n", g_bad, g_checks);
        return Cleanup(1);
    }
    printf("labeltest: %d checks green\n", g_checks);
    return Cleanup(0);
}
