# LunarPSD 0.7.0 (Vezer 0.7.0-vezer kernel) — Architecture & Milestone Plan

LunarPSD ("Plain Standing Distro") is a minimal 64-bit
freestanding x86_64 OS running on the Vezer kernel, in C, booted
via GRUB (Multiboot2) on Arch/Vexel Linux and tested in QEMU.

Status: **LunarPSD 0.7.0 complete — M1–M13 implemented and
gate-verified** (see M1–M13 notes below). Tags: `v0.1.0`
(rollback point), `v0.2.0-m5` (M5 checkpoint), `v0.2.0`,
`v0.3.0`, `v0.4.0`, `v0.5.0`, `v0.6.0`, `v0.6.1`, `v0.6.2`,
`v0.7.0` (this release). Each milestone was gated in QEMU before
the next started.

## Milestone 1 implementation notes (verified in QEMU)

- Framebuffer checkpoint resolved: GRUB gave `0xFD000000`,
  800×600, 24 bpp — above 1 GiB, confirming the 4 GiB identity map
  (PML4→PDPT→4×PD of 2 MiB pages) was required. The banner drawn
  in that run proves the mapping reaches the framebuffer.
- Header framebuffer *request* tag is type 5; the matching tag in
  the boot information is type **8** (type 5 there is boot-device).
  The driver parses type 8.
- GRUB chose 24 bpp despite the 32 bpp request and
  `gfxmode=1024x768x32` in `grub.cfg`; the driver therefore
  accepts 24 or 32 bpp RGB.
- Gate result: serial reached `M1 OK`, screendump pixel counts were
  only `#000000`/`#D71921`/`#F4F4F4` (94.4% black, 19,656 red pixels
  in the top Glyph bar, 4,365 off-white banner pixels below it),
  and `build/qemu.log` contained no triple fault / exception.

## Milestone 2 implementation notes (verified in QEMU)

- `gdt.c` installs a 7-entry GDT (null, kernel code/data, reserved
  user code/data, 64-bit TSS): `rsp0` = boot `stack_top`, IST1
  (double fault) = a dedicated 16 KiB stack in `gdt.c`.
- `isr.asm` stubs for vectors 0–47 feed one common handler whose
  register-frame layout matches `struct interrupt_frame` in
  `isr.h` (vector at offset 120). `idt.c` installs gates 0–47
  (`#DF` via IST1), leaves ≥48 not-present, and dispatches IRQs
  through a per-line handler table (M3 keyboard will register
  IRQ1 there), sending EOI after the handler.
- PIC remapped to 32/40 with only IRQ0 unmasked; PIT channel 0 at
  100 Hz (divisor 11931, so 100 ticks = 1 s uptime).
- Normal-boot gate: serial `M2 OK`, uptime ticks advanced exactly
  100/s (`ticks=900 seconds=9` at ~9 s), 918 IRQ0 (`INT=0x20`)
  services in the 10 s int log, **0 `check_exception`, 0 triple
  faults**. The screen shows a live `uptime N s` line.
- Panic self-test (`make clean && make SELFTEST_PANIC=1 iso`,
  fires `ud2`): exactly one deliberate `#UD` (`v=06`) in the int
  log, **0 triple faults**; serial printed the full register dump
  (RIP `0x101b54`, CS `0x08`, RFLAGS `0x246`); screendump had only
  `#000000`/`#D71921`/`#F4F4F4`, a 33,708-red-pixel title bar with
  black `VEZER PANIC` text, and 15,654 off-white register pixels.

## Milestone 3 implementation notes (verified in QEMU)

- PS/2 Set-1 driver on IRQ1 (`drivers/keyboard`): make/break
  codes, separate L/R shift state, Caps Lock toggling letters
  only (shift XOR caps), 256-entry ring buffer, blocking
  `keyboard_getchar()` that `hlt`-waits (needs `sti`).
- Shell (`kernel/shell`): `vezer> ` prompt at y=228 below the boot
  banner, echo + Backspace line editing, scrolling via
  `fb_scroll_up(56, 16)` so the Glyph bar stays pinned. Shell
  output is mirrored to serial for headless `-serial stdio` runs.
  `clear` redraws the Glyph bar with its lit count preserved.
- Commands (`kernel/commands`, `kernel/cpuinfo`): all ten from
  the table implemented. `meminfo` prints every MB2 region plus
  usable/other totals (QEMU: 127 MiB usable of 128 MiB);
  `peek` reads 64 bits (unmapped reads deliberately #PF-panic);
  `glyph <0-6>` sets the bar (out-of-range prints usage);
  `panic` calls the M2 panic path; `reboot` writes CF9 reset
  (`0x06` then `0x0E`), falling back to the keyboard-controller
  pulse (`0x64`/`0xFE`, IBF waited out first).
- Linker fix found via `peek`: `.multiboot2` had no ALLOC flag, so
  it sat outside all LOAD segments at file offset `0x5FF8` —
  uncomfortably close to GRUB's 32 KiB header-scan limit as the
  kernel grows. Section now `"a"` + explicit `PHDRS` (text/data):
  header at file offset `0x1000` in segment 0, `_start` follows
  it, and the ld RWX-segment warning is gone.
- Gate (driven by QEMU monitor `sendkey`, the real PS/2 path):
  `help`, `uname`, shifted `UNAME` → unknown, Caps Lock on/off,
  Backspace correction (`unx<BS>ame`), `cpuinfo` (AuthenticAMD /
  QEMU Virtual CPU; SSE/SSE2/SSE3 + NX/LM present, AVX absent),
  `meminfo`, `uptime`
  (12 s at 1244 ticks), `peek 0x100000` → `0xe85250d6` (MB2
  magic) and `peek` of `vezer_mb2_info` → saved MB2 pointer,
  `glyph 3`/`glyph 6`/`glyph 9`→usage, unknown command, `clear`
  then `uname` again, `panic` → M2 panic screen, `reboot` →
  VM reset and second boot banner. All phases: **0 triple
  faults, 0 exceptions** in their `-d int,cpu_reset` logs.
  (Reboot test caveat: with `-no-reboot -no-shutdown` QEMU
  *pauses* on the reset-as-shutdown instead of exiting, which
  looks like a hang — drop `-no-shutdown` to observe the exit.)

## Milestone 4 implementation notes (verified in QEMU)

- PMM (`mm/pmm`): bitmap over the first 4 GiB (1M frames, static
  128 KiB BSS array, bit 1 = used) — the cap matches the M1
  identity map. Only whole frames inside type-1 (usable) MB2
  regions are marked free. Reservations on top: low 1 MiB,
  kernel image (`__kernel_start`/`__kernel_end` linker symbols),
  the MB2 boot-info block, and the framebuffer extent.
  `pmm_alloc_frame(s)` (contiguous for the latter), freeing with
  alignment/double-free checks that panic on misuse.
- Heap (`mm/heap`): 16 MiB contiguous PMM carve-out, first-fit
  free list in the blocks themselves, splitting + coalescing,
  16-byte alignment (`kmalloc(0)` = 16 bytes), `kfree(NULL)` is
  a no-op, invalid/double frees and corrupted headers panic.
  Not interrupt-safe (boot/shell context only, 0.1.0 scope).
- Gate: serial `M4 PMM: usable 127 MiB, free 28328 frames
  (110 MiB) after reservations`, `M4 heap: 16 MiB total,
  16777200 bytes free`, `M4 OK` — the boot self-test covers
  alignment, zero-size, neighbour-pattern overlap checks,
  free-then-realloc reuse, an 8 MiB allocation after frees, and
  free-byte round-trip (coalescing). Cross-checks via shell
  `peek`: `vezer_mb2_info` still holds the exact MB2 pointer
  (`0x138270`) and `heap_base` is `0x139000`, the first frame
  after the reserved boot-info — i.e. PMM reservations held and
  `meminfo` still parses correctly after heap activity.
  Full M3 regression (all ten commands, panic, reboot) re-ran
  green on this binary; all phases 0 triple faults / 0
  exceptions.

## Milestone 5 implementation notes (verified in QEMU)

- Rollback point before 0.2.0 work: git repo initialised, the
  verified 0.1.0 tree committed and tagged `v0.1.0`.
- `fs/ramfs`: heap-backed node tree (name/parent/children/
  siblings + file buffer). `create`, `mkdir`, `mkdir_p`,
  `write` (create-or-replace), `delete` (files and empty dirs),
  `list`, plus `.`/`..`-aware path resolution and canonical
  path building. Error codes distinguish ENOENT/ENOTDIR/
  EISDIR/EEXIST/ENOTEMPTY for shell messages.
- `fs/initrd`: finds the ustar GRUB module (boot-info type 3),
  verifies header checksums, `mkdir_p`s parents, writes files.
  PMM now also reserves module ranges (collected first, applied
  after the map — tag-order independent) so the heap carve can
  never overwrite the tar before unpacking.
- Build: `rootfs/` (`etc/motd`, `etc/vezer.conf`,
  `home/welcome.txt`) packed by GNU tar into a deterministic
  ustar `initrd.tar` (`--sort=name`, owner 0, fixed mtime),
  staged into the ISO and loaded with `module2 /boot/initrd.tar`.
  Boot log: `initrd: unpacked 6 entries, 219 bytes`.
- Shell: CWD state with `vezer:<path>> ` prompt; `ls [path]`,
  `cd`, `pwd`, `cat`, `touch`, `mkdir`, `rm`, `write <f> <text>`
  added (`rm`/`cat` refuse directories, `ls` suffixes dirs
  with `/`). Version strings bumped to `0.2.0-vezer`.
- Gate (monitor `sendkey` session): initrd contents readable
  via absolute and relative paths, `cd /home` → prompt
  `vezer:/home> `, `cd ..`, touch/write/cat/rm round-trip,
  mkdir + nested mkdir, all error paths, `clear` preserving
  CWD and Glyph count, panic and reboot regressions — every
  phase 0 triple faults / 0 exceptions.

## Milestone 6 implementation notes (verified in QEMU)

- Keyboard now returns key events (`keyboard_getkey`): ASCII
  and Ctrl+letter codes (1–26) for ordinary keys, `KEY_UP/
  DOWN/LEFT/RIGHT/DELETE` (256+) for extended keys. Left/right
  Ctrl tracked (right Ctrl via the `0xE0` prefix), Shift/Caps
  behaviour unchanged from M3.
- Shell line editor: insertion at the cursor (mid-line edits
  redraw only the tail), Left/Right movement, Delete and
  Backspace, `Ctrl+L` clear-and-redraw of prompt+line, and a
  16-entry history (Up/Down with an in-progress-line stash,
  consecutive duplicates not re-added). Editing a recalled
  entry does not rewrite the stored history.
- `kernel/editor` (`edit <file>`): full-screen modal editor,
  black canvas, off-white text with an inverted cursor cell,
  red top bar (`EDIT <path> [+]`) and bottom bar
  (`Ln <n>  Col <n>   Ctrl+S Save   Ctrl+Q Quit`). Arrow keys
  move by line/column (column preserved across lines),
  scrolling included. `Ctrl+S` writes the buffer to ramfs
  (creating the file if needed, logged to serial), `Ctrl+Q`
  exits discarding unsaved changes and restores the shell
  screen via `shell_clear()`. Directories are refused.
- `stat` / `heapinfo`: live PMM usable/free/reserved frame
  counts (MiB) and heap total/free/used bytes from
  `pmm_*_frame_count()` / `heap_free_memory()`; `stat` with no
  argument adds uptime + CWD, `stat <path>` shows canonical
  path, type, and file size or directory child count.
- Gate (monitor `sendkey` sessions): history recall/stash,
  mid-line insert+backspace fix, Ctrl+L redraw continuing the
  same line, editor insert on new/existing files, Down+insert
  on line 2, Right×5+Backspace within a line, save sizes exact
  (109/25 bytes), directory refusal, `stat`/`heapinfo` live
  values (heap free dropped 16776240 → 16776048 bytes after a
  50-byte write), editor screendump (24,957 top-bar and 24,834
  bottom-bar red px), panic/reboot regressions, and the full
  M5 suite re-run green — every phase 0 triple faults /
  0 exceptions. M1–M4 boot markers unchanged.

## Milestone 7 — LunarPSD rebrand + `flaner` (verified in QEMU)

- OS rebranded to LunarPSD ("Plain Standing Distro") on the
  Vezer kernel `0.3.0-vezer`: GRUB menuentry `LunarPSD 0.3.0
  (Vezer Kernel)`, prompt `lunar:<path>> ` in Earthshine Cyan,
  boot banner `LUNARPSD / 0.3.0-vezer`, rootfs texts updated,
  `uname` prints `Vezer 0.3.0-vezer x86_64`. Build still
  produces `vezer.iso`, with `lunarpsd.iso` symlinked to it.
- Lunar theme replaces the Nothing palette everywhere
  (framebuffer constants renamed semantically): Deep Space
  Void `#07090D` background, Regolith Silver `#E2E8F0` text,
  Crater Slate `#475569` borders/muted labels and unlit Glyph
  segments, Earthshine Cyan `#38BDF8` accent (lit Glyph
  segments, prompt, editor bars with Deep Space text), and
  Telemetry Amber `#F59E0B` panic bar/labels. The 6-segment
  Glyph bar geometry is unchanged (19,656 accent px lit).
- `flaner` (OpenIndiana-style wide fetch): 19-row × 34-col
  crescent-moon ASCII art (lit limb in Regolith, shadow disc
  and crater texture in Crater, `+` stars in Earthshine, `*`
  stars in Amber, four-point sparkle overlays on bright
  stars) beside a live telemetry column — `user@lunarpsd`,
  OS/Kernel lines, uptime from PIT ticks, shell/editor
  strings, ramfs node count (5 on a fresh boot), framebuffer
  resolution, CPUID vendor+brand, PMM used/usable MiB with
  free frames, and heap KiB used/total — plus a five-swatch
  palette strip (Void/Regolith/Crater/Earthshine/Amber)
  below. Rendered at the shell cursor with pre-scrolling,
  mirrored line-by-line to serial.
- Gate: `flaner` session (all telemetry lines live and
  correctly formatted, palette strip and all five colours in
  the screendump, prompt returns below the fetch and executes
  `uname`), panic screen on Amber (33,708 bar px), `help`
  listing, and the full M5 (27 PASS) and M6 (19 PASS) suites
  re-run green on the rebranded binary — every phase
  0 triple faults / 0 exceptions.

## Milestone 8 — 0.4.0: sharper display, new moon, life + calc

- Resolution: the Multiboot2 framebuffer request tag now asks
  for 1024x768x32 (`grub.cfg` gfxmode list falls back through
  1024x768x32 → 1024x768 → 800x600x32 → 800x600 → auto). QEMU now
  delivers 1024x768x32 (pitch 4096), giving 128x48 character
  cells; the driver and Glyph bar already scale with width, so
  an 800x600x24 fallback remains graceful.
- `flaner` art redesigned: 20 rows × 36 cols, larger smooth
  crescent with layered crater shading (`@ # %` Regolith,
  `+ : .` Crater) and a starfield (`* + . o`) in Earthshine and
  Amber. Because `+` and `.` are both shading and star glyphs,
  every art row carries a parallel class row (moon/star) so the
  palette is chosen by role, not just character. Telemetry
  column moved out by 32 px (4 cells) for breathing room.
- `life`: full-screen Conway's Game of Life, Earthshine cells on
  Deep Space, toroidal edges, 8 px cells sized from the live
  framebuffer, 80 ms generations on the PIT clock, header line
  with state/generation. Space pauses (and steps while paused),
  `r` randomizes and resumes, `q` frees the grids, restores the
  shell screen and returns to the prompt.
- `calc <expr>`: recursive-descent integer evaluator (decimal
  and 0x hex literals, `+ - * / %`, parentheses, unary minus),
  printing signed decimal plus 64-bit hex; explicit division-by-
  zero and syntax errors.
- Gate: `calc` cases (hex, product, parens, modulo, negative,
  0x10*0x10, div-by-zero, incomplete expr, no-arg usage) all
  correct; `life` screendump had 71,885 Earthshine px and the
  Space/Space/r key path and `q` → prompt → `uname` all worked;
  `flaner` suite re-ran green at 1024x768x32 (all five palette
  colours in the screendump, 43,564 amber px on the panic bar);
  full M5 and M6 suites green at the new resolution. Every
  session: 0 triple faults / 0 exceptions.

## Milestone 9 (0.5.0) — Linux x86_64 binary compatibility

Goal: run unmodified, statically linked x86_64 Linux ELF binaries
from ramfs via `exec <path> [args...]` (or `/path` directly).

- **Ring 3**: GDT reordered for the syscall ABI (kernel code 0x08,
  kernel data 0x10, user data 0x18, user code 0x20); TSS `rsp0` is
  a dedicated 16 KiB entry stack. `IA32_STAR[47:32]` = kernel code
  (SYSCALL CS=0x08, SS=0x10), EFER.SCE enabled, LSTAR =
  `syscall_entry`, SFMASK clears TF/IF/DF/NT/AC. `syscall_entry`
  saves the user RSP and all GPRs (the Linux ABI preserves every
  register except RAX/RCX/R11), dispatches with the Linux argument
  order (RDI/RSI/RDX/R10/R8/R9), and returns via `iretq` (SYSRET
  was abandoned: QEMU's SYSRET leaves SS at RPL 0, which the next
  Ring-3 return would reject).
- **User address space** (`mm/vmm`): each process gets a private
  PML4. The first 4 MiB are cloned identity mappings (entry code,
  stacks) as supervisor pages; user pages anywhere else in the
  lower half carry the USER bit. The kernel switches to the user
  CR3 only while Ring 3 runs (`user_enter`), and back on
  syscall/interrupt entry (ISR common path restores it before
  `iretq`). Page-table frames and user frames are tracked and
  returned to the PMM on exit.
- **ELF64 loader** (`kernel/process`): ET_EXEC x86_64 only, each
  PT_LOAD page mapped user-RW with file bytes copied and `.bss`
  zeroed; rejects non-static/invalid images with a shell message.
- **User stack**: 16 pages below `0x7ffffff00000`, populated with
  Linux startup layout: argc/argv (argv[0] = path)/envp
  (`TERM`, `HOME`, `PATH`)/auxv (`AT_PAGESZ`, `AT_RANDOM`,
  `AT_NULL`).
- **Syscalls** (`cpu/syscall`): read (stdin from the keyboard with
  echo, file fds from ramfs), write (stdout/stderr to framebuffer
  + serial, file fds append into ramfs), close, fstat (Linux
  x86_64 `struct stat`), mmap (anonymous), brk, ioctl (-ENOTTY),
  writev, arch_prctl (ARCH_SET_FS/GET_FS via FS_BASE MSR),
  set_tid_address, exit_group (returns to `lunar-sh` with the
  code), openat (ramfs, O_CREAT/O_TRUNC). Extras for real
  binaries: mprotect/munmap, rt_sigaction/rt_sigprocmask, getpid/
  getuid/getgid/gettid, sched_yield, set_robust_list, prlimit64,
  and rseq → -ENOSYS. Unknown numbers → -ENOSYS. User pointers are
  validated by walking the process page tables (`uvm_translate`)
  before any copy, so a bad pointer returns -EFAULT rather than
  faulting the kernel. A Ring-3 exception kills only the process
  (prints vector/RIP/error/CR2, exit 139).
- **Test binaries** (`userland/`, no libc, `gcc -static -nostdlib
  -no-pie`): `hello_linux` (write + argc/argv) and
  `file_test_linux` (openat/read /etc/motd, create + write + reopen
  /home/from_linux.txt), packed into `/bin/` of the initrd.
- Bugs found & fixed while gating: iretq Ring-3 frame had CS/SS
  swapped; panic handler drew the framebuffer with the user CR3
  still loaded (now always restores the kernel CR3); syscall exit
  did not preserve RDI/RSI/RDX/R8/R9/R10 (the Linux ABI requires
  all but RAX/RCX/R11); STAR halves were reversed (SYSCALL reads
  [47:32], not [63:48]); argv was missing the path offset (argc
  was short by one).
- Gate: `/bin/hello_linux` → message, `argc = 1`, exit 0;
  `/bin/file_test_linux` → motd read through openat, 43-byte file
  written and read back (shell `cat` confirms it persisted);
  `exec /bin/hello_linux arg1 arg2` → `argc = 3`, `argv[1] =
  arg1`; M5 (27), M6 (19), flaner (15), life/calc (11) suites all
  green. Every run: **0 triple faults, 0 exceptions** in the
  `-d int,cpu_reset` logs.

## Milestone 10 (0.6.0) — lpkg package manager + 118-package repo

- `userland/lunarbox.c`: one freestanding multicall ELF with 116
  applets (numeric, text, encoding, filesystem, fun), dispatching
  on `argv[0]` or `lunarbox <applet>`; a hidden `--list` prints the
  applet names. It defines the mem* symbols GCC may emit calls to
  even with `-fno-builtin`, and uses only syscalls the kernel
  serves. Built with `-Os -ffunction-sections -Wl,--gc-sections -s`
  (~29 KiB).
- `scripts/gen_repo.py` (run by `make`): derives the package list
  from `lunarbox --list`, then writes one ustar `.lpkg` per applet
  (`PKGINFO`, `bin/<name>` = lunarbox, `share/doc/<name>.txt`), the
  `lunarbox` runtime package and the `lunar-extras` meta package,
  plus `/var/repo/INDEX` (`name|version|category|depends|description`).
  Result: 118 packages, initrd 4.8 MiB (< 8 MiB budget).
- Kernel `fs/tar` (shared ustar reader, `initrd.c` refactored onto
  it) and `kernel/lpkg`: `list`, `search`, `install` (recursive
  dependency resolution), `remove` (deletes exactly the files in
  the per-package manifest), `info`, `installed`. DB in
  `/var/db/lpkg/installed.db` + `/var/db/lpkg/files/<pkg>.list`.
  The shell runs installed commands by bare name via `/bin/<cmd>`;
  `flaner` gained a live `Packages: N (lpkg) / M avail` line.
- New syscalls for the userland: `sysinfo` (99), `getdents64`
  (217), `mkdirat` (258), `unlinkat` (263); `openat` now allows
  read-only opens of directories; `PWD` is passed in the startup
  environment.
- Bugs found while gating: `index_foreach` left the newline it
  temporarily NUL-terminated unrestored when a callback matched
  early, so later iterations stopped at that point; `find_pkg`
  compared the name it had pre-filled instead of a found flag, so
  failed lookups returned a half-empty entry (the DB got
  `lunarbox||`). Also fixed: the DB append wrote at offset 0,
  `strncmp_ci` never matched a needle exhausted before the haystack,
  and the INDEX buffer was undersized. The boot stack was raised
  to 64 KiB since the nested install path is deep.
- Gate: `lpkg list` 118/118 (with `[installed]` markers),
  `search calc` matches, `info grep` metadata + archive size,
  `install grep` pulling `lunarbox` first, `grep Distro /etc/motd`
  by bare name, `hello`, `install lunar-extras` resolving
  banner/moonphase/orbit/cowsay (`already installed` for repeat
  deps), `remove grep` making it unknown again, `flaner`
  `Packages: 7 (lpkg) / 118 avail`, heap growing across installs.
  M5 (27), M6 (19), flaner (15) and life/calc (11) suites all
  re-ran green. Every session: 0 triple faults / 0 exceptions.

## Milestone 11 (0.6.1) — scale the repo to 110,052 packages

- REPO.DB: instead of 100,000 unpacked files or heap structs, one
  contiguous sorted file of fixed **64-byte records**
  (`name[30] category[8] applet[14] dep_index u32 flags
  reserved[7]`) living in ramfs, queried **in place** by
  `lpkg` with O(log N) binary search (17 comparisons for 110k
  entries). 7,043,328 bytes total. The kernel never copies it.
- Shared engine: `/lib/lunarbox.elf` (one ELF, 123 applets).
  Packages install as tiny stubs `/bin/<name>` containing
  `#!/lib/lunarbox.elf <applet>`; the kernel exec path gained
  shebang support (interp + applet id + the caller's args), so
  every package runs in Ring 3 via the shared ELF. New flagship
  applets: `gravity`, `starmap`, `bf` (brainfuck), `forth`,
  `maze`, `tree`, `crc32`.
- `scripts/gen_repo.py`: derives the applet set from
  `lunarbox --list`, keeps the flagship utilities, generates the
  bulk families (`astro-catalog-*` 20k, `rfc-ref-*`,
  `posix-man-*`, `unit-conv-*`, `hash-tool-*`, `algo-bench-*`,
  `lunar-mod-*`, `game-cart-*`, `net-tool-*`, `sys-info-*` 10k
  each), sorts lexicographically and resolves dependency indices.
  Categories: astro 30000, dev 20009, net 20000, games 10020,
  crypto 10006, math 10005, sys 10002, core 10.
- `lpkg stats` (total, category histogram, DB size, installed),
  `list [page]` (25/page, "page N/4403"), `search` (scan, up to
  25 shown + total), `info` (binary search, record index,
  [installed]/[available]), `install` (dep chain walk via dep
  indices), `remove`, `installed`. Base install at boot is only
  the 8 essentials (`ls cat echo pwd mkdir rm cp mv`) - 110,044
  packages start available. `flaner` now prints
  `Packages: 13 (lpkg) / 110052 repo`.
- The Makefile QEMU target uses `-m 512M` (PMM reported 511 MiB
  usable; heap stays 16 MiB). initrd is 6.9 MiB (< 8 MiB).
- Gate: stats 110052 / 8 categories / 7043328 bytes; list pages
  1 and 2 of 4403; search `astro-catalog-0001` → 10 matches;
  `info sys-info-9999` via binary search near the end of the DB;
  install `moonphase` (pulls lunarbox),
  `astro-catalog-00042` (pulls orbit → lunarbox already
  installed), `lunar-mod-9999` (→ moonphase, already installed);
  all run by bare name in Ring 3;
  `exec /bin/calc 2 + 3` → `5 (0x5)`; `remove
  astro-catalog-00042` → command unknown again; flaner line
  above. All suites re-ran green (M5 27, M6 19, flaner 15,
  life/calc 11) with **0 triple faults / 0 exceptions** in every
  session.
- Fixed while gating: the stub's script path leaked into the
  applet's arguments (calc saw "/bin/calc 2 + 3"); the kernel now
  passes `interp applet <args...>`.

## Milestone 12 (0.6.2) — TTY fun & eye-candy suite

- Kernel groundwork for animated TTY applets:
  - **ANSI interpreter** in the shell console (`shell.c`):
    absolute positioning (`H`/`f`), erase display/line (`J`/`K`),
    relative moves (`A`–`D`), save/restore (`s`/`u`) and SGR
    colours (`m`) mapped onto the Lunar palette (31/33/91/93 →
    Amber, 32/34/36/92/94/96 → Earthshine, 35/37/95/97 →
    Regolith, 30/90 → Crater). Row 1 starts below the Glyph bar
    (y=48) so `clear` never erases it. Escape bytes are not
    mirrored to serial.
  - New syscalls: `poll` (7) for stdin readiness + timeout
    sleeping, `nanosleep` (35), and raw single-key stdin: `read`
    of exactly one byte on fd 0 returns one key immediately
    (no echo, no line buffering; Ctrl+C arrives as 3).
- `lunarbox` applets (all exit on `q`/Ctrl+C back to the prompt):
  `cmatrix`, `cowsay [text]` (default "lunarpsd is the best
  operating system ever"), `moonsay`, `sl [--lunar]`, `figlet`,
  `lolcat`, `pipes`, `donut` (fixed-point torus: Bhaskara
  sin/cos in Q10, int64 math only, zero FPU), `stars`
  (integer 3D warp field), `htop` and `fastfetch`. Timing comes
  from `poll` timeouts, so no applet ever blocks the shell.
- `gen_repo.py` now packages **every** applet from
  `lunarbox --list` (so new toys can never be forgotten),
  `cmatrix`/`pipes`/`donut`/`stars`/`sl`/`figlet`/`lolcat`/
  `cowsay`/`moonsay` are `games`, `htop`/`fastfetch` are `core`:
  110,134 packages in REPO.DB (7,048,576 bytes).
- Gate: install + run `cmatrix` (screendump: 11,987 Earthshine
  px below the bar), `cowsay`, `sl`, `donut` (screendump: 20,490
  themed art px), `fastfetch`, `htop`, `moonsay`; `q` exits each
  animation with the prompt back; all regression suites re-run
  green; every session 0 triple faults / 0 exceptions.

## Milestone 13 (0.7.0) — LunarDream window manager

- PS/2 mouse (`drivers/mouse`): aux device enabled on the 8042,
  IRQ 12 unmasked (plus the IRQ 2 cascade), 3-byte packet
  parsing with resync on bit 3, sign-extended dx/dy, clamped
  coordinates and Left/Right button state.
- Shared 8042 dispatch: both IRQ 1 and IRQ 12 call one handler
  that reads a byte and routes it by the status bit (bit 5 =
  aux). Before this, one device's byte could be stranded behind
  the other's IRQ, silently losing keystrokes whenever the mouse
  was active.
- `gui/canvas`: a full-screen 32-bit back buffer allocated from
  the heap (flicker-free), with pixel/fill/rect/text primitives
  and a fast blit to the linear framebuffer (memcpy for 32 bpp,
  byte writes for 24 bpp).
- `gui/dream` (LunarDream): Deep Space desktop with a starfield,
  a Lunar top bar (`LunarDream`, `[TILE]`/`[FLOAT]`, uptime,
  RAM, launcher buttons for Terminal/Flaner/Notes/Life and
  `[Exit]`), and a mouse cursor. Auto-tiling (grid layout,
  Earthshine Cyan active border, Crater Slate inactive) and
  floating mode (title-bar or Alt+drag, `[x]` close, click to
  focus with z-order). Keys: `Alt+Enter` spawn terminal,
  `Alt+Q` close, `Alt+Tab` cycle, `Alt+T` toggle layout,
  `Alt+Shift+E` exit back to `lunar-sh`. Alt combos arrive as
  `KEY_ALT_BASE`/`KEY_ALT_SHIFT_BASE` + scancode from the
  keyboard driver.
- Apps: embedded **Lunar Terminal** (command output captured via
  a shell output hook, executed in the Ring-0 shell, full-screen
  apps blocked inside it), **Flaner Monitor** (CPUID, RAM bar,
  lpkg counts, uptime), **Lunar Notes** (edits ramfs
  `/home/dream_notes.txt`, Ctrl+S saves) and **Life Canvas**
  (Game of Life, space pause/step, r randomize).
- Gate: launch `dream`, mouse click at the moved coordinates
  (`dream: click 632 304`), `Alt+T` TILE→FLOAT→TILE, `Alt+Enter`
  spawn, `Alt+Tab` focus cycle, `Alt+Q` close, title-bar drag
  forcing FLOAT, `Alt+Shift+E` exit with the prompt and `uname`
  working afterwards; 0 triple faults / 0 exceptions.

## Global constraints (all milestones)

- Name/version: `LunarPSD`, kernel `Vezer 0.7.0-vezer`
- Identity: Lunar theme — Deep Space Void `#07090D` background,
  Regolith Silver `#E2E8F0` text, Crater Slate `#475569`
  borders/muted labels, Earthshine Cyan `#38BDF8` accent and
  prompt, Telemetry Amber `#F59E0B` panic accent,
  6-segment Glyph status bar at top.
- Zero external libraries. Freestanding C (`-ffreestanding -nostdlib
  -fno-builtin -mno-red-zone -mcmodel=kernel -m64`), GAS
  (`as`/`ld`) for assembly, `grub-mkrescue`/`xorriso`,
  `qemu-system-x86_64`. One assembler only: GAS, not NASM.
- Multiboot2 is the boot contract: entry is 32-bit, we transition
  to long mode, then all C is 64-bit. MB2 boot info pointer and the
  framebuffer/memory-map tags are saved before they are needed.
- Custom minimal `string`/`stdio`-free helpers in-kernel (no libc);
  serial COM1 (`0x3F8`, polled, 38400 8n1) is the always-available
  debug channel, independent of the framebuffer.
- Out of scope for 0.1.0: userspace, ELF loading, filesystems,
  networking, SMP, APIC, ACPI poweroff, PMM-based paging changes.
- Build artifacts go to `build/`; the ISO is `vezer.iso` at the
  project root (the path the test command expects).

## Common verification gate (every milestone)

```bash
make iso
timeout 10 qemu-system-x86_64 \
  -cdrom vezer.iso -serial stdio -no-reboot -no-shutdown \
  -d int,cpu_reset -D build/qemu.log
```

Pass criteria, checked before moving on:

1. ISO builds with no errors; kernel ELF links without undefined
   symbols.
2. Serial stdio shows the expected milestone markers (banner,
   handler/tick/shell lines as applicable).
3. Framebuffer shows the expected screen (Glyph bar, banner,
   panic screen, or shell prompt) — checked visually in QEMU.
4. `build/qemu.log` contains **no** `Triple fault` and no repeated
   `cpu_reset` — i.e. zero triple faults. `-no-reboot` /
   `-no-shutdown` guarantee a fault stops visibly instead of looping.
5. Any failure: fix that milestone, re-run the gate. Do not start
   the next milestone on a red gate.

## Milestone 1 — Boot & Glyph Framebuffer

Goal: GRUB → long mode → 64-bit C → serial + framebuffer banner.

- **Multiboot2 header** in the first 8 KiB of the loaded image,
  8-byte aligned, with framebuffer request (tag type 5, preferably
  linear RGB24/32) and termination tag.
- **32→64 bootstrap (GAS):** set up a temporary 32-bit GDT + stack,
  build a 4-level identity page table (PML4 → PDPT → PD with 2 MiB
  huge pages, identity-mapping low memory), set `CR3`, enable
  PAE/EFER.LME/paging, far-jump into a 64-bit GDT code segment,
  then call `kmain(mb2_info_ptr, mb2_magic)` in C.
  - Checkpoint: confirm the MB2 framebuffer physical address falls
    inside the identity-mapped range on QEMU; extend the PDPT
    entries if it does not. Record the decision here when built.
- **Serial COM1 logger** (`drivers/serial`): port I/O on `0x3F8`,
  init early (before framebuffer), `serial_putc/puts/printf`-style
  minimal formatting, used for every boot milestone marker.
- **Framebuffer driver** (`drivers/framebuffer`, `drivers/font`):
  parse the MB2 framebuffer tag (address, pitch, width, height,
  bpp), write pixels with bounds checking, built-in bitmap font
  (8×16), string drawing, clear/fill helpers.
- **Glyph bar + banner** (`drivers/glyph`): 6-segment status bar
  pinned to the top of the screen; segment = rounded rectangle,
  lit segments in `#D71921`, unlit in dark grey; boot banner text
  `VEZER 0.1.0-vezer` in `#F4F4F4` on `#000000` below it.
- **Build:** `Makefile` (`all`/`iso`/`run`/`clean`) + `linker.ld`
  (kernel at 1 MiB, `.multiboot2` section first, stack in BSS) +
  `grub/grub.cfg`; `grub-mkrescue -o vezer.iso build/iso`.

Gate: banner + 6 Glyph segments visible, `kmain`/long-mode markers
on serial, clean QEMU log. No interrupts still — polling only.

## Milestone 2 — Interrupts & Panic Screen

Goal: proper 64-bit descriptor tables, exceptions, timer ticks.

- **64-bit GDT/TSS** (`cpu/gdt`): null, kernel code/data,
  user code/data reserved, TSS with kernel stacks per privilege;
  `lgdt`/`ltr`. Replaces the temporary bootstrap GDT.
- **IDT + ISR stubs** (`cpu/idt`, `cpu/isr` GAS stubs): 256 entries,
  vector 0–31 CPU exceptions routed to C handlers with the full
  register frame (rax–r15, rip, rsp, rflags, error code).
- **Panic screen** (`kernel/panic`): on any exception, stop the
  interrupted context, redraw the screen black/red — red header
  `VEZER PANIC`, exception name/number, hex register dump in
  off-white on black with red accents, `#D71921` highlight bar —
  and mirror the same dump to serial. Halt loop (`cli`/`hlt`).
- **PIC/PIT** (`cpu/pic`, `cpu/pit`): remap legacy PIC to vectors
  32–39, mask all lines, unmask IRQ0 only; PIT channel 0 at
  100 Hz; IRQ0 handler increments a monotonic tick counter
  exposed as `pit_ticks()` for later uptime. Decision fixed here:
  **100 Hz**, so 100 ticks = 1 second.
- Optional self-test behind a build flag: deliberate `ud2`/div-by-
  zero to prove the #UD/#DE path renders the panic screen.

Gate: deliberate exception produces the panic screen + identical
serial dump, tick counter advances (serial heartbeat in a test
build), zero triple faults, no spurious IRQ storm in the int log.

## Milestone 3 — Keyboard & Vezer Shell

Goal: interactive Ring-0 shell over PS/2 + framebuffer.

- **PS/2 keyboard** (`drivers/keyboard`): IRQ1 on vector 33,
  Scancode Set 1 decode, Shift and Caps Lock state, key-release
  handling (break codes), a small ring buffer; `getchar()`-style
  blocking read consumed by the shell. Line editing: echo to
  framebuffer, Backspace, Enter.
- **Shell** (`kernel/shell`, `kernel/commands`): prompt `vezer> `,
  tokenise on spaces, dispatch table. Commands and contracts:

  | Command | Behaviour |
  |---|---|
  | `help` | list all commands |
  | `clear` | clear screen, redraw Glyph bar + prompt |
  | `uname` | prints `Vezer 0.1.0-vezer x86_64` |
  | `cpuinfo` | CPUID: max leaf, vendor string, brand string, basic feature flags |
  | `meminfo` | parse saved MB2 memory map: total/usable regions and sizes |
  | `uptime` | PIT ticks → `HH:MM:SS` (100 Hz ticks) |
  | `peek <hex_addr>` | read 64 bits at an identity-mapped address, print hex |
  | `glyph <0-6>` | light the first N of the 6 Glyph segments (`0` = all off) |
  | `panic` | deliberately raise an exception → panic screen (M2 path) |
  | `reboot` | keyboard-controller reset pulse (`0x64`/`0xFE`), fallback `0xCF9` |

- CPUID via inline asm wrapper (`kernel/cpuinfo`); MB2 mmap parsing
  shared with M4 (pointer/tag preserved from M1 boot).

Gate: type every command in QEMU by hand, screenshot/serial-check
each output, `panic` renders the M2 screen, `reboot` resets under
QEMU, zero triple faults outside the deliberate `panic`.

## Milestone 4 — Memory Allocator

Goal: know all RAM, then hand it out safely.

- **PMM bitmap** (`mm/pmm`): build from the MB2 memory map —
  mark every usable region free, then reserve: kernel image,
  boot page tables/stack, MB2 info + modules, framebuffer MMIO,
  ACPI/reserved regions, and the bitmap's own pages. Frame
  alloc/free with bounds and double-free checks (panic on misuse).
- **Kernel heap** (`mm/heap`): carve a heap region from PMM frames,
  16-byte aligned `kmalloc`/`kfree` over a simple free-list with
  per-block header (size + free flag), splitting on alloc and
  coalescing on free. Exact carve size recorded at build time.
- No virtual-memory redesign: heap stays inside the M1 identity
  map; PMM is bookkeeping only in 0.1.0.

Gate: serial boot log prints PMM totals (usable/reserved frames),
a build-flag self-test allocs/frees/overlaps-checks several blocks
(including aligned and zero-size requests) without corruption,
`meminfo` agrees with the PMM, zero triple faults.

## Proposed file tree

```
vezer/
├── PLAN.md                  # this plan / gate checklist
├── Makefile                 # all | iso | run | clean
├── linker.ld                # 1 MiB load, .multiboot2 first, stack
├── grub/
│   └── grub.cfg             # menuentry -> /boot/vezer.kernel
├── build/                   # objects, iso staging, qemu.log (gitignored)
├── vezer.iso                # grub-mkrescue output (test command's -cdrom)
└── src/
    ├── boot/
    │   ├── boot.asm         # MB2 header, 32-bit entry, GDT, paging, long mode
    │   └── multiboot2.h     # MB2 constants + tag structs
    ├── cpu/
    │   ├── gdt.c / gdt.h    # 64-bit GDT + TSS
    │   ├── idt.c / idt.h    # IDT setup
    │   ├── isr.asm          # GAS ISR stubs (exceptions + IRQ0/IRQ1)
    │   ├── pic.c / pic.h    # 8259 remap + mask
    │   └── pit.c / pit.h    # PIT 100 Hz, tick counter
    ├── drivers/
    │   ├── serial.c / serial.h       # COM1 0x3F8 logger
    │   ├── framebuffer.c / framebuffer.h
    │   ├── font.h           # 8x16 bitmap glyphs
    │   ├── glyph.c / glyph.h         # 6-segment top bar
    │   └── keyboard.c / keyboard.h   # PS/2 IRQ1, shift/caps
    ├── kernel/
    │   ├── main.c           # kmain: init order drivers -> cpu -> shell
    │   ├── panic.c / panic.h         # Nothing-style panic screen
    │   ├── shell.c / shell.h         # vezer> prompt, line editing
    │   ├── commands.c / commands.h   # help/clear/uname/cpuinfo/...
    │   ├── cpuinfo.c / cpuinfo.h     # CPUID wrapper
    │   └── string.c / string.h       # freestanding helpers (not libc)
    └── mm/
        ├── pmm.c / pmm.h    # bitmap PMM from MB2 mmap
        └── heap.c / heap.h  # kmalloc/kfree
```

## Order of work

1. M1 gate green → 2. M2 gate green → 3. M3 gate green → 4. M4 gate
green. Deferred decisions (framebuffer range vs identity map,
PIT already fixed at 100 Hz, heap carve size, `peek` width fixed
at 64-bit) are recorded in this file as each milestone is built,
not guessed in advance.
