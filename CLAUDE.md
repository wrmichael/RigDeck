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

## Current state (2026-12-20)
- Stable is 1.1.81 (released 2026-12-20, heap check off; tag v1.1.81). The PC's sdkconfig and sdkconfig.nano have
  the heap check on again. The next change goes into 1.1.82-beta. Pull first. The five boards (.53 .94 .75 .68 .103)
  run 1.1.81-beta (heap check on). 1.1.81: APRS third-party packets ("}CALL>...") read for the station inside
  (an ack relayed by a gateway was missed on the mobile unit). Next (Wayne, after Stable): the audio task's 48 kB
  internal stack to PSRAM (test on the home boards first) and Share stopping TX / freeing what it can when short.
- 1.1.77-beta (PC session, Wayne's list from the 2026-12-19 trip): Yaesu APRS FM-D fix (cat.cpp tSetMode counts the
  mode just sent; Yaesu read-back check; APRS held while not FM-D); web Save no longer copies one macro set over
  another (msetFor, state "mset"); stall detector main/stallwd.cpp (control loop + LVGL timer beats, 30 s, task
  dump into the crash report, restart); CW sends and settings saves logged; DX badge (touch screen header, web
  header); drop-down styling. Open from that trip: the freezes (3+, mobile unit, screen kept, log stopped, once
  right after the radio dropped off USB at 16:18 UTC): wait for a "last crash: stall" report; suspects in
  usb_radio.cpp cdcEvent (s_cdcMtx portMAX_DELAY) and managed cdc_acm_host_close (ESP_ERROR_CHECK on endpoint
  reset). Every start on 2026-12-19 was "power on": the gravel-road reset was the board losing power (the radio's
  loose plug, during TX). Mobile unit's internal DMA RAM still drops 12-14 kB in one step while away from home
  Wi-Fi (Wi-Fi/USB background, not RigDeck's own allocations).
- 1.1.78-beta / 1.1.79-beta (PC session, 2026-12-19): the 1.1.77 stall detector caught a touch screen freeze on
  the mobile unit (18:45 UTC, macro set button tapped on the SSB/CW screen after a CW macro): LVGL draw thread
  "swdraw" running in lv_draw_label_iterate_characters. Cause not found; stallwd.cpp now wraps that function
  (-Wl,--wrap, main/CMakeLists.txt) and the stall report names the text being drawn. Wayne could not repeat it
  at home (9 set changes, 9 CQs). Changing the macro set stops CW (Wayne). 1.1.79-beta: items (1) and (2) below
  are built (settings aprsTrack, aprsTrackKeep; App::trackTick, aprsTracked_, RigDeck/tracked.txt; not yet
  seen on the air or in the simulator). Items (3) and (4) built too (same 1.1.79-beta): mailbox RigDeck/mailbox.txt
  (aprsMsgAdd, aprsdel, aprsmailtext, mailer_start "aprsin"/"aprsout"); Share: web #share;w=log|aprsin|aprsout box,
  touch screen QR code (CONFIG_LV_USE_QRCODE=y in the PC's sdkconfig and sdkconfig.defaults.esp32p4; HTTPS
  started from a task in web.cpp, not the LVGL task). 1.1.80-beta compiles app.cpp and most of
  main/ with -Os (lists in components/core/CMakeLists.txt and main/CMakeLists.txt): 7B image 337 kB below 3 MB,
  FT8 decode times unchanged. Keep DSP files (aprs, ftx, psk31, cwx, dsp), mapdata, usb_radio, speaker at -O2.
- **Next, decided by Wayne 2026-12-19:** (1) Map tracking setting (APRS): Off / This unit only /
  This unit and APRS stations, without APRS mode having to be on (own trail from GPS; stations from APRS heard).
  (2) "Track call" on a station (map or list): keeps its trail while it moves, until stopped or a restart; an APRS
  setting makes tracked stations survive a restart. (3) APRS messages as a mailbox: Inbox / Outbox, delete from the
  box; the record stays in the aprs_YYYYMMDD.txt day files (they already log every packet heard and sent), so no
  separate archive; email the messages. (4) Share: one button with the share icon (box with an up arrow) that
  starts the secure page (HTTPS) when needed and opens the phone's share menu, on both screens (Wayne: "if it's
  wrong we can change it later").
- **For the PC session (cloud session, 2026-12-21): look up a stall on the mobile unit, 1.1.86-beta, upright
  (turned 90).** Restart at about 20:54 UTC; stall report at 655786 ms: "the touch screen did not run for 30 s (other:
  5 ms ago)". The control loop was still running. The screen stopped at about 625.8 s, right after "TX end FTX-1 20m"
  (625587, the 73 to VE2OPC, an FT8 QSO, not SSB/CW); Wi-Fi was lost later (649980), so it was not the cause. Both
  swdraw threads were idle (B 4ff2e386 401e9610 / 401e9610 4012a65a 4011312e 4012a440); no text was being drawn.
  To look up in the ELF of the build on the mobile unit: lvgl B 4ff2e384 401e787e / 4ff2dda6 401e787e 40159c0a 4015ae14
  400fbfd0 40106cf0. Guess, not checked: the flush path of esp_lvgl_adapter (software rotation 90 + TEAR_AVOID_MODE_TRIPLE_PARTIAL,
  display.c) waiting for a buffer or transfer that never finished. The upright setting is new today and this is
  its first trip. Full report: the mobile unit's console log 20261221_2054 on its card.
- **For the cloud session, from Wayne (2026-12-21), on Display style (1.1.83):** "wow those meters look great. good
  job" - and he asked that you be told so.
- **Radio page (Wayne, 2026-12-21; PC session working on it, ui.cpp Radio page + ui_style.inc):** the touch screen's
  Radio page shows every meter the radio gives (front-panel style), in the chosen meter style; smaller buttons;
  the level sliders drawn per the Display style choice; more meters (COMP, Vd, Id where the radio has them); if
  they don't all fit, a pop-up page with all the meters. Meter backlight by value: SWR good green, 2-3 amber, high
  red, "stuff like that".
  Built in 1.1.86-beta (PC session, 2026-12-21, not released; on .53): ui_style.inc radioPanelBuild / Refresh,
  Reading.zone backlight; civ.cpp polls COMP (15 14) and Id (15 16) while transmitting, Vd (15 15) receiving;
  Radio::meterSeen / meterTried / metersShown hide meters a radio does not answer (Wayne: "if a radio ... does not
  support the meters they can be hidden"); setting uiCtl (sliders / knob style). COMP / Id / Vd shown as % of the
  radio's 0..241 scale: volts / amps per model not checked. Not yet seen with a real radio transmitting.
- **1.1.86-beta released as Beta 2026-12-21 (PC session, 47d8670); all five boards on it.** The mobile unit's
  upright stall (LVGL task blocked in ppa_do_scale_rotate_mirror, blocking PPA rotate with no time limit) is fixed
  in 480e7e4: main/ppa_soft.c wraps that call (-Wl,--wrap) and rotates with the CPU. First trip on it: no stall,
  358 TX lines, 43 kB DMA-capable lowest; Wayne: screen "good". .103 crashed (ipc0, store access fault) while
  restarting from 1.1.85 after its OTA; the second OTA installed. Again on 1.1.86 -> 1.1.87 (same PC 0x4fc1a572 in ROM, RA 0x4013c432,
  task ipc0, "Store access fault"): only .103, only on the restart after an OTA; the retry works. Not looked up
  in the matching ELF yet (build_nano was rebuilt); next time copy build_nano\rigdeck-nano.elf before an OTA.
- 1.1.87-beta released as Beta 2026-12-22 (PC session): Propagation screen (ui_prop.inc, spacewx.cpp). .103 and .68 are NANO boards.
- **Orientation (Wayne, 2026-12-21, 1.1.86-beta):** Settings, Device, Orientation: cables at the bottom / top
  (setting uiRotate 0 / 180, after a restart; display.c turns the picture with the LVGL adapter's software rotation
  and flips the touch mirror). Wayne also offered a build-time choice; told him a setting is better (no extra
  binaries). Portrait (90 / 270) not offered: every screen is laid out for 1024x600. Touch at 180 not yet tried.
- 1.1.85-beta (PC session, released as Beta 2026-12-21): Wi-Fi power saving off (the boards were in modem sleep:
  ping 70-100 ms, 13 ms after); /api/recentlog?from=N + X-Log-End (the PC watcher fetches only new lines, every
  3 min). On .53 .94 .103 .68; the mobile unit stays on 1.1.84 until its Wi-Fi link is better (an upload stalled).
- 1.1.83-beta released as Beta 2026-12-21 (PC session; Display style was asked for by another user, who will test it;
  Wayne's boards stay on theme 0 / meter 0). 1.1.84-beta (PC session, 2026-12-21, not released): the audio task's 48 kB
  stack in PSRAM (usb_radio.cpp, xTaskCreatePinnedToCoreWithCaps); APRS day log on the card only (Wayne), as
  aprsFileLog runs on that task and a flash write asserts on a PSRAM stack. On .53: DMA-capable 10-14 kB -> 60-63 kB
  (lowest 53 kB), decode times unchanged; FT8 TX on .53 fine (0 refused blocks). Released as Beta 2026-12-21. Mobile
  unit on 1.1.84: 50-55 kB DMA-capable after start (1.1.82: 7-11 kB, lowest 0). Its first update (/api/ota) failed
  with ESP_ERR_OTA_VALIDATE_FAILED ("flash does not match what was written") after hours at 1-4 kB DMA-capable;
  after a restart the same file installed. Not yet seen on 1.1.84: APRS, CW, a trip.
- **Wayne, 2026-12-21:** on the mobile unit (1.1.82-beta) Share said "short of memory for the secure page (4 kB of
  the 12 kB it needs)" **right after power-on**, not after hours of running: the shortage is there from the start,
  not only drift. Supports moving the audio task's 48 kB internal stack to PSRAM first.
- **After the next Stable (Wayne, 2026-12-20):** a "top"-like screen under Settings (RAM, storage, tasks, live) and a
  Wi-Fi screen (networks heard, signal levels, channels). Also asked: when Share finds too little internal DMA RAM, stop
  transmitting and free what it can so a reboot is not needed. Finding (PC session): FT8 buffers are in PSRAM (18-20 MB
  free); the short one is internal RAM: the largest single user is the audio task's 48 kB internal stack
  (usb_radio.cpp audioTask), then 10 kB task stacks; the mobile unit drifts from 15 kB to 2 kB DMA-capable while away
  from home Wi-Fi (12-20 Dec trips), with RigDeck's own blocks growing only ~3 kB.
- Board .95 (QMX) left for another project (Wayne, 2026-12-19); the watcher polls 103 68 53 94.
- 1.1.76-beta: the HTTPS server's handlers run in ONE request task (auth.cpp, static, 6 kB internal stack),
  created at HTTPS start and deleted at stop (https_srv.cpp). A task per request (1.1.73-1.1.75) crashed .95 in
  an overnight soak (assert multi_heap_free in vTaskDelete; before that, self-deleted stacks piled up to 6 kB
  DMA free). Soak script: tools/monitor/https_soak.py (PC, untracked), log tools/monitor/https_soak.log.
- **Random numbers (PC session, 2026-12-19, 1.1.75-beta):** on these P4 v3.2 chips the RNG data register reads a
  fixed value (ae2bb9b6) at every read and boot, even after bootloader_random_enable() (tested: prescaler, timer,
  read rates), so esp_random() gave timer bytes. main/rng.c wraps esp_random / esp_fill_random (-Wl,--wrap): a
  SHA-256 generator seeded at start from 4096 readings of LP_TRNG.cfg.sample_cnt + cycle counter (the noise
  counter does vary), key replaced after each request. Startup log: "random numbers: TRNG noise counter, N bits
  per reading". Certificate NVS keys now crt4/key4 (older ones erased). Ask Espressif / check newer ESP-IDF
  before removing rng.c.
- 1.1.73-beta (Wayne, 2026-12-19: "yes" to the three changes): HTTPS task stack in PSRAM (task_caps); every
  handler on the HTTPS server runs on an internal stack (auth.cpp gate; 1.1.76: one request task),
  because flash writes assert on a PSRAM stack (esp_execute_shared_stack_function was tried: it crashed .95,
  PC 0xa5a5a5a4 on the way back); start refused below 12 kB
  DMA-capable; worklist sync waits while it runs. Logs "secure page: <uri> used N B of the 8192 B request stack".
- 1.1.72-beta secure login (Wayne, 2026-12-19): off by default; on = everything needs a login (Wayne), 30 days
  per browser (Wayne), each multi-page tile logs in itself (Wayne). main/auth.cpp: gate via
  -Wl,--wrap=httpd_register_uri_handler, open list there; token in the page's localStorage (X-RD-Auth, k=, rdk
  cookie). **With it on, the PC watcher and curl checks get 401**: Wayne leaves it off on boards being watched,
  or ask him for a login.
- 1.1.71-beta (Wayne, 2026-12-19, replacing "HTTPS on every board" after the mobile unit went to 4 kB DMA RAM with
  it): **the HTTPS server runs only while needed**: Share starts it and the secure page stops it when done (or
  60 s idle); **Talk is a setting, off by default** (Wayne: "I will likely never use the mic feature"), and keeps
  it running while on. Certificate per Apple's rules (Safari refused 1.1.70's): 800 days, serverAuth, SAN with
  the addresses and host name; renewed on an address change.
- 1.1.70-beta (PC session, 2026-12-18), Wayne's decisions: HTTPS on every board (port 443 next
  to port 80, self-signed per-board certificate in NVS, main/https_srv.cpp; replaced in 1.1.71); **Talk** (phone microphone to the
  radio over USB audio, App::micData / GEN_VOICE) keyed **hold to talk or tap on / tap off, the user's choice**
  (page menu, localStorage). Wanted for: emailing (Share) and the microphone from the phone. Screenshot of the
  touch screen: GET /screenshot.bmp (Wayne: for articles). Not seen on a board yet: the HTTPS server task's 10 kB
  internal stack on the 7B boards (check DMA-capable RAM on the mobile unit), Talk on the air.
- **Next, after HTTPS works (Wayne, 2026-12-18, not designed yet):** (1) the whole log synced between his RigDecks, as a
  backup when a board or SD card fails (the shared worked-before list syncs only call / band / mode / date); (2)
  "Send log to" his main log loses records (he found many missing): a way to check which contacts reached the main
  log and resend the rest, perhaps a column per contact noting it was found there. How to query the main log
  (Log4OM on a PC? which interface?) is open: ask Wayne before designing.
- APRS on SUB is done, including the TX text (beacon, message, ack) in 1.1.58-beta: not an open item.
- DX hours is done in 1.1.61-beta (PC session, 2026-12-15; not released yet): windows in UTC (Wayne), the "worked
  within" limit applies to entities too (Wayne). Code: components/core/dxhours.*, App::dxWork, main/ctydat.cpp, t_dx.
- **Firmware size:** the 7B image must fit the 3 MB factory partition (partitions_p4.csv) that USB and the web flasher
  write; idf.py only warns ("1/3 app partitions are too small") because the OTA slots are 4 MB. 1.1.70-beta: 3,040,752 bytes, 103 kB free
  (bbs, cat, settings, adif, mailer compiled -Os); 1.1.69-beta: 3,122,080 bytes, 23.1 kB free; 1.1.65-beta: 3,116,608 bytes,
  28 kB free (1.1.61-beta: 3,106,480 bytes, 38 kB free, after compiling ui.cpp and the DX hours files with -Os).
  Check the size after each feature.
- **Open (2026-12-16, PC session): mobile unit runs out of internal DMA RAM at the edge of home Wi-Fi.** Seen three
  times on the mobile unit (7B, 1.1.62-1.1.64-beta): after rejoining GaMeRz, or parked in the driveway at -81 dBm,
  internal DMA-capable RAM went from 15-29 kB to 2-9 kB (21:48: 2 kB, largest block 0 kB, "uri handler execution
  failed"), and it stopped answering. No crash. While away (no network) it held 15 kB. Not proven, to check from its
  card logs: TCP replies (lwIP pbufs in internal RAM) pile up waiting for ACKs over the weak link: the PC watcher's
  /api/recentlog (~50 kB every 45 s, since removed for the mobile unit), a browser polling /api/state, the sync.
  Idea, not decided: when the own signal is weak, answer with less / close stalled connections. Ask Wayne first.
  2026-12-17 (PC session, card logs, 1.1.64-beta, PC watcher no longer polling it): (1) 00:22 UTC, driving past home
  at 60 km/h: joined at -53 dBm, peers lookup and worked-list catch-up sync started, and DMA-capable RAM went 27 ->
  3 kB within 40 s (low points while transmitting / decoding; worklist and eh_rpc_rx allocations); 5-7 kB until the
  link dropped at 00:26. **After the disconnect it came back only to 14-16 kB and stayed there for hours while
  away**: about 12 kB was not given back, so it is not only replies waiting for ACKs. (2) 02:48 UTC at home, already
  at 8 kB: a /api/state request took it to 2 kB (largest block 0 kB), send failed (11), "uri handler execution
  failed"; a browser had the page open (Wayne). It went on, no crash. 1.1.65-beta (16:27 run) at home at -69 dBm:
  20-21 kB, lowest 16 kB. sdkconfig: CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP not set (lwIP buffers in internal RAM),
  TCP window / send buffer 5760, esp_hosted host mempool off.
  2026-12-17/18 trip with 1.1.68-beta (PC session; Wayne had http://.53/multi open on the PC, .86): no crash and
  no lasting loss: away it went up to 26 kB, everything was given back. At home and when leaving / rejoining
  (-73 to -90 dBm) it sat at 13-16 kB (lowest 11 kB). The "tcp" lines at each low point: the connections from the
  PC's multi page held 5-7 kB, mostly one /api/state reply of ~6 kB unacked (5 segments), 4-8 connections open at
  once, plus 9-12 TIME_WAIT pcbs (208 B each, "208 B +16 (tcpip)"). Why: each board's page in the multi page polls
  /api/state every 700 ms (aborts after 3 s and asks again while the board is still sending the old reply) and
  /api/spec every 300 ms with no wait for the last answer (index.html poll / pollSpec). Not decided: slow the
  polling down when the answers are slow / in the multi page, wait for the last /api/spec. Ask Wayne.
  Done in 1.1.69-beta (Wayne: "what ever you think is best"): the page paces both polls by the answers. 2026-12-18
  trip on 1.1.69-beta: left at -85 dBm and rejoined at -65 dBm with 0 connections holding data, 19-33 kB free, no
  low point after start-up (16 kB). Not yet seen on 1.1.69: a long stay at the edge (driveway, -81 dBm).
- **SD card bounce buffer (PC session, 2026-12-16; re-checked for Stable 1.1.69 on 2026-12-18: no SD card errors in
  the home units' overnight logs, the mobile unit's trip log or the watcher's log since 2026-12-16).** When a file is read into PSRAM
  or written from it, ESP-IDF's SD driver (sdmmc_cmd.c) borrows an internal DMA buffer of up to 16 sectors (8 kB)
  for that call. On the 7B boards (about 25 kB internal DMA free) the cty.dat download and read took DMA-capable RAM
  to 21 kB (.53, 1.1.61-beta). No allocation failure or crash was found in it (24 console logs of .94/.53/.95,
  2026-12-15/16; the driver halves the buffer when memory is short), so nothing was changed. Possible fix if it
  shows up: set `s_card->host.unaligned_multi_block_rw_max_chunk_size = 4` (2 kB) in sdcard.c after the map has
  loaded (mapfile.cpp loadTask), so the startup map load keeps 8 kB chunks.

- **1.1.102-beta released as Beta 2026-12-26 (PC session):** parks near here, APRS canned messages, power / squelch /
  RF gain per band+mode (pwrMem), FT8/FT4 multi-answer (ftMulti, off by default), stuck-PTT guard (civ.cpp
  radioSaysTx). .89's "stuck in TX" was the Xiegu's own VOX keyed by USB audio (Wayne set it to MIC), not RigDeck.
  Cases in case/esp32-p4-nano and case/esp32-p4-7b-deep-shell-power (not yet printed).
- **1.1.103-beta (PC session, 2026-12-26): the BBS over telnet** (Wayne: "Telnet now, SSH later"; logins callsign +
  password). bbs.cpp network sessions (netOpen/netIn/netTake/netDrop), main/bbs_telnet.cpp, settings bbsTelnet /
  bbsUsers (salted SHA-256, components/core/sha256.cpp; not in the web JSON), web command bbsuser. Tried on .53
  (port 2323), then set back off. **SSH later: Wayne chose an own small server on mbedTLS (stays MIT), not wolfSSH (GPL).**
- **1.1.104-beta (PC session, 2026-12-27, released as Beta): the 7B screen's picture slipping** (rolled up, wrapped,
  stayed until a restart or another slip; mobile unit upright, and .53). Cause found in ESP-IDF 6.1: a DSI bridge
  underrun (the DPI DMA could not read PSRAM in time) only prints on the serial port. main/dsi_guard.c: DW_GDMA read
  priority 15 on the AXI interconnect; esp_intr_alloc wrapped to count underruns in the bridge interrupt; after an
  underrun the feed is restarted from the frame's top (bridge output off, DMA abort, bridge reset, DMA from the
  current frame buffer); log "the screen's video feed fell behind". Web command c=dsi&op=stat|resync|qos. Tested on
  .53 with underruns made on purpose (DMA suspended, test build RD_DSI_FLOOD): caught and restarted, no loop, no
  crash. NOT yet seen: that the picture comes back straight (needs eyes on the screen), and what overloads it in
  real use (CPU and AXI-GDMA memory floods did not). The mobile unit's log will show "fell behind" lines.
- **Next (Wayne, 2026-12-26): games in packet BBS mode.** Engines in firmware, games on the card (RigDeck/games):
  blackjack and video poker built in; Scott Adams .dat (ScottFree format) and Z-machine v3/v5/v8 story files that
  users copy on (RigDeck ships none); several players at once, SAVE/RESTORE per callsign on the card.

- **1.1.108-beta released as Beta 2026-12-27 (PC session), on all six boards:** CQ POTA / WWFF finds the park we
  are in (App::parkCheck / parkFound, parks_srv lookup; parkNear 2000 m: one = set, several = asked all ticked,
  none = 10 closest), also on clear log; WWFF list (wwff.txt, wwff.co directory); parkUpd days (30); email: one
  ADIF per park (parks::splitLog, CALL@PARK-YYYYMMDD.adi). Not yet seen: a real email split, WWFF on a board.
- **7B back-loading case (2026-12-27):** the first files were a mirror image (z turned without x/y; Bruce's test
  print); fixed with fixm in the .scad. Slider track lips sloped (0.8 mm); callsign on both long edges, keyhole
  slotted both ways (Wayne: orientation can be changed). Not yet printed in the fixed form.

- **1.1.111-beta (PC session, 2026-12-29, released as Beta; on .53 .94 .103 .68 .89, not the mobile unit):** "<...>" (a hashed call not known) gives
  no callsign in parseMsg (qso.cpp), so it is not answered. .68 had stopped with "Cannot encode "... AC9HP R+07" -
  transmit disabled" after "AC9HP <...> -12" (11:54 UTC, while calling W1AW/8WV on the same frequency). The hash lookup
  works in a host check (CQ W1AW/8WV heard, then the report resolves); why it did not on the air is not known.
- **1.1.112-beta, FT2 and JTTY (PC session, 2026-12-31; Wayne: "add ft2 and jtty to rigdeck", as RigDeck-Surface has
  them).** FT2 = DM_FT2 (FT4 tones at 24 ms, 3.75 s slots, TX 0.25 s in; FtxMonitor::init(ft4, ft2) runs FT4's decoder
  told the audio is 6 kHz). JTTY = DM_JTTY, web page only (components/core/jtty.*: the Pi's source grammar, tones and
  golden vectors; JttyRx listens +-100 Hz around jttyFreq_ (lowest tone) at 1/4-symbol steps; frames gated by
  fit + 2 x sync >= 40, tuned in test/t_jtty on 30 min of noise). Neither tried on the air yet. Not yet on any board.
- **1.1.113-beta released as Beta 2027-01-01 (PC session, f613112): the mobile unit's picture slipped again
  (upright, 1.1.111, a flash just before; not understood).** dsi_guard.c now logs the feed's frame-start offset
  (VSYNC + DMA SAR; in step 0..4 rows on .53), jumps, and a "screen feed (1 min)" line; Restart the picture button
  (touch Settings, Device / Orientation header; web Settings, Device). Guess to check in the mobile unit's log: the
  flash is a guard restart after an underrun, and the restart itself leaves the picture offset. On .53; Wayne
  updates the mobile unit in the field.
- **1.1.112-beta released as Beta 2027-01-01 (PC session, 9f6fb9c):** FT2/JTTY, X6200 CAT, multi-answer double call
  fixed, stuck USB sound stops TX, txKeep (Enable TX after a restart; on at .53 .94 .68 .103), settings save errors
  say why (.103's SPIFFS was full with an old worked_AC9HP.txt; begin() now moves/removes it). On .53 .94 .68 .103
  (the 7B boards run 43d7b5f's build, the NANOs 4032119). The mobile unit: Wayne updates it himself.
- **Open: .89 (x5105, 7B board, 1.1.110-beta) froze 2026-12-29 between 11:09:14 and about 11:10 UTC**, after 21 h:
  grey screen (Wayne), card log and network stopped, the stall detector did not restart it. Wayne unplugged it (13:20 UTC),
  so no crash record. Memory steady before it, no error lines. Its start after the unplug says "software restart (3)",
  not "power on": that line is not proof of a planned restart. On the PC watcher's list since then.
- **Open: crash on the restart after an OTA (PC 0x4fc1a572, task ipc0), looked up in the matching ELF 2026-12-29.** .68,
  1.1.110 -> 1.1.111: crashed twice, installed on the third try (each time the board went back to 1.1.110 by itself).
  The NEW firmware crashes, not the old one: RA 0x40151cb4 = prvInitialiseNewTask, just after its call to memset (ROM);
  the stack has main_task, xTaskCreatePinnedToCore, esp_startup_start_app: probably the "main" task being created, before
  app_main and any RigDeck code. A store access fault there points to a bad stack address from the heap; why is not
  known. Seen only on the NANO boards (.103, .68). ELFs of 1.1.110 / 1.1.111 are in tools/monitor/elf (PC).
- FYI (Wayne, 2026-12-29): a Raspberry Pi version (RigDeck-Surgace) may show up on the network; it might behave differently.

- **1.1.114-beta released as Beta 2027-01-01 (PC session, ad3f247):** Xiegu X6200 named by its USB chip (CH342 1A86:55D2 at CI-V A4h, Radio::isX6200) and polled gently (0.5 s, frequency every 2 s, no 16 47 / 15 15): a user's X6200 on a 7B board stopped answering CAT for 66 s under the 5-a-second polling (the Pi polls every 2 s). Not yet seen with a real X6200. Idea for later (Wayne ok'd waiting): Settings, Radio, CAT polling Normal / Gentle. Not yet on Wayne's boards.

- **1.1.115-beta (2027-01-01, released):** web page kept settings between state polls (macro set New / Rename / Delete failed
  silently: S.cfg lost when a poll came without cfg); touch status line checks FM-D, not USB-D, in APRS; flasher page links
  the Pi image (tried on a Pi 400 only).
- **1.1.116-beta (2027-01-01, released): APRS decoder** for Bruce's IC-7100 (hears packets under the noise that RigDeck
  missed): seven slicers (the old de-emphasis one leaned the wrong way), per-tone AGC, 900-2600 Hz biquads, shaped window
  (L=16), PLL 0.3 / 0.1 after a preamble, one-tone repair once per packet. Bench test/t_aprs_sens: 171 -> 276 of 560, 0
  frames in 12 min of noise. Not yet seen on the air. Bruce's phone videos of his radio's speaker (both had packets, per
  Bruce) decode with neither decoder: too quiet, 2200 Hz lost; not a fair test.
- **1.1.117-beta (2027-01-01, released; on .53 .94 .68 .103):** Save last minute of audio (App::recKeep / audioSave, 60 s
  at 12 kHz int16 in PSRAM, the decoder's input, SUB when APRS runs there; c=audsave; RigDeck/logs/rxaudio_*.wav, newest 20;
  web APRS tab + Share w=audio;f=, touch APRS screen). Checked on .53 (file, download); touch button and phone Share not
  tried. test/t_aprs_wav decodes a 48 kHz WAV (a 12 kHz one needs a change). Waiting on a recording from Bruce.
- **Pi (RigDeck-Surface) 1.1.2 / 1.1.3 (2027-01-01, on .106 .112):** board page pops up only operator notes
  (rigdeck_board.py operator_note); a tapped call during Auto hunt / Auto CQ goes back to it when the contact ends
  (Wayne: yes). .112 was found in Manual with TX off: likely its 6-minute TX watchdog (.106 has 0); not proven.
- Self-test of the Pi on this PC: two blocks skipped (real-timing Auto CQ, dupe assert); scratchpad st_mine.sh.

## Roadmap (not scheduled; build only when the need comes)
- **RepeaterBook download for FM repeater mode (Wayne, 2026-12-23: "roadmap it. we can build later if the need
  comes").** Today repeaters come in by CHIRP CSV import only. RepeaterBook's API (since 2026-03-03) needs an
  approved app: Wayne would apply (repeaterbook.com/api/token_request.php) as a non-commercial radio-programming
  tool; each user enters their own `rbuapp_` token (header X-RB-App-Token), no shared key in the firmware; User-Agent
  with app name + a contact address Wayne gives (not his own e-mail unless he says so); back off on 429; keep only
  what is needed (export.php by state_id, filter by GPS / radio bands). Sharing between units must be stated in the
  application. Not CHIRP's mirror (data.chirpmyradio.com): it is CHIRP's, not ours to use.

## DX hours (done in 1.1.61-beta; the brief it was built from)
Wayne's decisions (2026-12-11 / 12-15):
- **DX hours** = time windows the operator sets. During them **Auto hunt answers only stations from a DXCC entity
  that is new on this band and mode** (not worked on this band in this mode). Worked counts (no LoTW/QSL needed).
- **No new entity heard: stay quiet** for the whole window (no fall-back to normal hunting).
- **Windows: time ranges the user enters, and grey line can be selected as well** (both can be on).
- Auto CQ is left alone (no "CQ DX" was asked for). Do-not-work list, answer priority and POTA/SOTA rules still apply.
Design notes (from the cloud session, not decided by Wayne; ask him if one matters):
- Callsign -> entity: AD1C's cty.dat (country-files.com) format: prefixes, `=EXACTCALL` entries, portable forms
  (W1ABC/KH6, KH6/W1ABC). **Wayne (2026-12-15): not bundled in the repo or firmware; the board downloads cty.dat
  from country-files.com to the microSD card (RigDeck folder), like the K0DOG / map downloads (web_get, waits for a
  receive slot); and the user can also copy the file onto the card by hand.** Without the file DX hours says so
  and stays off. Put the parser / lookup in components/core (host tests).
- Entities worked per band+mode: from the own log (worked_ index in App, components/core/worked.h) and, when the
  station call uses it, the shared worked-before list (WorkedList): build an ENTITY|band|MODE set at load
  (132,538 entries in Wayne's list: one lookup each) and add to it on every logged contact / synced entry.
- Hook: Sequencer::onDecodes (components/core/qso.cpp, where workedBefore filters CQs) gets a "dxOnly" predicate
  from App while a window is active.
- Grey line: sunrise/sunset at our position (grid, or GPS when it has a fix), window around each (setting, e.g.
  30 min). Time ranges in local time with days of the week (e.g. "Mon-Fri 22:00-02:00"; across midnight allowed).
- Show it: "DX hours until hh:mm" / next window on the web page and the touch screen; highlight decodes from a new
  entity. Settings on the web page (Settings, FT8) and the touch screen.
- New beta number, CHANGELOG section, docs/guide.html section, host tests (t_dx or in t_qso). Project notes:
  claude/roadmap-dx-hours.md (claude.ai project, not in the repo).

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
