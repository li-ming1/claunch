[简体中文](README.md) | English

# claunch

A single-file, zero third-party-dependency, zero C-runtime Windows desktop grid launcher (x64 / Windows 10, 11).

The build combines `claunch.c` and an assembly stub into one executable that imports only seven Windows system DLLs.

<p align="center">
  <img src="docs/screenshot.webp" alt="The claunch panel: wallpaper, search field, group row and cell grid" width="720">
</p>

## Features

- **Dense grid**: square slot model. Drag-and-drop swaps with the target cell, clearing a cell
  never shifts the others; cells can be inserted/removed, the grid re-flows to fill the window,
  and the edge is resizable.
- **Independent groups**: a default "Frequent" group, add/remove/rename as needed; drag rows to
  reorder, which also sets the mouse-wheel switching order; each group remembers its own scroll
  position; drag a cell onto a group row to move it there; the wheel scrolls the grid first and
  switches groups at the ends.
- **Drop and go**: exe / .lnk / folders, plus shell virtual items such as Recycle Bin and
  This PC (OLE drag-and-drop). Virtual item icons are stateful (Recycle Bin full/empty, synced
  with the desktop on wake). Single click to launch with result feedback in the title bar;
  right-click a cell to open its file location, edit its properties or clear it. Choose “更多操作” (More actions)
  to run as administrator or insert or delete a cell. Stale items are pruned automatically at startup,
  and the tray menu's "Sweep stale items" runs the same check on demand (undoable).
- **Five wake paths**: tray icon, global hotkey (default Ctrl+Alt+K, changeable in Settings;
  if taken, the original key is kept), double-click on empty desktop, holding the left
  mouse button and dragging the cursor into the panel, or touching a docked edge (pick the
  edge in Settings → Advanced settings (高级设置) → Edge wake (贴边唤出)).
- **Full keyboard support**: arrow keys to move the hover, Enter/number keys to launch, Del to
  clear a cell, Home/End/PageUp/PageDown to page, Ctrl+wheel zoom (40–160, remembered), and
  type-to-search across groups (prefix > word-start > substring > pinyin initials, `jsb` → Notepad),
  Ctrl+C/V to copy/paste the hovered cell, Ctrl+Z to undo a delete/clear/group-removal/overwrite
  and Ctrl+Y to redo it, Esc to clear the search box.
- **Wallpaper**: pick an image in Settings to sit behind the panel (cached with its long edge
  scaled to 1600 px); the “背景透出” (background show-through) slider blends it with the theme
  colour from 0–100% (default 45), and “清除” (Clear) returns to a solid background. The choice
  is stored in the config and survives restarts.
- **Silent start**: goes straight to the tray; stale-item cleanup is deferred to the first wake;
  run-at-startup writes to HKCU Run. Launching a second instance (arguments ignored) simply
  wakes the panel and exits — usable as a wake shortcut for the taskbar or scripts.

## Memory and footprint

This is what the project actually optimizes for. All figures are measured:

| State | Modules | Total WS | Private commit |
|---|---|---|---|
| Tray (silent) | 23 | 0.37 MB | 1.75 MB |
| Panel visible | 31–33 | ~11 MB | 2.5 MB |

The R148 x64 build measures 99,328 bytes (97 KiB). `dumpbin /dependents` shows no CRT DLL.

With a wallpaper set, waking also keeps one bitmap whose long edge is at most 1600 px resident
(up to ~10 MB of private commit; an unscaled 4000 px original would have taken 64 MB) and loads
`gdiplus.dll` to decode the image — both only when a wallpaper is actually configured, so a
process without one matches the table above. Clearing the wallpaper releases the bitmap.

> Note: `Total WS` includes shared image pages (the shared pages of system DLLs pulled in on
> wake); Task Manager's "Memory" column shows the **private working set**, which excludes them.
> When comparing memory, use the private-working-set figure.

The following design constraints make this possible (details in the header comments of
[claunch.c](claunch.c)):

- No `SHGetFileInfo` for icons (it drags in the whole shell icon pipeline); `.lnk` files are
  minimally parsed directly per MS-SHLLINK.
- Regular launches use `CreateProcessW`, not `ShellExecuteW` (the latter pulls in a WinRT stack
  that stays resident).
- The main window disconnects its IME association to keep input methods out of the process.
- OLE initialization and the icon pipeline are deferred to the first wake: silent tray residency
  pays no COM initialization cost.
- Working set is trimmed and the offscreen buffer freed when the panel hides.
- **No libcmt/ucrt**: wide-char primitives, the formatting core, config I/O, the entry point,
  the `/GS` cookie, and `mem*` are all implemented in-tree.

## Building

Requires Visual Studio 2022 (with the C++ toolset) and the Windows SDK. From the repo root:

```powershell
pwsh -File build.ps1
```

The script locates `cl.exe` / `vsdevcmd.bat` itself (it uses whatever is on `PATH` when you
are already in a dev prompt), so you never type the compile line by hand: the flags live in
`build.ps1` only, and CI runs that same script.

Outputs: `claunch.exe` (no CRT dependency), `claunch.map` (RVA to symbol, used to name
addresses in `claunch_crash.txt`), `claunch.pdb`. CI uploads only the exe.

Before committing, run the local gate. It uses the same build, architecture, canary, and
behavior checks as CI:

```powershell
pwsh -File tests/gate.ps1 -NoReal
```

`-NoReal` skips the real-desktop gates. The gate builds first, then runs the architecture
invariants, invariant canary, and behavior probes.

> The `ml64` object name must be `/Fo claunch_chkstk.obj` — with a **space**, not `/Fo:…`.
> The colon form silently produces no file yet returns 0.

## Releases

Official releases live on the [Releases](../../releases) page. Pushing a `vX.Y.Z` tag makes CI
build from the clean source and attach `claunch.exe` to the matching release. Assets:

| Asset | Contents |
|---|---|
| `claunch.exe` | x64 executable (no CRT dependency), built by tag-triggered CI from clean sources |
| Source code (zip / tar.gz) | Source archives attached automatically by GitHub |

Everyday builds (pushes / PRs without a tag) are available as the `claunch-x64` artifact of the
matching run on [Actions](../../actions). To verify the binary: `dumpbin /dependents claunch.exe`
should list only the 7 system DLLs.

## Usage

1. Double-click `claunch.exe`; it goes silently to the tray. Launching it again while it runs
   simply wakes the panel.
2. Press `Ctrl+Alt+K` (or double-click empty desktop) to wake the panel; it pops up at the cursor.
3. Click “添加文件…” (Add files) in an empty group or right-click an empty cell. Hold `Ctrl` or `Shift` to select multiple files.
   Files fill empty cells in order, skipping existing items. You can also drag in programs, shortcuts, folders or the Recycle Bin.
   If you drop a file with the same path as another entry in the group, claunch keeps both entries and shows a notice in the title bar. Press `Ctrl+Z` to undo the entire drop.
4. Click “+ 新建分组” at the bottom of the sidebar to create a group. Empty cells light up on hover or drag. Enable “简洁模式” in Settings to hide app backgrounds.
   Right-click a group and select “按名称整理” (Sort by name) to sort its apps. Empty cells stay in place. Press `Ctrl+Z` to undo the sort.
5. Type to search all groups. For names starting with 1–9, click “搜索” (Search) at the top left first. Select a result to see its group in the title bar. Click “清除” (Clear) or press `Esc` to return to your previous position.
6. Click an item to launch it. `Del` clears a cell, `Ctrl+Z` undoes an action or an entire import, and `Ctrl+Y` redoes it.
   Click the down arrow at the top right to hide the panel in the tray. Right-click the tray icon to show the panel, open settings, clear stale items or exit.

## Configuration

`claunch.ini` (UTF-8) lives next to the exe. The program writes it atomically (writes
`claunch.tmp` first, then renames it over the original, so a power cut mid-write cannot tear
the config). Keys:

| Key | Meaning |
|---|---|
| `Rect=x y w h` | Window rectangle (physical pixels; restored on DPI change) |
| `Pinned=0/1` | Always on top (stays visible, no auto-hide) |
| `Dock=0..4` | Edge-dock mode: 0 off / 1 top / 2 left / 3 right / 4 bottom |
| `DockPos=<n>` | Offset along the docked edge (px from the work-area origin, -1 = centered; remembered when you drag the panel) |
| `Hotkey=<mods> <vk>` | Wake hotkey; mod bits: 1=Alt 2=Ctrl 4=Shift, addable; vk is a virtual-key code |
| `Group=<n>` | Group shown on open (0-based index) |
| `Cell=<40..160>` | Base cell size (the value remembered by Ctrl+wheel) |
| `[Groups] G0…` | Group names; indices must be contiguous from 0 |
| `[Items] I0…` | Items, five fields: `name\|path\|group\|args\|tooltip` (last three optional) |
| `[Theme]` section | Appearance: `Preset=dark/light/custom`, `Alpha=30..100` (opacity), `GridLines=0/1` (0 for compact mode, 1 for the grid), `Wall=<image path>`, `WallShow=0..100` (background show-through, default 45 — higher shows more of the image), plus 16 color keys `Bg`/`Side`/`Cell`/`CellHi`/`Line`/`Accent`/`Accel`/`Text`/`Dim`/`Panel`/`Shadow`/`SideSel`/`Bad`/`Close`/`ClosePr`/`BtnPr` (`RRGGBB`, overriding the preset's same-named fields) |

## License

MIT, see [LICENSE](LICENSE).
