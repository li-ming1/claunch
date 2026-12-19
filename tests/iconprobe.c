// iconprobe.c - 唤醒后的虚拟图标只加载一次。
#define UNICODE
#define _UNICODE
#define WIN32_LEAN_AND_MEAN
#define COBJMACROS
#include <windows.h>
#include <shellapi.h>
#include <shlobj.h>
#include <stdio.h>

static int g_queries, g_destroys;
static HRESULT WINAPI ProbeParse(PCWSTR, IBindCtx *, PIDLIST_ABSOLUTE *, DWORD, SFGAOF *);
static DWORD_PTR WINAPI ProbeInfo(PCWSTR, DWORD, SHFILEINFOW *, UINT, UINT);
static BOOL WINAPI ProbeDestroy(HICON);
#define SHParseDisplayName ProbeParse
#define SHGetFileInfoW ProbeInfo
#define DestroyIcon ProbeDestroy
#define wWinMain claunch_app_wWinMain
#include "../claunch.c"
#undef SHParseDisplayName
#undef SHGetFileInfoW
#undef DestroyIcon

static HRESULT WINAPI ProbeParse(PCWSTR name, IBindCtx *context, PIDLIST_ABSOLUTE *pidl, DWORD flags, SFGAOF *attributes)
{
    (void)name; (void)context; (void)flags; (void)attributes;
    *pidl = (PIDLIST_ABSOLUTE)CoTaskMemAlloc(sizeof(USHORT));
    if (!*pidl) return E_OUTOFMEMORY;
    *(USHORT *)*pidl = 0;
    return S_OK;
}

static DWORD_PTR WINAPI ProbeInfo(PCWSTR path, DWORD attributes, SHFILEINFOW *info, UINT size, UINT flags)
{
    (void)path; (void)attributes; (void)size;
    if (!(flags & SHGFI_PIDL) || !(flags & SHGFI_ICON)) return 0;
    g_queries++;
    info->hIcon = CopyIcon(LoadIconW(NULL, IDI_APPLICATION));
    return info->hIcon ? 1 : 0;
}

static BOOL WINAPI ProbeDestroy(HICON icon)
{
    g_destroys++;
    return DestroyIcon(icon);
}

int main(void)
{
    int failed = 0;
    HWND window = CreateWindowExW(0, L"STATIC", L"iconprobe", WS_OVERLAPPED, 0, 0, 420, 320, NULL, NULL, NULL, NULL);
    if (!window) return 1;
    g_hwnd = window;
    g_cw = 420; g_ch = 320; g_sideW = 84; g_titleH = 34;
    g_cell = 72; g_gap = 3; g_cols = 4; g_nGroups = 1;
    wcpy(g_groups[0].name, ACNT(g_groups[0].name), L"主组");
    AddItemRaw(L"回收站", L"::{645FF040-5081-101B-9F08-00AA002F954E}", 0, NULL, NULL);
    AddItemRaw(L"此电脑", L"::{20D04FE0-3AEA-1069-A2D8-08002B30309D}", 0, NULL, NULL);
    RefreshVirtualIcons();
    HICON recycle = g_items[0].icon, computer = g_items[1].icon;
    if (g_queries != 2 || !recycle || !computer) { puts("FAIL initial wake icon queries"); failed++; }
    EnsureIcon(0); EnsureIcon(1);
    if (g_queries != 2) { puts("FAIL painting queried refreshed icons again"); failed++; }
    if (g_items[0].icon != recycle || g_items[1].icon != computer) { puts("FAIL painting replaced an owned icon"); failed++; }
    if (!g_items[0].iconTried || !g_items[1].iconTried) { puts("FAIL refreshed virtual icons were left uncached"); failed++; }
    DropAllIcons();
    if (g_destroys != 2) { puts("FAIL refreshed icons were not destroyed exactly once"); failed++; }
    g_hwnd = NULL;
    DestroyWindow(window);
    if (failed) return 1;
    puts("PASS iconprobe");
    return 0;
}
