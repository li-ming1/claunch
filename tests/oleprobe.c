// oleprobe.c — OLE 拖放的两层：CFSTR_SHELLIDLIST 的字节解析 + IDropTarget 状态机。
//
// 覆盖缺口（此前为零）：proptest 的 P2 只是把 HandleShellIdList 里那几行校验
// **表达式抄了一遍**在本地跑，既没走 PidlJoin 也没走 PidlTermIn；DtDragEnter/
// DragOver/Leave/Drop 四个入口更是从没被调用过——s_oleEffect/g_extDrag
// 的进出全靠读代码。上游是任意第三方程序，PidlLen 一步能跳 64KB。
#define UNICODE
#define _UNICODE
#define wWinMain claunch_app_wWinMain
#include "../claunch.c"
#include <stdio.h>

static int g_fail;
static void Chk(BOOL c, const char *what)
{
    if (!c) { printf("FAIL %s\n", what); fflush(stdout); g_fail = 1; }
}

// ---------------------------------------------------------------- 假 IDataObject
typedef struct {
    IDataObjectVtbl *lpVtbl;
    HGLOBAL hdrop;        // CF_HDROP 载荷（可为 0）
    HGLOBAL idl;          // CFSTR_SHELLIDLIST 载荷（可为 0）
    CLIPFORMAT cf;        // IDList 的格式原子
    BOOL q1, q2;          // QueryGetData 认不认这两个格式（FALSE = 懒渲染，只能靠 GetData 探）
    LONG refs;
} FakeDO;

static HRESULT __stdcall Fq(IDataObject *s, REFIID i, void **o) { (void)s; (void)i; if (o) *o = NULL; return E_NOINTERFACE; }
static ULONG   __stdcall Fa(IDataObject *s) { return (ULONG)InterlockedIncrement(&((FakeDO *)s)->refs); }
static ULONG   __stdcall Fr(IDataObject *s) { return (ULONG)InterlockedDecrement(&((FakeDO *)s)->refs); }

static HGLOBAL Pick(FakeDO *s, CLIPFORMAT cf)
{
    if (cf == (CLIPFORMAT)CF_HDROP) return s->hdrop;
    if (s->cf && cf == s->cf) return s->idl;
    return NULL;
}

static HRESULT __stdcall Fget(IDataObject *a, FORMATETC *f, STGMEDIUM *m)
{
    FakeDO *s = (FakeDO *)a;
    HGLOBAL hg = f ? Pick(s, f->cfFormat) : NULL;
    if (!hg) return DV_E_FORMATETC;
    m->tymed = TYMED_HGLOBAL;
    m->hGlobal = hg;
    // 指向自己：ReleaseStgMedium 会调我们的 Release，而不是把探针的 HGLOBAL 释放掉
    m->pUnkForRelease = (IUnknown *)s;
    Fa(a);
    return S_OK;
}
static HRESULT __stdcall Fquery(IDataObject *a, FORMATETC *f)
{
    FakeDO *s = (FakeDO *)a;
    if (!f) return DV_E_FORMATETC;
    if (f->cfFormat == (CLIPFORMAT)CF_HDROP) return s->q1 && s->hdrop ? S_OK : DV_E_FORMATETC;
    return s->q2 && s->idl && f->cfFormat == s->cf ? S_OK : DV_E_FORMATETC;
}
static HRESULT __stdcall Fni2f(IDataObject *a, FORMATETC *b, STGMEDIUM *c) { (void)a; (void)b; (void)c; return E_NOTIMPL; }
static HRESULT __stdcall Fca(IDataObject *a, FORMATETC *b, FORMATETC *c) { (void)a; (void)b; (void)c; return E_NOTIMPL; }
static HRESULT __stdcall Fset(IDataObject *a, FORMATETC *b, STGMEDIUM *c, BOOL d)
{ (void)a; (void)b; (void)c; (void)d; return E_NOTIMPL; }
static HRESULT __stdcall Fenum(IDataObject *a, DWORD b, IEnumFORMATETC **c) { (void)a; (void)b; (void)c; return E_NOTIMPL; }
static HRESULT __stdcall Fadv(IDataObject *a, FORMATETC *b, DWORD c, IAdviseSink *d, DWORD *e)
{ (void)a; (void)b; (void)c; (void)d; (void)e; return E_NOTIMPL; }
static HRESULT __stdcall Funadv(IDataObject *a, DWORD b) { (void)a; (void)b; return E_NOTIMPL; }
static HRESULT __stdcall Feadv(IDataObject *a, IEnumSTATDATA **b) { (void)a; (void)b; return E_NOTIMPL; }

static IDataObjectVtbl kDoVtbl = {
    Fq, Fa, Fr, Fget, Fni2f, Fquery, Fca, Fset, Fenum, Fadv, Funadv, Feadv,
};

// ---------------------------------------------------------------- CIDA 拼装
static UINT L2(LPCITEMIDLIST p)          // “含终结符的总字节数”，这里独立实现
{
    UINT n = 0;
    while (p->mkid.cb) { n += p->mkid.cb; p = (LPCITEMIDLIST)((const BYTE *)p + p->mkid.cb); }
    return n + 2;
}

// 全 PIDL → (父目录 PIDL, 末项 PIDL)：桌面拖放给空父 + 全 PIDL，
// 资源管理器给父目录 + 相对项；两种都要能拼回原路径
static void Split(LPCITEMIDLIST full, LPCITEMIDLIST *par, LPCITEMIDLIST *kid)
{
    const BYTE *b = (const BYTE *)full;
    UINT total = L2(full), last = 0, off = 0;
    for (;;) {
        WORD cb, nb;
        memcpy(&cb, b + off, 2);
        if (!cb) break;
        memcpy(&nb, b + off + cb, 2);
        if (!nb) { last = off; break; }
        off += cb;
    }
    BYTE *p = (BYTE *)CoTaskMemAlloc(last + 2);
    if (last) memcpy(p, b, last);
    *(WORD *)(p + last) = 0;                 // 父目录自己的终结符
    BYTE *k = (BYTE *)CoTaskMemAlloc(total - last);
    memcpy(k, b + last, total - last);
    *par = (LPCITEMIDLIST)p;
    *kid = (LPCITEMIDLIST)k;
}

// 造一个 CIDA 块：aoffset[0]=父，aoffset[1..n]=各子项。kids 可故意非法
static HGLOBAL MkCida(LPCITEMIDLIST par, LPCITEMIDLIST *kids, UINT n, BOOL breakKid)
{
    UINT len[9], total;
    for (UINT i = 0; i < n && i < 8; i++) len[i] = L2(kids[i]);
    total = sizeof(CIDA) + 4 * (n + 1);
    UINT pl = par ? L2(par) : 0;
    total += pl;
    for (UINT i = 0; i < n && i < 8; i++) total += len[i];
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, total);
    BYTE *b = (BYTE *)GlobalLock(hg);
    CIDA *c = (CIDA *)b;
    c->cidl = n;
    UINT off = sizeof(CIDA) + 4 * (n + 1);
    c->aoffset[0] = off;
    if (pl) memcpy(b + off, par, pl);
    off += pl;
    for (UINT i = 0; i < n && i < 8; i++) {
        c->aoffset[i + 1] = off;
        if (breakKid && i == n - 1 && len[i] >= 4) {
            WORD bad = (WORD)(len[i] + 64);   // 首项 cb 直接跳出分配区
            memcpy(b + off, &bad, 2);
        } else {
            memcpy(b + off, kids[i], len[i]);
        }
        off += len[i];
    }
    GlobalUnlock(hg);
    return hg;
}

// 真 HDROP：DROPFILES 头 + 宽字符双零结尾表
static HGLOBAL MkDropBox(const WCHAR **files, int n)
{
    size_t bytes = sizeof(DROPFILES) + sizeof(WCHAR);
    for (int i = 0; i < n; i++) bytes += (wlen_(files[i]) + 1) * sizeof(WCHAR);
    HGLOBAL hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, bytes);
    if (!hg) return NULL;
    BYTE *base = (BYTE *)GlobalLock(hg);
    DROPFILES *df = (DROPFILES *)base;
    df->pFiles = (DWORD)sizeof(DROPFILES);
    df->fWide = TRUE;
    WCHAR *q = (WCHAR *)(base + sizeof(DROPFILES));
    for (int i = 0; i < n; i++) {
        CopyMemory(q, files[i], wlen_(files[i]) * sizeof(WCHAR));
        q += wlen_(files[i]);
        *q++ = 0;
    }
    *q = 0;
    GlobalUnlock(hg);
    return hg;
}

static POINT SlotPt(int slot)
{
    RECT r = CellRect(slot);
    POINT p = { (r.left + r.right) / 2, (r.top + r.bottom) / 2 };
    ClientToScreen(g_hwnd, &p);              // Dt* 的入参是屏幕坐标
    return p;
}

static void Seed(int n)
{
    g_nItems = 0;
    for (int i = 0; i < n; i++) {
        wfmt(g_items[i].name, ACNT(g_items[i].name), L"项%d", i);
        wfmt(g_items[i].path, MAX_PATH, L"C:\\Windows\\old%d.exe", i);
        g_items[i].group = 0;
    }
    g_nItems = n;
    g_nGroups = 1;
    wcpy(g_groups[0].name, 48, L"主组");
    g_curGroup = 0;
    wcpy(g_filter, ACNT(g_filter), L"");         // 过滤残留会让落点格位算错
    ApplyFilter();
    ClampScroll();
}

// 解析层：直接喂 HandleShellIdList（落点语义在那里定）
static int DropIdl(HWND h, HGLOBAL hg, int slot)
{
    FakeDO d;
    ZeroMemory(&d, sizeof d);
    d.lpVtbl = &kDoVtbl;
    d.idl = hg;
    d.cf = (CLIPFORMAT)g_cfShellIdList;
    d.q2 = TRUE;
    d.refs = 1;
    POINT q = SlotPt(slot), c = q;
    ScreenToClient(h, &c);
    return HandleShellIdList(h, (IDataObject *)&d, c);
}

int main(void)
{
    // WS_VISIBLE + 0 尺寸 = 肉眼看不见，但 IsWindowVisible 为真（DragSteadyShow 不会
    // 去 ShowPanel 把面板弹到桌面上）。不抢焦点、不占屏幕（规则 55/61）
    HWND h = CreateWindowExW(0, L"STATIC", L"ole", WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                             0, 0, 0, 0, NULL, NULL, NULL, NULL);
    Chk(h != NULL, "建窗失败");
    if (!h) { puts("== 有失败项 =="); return 1; }
    Chk(IsWindowVisible(h), "前置条件：窗口必须被视为可见（否则 Dt 会去 ShowPanel）");
    g_hwnd = h;
    WndProc(h, WM_SIZE, SIZE_RESTORED, MAKELPARAM(420, 320));   // 面板几何
    Chk(g_cols > 0 && g_cell > 8, "WM_SIZE 没算出面板几何");

    CreateDirectoryW(L"ol", NULL);
    wcpy(g_ini, MAX_PATH, L"ol\\claunch.ini");
    DeleteFileW(g_ini);
    // 走主窗首次显示和销毁的真实入口，反复进入/退出各保持一份注册。
    InitOleDrop(h);
    InitOleDrop(h);
    Chk(s_oleInit && s_dropOn && g_cfShellIdList, "重复注册后 OLE 目标不可用");
    CloseOleDrop(h);
    CloseOleDrop(h);
    Chk(!s_oleInit && !s_dropOn, "重复关闭后 OLE 注册仍在");
    InitOleDrop(h);
    Chk(s_oleInit && s_dropOn, "关闭后无法重新注册 OLE 目标");

    // 真 PIDL：一个文件系统项（必然能取出路径）
    LPCITEMIDLIST fs = NULL, par = NULL, kid = NULL, emptyP = NULL;
    DWORD eaten = 0;
    const WCHAR *target = L"C:\\Windows\\notepad.exe";
    if (GetFileAttributesW(target) == INVALID_FILE_ATTRIBUTES) target = L"C:\\Windows\\win.ini";
    Chk(SUCCEEDED(SHParseDisplayName(target, NULL, (PIDLIST_ABSOLUTE *)&fs, 0, &eaten)),
        "SHParseDisplayName 造不出真 PIDL（前置条件）");
    if (!fs) { puts("== 有失败项 =="); return 1; }
    Split(fs, &par, &kid);

    // ============================================================ 解析层
    // 1) 父目录 + 末项：PidlJoin 拼回去，路径必须与原路径一致
    Seed(0);
    HGLOBAL hg = MkCida(par, &kid, 1, FALSE);
    int got = DropIdl(h, hg, 0);
    WCHAR want[MAX_PATH];
    wcpy(want, MAX_PATH, target);
    BOOL same = got == 1 && g_nItems == 1;
    for (int i = 0; same && i < MAX_PATH; i++) {
        WCHAR a = g_items[0].path[i], b = want[i];
        if (a >= L'a' && a <= L'z') a -= 32;
        if (b >= L'a' && b <= L'z') b -= 32;
        if (a != b) same = FALSE;
        if (!a) break;
    }
    Chk(same, "父目录 + 末项拼不回原路径（PidlJoin 的字节拼接错了）");
    GlobalFree(hg);

    // 2) 桌面级：空父 + 全 PIDL，拼出来就是条目自身
    emptyP = (LPCITEMIDLIST)CoTaskMemAlloc(2);
    *(WORD *)emptyP = 0;
    Seed(0);
    hg = MkCida(emptyP, &fs, 1, FALSE);
    got = DropIdl(h, hg, 0);
    Chk(got == 1 && g_nItems == 1 && g_items[0].path[0] == target[0],
        "空父 + 全 PIDL（桌面级拖放）没拼对");
    GlobalFree(hg);

    // 全库已满，当前组却没有条目。文件系统 PIDL 也必须依据实际写入结果计数。
    Seed(MAX_ITEMS);
    AddGroup(L"空组");
    SelectGroup(1);
    SnapDropAll(g_undo, &g_undoN);
    hg = MkCida(par, &kid, 1, FALSE);
    got = DropIdl(h, hg, 0);
    Chk(!got && !g_undoN && ViewCount() == 0, "满库时 PIDL 虚报落位或消耗了撤销层");
    GlobalFree(hg);

    // 3) 虚拟项（回收站）：取不到路径，必须落到 “::{CLSID}” 解析名 + 非空显示名
    LPCITEMIDLIST vb = NULL;
    if (SUCCEEDED(SHParseDisplayName(L"::{645FF040-5081-101B-9F08-00AA002F954E}", NULL,
                                     (PIDLIST_ABSOLUTE *)&vb, 0, &eaten)) && vb) {
        Seed(0);
        hg = MkCida(emptyP, &vb, 1, FALSE);
        got = DropIdl(h, hg, 0);
        printf("虚拟项：applied=%d path=%ls nameLen=%d\n", got, g_items[0].path,
               (int)wlen_(g_items[0].name));
        Chk(got == 1 && g_items[0].path[0] == L':' && g_items[0].path[1] == L':',
            "虚拟项没存成 “::{CLSID}” 解析名");
        Chk(g_items[0].name[0] != 0, "虚拟项没取到显示名（格子里会是一条无名条目）");
        GlobalFree(hg);
    } else {
        puts("（跳过虚拟项：这台机器造不出回收站 PIDL）");
    }

    // 4~7) 结构非法的 CIDA：一条都不许收，条目数与空占位都不许变
    Seed(3);
    hg = MkCida(par, &kid, 1, TRUE);           // 末项链断掉
    got = DropIdl(h, hg, 4);
    printf("断链：applied=%d 条目数 %d\n", got, g_nItems);
    Chk(got == 0 && g_nItems == 3, "链断掉的数据被当成有效数据收了");
    GlobalFree(hg);

    Seed(3);
    hg = MkCida(par, &kid, 1, FALSE);
    CIDA *c = (CIDA *)GlobalLock(hg);
    c->aoffset[1] = (DWORD)GlobalSize(hg) + 8; // 子项偏移越界
    GlobalUnlock(hg);
    got = DropIdl(h, hg, 4);
    printf("偏移越界：applied=%d 条目数 %d\n", got, g_nItems);
    Chk(got == 0 && g_nItems == 3, "子项偏移越界的数据被收了");
    GlobalFree(hg);

    Seed(3);
    hg = GlobalAlloc(GMEM_MOVEABLE | GMEM_ZEROINIT, 4);   // 连结构体都不完整
    got = DropIdl(h, hg, 4);
    Chk(got == 0 && g_nItems == 3, "4 字节的 CIDA 被收了");
    GlobalFree(hg);

    Seed(3);
    hg = MkCida(par, &kid, 1, FALSE);
    c = (CIDA *)GlobalLock(hg);
    c->cidl = 0xFFFFFFFFu;                     // cidl 溢出
    GlobalUnlock(hg);
    got = DropIdl(h, hg, 4);
    printf("cidl=0xFFFFFFFF：applied=%d 条目数 %d\n", got, g_nItems);
    Chk(got == 0 && g_nItems == 3, "cidl 溢出的数据被收了（或补出了空格）");
    GlobalFree(hg);

    // 8) 回归基线：两个同父项落在格 1 → 依次落 1/2 两格
    LPCITEMIDLIST fs2 = NULL, par2 = NULL, kid2 = NULL;
    const WCHAR *target2 = L"C:\\Windows\\win.ini";
    if (SUCCEEDED(SHParseDisplayName(target2, NULL, (PIDLIST_ABSOLUTE *)&fs2, 0, &eaten)) && fs2) {
        Split(fs2, &par2, &kid2);
        Seed(4);
        LPCITEMIDLIST two[2] = { kid, kid2 };
        hg = MkCida(par, two, 2, FALSE);
        got = DropIdl(h, hg, 1);
        printf("两条合法：applied=%d 条目数 %d\n", got, g_nItems);
        Chk(got == 2 && g_nItems == 4, "两条合法项没按落点依次落位");
        GlobalFree(hg);
        CoTaskMemFree((void *)kid2);
        CoTaskMemFree((void *)par2);
        CoTaskMemFree((void *)fs2);
    }

    // ============================================================ IDropTarget 状态机
    const WCHAR *one[] = { L"C:\\Windows\\a1.exe" };
    HGLOBAL oneDrop = MkDropBox(one, 1);
    HGLOBAL idlOk = MkCida(par, &kid, 1, FALSE);

    // S1: 只给 SHELLIDLIST（虚拟项那种数据对象）→ 认，报 COPY，且点得着落点
    FakeDO d;
    ZeroMemory(&d, sizeof d);
    d.lpVtbl = &kDoVtbl;
    d.idl = idlOk;
    d.cf = (CLIPFORMAT)g_cfShellIdList;
    d.q1 = d.q2 = TRUE;
    d.refs = 1;
    Seed(4);
    wcpy(g_filter, ACNT(g_filter), L"项");     // 用户正在搜索
    ApplyFilter();
    DWORD ef = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    POINT at = SlotPt(1);
    POINTL ptl = { at.x, at.y };
    DtDragEnter(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    printf("S1 Enter：ef=%lu extDrag=%d dropCell=%d\n",
           (unsigned long)ef, (int)g_extDrag, g_dropCell);
    Chk(g_extDrag, "DragEnter 没立起 g_extDrag（心跳隐藏不会被冻结）");
    Chk(ef == DROPEFFECT_COPY, "报的效果不在源允许集里（源会全程显示禁止光标）");
    Chk(g_filter[0] == 0, "拖入时没清过滤（高亮格位与实际落点会错开一格）");
    int cellAt = g_dropCell;
    Chk(cellAt >= 0, "拖入后没有落点高亮");

    // S2: DragOver 必须报同一个效果（源按它画光标），且落点跟着走
    ef = 0;
    DtDragOver(&g_drop, 0, ptl, &ef);
    Chk(ef == DROPEFFECT_COPY, "DragOver 报的效果与 DragEnter 不一致（光标会闪）");

    // S3: 取消（DragLeave）→ 状态全清，搜索词原样还回去
    ef = 0;
    DtDragLeave(&g_drop);
    printf("S3 Leave：extDrag=%d dropCell=%d autoDir=%d filter=%ls\n",
           (int)g_extDrag, g_dropCell, g_oleAutoDir, g_filter);
    Chk(!g_extDrag, "DragLeave 没清 g_extDrag（心跳一直被冻结）");
    Chk(g_dropCell == -1, "DragLeave 没清落点高亮（高亮框会留在屏幕上）");
    Chk(g_oleAutoDir == 0, "DragLeave 没停自动滚动");
    Chk(wcmp_(g_filter, L"项") == 0, "取消拖放后用户的搜索词没还回去");

    // S4: 没有可收格式 → NONE，且不点高亮
    FakeDO dn;
    ZeroMemory(&dn, sizeof dn);
    dn.lpVtbl = &kDoVtbl;
    dn.refs = 1;                               // 两种载荷都没有
    ef = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    DtDragEnter(&g_drop, (IDataObject *)&dn, 0, ptl, &ef);
    Chk(ef == DROPEFFECT_NONE, "不能收的数据对象被报成了可落放");
    Chk(g_dropCell == -1, "不能收的数据对象却点亮了落点");
    DtDragLeave(&g_drop);

    // S5: 文件和 PIDL 都可能指向原文件，不能让来源按移动成功删除原件。
    FakeDO files = d;
    files.idl = NULL;
    files.hdrop = oneDrop;
    IDataObject *sources[] = { (IDataObject *)&files, (IDataObject *)&d };
    for (int i = 0; i < ACNT(sources); ++i) {
        int items = g_nItems;
        ef = DROPEFFECT_MOVE;
        DtDragEnter(&g_drop, sources[i], 0, ptl, &ef);
        Chk(ef == DROPEFFECT_NONE && g_dropCell == -1, "只允许移动时应拒绝并保持无高亮");
        DtDrop(&g_drop, sources[i], 0, ptl, &ef);
        Chk(ef == DROPEFFECT_NONE && g_nItems == items && !wcmp_(g_filter, L"项"),
            "拒绝移动后仍落位或丢失搜索");
    }
    ef = DROPEFFECT_MOVE | DROPEFFECT_LINK;
    DtDragEnter(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    Chk(ef == DROPEFFECT_LINK, "Shell 项允许链接和移动时应返回链接");
    DtDragLeave(&g_drop);
    wcpy(g_filter, ACNT(g_filter), L"项");
    ApplyFilter();
    ef = 0;                                    // 允许集空
    DtDragEnter(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    Chk(ef == DROPEFFECT_NONE, "允许集为空却报了效果（源端会掩成禁止）");
    Chk(!wcmp_(g_filter, L"项"), "允许集为空仍清空了搜索词");
    int before = g_nItems;
    DtDrop(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    Chk(ef == DROPEFFECT_NONE && g_nItems == before && !wcmp_(g_filter, L"项"), "允许集为空仍落位");
    ClearFilter();

    // 空组只有可接收的拖入才需要展示落点，取消后回到添加引导。
    Seed(0);
    ef = DROPEFFECT_MOVE;
    DtDragEnter(&g_drop, (IDataObject *)&files, 0, ptl, &ef);
    Chk(!ef && ShowEmptyGuide(), "拒收的拖入隐藏了空组引导");
    DtDragLeave(&g_drop);
    ef = DROPEFFECT_COPY;
    DtDragEnter(&g_drop, (IDataObject *)&files, 0, ptl, &ef);
    Chk(!ShowEmptyGuide() && g_dropCell == 1, "可接收文件的落点被引导遮住");
    DtDragLeave(&g_drop);
    Chk(ShowEmptyGuide() && !ViewCount(), "取消拖入后没有恢复空组引导");

    // 搜索结果可滚动时，拖入显示组内落点，取消后恢复刚才那一页。
    Seed(80);
    g_groups[0].scroll = 0;
    g_scroll = g_scrollTo = 0;
    int groupScroll = ScrollMax();
    Chk(groupScroll > RowPitch(), "搜索夹具不足两页");
    g_scroll = g_scrollTo = groupScroll;
    g_hoverCell = 6;
    OnChar(L'项');
    Chk(!g_scroll && !g_scrollTo && g_hoverCell < 0, "搜索输入不应同步查询视图");
    g_scroll = g_scrollTo = RowPitch();
    ef = DROPEFFECT_COPY;
    DtDragEnter(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    Chk(g_scroll == groupScroll, "拖入时未按原组位置显示落点");
    DtDragLeave(&g_drop);
    Chk(g_scroll == RowPitch() && g_scrollTo == RowPitch() && !wcmp_(g_filter, L"项"),
        "拖出后丢失搜索结果页");
    OnKeyDown(VK_ESCAPE);
    Chk(g_scroll == groupScroll && g_hoverCell < 0, "退出搜索后保留了错误的高亮或滚位");

    // S6: Drop 但一条都没落位 → 绝不能报成功（源按 MOVE 处理会删原件）
    Seed(3);
    FakeDO dz;
    ZeroMemory(&dz, sizeof dz);
    dz.lpVtbl = &kDoVtbl;
    dz.hdrop = MkDropBox(NULL, 0);              // 合法的“零文件” HDROP
    dz.q1 = TRUE;
    dz.refs = 1;
    ef = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    DtDragEnter(&g_drop, (IDataObject *)&dz, 0, ptl, &ef);      // 先入，让效果落定
    DtDrop(&g_drop, (IDataObject *)&dz, 0, ptl, &ef);
    printf("S6 零文件 Drop：ef=%lu 条目数 %d\n", (unsigned long)ef, g_nItems);
    Chk(ef == DROPEFFECT_NONE, "一条都没落位却报成功（MOVE 拖会把用户的文件删掉）");
    Chk(g_nItems == 3, "零文件 Drop 改了条目数");
    GlobalFree(dz.hdrop);

    // S6b: HDROP 有文件但一条也收不下（路径 ≥ MAX_PATH）→ 同样不许报成功
    Seed(3);
    static WCHAR longp[MAX_PATH + 40];
    for (int i = 0; i < MAX_PATH + 30; i++) longp[i] = (WCHAR)(L'a' + i % 26);
    longp[MAX_PATH + 30] = 0;
    const WCHAR *ov[] = { longp };
    FakeDO do2;
    ZeroMemory(&do2, sizeof do2);
    do2.lpVtbl = &kDoVtbl;
    do2.hdrop = MkDropBox(ov, 1);
    do2.q1 = TRUE;
    do2.refs = 1;
    ef = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    wcpy(g_filter, ACNT(g_filter), L"项");
    ApplyFilter();
    DtDragEnter(&g_drop, (IDataObject *)&do2, 0, ptl, &ef);
    DtDrop(&g_drop, (IDataObject *)&do2, 0, ptl, &ef);
    printf("S6b 超长路径 Drop：ef=%lu 条目数 %d\n", (unsigned long)ef, g_nItems);
    Chk(ef == DROPEFFECT_NONE, "路径超长一条都没收却报成功（MOVE 拖会删原件）");
    Chk(g_nItems == 3, "超长路径 Drop 改了条目数");
    Chk(!wcmp_(g_filter, L"项"), "拒收整批后没有恢复拖入前的搜索词");
    GlobalFree(do2.hdrop);

    // S7: 真 HDROP 落放 → 条目增加、报非 NONE、过滤保持清空（用户已动手）
    Seed(3);
    wcpy(g_filter, ACNT(g_filter), L"项");
    ApplyFilter();
    ef = DROPEFFECT_COPY | DROPEFFECT_MOVE;
    DtDragEnter(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    at = SlotPt(3);
    ptl.x = at.x;
    ptl.y = at.y;
    DtDrop(&g_drop, (IDataObject *)&d, 0, ptl, &ef);
    printf("S7 真落放：ef=%lu 条目数 %d filter=%ls\n", (unsigned long)ef, g_nItems, g_filter);
    Chk(ef != DROPEFFECT_NONE, "落位成功却没报效果（源端会当成失败）");
    Chk(g_nItems == 4, "SHELLIDLIST 落放没把条目加进去");

    GlobalFree(oneDrop);
    GlobalFree(idlOk);
    CoTaskMemFree((void *)kid);
    CoTaskMemFree((void *)par);
    CoTaskMemFree((void *)emptyP);
    CoTaskMemFree((void *)fs);
    CoTaskMemFree((void *)vb);

    DeleteFileW(g_ini);
    RemoveDirectoryW(L"ol");
    CloseOleDrop(h);
    DestroyWindow(h);
    if (g_fail) { puts("== 有失败项 =="); return 1; }
    puts("oleprobe: 全部通过");
    return 0;
}
