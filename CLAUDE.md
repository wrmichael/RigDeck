# RigDeck: notes for Claude working on this repository

Owner: Wayne Michael, AC9HP. Two Claude sessions work on this repo: a cloud session (feature work, log reading,
roadmap) and Claude Code on Wayne's PC (builds, flashing, crash lookups). Both push to `main`.

## Rules
- **Pull before you start, push when done.** If you change an area the other session may be working on, say so in
  the commit message. Keep PC-side fixes small and focused.
- **Commit as Wayne:** `git -c user.name="Wayne Michael" -c user.email="wrmichael@users.noreply.github.com" commit`,
  with the Co-Authored-By line for Claude. Never put Wayne's own e-mail addresses anywhere.
- **Beta first.** New work goes into a `-beta` version (version.txt, e.g. 1.1.44-beta) with a CHANGELOG.md section.
  Stable moves only when Wayne says "go stable".
- **Public docs** (README, CHANGELOG, docs/guide.html, commit messages) describe what RigDeck is and does. No
  directions that were not taken, and nothing guessed written as fact: guesses go to Wayne as questions.
- New features: update docs/guide.html and the CHANGELOG with them.

## Current state (2026-12-15)
- Stable is 1.1.57 (released). The repo is at 1.1.58-beta: the next change goes into 1.1.58-beta or later, never
  1.1.57. Pull before starting.
- APRS on SUB is done, including the TX text (beacon, message, ack) in 1.1.58-beta: not an open item.

## What it is
ESP32-P4 firmware: FT8/FT4/FT-CW/PSK31/CW/APRS/packet station controller for USB radios (FTX-1, IC-705, IC-7100,
QMX, TS-2000 ...). Boards: Waveshare ESP32-P4-WIFI6-Touch-LCD-7B (touch screen, `build\`) and ESP32-P4-NANO
(headless, `build_nano\`). ESP-IDF 6.1, LVGL 9.5. Web page served by the board; web flasher on GitHub Pages
(docs/, Stable in docs/stable and docs/nano/stable).

## Code map
- `components/core`: host-testable logic (app: modes, slots, TX, APRS, logging, state JSON, commands; qso
  sequencer; cat/civ radio protocols; settings; aprs/ax25/bbs; dsp; cwtrain ...).
- `main`: board code (usb_radio, ui.cpp touch screen + ui_*.inc, web.cpp + main/web/index.html, net, ota, sdcard,
  sdlog, crashinfo.c, speaker, mapfile, gps_module ...).
- `components/espressif__usb`, `components/espressif__esp_hosted`: patched local copies (do not update blindly).

## Build, release, tests
- PC: repo at `C:\RigDeck`, Wayne's own sdkconfig and sdkconfig.nano (never `idf.py set-target` there). A new
  option in sdkconfig.defaults* does not reach an existing sdkconfig that already has a value for it: change those
  two files too (2026-12-14: CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y set in both by the cloud session; copies of the
  old ones kept as *.before-mbedtls-psram). 2026-12-14 (1.1.53-beta): CONFIG_HEAP_POISONING_LIGHT=y set in both by the PC session (copies:
  *.before-heap-poisoning). `tools\update_flash.bat`
  pulls, builds, flashes; `tools\release.bat` / `release.ps1` builds both boards into docs/ for the flasher (these
  tools are on the PC only, untracked). An untracked file at a path a pull wants makes `git pull` fail and the old
  code gets built: check version.txt after a build.
- Host tests (Linux/WSL): `sh test/build.sh` (t_cat, t_qso, t_aprs ...). Touch-screen simulator:
  `LVGL=<lvgl v9.5.0 checkout> sh test/ui_sim.sh` (screenshots in test/out/ui).
- A GitHub release is made by pushing a tag `vX.Y.Z` for a Stable version (.github/workflows/release.yml checks
  docs/stable and docs/nano/stable carry that version).
- Stable builds have the heap check off, Beta builds on (decided 2026-12-15, Stable 1.1.57): for a Stable build
  the PC session sets CONFIG_HEAP_POISONING_DISABLED=y in sdkconfig and sdkconfig.nano, runs release.ps1, copies
  the images into docs/stable and docs/nano/stable, then puts HEAP_POISONING_LIGHT back for the next Beta.
- **File writing: never fwrite followed by fputc / fputs / fprintf on the same FILE.** ESP-IDF 6.1's C library
  (picolibc 1.8.10) then writes one byte past the 128-byte FILE buffer when fwrite left it exactly full: this was
  the mobile unit's heap damage (1.1.57-beta). Use appendFile (app.cpp: open/write/close) or fileWrite (adif.cpp,
  ends with fflush). The host tests (glibc) cannot catch it.

## Watching a running board (decided 2026-12-11: plain HTTP, no extra console port)
The boards are on Wayne's home network (GaMeRz, 192.168.68.x; addresses can change, the "peers: found RigDeck at
..." lines in any board's log list them; the mobile unit was 192.168.68.69 on 2026-12-11). From the PC, read-only:
- `curl http://<board>/api/recentlog`: the recent console log from memory (the same text as the page's "recent"
  download). Poll it (e.g. every 30-60 s) to watch a run; useful lines: `last crash`, `started after`, `memory:`,
  `decoding took`, `decoding still running`, `USB link lost`, `TX:` / `RX`.
- `curl http://<board>/api/consolelogs` lists the console files on the microSD card (JSON, newest first);
  `curl "http://<board>/consolelog?f=<name>"` downloads one (earlier runs, before a restart).
- `curl http://<board>/api/state` (JSON state) and `/api/health`.
Do not send commands (`/api/cmd`) or change settings unless Wayne asks: the board may be transmitting.
Mobile units are only reachable when they are at home; the cloud session cannot reach this network at all.

## Looking up a crash
On the next start after a crash the console log has `last crash: ...` with the reason, the task, `PC`, `RA` and
`stack:` addresses. Look them up in the ELF of the build that is on the board, **before rebuilding** (a rebuild
moves the addresses):
```
riscv32-esp-elf-addr2line -pfiaC -e build\rigdeck.elf <PC> <RA> <stack addresses...>
```
(NANO: the ELF in `build_nano\`.) Report the functions and lines to Wayne / in the commit or issue.
