// tests/textprobe.c — R157 文字直排快路径：能放下的单行文字走 GetTextExtent+ExtTextOut，
// 其余回退 DrawTextW。这里逐像素对照原 DrawTextW：不同字体/字号/对齐/省略号/裁剪，
// 含中文、重音、阿拉伯文和图标私用区字形；空串、控制字符与放不下的长串必须回退且结果不变。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_probe_wWinMain
#include "../claunch.c"
#include <stdio.h>

#define W 240
#define H 64
static BYTE *g_bits[2];
static HDC g_dc[2];
static HBITMAP g_bmp[2];
static HBRUSH g_bg, g_bg2;
static int g_checks, g_bad;

static void Chk(BOOL ok, const char *what)
{
    g_checks++;
    if (!ok) { g_bad++; printf("FAIL %s\n", what); }
}

static HFONT MkFont(int h, int w, const WCHAR *face, BYTE q, BOOL italic)
{
    LOGFONTW lf;
    ZeroMemory(&lf, sizeof lf);
    lf.lfHeight = h; lf.lfWeight = w; lf.lfQuality = q; lf.lfItalic = (BYTE)(italic ? 1 : 0);
    wcpy(lf.lfFaceName, LF_FACESIZE, face);
    return CreateFontIndirectW(&lf);
}

static void One(const WCHAR *txt, HFONT f, RECT r, UINT fl, HBRUSH bg)
{
    FillRect(g_dc[0], &(RECT){0, 0, W, H}, bg);
    FillRect(g_dc[1], &(RECT){0, 0, W, H}, bg);
    DrawText1(g_dc[0], f, r, txt, RGB(232, 234, 238), fl);
    HFONT old = (HFONT)SelectObject(g_dc[1], f);
    SetBkMode(g_dc[1], TRANSPARENT);
    SetTextColor(g_dc[1], RGB(232, 234, 238));
    RECT rb = r;
    DrawTextW(g_dc[1], txt, -1, &rb, fl | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(g_dc[1], old);
    GdiFlush();
    int bad = 0;
    const BYTE *a = (const BYTE *)g_bits[0], *b = (const BYTE *)g_bits[1];
    for (int i = 0; i < W * H * 4; i += 4)
        if (a[i] != b[i] || a[i + 1] != b[i + 1] || a[i + 2] != b[i + 2]) bad++;
    g_checks++;
    if (bad) {
        g_bad++;
        if (g_bad <= 8)
            printf("FAIL text diff=%d flags=%04x rect=%ld,%ld,%ld,%ld txt=%ls\n",
                   bad, fl, r.left, r.top, r.right, r.bottom, txt);
    }
}

int main(void)
{
    HDC scr = GetDC(NULL);
    BITMAPINFO bi;
    ZeroMemory(&bi, sizeof bi);
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = W; bi.bmiHeader.biHeight = -H;
    bi.bmiHeader.biPlanes = 1; bi.bmiHeader.biBitCount = 32; bi.bmiHeader.biCompression = BI_RGB;
    for (int i = 0; i < 2; i++) {
        g_dc[i] = CreateCompatibleDC(scr);
        g_bmp[i] = CreateDIBSection(scr, &bi, DIB_RGB_COLORS, &g_bits[i], NULL, 0);
        SelectObject(g_dc[i], g_bmp[i]);
    }
    g_bg = CreateSolidBrush(RGB(22, 24, 30));
    g_bg2 = CreateSolidBrush(RGB(44, 44, 60));
    HFONT fonts[] = {
        MkFont(-12, FW_NORMAL, L"Segoe UI", CLEARTYPE_QUALITY, FALSE),
        MkFont(-16, FW_SEMIBOLD, L"Segoe UI", CLEARTYPE_QUALITY, TRUE),
        MkFont(-13, FW_NORMAL, L"Microsoft YaHei UI", DEFAULT_QUALITY, FALSE),
        MkFont(-12, FW_NORMAL, L"Segoe MDL2 Assets", DEFAULT_QUALITY, FALSE),
    };
    const WCHAR *txts[] = {
        L"分组0", L"+ 新建分组", L"Ctrl+Alt+K", L"abcdefghijklmnopqrstuvwxyz0123456789",
        L"café", L"\u0627\u0644\u0639\u0631\u0628\u064a\u0629", L" ", L"", L"a\nb", L"x\ty",
        L"\ue711", L"\ue718", L"「测试」",
    };
    const UINT flags[] = { DT_LEFT, DT_CENTER, DT_RIGHT, DT_CENTER | DT_END_ELLIPSIS };
    const int ws[] = { 30, 76, 150 }, hs[] = { 12, 14, 16, 24 };
    for (int fi = 0; fi < (int)_countof(fonts); fi++)
        for (int ti = 0; ti < (int)_countof(txts); ti++)
            for (int s = 0; s < 2; s++)
                for (int hi = 0; hi < (int)_countof(hs); hi++) {
                    RECT r = { 7, 5, 7 + ws[s], 5 + hs[hi] };
                    for (int fl = 0; fl < (int)_countof(flags); fl++)
                        One(txts[ti], fonts[fi], r, flags[fl], (ti & 1) ? g_bg2 : g_bg);
                }
    for (int fi = 0; fi < (int)_countof(fonts); fi++) {
        HFONT old = (HFONT)SelectObject(g_dc[0], fonts[fi]);
        for (int ti = 0; ti < (int)_countof(txts); ti++) {
            int len = 0;
            while (txts[ti][len]) len++;
            SIZE sz;
            if (!GetTextExtentPoint32W(g_dc[0], txts[ti], len, &sz)) continue;
            for (int hi = 0; hi < (int)_countof(hs); hi += 2) {
                for (int dw = -1; dw <= 0; dw++) {   // 恰好放下 / 差 1px 必须回退
                    int w = sz.cx + dw;
                    if (w < 1 || w > W - 20) continue;
                    RECT r = { 7, 5, 7 + w, 5 + hs[hi] };
                    One(txts[ti], fonts[fi], r, DT_CENTER | DT_END_ELLIPSIS, g_bg);
                    One(txts[ti], fonts[fi], r, DT_LEFT, g_bg2);
                }
            }
        }
        SelectObject(g_dc[0], old);
    }
    // R161 度量缓存键：同槽冲突、同指针改文、字体代数和旧缓存投毒都必须重算。
    {
        RECT wide = { 7, 5, 157, 29 };
        WCHAR mbuf[16];
        wcpy(mbuf, ACNT(mbuf), L"A!");
        One(mbuf, fonts[0], wide, DT_CENTER, g_bg);
        wcpy(mbuf, ACNT(mbuf), L"Aa");     // 与 A! 同槽（hash & 63 相同），宽度不同
        One(mbuf, fonts[0], wide, DT_CENTER, g_bg);
        One(L"分组0", fonts[0], wide, DT_CENTER, g_bg);
        int slot = -1;
        for (int i = 0; i < (int)_countof(s_tm); i++)
            if (s_tm[i].f == fonts[0] && !wcmp_(s_tm[i].s, L"分组0")) { slot = i; break; }
        Chk(slot >= 0, "分组0 应已进入文字度量缓存");
        if (slot >= 0) {
            s_tm[slot].sz.cx += 23; s_tm[slot].sz.cy += 5;
            ReleaseFonts();                 // 字体代数 +1：同字体同原文也不能复用投毒项
            One(L"分组0", fonts[0], wide, DT_CENTER, g_bg);
        }
    }
    for (int fi = 0; fi < (int)_countof(fonts); fi++) DeleteObject(fonts[fi]);
    DeleteObject(g_bg); DeleteObject(g_bg2);
    for (int i = 0; i < 2; i++) { DeleteDC(g_dc[i]); DeleteObject(g_bmp[i]); }
    ReleaseDC(NULL, scr);
    printf("textprobe: %d checks, %d failed\n", g_checks, g_bad);
    return g_bad ? 1 : 0;
}
