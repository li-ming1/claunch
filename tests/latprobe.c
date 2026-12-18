// 交互延迟预算：这是格子启动器唯一能被称为「手感」的东西。
//
// 九个门禁里原本只有 e2e 场景 3 量延迟，而它量的是**冷启动与唤出**（进程从零到首帧），
// 恰恰不是用户真正在用的那一刻：唤出之后每敲一个字、每拖一批文件、每次滚动，都在同一条
// 路径上重算视图。R109 把 DropBegin 的「整批补齐」改成「落一条补一条」，我当时的结论是
// 「探针与 e2e 无可测差异」——那是猜的，没有量过。这个探针就是为了让那句话要么成立、
// 要么当场翻车，并且此后再有人往热点路径里塞同步重活，它会先喊。
//
// 计时用 QueryPerformanceCounter：产品的 GetTickCount64 是毫秒级，而这些操作全在
// 几十微秒量级，拿毫秒表量等于没量（数出来永远 0 或 1，预算也就只能写成笑话）。
//
// 预算怎么定：先量真实值，再留约 10 倍余量。10 倍是刻意的——门禁要抓的是「算法变了」
// （O(n) 变 O(n²) 是几十倍起跳），不是「这台机器慢一点」。数字写死并注明实测值，
// 改预算时必须连注释一起改，否则下一个人只会看到一串没来历的数字。
#include "../claunch.c"
#include <stdio.h>

static int g_fail;

static LONGLONG Qpc(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return t.QuadPart;
}
// 微秒。频率只问一次（Win7+ 上是常量，但没必要每轮调）
static double UsSince(LONGLONG a)
{
    static LONGLONG f;
    if (!f) { LARGE_INTEGER v; QueryPerformanceFrequency(&v); f = v.QuadPart; }
    return (double)(Qpc() - a) * 1e6 / (double)f;
}

// 探针自己的拼串：产品没有 printf 风格的宽字符格式化（FmtLine 是写配置行用的）
static void Mk(WCHAR *o, int cap, const WCHAR *pre, int v)
{
    int n = 0;
    while (*pre && n < cap - 1) o[n++] = *pre++;
    WCHAR d[12];
    int dn = 0;
    if (v == 0) d[dn++] = L'0';
    while (v > 0) { d[dn++] = (WCHAR)(L'0' + v % 10); v /= 10; }
    while (dn > 0 && n < cap - 1) o[n++] = d[--dn];
    o[n] = 0;
}

static void Budget(const char *what, double us, double budget, const char *note)
{
    printf("  %-30s %9.1f us   预算 %7.1f us%s\n", what, us, budget, us > budget ? "   ← 超了" : "");
    if (us > budget) {
        printf("FAIL  %s：%.1f us 超出预算 %.1f us（%s）\n", what, us, budget, note);
        g_fail++;
    }
}

// 128 条全在一组：MAX_ITEMS 满配，且同组里才有 128 个格子可落。
// 真实用户的格子在 20~40 条，但门禁按上限量——上限跑得动才谈得上「条数不影响手感」
static void Seed(int n, int groups)
{
    g_nItems = 0;
    g_nGroups = groups;
    for (int i = 0; i < g_nGroups; i++) Mk(g_groups[i].name, ACNT(g_groups[i].name), L"组", i);
    for (int i = 0; i < n; i++) {
        WCHAR name[48], path[96], args[16];
        Mk(name, ACNT(name), L"chrome-", i);
        Mk(path, ACNT(path), L"C:\\Program Files\\tool\\app", i);
        Mk(args, ACNT(args), L"--n=", i);
        AddItemRaw(name, path, groups == 1 ? 0 : i % groups, args, NULL);
    }
    g_curGroup = 0;
    g_filter[0] = 0;
    g_dpi = 96; g_cw = 800; g_ch = 600;
    g_sideW = 110; g_gap = 6; g_cellBase = 96; g_titleH = 30;
    g_grpH = 34; g_grpPadY = 6;
    g_scroll = g_scrollTo = 0;
    UpdateCell(); ViewDirty(); ClampScroll(); ClampGrpScroll();
}

int main(void)
{
    printf("交互延迟预算（128 条满格，QPC 计时）\n");

    // 键入和下一次视图查询。ApplyFilter 可能在钳制滚位时已重建，绘制只查询结果。
    Seed(128, 1);
    const WCHAR *keys[] = { L"c", L"ch", L"chr", L"chro", L"chrom", L"chrome",
                            L"chrome-", L"chrome-1", L"chrome-12", L"chrome-123" };
    const int nk = ACNT(keys);
    const int repeats = 5;
    LONGLONG t = Qpc();
    int hits = 0;
    for (int round = 0; round < repeats; round++) {          // 5 遍摊掉单次抖动
        for (int k = 0; k < nk; k++) {
            wcpy(g_filter, ACNT(g_filter), keys[k]);
            ApplyFilter();
            hits += ViewCount();
        }
    }
    double perKey = UsSince(t) / (double)(repeats * nk);
    printf("  （%d 次按键共命中 %d 条，证明过滤真的在算）\n", repeats * nk, hits);
    if (hits == 0) {
        printf("FAIL  过滤一个都没命中：这段测的是空路径\n");
        g_fail++;
    }
    // 预算 200us（实测 9.6）：人眼察觉的键入中断在 16ms 一帧以上，一个字给 200us 已经很紧
    // 了；它要抓的是「重建视图里被塞进了别的东西」（排序、磁盘、SHGetFileInfo）
    Budget("每敲一个字（含视图重建）", perKey, 200.0, "键入路径上出现了随条目数增长的同步重活");
    // 2. 一批 128 个文件的落位和重复检查。只测内存处理，配置写盘另测。
    //    以前是「开拖前一次补齐 nf 个空格」，现在是「落一条补一条」，代价要有人看着
    Seed(128, 1);
    for (int i = 0; i < g_nItems; i++) g_items[i].path[0] = 0;      // 全清成空格
    g_curGroup = 0; g_filter[0] = 0;
    ViewDirty(); g_scroll = g_scrollTo = 0; ClampScroll();
    while (g_undoN > 0) UndoPop();
    POINT p = { g_sideW + 4, g_titleH + 4 };                        // 第 0 格
    t = Qpc();
    DropCtx c;
    DropBegin(&c, p);
    for (int k = 0; k < 128; k++) {
        WCHAR path[96];
        // 同目录文件通常有较长的公共前缀，逐对比较会重复扫描目录名。
        Mk(path, ACNT(path), L"C:\\Program Files\\Common Files\\Vendor\\Desktop Tools\\Extensions\\Launchers\\tool-", k);
        DropApply(&c, path, NULL);
    }
    BOOL duplicate = DropHasDuplicate(&c);
    ClampScroll();
    double dropUs = UsSince(t);
    if (duplicate) {
        printf("FAIL  不同文件被识别成重复项\n");
        g_fail++;
    }
    int placed = c.applied;
    if (placed != 128) {
        printf("FAIL  128 个文件只落位了 %d 条（空格没补够，或者落位提前终止）\n", placed);
        g_fail++;
    }
    Budget("128 个文件落位及查重", dropUs, 500.0, "整批拖放处理超时");

    // 3. 一次完整重绘的视图代价：ViewDirty + ViewCount + 128 次命中查询。
    //    鼠标每移动一次要问好几次 ItemAtView，但单次查询只有几十纳秒（QPC 量不出来），
    //    真正会退化的是一次重建——所以量「重建 + 整屏查询」这一个完整帧
    Seed(128, 1);
    int acc = 0;
    printf("  （重建前视图 %d 条）\n", ViewCount());
    t = Qpc();
    for (int round = 0; round < 2000; round++) {
        ViewDirty();
        int count = ViewCount();
        for (int i = 0; i < count; i++) acc += ItemAtView(i);
    }
    double perFrame = UsSince(t) / 2000.0;
    if (acc < 0) printf("（%d）", acc);   // 防止整个循环被优化掉
    // 预算 5us（实测 0.3~0.4）：128 条的一整帧视图是纯内存活；5us 是 15 倍余量，
    // 越过它就意味着重建里混进了 I/O（图标、注册表、Shell），或者缓存检查被拿掉了。
    // P1 去掉 EnsureView 的有效性判断，每次查格重建一次，整帧应超出预算。
    Budget("一次整屏重建（128 条）", perFrame, 5.0, "视图重建混进了非内存操作，或每次查格都在重建");

    if (g_fail) {
        printf("FAIL  %d 条延迟预算被打破\n", g_fail);
        return 1;
    }
    printf("PASS  latprobe: 键入 / 整批落位 / 整屏重建 都在预算内\n");
    return 0;
}
