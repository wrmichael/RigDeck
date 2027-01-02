# Changes

## 1.1.120-beta
- The shared worked-before list needs a microSD card. Without one, a copy went into the board's own memory and filled it (62,718 of 133,526 entries): settings could no longer be saved. Without a card the list is now not kept and the page says why ("the shared worked-before list needs a microSD card"); a copy already in the board's memory is removed at the next start. With a card, a copy left in the board's memory is moved to the card, as before.

## 1.1.119-beta
- Touch screen meters: the SWR scale reads 1 to 4 in even steps, green below 2, amber from 2 to 3, red from 3. Every meter is green at rest and turns amber near danger and red for too much (before, a meter had a colour only while transmitting, and Po was drawn red); the audio level turns amber from -6 dB and red from -3 dB.
- FM repeaters: MURS (151-155 MHz) and FRS / GMRS (462-468 MHz) channels in a CHIRP file are listed as receive only on radios that receive there (IC-705, IC-7100), instead of being hidden. Amateur radios are not certified for those services, so RigDeck does not transmit on them; give them Duplex "off" in the file.

## 1.1.118-beta
- Touch screen: install updates without a browser. The "Update available" box has an Install button, and Settings, Device has Update firmware (latest Stable or latest Beta): the board downloads the release from the RigDeck site itself and installs it, with the same checks as a web page update (it stops transmitting, checks the whole image, and goes back to the old version if the new one does not start). Progress shows on the status line. Also a web command, otanet.
- Touch screen: a decode wider than the list's message column is cut at the edge instead of wrapping onto a second line.

## 1.1.117-beta
- Save last minute of audio: RigDeck always keeps the last minute of received audio (what the decoders are given, from the receiver APRS listens on), and the button writes it to the card as a WAV file (RigDeck/logs/rxaudio_<date>_<time>.wav, 12 kHz, 16-bit; the newest 20 are kept). On the web page's APRS tab (with a download link, and Share on a phone) and on the touch screen's APRS screen; the files are also listed with the card's log files (Settings, Diagnostics). For packets that are heard but not read: a recording to send in and test the decoder with.

## 1.1.116-beta
- APRS / packet receive reads weaker packets. Measured on a test bench (test/t_aprs_sens: noise and the tone tilt of FM receivers), it reads about 60 % more test packets than 1.1.115, and many more on de-emphasised audio, the usual FM receiver output: with 12 dB of tilt, where 1.1.115 read none. The slicer meant for de-emphasised audio leaned the wrong way; now seven slicers cover a wide tilt range, two of them following each tone's level separately. A steeper 900-2600 Hz filter in front, a shaped tone detector window, a steadier bit clock after a preamble, and a packet with one wrong tone is repaired (checked against its FCS and the AX.25 addresses). Plain noise still gives no packets (12 minutes tested).

## 1.1.115-beta
- Web page, Settings, CW: **New set**, **Rename** and **Delete** for macro sets did nothing once the page had been open a moment (the page kept the settings only from its first update).
- Touch screen, APRS: the status line no longer says "Radio is not in USB-D" when the radio is in FM-D, as APRS needs; it now warns when the radio is not in FM-D.

## 1.1.114-beta
- Small changes to the FT8 / FT4 contact sequence.
- The Xiegu X6200 is shown as "X6200", not "IC-705" (it answers at the IC-705's CI-V address; RigDeck tells them apart by the radio's USB serial chip). Levels learnt for it as "IC-705" are learnt again.
- The X6200 is asked over CAT every 0.5 s (other radios: every 0.2 s), the frequency every 2 s, without the break-in and supply voltage readings: a user's X6200 stopped answering for a minute under the faster polling.

## 1.1.113-beta
- **Restart the picture** (touch screen: Settings, Device; upright, on the Orientation page; web page: Settings,
  Device): when the picture has slipped, starts the screen's feed again from the top without a restart. Logged.
- **The screen's feed is watched every frame** (the mobile unit's picture slipped, upright, with a flash first):
  at each frame start the board notes where the feed is reading in the picture; a jump is logged at once ("the
  screen's feed moved ..."), and once a minute a "screen feed" line gives the frames, that position's range, the
  bridge's buffer, every kind of screen interrupt, underruns and restarts.
- **Enable TX after a restart now also works after an update.** An update (and the Restart command) stops
  transmitting first, and that was remembered as Enable TX off.

## 1.1.112-beta
- **Settings could not be saved on a board whose memory was full.** A board that ran without a microSD card at
  first kept its worked-before list in its own memory (1.7 MB of 1.9 MB); after a card was fitted the list moved
  to the card but the old copy stayed, and "Could not save settings" followed. At start-up the old copy is now moved
  to the card, or removed when the card has its own. "Could not save settings" now says which step failed and why,
  and the start-up log lists large files left in the board's memory.
- **Setting: Enable TX after a restart** (web page, Settings, FT8 contacts; off by default). When on, a board that had
  Enable TX on before a restart or an update turns it back on once the clock is set and the radio is connected
  (within 10 min). Kept on the card in RigDeck/txon.txt; whatever turned TX off before the restart keeps it off.
- **The radio's USB sound not answering: RigDeck stops transmitting, tries once to bring it back, then says so.**
  The Xiegu X6200's sound chip twice stopped answering (every request refused, for hours, until the board was
  switched off and on), and RigDeck kept keying the radio with no audio. Now, after about 5 s of the sound not
  starting while memory is fine, transmitting stops, the USB port is switched off and on once, and if that does not
  bring it back the screen and web page say to unplug the radio's USB cable (or switch the radio off and on).
  Restarting RigDeck by itself is kept for when memory is short.
- **Answering several at once (Auto hunt): one station is no longer called twice in the same transmission.** When
  the main contact ended, it could pick a CQ from a station one of the other places was already calling
  ("VE3EB AC9HP EM69 | VE3EB AC9HP EM69"); it now leaves those to the place calling them.
- **Xiegu X6200 CAT over USB.** The X6200's DEV port has a WCH CH342 two-port serial chip (1A86:55D2), a standard USB
  serial device; RigDeck took every WCH chip for a CH340 and never got CAT from it. The CH342, CH343 and CH9102 are now
  opened as standard serial ports (rate set for each probe). Found on its second port at CI-V address A4 (shown as
  "IC-705"); the radio's sound card already worked. Use the DEV port, not HOST.
- **Saving a setting no longer takes about 17 kB of internal memory for a moment.** The change list in the log was
  built from a copy of all ~200 settings in small pieces, which on the board come from internal RAM: on the mobile
  unit a save from the touch screen took DMA-capable memory to 0 kB twice. Now about 2 kB.
- **FT2** (Wayne: "add ft2 and jtty to rigdeck", the two modes RigDeck-Surface, the Pi version, has): FT4's signal at
  twice the speed (24 ms symbols, tones 41.7 Hz apart) in 3.75 s slots, sent 0.25 s into the slot, as the Pi version
  sends it. Everything FT4 does works in FT2: Manual, Auto CQ, Auto hunt, several at once, the worked-before and DX
  hours rules. A mode button on both screens; dial frequencies are the Pi version's (40 m 7.062, 20 m 14.084 MHz ...).
  Logged as MFSK / FT2. The decoder is FT4's, told the audio runs at half its rate. Tried RigDeck to RigDeck in the host
  test (t_codec), not yet on the air with other FT2 software.
- **JTTY** (web page): WSJT-X 3.2's keyboard mode. Typed text goes out in frames of 1.9 s (5 characters, or a call, a
  report, a grid or a set phrase in one), up to 80 characters per transmission; RigDeck listens all the time, 100 Hz
  either side of the TX frequency (the lowest of the four tones; tap the waterfall to move it). A JTTY panel like
  PSK31's: received text, Send, CQ / Answer / Report / 73, Log QSO (logged as MFSK / JTTY, as the Pi version does).
  The touch screen says to use the web page, as for PSK31. Built from the Pi version's JTTY (the same tones for the
  same text, its test vectors pass); not yet tried against WSJT-X itself on the air. Host test t_jtty: messages
  decoded down to about -12 dB (SNR in 2500 Hz), single frames to -14 dB; no false text in 30 minutes of noise.
- A GPS module on the board's pins is found by itself (Wayne; a user had wired one and not turned it on): Settings, Clock,
  "GPS module on the header" is now Auto / On / Off, Auto unless set. On Auto RigDeck listens on the module's pin for up
  to a minute at each start, at the usual baud rates, and uses the module when it hears GPS sentences (no fix needed).
  With none there it stops listening. A board where this was off is on Auto after the update; choose Off to stop the search.
- An empty grid square is filled in from GPS. One that is set is left alone, unless "Grid from GPS" is on.
- Update: an update sent in pieces (from the web page) that never finished no longer blocks the next one. Until a
  restart, every other update was refused ("Could not start the update (ESP_ERR_OTA_ALREADY_IN_PROGRESS)").
- Send log to over UDP: a contact is marked sent only when the logger's address is on a network the board is on (the
  home network's or the board's own hotspot's), or is an internet address while a home network is joined. Out on a
  phone's hotspot the packets to the logger's home address left the board and went nowhere, and the contacts were
  marked sent, so Send unsent skipped them (Wayne's mobile unit, 21 contacts on one trip). They now wait in the queue
  and go when the board is back on the logger's network. TCP was not affected. A failure repeated every 15 s is
  logged once.
- Email unsent (Wayne): mails only the current log's contacts the logger has not had yet, as an ADIF attachment
  (web page: Log tab, "Email unsent"; touch screen: logbook, Send unsent, then Email). They are not marked sent by it.

## 1.1.111-beta
- FT8 / FT4: a message from a station whose callsign is not known yet (shown as <...>) is no longer answered. RigDeck
  took "..." as the callsign, could not send the answer ("Cannot encode "... AC9HP R+07" - transmit disabled") and
  stayed off the air until TX was turned on again (Wayne). Such a message is now passed over and Auto CQ / Auto hunt go
  on; tapping one says "Nothing to call in that message".

## 1.1.110-beta
- Wi-Fi (Wayne): the status line on the touch screen and the web page now names the network being tried or joined,
  and with more than one network set, which of them it is ("network 2 of 2"). Before, the touch screen said only
  "Home network", so it was not clear that RigDeck had moved on to network 2.
- Each network in a box of its own on the web page (name, password, Connect, and whether it is the one joined), with
  "Skip in auto connect" (Wayne): the network is kept, auto connect passes over it, its Connect button still joins it
  (touch screen: Settings, Wi-Fi, "auto connect: Use / Skip" under each network). Connect saves the settings and joins
  that network first; if it cannot be joined, auto connect goes on through the list. (The first 1.1.110 builds joined
  the wrong network from Connect: Home joined network 2 and network 2 joined Home.)
- An iPhone's hotspot is on 5 GHz unless Maximize Compatibility is on (Settings, Personal Hotspot), and RigDeck only
  joins 2.4 GHz networks: the guide now says so.
- Names in the logger (Wayne): typing a call in the SSB / CW logger (touch screen and web page) fills an empty Name box
  with the name logged with that call before (current log and archive); if none, and a QRZ.com login is set
  (Settings, Logging: QRZ.com user and password), RigDeck asks QRZ.com in the background with a 5 s limit, only while
  joined to a network. Logging never waits for it; a name typed by hand is never replaced. Not yet tried with a real
  QRZ.com login (with or without an XML data subscription).
- Settings: "Test login" for QRZ.com (web page and touch screen): saves, logs in and looks up your own call, and says what came back.
- Web Settings pages: the settings in framed groups (e.g. Logging: Sending the log, Email, QRZ.com, Map) (Wayne).
- QRZ.com names without the middle initial ("David B" is logged as "David"; "Mary Ann" stays whole) (Wayne).
- CW macros: {NAME} is the logger's Name box (Wayne: "TU {NAME} UR {RST}"); left out when the box is empty. The touch
  screen's logger shows the name found and where from (your log or QRZ.com).
- All stations page (/multi): HALT ALL (Halt, TX off and Stop CW on every station, then a check of which still
  transmit), and Current logs / All logs: one .zip with each station's log (Wayne). A RigDeck's log can now be read by
  a page on the home network (or a file), not by other web sites.
- The ipc tasks' stacks are 2 kB (were 1 kB): on the mobile unit only 308 bytes of ipc0's were left at its lowest,
  and the restarts during or right after an update (.103, and .53 on 2026-12-27) were all in ipc0. Not proven to be the
  cause; it costs 1 kB of internal memory per core.

## 1.1.109-beta
- Find my park (Wayne): a button in Parks near here (touch screen: Settings, Station, Parks near; web page: Settings,
  Station) asks which park you are in at any time, also with plain CQ, without switching CQ POTA off and on.
- Without a GPS fix RigDeck no longer picks a park by itself (Wayne: "may not always have a GPS"): the fixed
  position is usually home and a grid square's centre can be tens of km off, so it always asks, with the closest
  parks to that position and none ticked, and says where the position came from. For parks a GPS fix now comes
  first, before the fixed position (APRS still uses the fixed position first).

## 1.1.108-beta
- CQ POTA / CQ WWFF finds the park you are in (Wayne): when "Call CQ as" is set to POTA or WWFF, and when the log is
  cleared while it is, RigDeck looks up the parks closest to its position. One park within the new setting "the
  park within" (2000 m to start) becomes the Reference (MY_SIG_INFO) with the Programme by itself. Several within
  it (a two-fer): it asks, on the touch screen and the web page, with all of them ticked; untick the ones you are not
  in. None within it: it asks with the 10 closest to tick. A two-fer's references are kept comma separated.
- WWFF's directory (wwff.co, about 25 MB) as a second list next to POTA's: download it on the board or upload it
  from the web page. The parks list shows WWFF's while CQ WWFF is set.
- New setting "Park lists updated": by hand only, or every 7, 30 (to start) or 90 days, while on the home network;
  only lists already on the card are fetched again.
- Email of the current log: with more than one park in the log, one email with one ADIF file per park, each with
  that park alone as MY_SIG_INFO, named CALL@PARK-YYYYMMDD.adi; contacts without a park in a file of their own.
  With one park the file is named the same way.

## 1.1.107-beta
- Up to four Wi-Fi networks (Wayne): Settings, Network (web page) / Wi-Fi (touch screen), Network 2, 3 and 4 under
  the home network. When one is not found, or fails three times in a row, RigDeck tries the next; after the last it
  starts again from the home network, waiting longer after each round (up to a minute). It stays on the network it
  joined until that link drops.

## 1.1.106-beta
- 7B boards: about 19 kB more internal memory free. Since 1.1.102 the park list, the telnet BBS and the screen's
  video-feed watch each kept a task stack in internal memory, and the park list a fixed 4 kB upload buffer; the
  stacks are now in PSRAM and the buffer is taken only during an upload. On the mobile unit, away from home Wi-Fi,
  internal DMA-capable memory had gone from about 50 kB (1.1.101) to 14 kB.
- Share: the secure page now starts only with 20 kB of that memory free (was 12 kB). On the mobile unit it started
  with 14 kB, and then every connection from the phone failed ("the https would not come up") until a restart.

## 1.1.105-beta
- Several at once now in FT8 / FT4 Auto hunt too (Wayne; the same experimental setting, off by default, renamed
  "Several at once"): RigDeck calls up to the set number of stations heard calling CQ in one slot, each at its own
  audio offset with an equal share of the power, and works each one through to its own log entry. Only CQs heard in
  the slot the contacts under way listen in are taken.
- Web page: the Share buttons (current log, APRS mailbox) are shown only on a phone or tablet (Wayne); on a PC,
  Download and Email do the same.

## 1.1.104-beta
- Touch screen (7B): the picture slipped and stayed rolled up or across (seen on the mobile unit and on .53) when the
  display's feed from memory fell behind for a moment (an "underrun"). The feed's memory reads now go first on the
  chip, and after an underrun RigDeck starts the picture again from the top of the frame by itself. The log says
  "the screen's video feed fell behind (N time(s)) ...". Tried on a board with underruns made on purpose: each one
  was caught and the feed restarted; whether the picture comes back straight every time is not yet seen.

## 1.1.103-beta
- The packet BBS over telnet (Wayne; off by default): Settings, Packet, "BBS over telnet, TCP port" (23 is telnet's
  usual port). Each user logs in with a callsign and password set on the Packet tab's BBS box (Telnet logins); RigDeck
  keeps a salted SHA-256 hash, not the password, and does not echo it. The same commands as over the air; up to 3
  telnet users besides the stations on the air; closed after 15 minutes without input or three wrong passwords.

## 1.1.102-beta
- Parks near here (POTA; Wayne): RigDeck keeps POTA's park list (pota.app/all_parks_ext.csv) on the microSD card,
  downloaded over the home network (touch screen: Settings, Station, Parks near, Download list; web page: Settings,
  Station) or uploaded from the web page, and shows the eight parks closest to the GPS fix (else the fixed position,
  else the grid's centre), with distance and direction. Tapping one sets it as the Reference (MY_SIG_INFO) with
  Programme POTA (MY_SIG). The list is looked up again after moving 300 m.
- The header's Sig bar is named Po while transmitting (Wayne: it shows power out then).
- APRS canned messages (Wayne): groups of ready messages, like the CW macro sets. Canned next to Send on the touch
  screen's APRS Messages tab, and under the web page's message box: pick a group, tap a message, and it goes into the
  text box. Five groups to start with (General, Mobile, POTA, Meet, Emergency); up to 8 groups of 10 messages, set on
  the web page (Settings, APRS, Canned messages). {MYCALL}, {CALL}, {GRID} and {REF} are filled in when sent.
- TX power, squelch and RF gain per band and mode (Wayne; setting, off by default): what is set on the radio or the
  Radio page is noted for the band and mode in use (FT8, FT4, APRS, CW, SSB ...) and set again on coming back to
  them (e.g. the squelch open on APRS). Icom and Yaesu radios are asked for these levels while it is on.
- A radio that keeps saying it is transmitting (over 60 s while RigDeck is not keying it) is no longer believed until
  it reconnects: RigDeck then stops showing it as transmitting and goes on reading its mode. (Seen on a Xiegu that
  answers as an IC-7100, keyed by its own VOX from the USB audio: set the radio's PTT to MIC, not VOX.)
- Answering several callers at once in FT8 / FT4 Auto CQ (Wayne; experimental, off by default; 2 to 4 at once, 3 to
  start): the extra callers get their own exchanges, sent in the same slot 60 Hz (FT4: 90 Hz) apart, each with an equal
  share of the power. Ordinary callers only, no Fox / Hound. A caller repeating after a missed RR73 is no longer
  logged twice when several stations were worked in the last 3 minutes.

## 1.1.101-beta
- Share and email with little memory (Wayne, after the mobile unit stopped loading its page on 2026-12-25: internal
  DMA-capable RAM went to 0 kB while the secure page sent the log, an email started and the plain page kept
  polling). When that RAM is below 8 kB the page's status and waterfall requests get a short "busy" answer and the
  page asks again 3 s later; an email waits (up to 20 s, "Email: waiting for memory ...") until 14 kB are free
  before it opens its secure connection to the mail server.

## 1.1.100-beta
- The Radio page has the meter strip under its header too (Wayne: the meters in the same place on every page); its
  own S bar in the header is gone, and the knobs size themselves to the room left. The front-panel meters below stay.
- SWR, Po and ALC now move when the radio is keyed by its own microphone PTT or CW keyer, not only when RigDeck
  keys it (Wayne: on the SSB/CW screen the SWR meter never moved). RigDeck reads the radio's transmit state and then
  asks for the transmit meters.

## 1.1.99-beta
- The header meter is gone (Wayne: it repeated the strip's S meter): the header shows the Sig and Aud bars (the
  audio level) for every meter style, and a tap on the meter strip opens Display style, as the header meter did.

## 1.1.98-beta
- Meters in one place (Wayne): the main, SSB/CW and APRS screens show S (Po while transmitting), SWR and ALC in a
  strip right under the header, in both orientations. With the Original meter style they are three thin bars (SWR
  and ALC amber, then red, as they rise); with a drawn style (Display style, Meters) they are drawn in that style
  and the screens are laid out for them; changing between Original and a drawn style asks for a restart. The
  meters in the main screen's control panel, the APRS side panel and the SSB/CW screen (with its Meter / Decode /
  Hide buttons) are gone; in CW the SSB/CW screen always shows the decoder.

## 1.1.97-beta
- Meters on every screen used while transmitting (Wayne): the wide main screen now has the S / Po, SWR and ALC
  meters across the control panel, with thinner buttons above them; the QSO line and the speaker switch are
  under them, and the meter text line is gone. The APRS screen shows them under the station details (wide) or
  beside the buttons (upright). The SSB/CW screen (CW), the Repeaters screen and the Radio page already had them.

## 1.1.96-beta
- Touch screen freeze (the mobile unit, 1.1.95, 2026-12-24): the screen stopped for 59 s while drawing the status
  note beside TX ("Update finished: this firmware is now kept") and the stall detector restarted the board. The
  label used LVGL's "dots" mode, which writes the "..." into the label's text in place whenever the label is
  measured, while the drawing threads may be reading that text; the 1.1.78 freeze (a macro label) was on a dots
  label too. RigDeck now shortens such texts itself and gives LVGL the finished copy; no label uses dots mode.
  Not proven to be the cause: watch for another "last crash: stall".

## 1.1.95-beta
- SSB/CW screen in CW (Wayne): meters (S / Po, SWR, ALC, in the chosen meter style). Wide, **Meter** puts them in
  the CW decoder's place and **Decode** brings the decoder back. Upright both fit: the meters over the decoder,
  with **Hide meters** and **Hide decoder** buttons for each.

## 1.1.94-beta
- Upright main screen meters (Wayne, from the mobile unit): the names (S / Po, SWR, ALC) are larger, centred
  under the arc, and drawn dark on the light faces (vintage, LCD) so they show; the meters are a little taller.
- Needle meters: the scale's end numbers stay inside the face ("100" was cut to "10" on a narrow meter).

## 1.1.93-beta
- Upright main screen (Wayne): three meters under the CQ / Tune / Log QSO / Clear buttons: S (Po while
  transmitting), SWR and ALC, in the chosen meter style, each with its name drawn faintly across it. The buttons
  above are thinner to make room, the QSO shows on one line under the meters, and the meter text line is gone.
  The wide layout is unchanged.

## 1.1.92-beta
- FM repeaters: edit and add repeaters on the touch screen too (Wayne): **Edit** (the repeater tapped last) and
  **Add** open a form with the keyboard: name, output frequency, offset (or transmit frequency for a split),
  tone frequency, grid or latitude / longitude, comment; shift, tone and mode are buttons that step through
  their choices.
- DX: a call with a state / event tag after it (W1AW/4KY, W1AW/4GA) counts as the home country, not as the
  country of the tag's first two characters (4K Azerbaijan, 4G Philippines; Wayne, W1AW stations). Real 4K / 4G
  calls and portable prefixes (W1ABC/4K) are unchanged.
- Shared between units (Wayne): RigDecks that share a worked-before list (master and copies) now share the
  do-not-work list and the FM repeater list (home repeaters included) too. A copy checks with the master every
  30 s on the home network; the later change wins; the first time two different lists meet they are joined.

## 1.1.91-beta
- FM repeaters (Wayne): four **home** buttons across the top of the repeater screen for the repeaters used every
  day: select a repeater and press Home (the web page's Repeaters tab has a Home button on each row too); a tap
  on a home button sets the radio to it, and the one it is set to is shown in amber. Beside the list: what the
  radio was last set to (receive and transmit frequency, shift, tone, and what could not be set), the signal /
  power and SWR meters and AF gain and squelch, in the meter style and sliders or knobs chosen under Display
  style. The home mark is kept in RigDeck/repeaters.csv (a "Home" column after CHIRP's).
- Touch screen: a long message on the transmit line (e.g. the ALC one) was drawn over three lines on top of the
  "Next:" text (Wayne's photo, mobile unit). It stays on one line now, beside the transmit text, ending in "..."
  when it does not fit.

## 1.1.90-beta
- FM repeaters (Wayne): **RPT** in the mode row opens a list of your repeaters; a tap sets the radio to one:
  frequency, FM, shift, offset and CTCSS tone (tone or tone squelch). The list is kept on the microSD card
  (RigDeck/repeaters.csv, a CHIRP CSV file). Load it on the web page's new **Repeaters** tab from a CHIRP CSV file
  (CHIRP's export, or RepeaterBook's CHIRP export), or copy the file onto the card as RigDeck/repeaters_import.csv;
  add, edit, hide and delete repeaters there; Hide and Delete on the touch screen too. CHIRP files carry no
  positions: a repeater given a grid square (or latitude, longitude) is listed by distance from the GPS position
  (or your grid), closest first. Repeaters on bands the radio cannot receive are not listed; those it can
  receive but not transmit on are marked "RX only" (bands per model: Icom, Yaesu, Kenwood, Elecraft; other
  radios: every repeater listed). Icom radios get shift, offset and tone; Yaesu radios shift and tone, the offset
  being the radio's own for the band; other radios frequency and FM only. Not yet tried on a radio.
  No download from RepeaterBook: its API is for approved applications only and does not allow keeping a list on
  the device.

## 1.1.89-beta
- Turned screen: the picture slid up and wrapped round on the mobile unit (1.1.86-1.1.88, Wayne's photos):
  rotating every update with the processor took too much of the memory the display reads from. The chip's
  picture hardware rotates again, as before 1.1.86, now with a time limit: if it does not finish a rotation within
  0.25 s (the 1.1.86 freeze), the processor takes over until the next restart, and the console log says so.

## 1.1.88-beta
- A tap that opens a screen no longer also taps the new screen: after a screen change the touch is ignored
  until the finger has been lifted for 0.2 s (Wayne: the clock opened Propagation and then the GPS screen, its
  GPS button being under the clock; Back then landed on the header meter, the Display style screen).
- Propagation: the GPS button moved away from the clock's place.

## 1.1.87-beta
- **Propagation screen** (touch screen, tap the clock): UTC time and date, sunrise and sunset and day or night at
  the grid, solar flux and K index from NOAA SWPC, and a band outlook from 80 m to 6 m (60 m included), green /
  amber / red. The outlook is an estimate from those numbers, not a forecast. Fetched when the screen is first
  opened, then every 3 hours and on Refresh. The GPS and clock status is one tap further (GPS button), or the
  Clock light.

## 1.1.86-beta
- **APRS on SUB, clearer note when a beacon is not sent:** it now says what is wrong with SUB and what APRS needs,
  e.g. "SUB is on 144.390 MHz but not in FM; APRS needs 144.390 MHz FM" (before: "SUB is on 144.390 MHz not FM,
  not on 144.390 MHz FM").
- **Radio page with the radio's meters (touch screen):** next to the level controls the page shows every meter the
  radio reports: S, Po, SWR, ALC, and on CI-V radios also COMP, Id and Vd (read as a share of the radio's own scale),
  in the meter style chosen under Display style. Meters the radio does not answer are hidden; with no meters at all
  the page says so. A tap on a meter (or "All meters" when there are seven) opens a page with all of them, large.
  While transmitting a meter's backlight follows its value: SWR green below 2, amber from 2 to 3, red above 3; ALC,
  COMP and Id likewise. The page's button rows are smaller to make room.
- **Knobs on the Radio page:** Display style, Knobs: the six level controls (AF and RF gain, squelch, RF power, mic
  gain, NR level) as sliders or as one of the three knob styles.
- **Orientation (touch screen, Settings, Device, Orientation):** which way the board stands: wide with the USB
  cables on the left (as delivered) or on the right, or upright with the cables at the top or the bottom; the picture
  and touch turn with it after a restart. Every screen has its own tall layout when upright.
- Upright APRS: the TX buttons on a second header row, the map across the screen with the station details and
  their buttons under it; on Messages, Email and Share on a row of their own.
- Upright SSB/CW: CW speed, Stop CW and Radio on a second header row, Name and Note under the callsign, the six CW
  macros three by two beside the set button.
- Upright Logbook, Edit contact, Contacts map, GPS, CW trainer and Display style: buttons that did not fit on one
  row go to a second row (Logbook: Share / Map / Undo delete; trainer: the six modes, speed / spacing / tone /
  volume, and each page's extra buttons), the logbook table in a smaller font, the contact's fields in four rows,
  the themes two by four, each meter style on two lines (signal beside Use, SWR and ALC under it), the knobs
  smaller with the level-control choices two by two. The Share box, the update notice and the start-up questions
  fit the narrower screen.
- Orientation: "Upright, cables up" and "Upright, cables down" turned the picture the wrong way (each gave the
  other's); swapped. A board already set upright shows the other choice marked: pick the one that matches again.
- The start-up screen fits the upright screen (the callsign was cut off at both sides).
- **Claude's Choice (Display style, Themes):** a whole look in one tap, next to Original: warm graphite panels,
  copper for the frequency and highlights, cream text, sage for receive and coral for transmit, with the Vintage
  amber meter in the header and Aluminium skirt knobs for the Radio page's level controls. The meter and knobs
  change at once; the colours apply after a restart. Each part can still be changed on its own.
- **SSB/CW opens in CW:** opening the SSB/CW page sets the radio to CW and selects the CW button; SSB is one tap
  away. A band change while on the page (from its Radio page, or with the radio's own band key) sets the chosen
  mode again on the new band, as the radio loads that band's last mode: CW stays CW, SSB takes LSB below 10 MHz
  (60 m excepted) and USB above.
  Leaving the page puts the radio back in USB-D (FM-D in APRS) for the digital modes, with the same check and
  repeat as after a band change.
- A mode, DATA or VFO change made by hand (SSB/CW, Radio page) is no longer undone by the USB-D check that runs for
  a few seconds after a band or mode switch.
- Transmit meters (Po, ALC, COMP, Id) read zero while receiving instead of holding the last transmit reading.
- ALC on Yaesu radios (FTX-1) is shown on the radio's whole 0-255 scale: FT8 read 149-155, about the middle of
  the FTX-1's own ALC bar, and showed as 100 % on the Icom scale (120 = full). Icom radios are shown as before.
- Turned screen: the picture is rotated by the processor instead of the chip's picture hardware. On the mobile unit
  (screen turned 90 degrees) the hardware once did not report the end of a rotation and the touch screen stopped
  until the stall detector restarted the board.

## 1.1.85-beta
- **Faster answers on the home network:** Wi-Fi power saving (modem sleep) is switched off when the board joins the
  home network. With it on, the boards answered in 70-100 ms on average (the router: 4 ms), which slowed the multi
  page and every other page.
- **Recent log in pieces:** /api/recentlog?from=N sends only the lines written since position N; the reply's
  X-Log-End header gives the position to ask from next time (after a restart the whole log comes again). The whole
  log is up to 128 kB, and while a board was sending it (8.6 s on one board) its web page waited. It is also sent in
  larger pieces now.

## 1.1.84-beta
- **More internal memory from the start (7B and NANO):** the receive-audio task's 48 kB stack is now in PSRAM
  instead of internal RAM. Internal DMA-capable RAM, which Share and the network need, was short right after
  power-on on the mobile unit (Share: 4 kB of the 12 kB it needs).
- **APRS packet log (aprs_YYYYMMDD.txt) on the microSD card only** (Wayne): without a card it is not written to the
  board's internal flash any more; the last 30 packets heard and sent still show on the APRS page.

## 1.1.83-beta
- **Display style (touch screen; Settings, Device, Display style, or tap the header meter):** all optional; the
  original look stays the default and is unchanged (Wayne).
  - **Colour themes:** Original, Night red, Amber terminal, Green phosphor, Ocean, Walnut & brass, High contrast,
    Daylight, Colour-blind safe (blue / orange in place of green / red). A theme applies after a restart, like
    Contrast; the one-colour themes also tint the waterfall and the meter faces.
  - **Meter styles** for the main screen's header (signal, Po while transmitting, with a thin audio / ALC bar):
    Original bars, LED bargraph with peak hold, Vintage amber needle, Black-face needle, Arc dial, LCD segments,
    Nixie readout. The needles move with a little inertia.
  - **The Display style screen** shows them off: every meter style live (signal, SWR, ALC) or with a demo sweep,
    "Use" for the header; theme swatches; three knobs (aluminium skirt, chicken-head, LED-ring encoder), the first
    one the real speaker volume. The web page's styles come next.
- **Speaker volume on the touch screen** (Wayne): switching the speaker on shows a volume slider; it hides itself
  after 3 s without a touch, and the level is heard while sliding (saved when let go). A long press on a speaker
  switch shows the slider without switching. Settings, Speaker volume still sets it too.
- APRS map: the "own beacons: green = repeated, red = not heard" key has a backing, so a station name under it
  stays readable (Wayne's photo, 2026-12-21: N9BA-1 under the key).

## 1.1.82-beta
- **Share when short of memory** (Wayne): the secure page needs about 12 kB of internal DMA-capable RAM, and the
  mobile unit had 2-6 kB on its trips on 2026-12-20, so Share was refused. Now Share stops any transmission
  (FT8 / FT4, CW, tune), waits up to 5 s for memory to come back and tries again; if there is still too little,
  the message says how much is free and that a restart frees it. On the web page and the touch screen.
- The console log lists every task's stack every 10 minutes (the least it has had free, and whether it is in
  PSRAM), to size the stacks in internal RAM.

## 1.1.81 (Stable)
- Stable release: everything from 1.1.70-beta to 1.1.81-beta below: the APRS mailbox, Share (with a QR code on
  the touch screen), map tracking and Track call, the DX badge, the secure page and secure login, Talk, the touch
  screen screenshot, the stall detector, the FTX-1 APRS mode fix, the CW macro set fixes, random numbers made on
  the board, and the firmware compiled for size. On 2026-12-20 the four home units ran 1.1.80-beta overnight with
  no restart, and the mobile unit made two trips on 1.1.80-beta with no crash or freeze.
- As before, Stable builds leave the heap check off.

## 1.1.81-beta
- APRS: packets an internet gateway relays to RF (third-party packets, "}CALL>...") are read for the station inside.
  An acknowledgement that came this way was missed and the message was sent twice more (mobile unit, 2026-12-20);
  messages to you, acknowledgements and positions relayed by a gateway now count like ones heard directly.

## 1.1.80-beta
- The DX badge shows only during a DX hours window (green; amber when it cannot work). Outside a window there is
  no badge any more (it was grey while waiting).
- More of the firmware is compiled for size: the control logic (app.cpp), packet, peers, worked-before, web,
  network, update and card files. The 7B image went from 30 kB to 337 kB below the 3 MB limit. The per-sample
  signal processing (FT8, PSK31, CW, the APRS demodulator), the USB audio, the speaker and the map drawing are
  still compiled for speed.

## 1.1.79-beta
- **APRS mailbox** (Wayne): Inbox and Outbox, up to 200 messages, kept on the microSD card over a restart
  (RigDeck/mailbox.txt). Delete one or the whole box: it leaves the box only, every packet stays in the APRS
  day files. Email the box (plain text) from the web page or the touch screen. Clear lists keeps the mailbox.
  The page's state carries the newest 25 of each box.
- **Share** (Wayne): one button with the share icon. Web page: the current log (Log tab) and the APRS box
  shown; it starts the secure page, which shows one Share button for the phone's share menu (the log as a file,
  the messages as text). Touch screen: Share on the Logbook screen and beside the APRS messages starts the
  secure page and shows a QR code of its address for the phone.
- **Map tracking** (Settings, APRS; Wayne): Off / This unit only / This unit and APRS stations. This unit's GPS
  track is drawn on the touch screen map whatever the mode (APRS need not be on; nothing is sent for it), and
  with the third choice the trail of each APRS station heard. With tracking on, **Map ›** on the operating
  screen opens the map when the radio is not in APRS.
- **Track call** (Wayne): a station chosen on the map or the list (touch screen) or in the web page's station
  list keeps its trail (amber on the map) whatever the tracking setting, until stopped or a restart. Settings,
  APRS, **Tracked calls over a restart**: Yes keeps them and their trails on the microSD card (tracked.txt).

## 1.1.78-beta
- **Touch screen freeze: the stall detector caught it (mobile unit, 2026-12-19 18:45 UTC).** After a CW macro
  was sent and the macro set button was tapped (General to POTA) on the SSB/CW screen, one of LVGL's draw threads
  kept running inside its text drawing (lv_draw_label_iterate_characters, with the text-selection path on its
  stack) and the screen stopped; the control loop went on. 1.1.77's detector restarted the board after 30 s. Not
  fixed yet: each label draw now notes its text (first 40 characters), length, selection and place, and the
  stall report starts with what the draw threads were drawing, then the running tasks (the report holds 2.5 kB,
  1.5 kB before).
- Changing the macro set (the set button on the SSB/CW screen, or the web page) stops the CW being sent and a
  repeating macro.
- The settings log no longer lists a setting written another way as a change (civAddr 136 and 0x88).

## 1.1.77-beta
From the mobile unit's trip on 2026-12-19 (Wayne's report and its console logs):
- **Fix: APRS on the main receiver left the FTX-1 (and other Yaesu radios) in DATA-U instead of DATA-FM.**
  RigDeck sent FM and then, at once, "data on", which it worked out from the mode the radio had last reported
  (USB or CW, as the radio had not answered yet): the second command put the radio in DATA-U. APRS messages sent
  that way went out as SSB audio and were never acknowledged. Now the mode just sent counts until the radio
  answers, Yaesu radios get the same read-back check as Icom ones (the mode is sent again up to 3 times), and
  APRS and packet frames are held while the radio does not read FM with DATA ("APRS held" on the status line and
  in the log, the mode sent again every 30 s). APRS on the FTX-1's SUB was not affected.
- **Fix: saving Settings on the web page could copy one CW macro set over another.** The page loaded the six macro
  fields once; when the set was then changed on the touch screen, Save wrote the old set's fields into the new
  set (the POTA set got the General macros, "CQ fp"). Now the page loads the set chosen on the device into the
  fields and says so, the board refuses a Save made with another set's fields (nothing is saved), and Settings
  names the set the six fields belong to.
- **Stall detector.** The touch screen froze several times (picture kept, no touches, console log stopped, no
  crash), once right after the radio dropped off USB; pulling the power lost the crash record. Now the control
  loop and the touch screen report every second that they run; when one has not for 30 seconds, the board writes
  every task's state and where it waits (addresses to look up in the build's ELF) into the crash report and
  restarts. After the restart the console log has "last crash: stall: ..." and the last lines from before it.
- The console log records each CW macro sent (set, button, text, long press) and typed CW text, and each settings
  save with the settings it changed ("settings saved: key: old -> new"; passwords only named).
- **DX badge** in the top line of the touch screen and the web page while DX hours is on: green in a window, grey
  waiting for the next one, amber when it cannot work (no cty.dat). Tap or click it for the times (Wayne).
- Web page: drop-down lists look like lists, with a lighter background than text boxes and an amber arrow drawn
  by the page (the same in every browser), so they are not taken for text boxes (Wayne).

## 1.1.76-beta
- **Fix (from 1.1.73-beta): a board could crash while the secure page was in use** (found by an overnight test on
  .95, polling the secure page like a browser: a heap check stopped it after about 3 minutes). Each request on
  the secure page had a task of its own, created and deleted per request; now one request task lives while
  the secure page runs (6 kB internal RAM, 10 kB before 1.1.73) and answers the requests one after another.
  In the test: 2,800 requests in 10 minutes, none failed, internal DMA-capable RAM steady.

## 1.1.75-beta
- **Fix: random numbers on the board were not random.** On these boards (ESP32-P4 v3.2, ESP-IDF 6.1) the chip's
  random number register reads one fixed value at every read and after every restart, and ESP-IDF's random
  function mixed it only with a slow timer. Everything that needs random numbers used that: the secure login's
  tokens and password salt (from 1.1.72-beta), the secure page's certificate key, and TLS on the board (its
  connections to the internet, the secure page). RigDeck now makes its own: at start it hashes 4096 readings of
  the chip's noise counter (SHA-256), and the console log says how much they vary ("random numbers: TRNG noise
  counter, 4.6 bits per reading" on .95). The secure page gets a new certificate (the browser asks once more);
  logins from 1.1.72-1.1.74 still work until a new password is set (Settings, Secure login). The secure login
  also starts its crypto library at power-on now, and a password is not set if its hash cannot be computed.
- Fix (from 1.1.72-beta): with the secure login on, installing Wi-Fi chip firmware from the page was refused
  (the upload did not carry the login).
- Fix (from 1.1.72-beta): in a browser that has logged in once (secure login), downloads the page makes itself
  (the screenshot, the recent log, exports) failed with a download error: the page added the login to their
  blob: address as well. Seen by Wayne on the PC with the screenshot button.

## 1.1.74-beta
- **Screenshot button** on the web page (Settings, Diagnostics, "Screenshot of the touch screen (PNG)", Wayne):
  saves what the 7-inch touch screen shows as a PNG (about 30 kB instead of the 1.2 MB BMP), named with the
  station and the time. On a NANO it says the board has no touch screen.

## 1.1.73-beta
- **The secure page (Share, the login, Talk) uses less internal RAM** (Wayne, after the 7B board .95 went down to
  9 kB internal DMA-capable RAM during a login from two browsers):
  - the HTTPS server's 10 kB task stack is now in PSRAM; each request on the secure page is answered by a task
    of its own with a stack in internal RAM, only while it is answered (needed for requests that write the flash chip). Short of RAM for it:
    the request gets "short of memory, try again in a moment" instead of failing further in.
  - the secure page is not started when internal DMA-capable RAM is already below 12 kB: the page says "RigDeck
    is short of memory right now: try again in a minute".
  - the shared worked-before list sync with the other RigDecks waits while the secure page runs.

## 1.1.72-beta
- **Secure login** (Settings, Device; **off by default**, Wayne): with it on, the web page and everything on it
  need a login; without one the page shows only "Log in (secure page)". The password is set and typed only on
  the board's secure page (https), which the board starts for it and stops right after; the page then goes back
  to the plain address. The board keeps only a salted hash of the password. A login lasts 30 days in that
  browser (kept by the page, sent with every request, so it also works in the multi-station page's tiles: each
  logs in once, through a small window of its own). "Log out everywhere" and a new password end every login;
  five wrong passwords in a row stop tries for 30 s. Open without a login: what other RigDecks use (/api/health,
  /api/peers, the shared worked-before list) and the page itself. The receive audio stream (port 8002) needs the
  login too. Forgotten password: switch it off on the touch screen (Settings, Device); NANO: install again with
  erase.

## 1.1.71-beta
- **The secure page (https) runs only while it is needed** (Wayne): for Share current log, and while Talk is on.
  1.1.70-beta ran it always, and its task's 10 kB of internal RAM took the mobile unit (7B, Beta) down to 9-20 kB
  free, lowest 4 kB (2026-12-19). Now:
  - **Share** (Log tab) shows on the plain page too: it has the board start its secure page and opens it at the
    address in use; one tap there opens the share menu, then the page goes back to the plain address and the
    board stops the secure page (by itself 60 s after a secure page was last open, at most 5 minutes after the
    start when none came).
  - **Talk** has its own setting, Settings, Radio, "Talk (phone microphone)", **off by default**: while it is on
    the secure page keeps running and the Talk button shows; off, neither. The board refuses Talk audio while it
    is off.
- **Certificate accepted by Safari:** 1.1.70-beta's could not be opened on an iPhone at all ("The certificate for
  this server is invalid"). The new one follows Apple's rules: valid for 800 days (it was until 2049), marked
  for server use, and naming the board's addresses (hotspot, home network) and its network name. A new one is
  made when an address changes or it is within 30 days of its end; each shows the usual warning, to be accepted
  once ("Show Details", "visit this website").
- Firmware 3,048,240 bytes (95 kB below the 3 MB partition).

## 1.1.70-beta
- **Secure web page: `https://<board>/`** (port 443), the same page as the plain address, on every board. Browsers
  allow the microphone and the share menu only on a secure page. Each board makes its own certificate (ECDSA
  P-256, signed by the board itself) on the first start and keeps it, so the first visit shows the browser's
  warning, to be accepted once per board. The plain address stays; other RigDecks and the multi-station page use
  it. The encryption's buffers are in PSRAM; the second server's task takes about 10 kB of internal RAM.
- **Talk: the phone's microphone to the radio** (SSB / CW tab, Radio panel; needs the secure page): SSB, AM or FM
  over the radio's USB sound chip, 8 kHz. Hold to talk, or tap on / tap off (chosen next to the button, kept in
  the browser). The radio transmits from the first audio and stops on release, after 0.6 s without audio (page
  closed or hidden, link lost) or after 3 minutes; a radio not in LSB, USB, AM or FM is refused. Level: Settings,
  "Talk (microphone) level %" (default 50). The radio must take its transmit audio from USB in that mode.
- **Share current log** now shows on the secure page (it needs one).
- **Screenshot of the touch screen** (7B): `http://<board>/screenshot.bmp`, 1024 x 600, drawn into PSRAM, with any
  message box on top. For the guide and articles.
- Listen on the secure page goes straight to the short-request path (browsers refuse the board's plain port 8002
  from a secure page).
- Firmware size: bbs, cat, settings, adif and the mailer are now compiled for size, which more than paid for the
  HTTPS server: 3,040,752 bytes, 103 kB below the 3 MB partition (1.1.69: 25 kB).

## 1.1.69 (Stable)
- Stable release: everything from 1.1.58-beta to 1.1.69-beta below: the shared worked-before list, DX hours,
  APRS SmartBeaconing and the trail of your own beacons, the Wi-Fi chip update from the internet, and web page
  polling paced by the link. On 2026-12-18 five home units ran it overnight with no restart, and the mobile unit
  left and rejoined the home network with no lasting loss of internal RAM.
- As in 1.1.57, Stable builds leave the heap check off. The "memory held" line of the console log then lists
  blocks by their size in memory instead of the size asked for.

## 1.1.69-beta
- **Web page: polling paced by the link.** The page now asks for the next update only after the last one has
  arrived, for the waterfall too (it used to ask every 0.3 s whatever happened), and waits longer when answers
  are slow (twice the answer's time, up to 5 s) or fail (2, 4 ... 8 s). On a good link nothing changes. On a weak
  one the replies no longer pile up in the device's internal RAM: on 2026-12-17/18 the mobile unit, near the edge
  of the home network with the multi-station page open on a PC, held about 6 kB of replies waiting to be
  acknowledged and had 4 to 8 connections open from that PC, down to 11 kB free.

## 1.1.68-beta
- Fixes 1.1.67-beta, which crashed at start-up: the new memory tracer asked for the running task's name before
  the first task had started. The boards went back to 1.1.66-beta on their own (the previous firmware is kept
  for this), so they kept running. Includes everything in 1.1.67-beta.

## 1.1.67-beta
- **Console log, "memory held" line: small blocks too.** It now counts every block in use in internal
  DMA-capable RAM by size (the size asked for, in Beta builds), names the task that last asked for each size,
  and lists the sizes that grew or shrank since the last line. 1.1.66-beta listed only blocks of 512 bytes or
  more, and on the mobile unit about 6 kB went in smaller pieces that it could not show.

## 1.1.66-beta
- **Console log: who holds internal DMA-capable RAM.** On a new low point, every 5 minutes, and every minute while
  less than 16 kB is free, a "memory held" line lists the blocks of 512 bytes or more taken after start-up and not
  given back, per task, and a "tcp" line lists the network connections holding data (waiting for an
  acknowledgement, not sent yet, received but not read) with how often they were resent. To find out why the mobile
  unit ran low on this RAM near the edge of the home network: on 2026-12-17 about 12 kB stayed taken for hours after
  a three-minute visit.

## 1.1.65-beta
- **APRS SmartBeaconing** (Settings, APRS; off by default): while a GPS reports speed and course, the beacon rate
  follows the speed (every 60 s at 90 km/h and up, every 30 min when parked at 5 km/h or less, in between fast x
  high / speed), and a turn of more than 28 degrees (more when slow: + 410 / km/h) sends one at once, at least 15 s
  after the last. All numbers are settings (web page and touch screen). Without speed from a GPS the fixed beacon
  interval applies. The console log says why a beacon went out (speed, turn). Asked for after a drive on
  2026-12-16, when beacons every 10 minutes gave aprs.fi a track 7 to 12 km between points.
- **APRS map: trail of your own beacons** (Trail button on the touch screen's map): a line along the places your
  beacons were sent from, a dot at each: green when a digipeater was heard repeating it back (the digipeater's
  call is kept), red when none was. Shows where the beacons reach a digipeater and where they do not.
- The GPS reader keeps the course from RMC sentences (with the speed), for SmartBeaconing.
- Firmware 3,116,608 bytes (28 kB below the 3 MB partition).

## 1.1.64-beta
- **Shared worked-before list:** a copy that paused the sync for a weak signal (below -80 dBm) starts again only
  above -75 dBm. On 2026-12-16 the mobile unit, driving away, read -82 then -80 dBm and tried one more sync just
  before the network dropped.

## 1.1.63-beta
- **Shared worked-before list: a unit leaving no longer stalls the master.** The master's web server answers one
  request at a time, and it waited without limit for the rest of a request from a copy that had gone out of range,
  so for minutes no other unit could sync (2026-12-16: the mobile unit synced while driving away). The master now
  gives up on a copy that sends or takes nothing for 4 s.
- Copies pause the sync while their home-network signal is below -80 dBm, and after a failed try wait 10, 20, 40,
  then 60 s before the next one (5 s while it works). A sync that gets no answer in time now says so instead of
  "the master answered -1".

## 1.1.62-beta
- **Wi-Fi chip: Install latest from the internet** (web page, Settings, Device, Wi-Fi chip): the browser downloads
  rigdeck-wifi-chip.bin from the RigDeck site and sends it to the board, like Install latest Stable / Beta does for
  RigDeck itself. Choosing a downloaded file still works.

## 1.1.61-beta
- **DX hours** (Settings, FT8, DX hours; touch screen: Settings, Operating): time windows in which Auto hunt answers
  only stations from a DXCC entity not yet worked on the band and mode in use (in the own log and, when the station
  call uses it, the shared worked-before list; "A contact counts as worked" applies). No new entity heard: Auto hunt
  stays quiet until the window closes. Windows are in UTC, with days and a time range that may cross midnight
  ("Mon-Fri 22:00-02:00, Sat Sun 12:00-16:00"); the grey line (minutes either side of sunrise and sunset at the
  grid square or GPS position) can be chosen as well. Auto CQ is not changed; the do-not-work list and answer
  priority still apply. The web page and the touch screen show "DX hours until ..." or the next window, and decodes
  from a new entity in green.
- The entities come from AD1C's cty.dat (country-files.com), which is not part of RigDeck: with DX hours on, the
  board downloads it to the microSD card (RigDeck/cty.dat) on the home network and renews it weekly, or it can be
  copied there by hand. Without it DX hours says so and stays off.
- The touch-screen code (ui.cpp) and the new DX hours code are compiled for size: with DX hours the firmware no
  longer fit the 3 MB partition that USB and the web flasher write. It now has 38 kB to spare (1.1.60-beta: 17 kB).

## 1.1.60-beta
- **Shared worked-before list: copies no longer lose the master while catching up.** The master read its list file
  from the top for every page a copy asked for (Wayne's import: 132,538 entries from a 301,159-contact Log4OM
  export, 3.9 MB), and held RigDeck's main lock while it read, so FT8, the radio link and the web page waited and
  copies ran into their time-out. Now the master notes where every 1000th entry starts in the file and reads only
  the page asked for, without holding the lock.

## 1.1.59-beta
- **Shared worked-before list: a big import no longer bogs the master down.** Each new entry was put into the
  sorted list on its own, moving the rest of the list every time, so an import slowed down more and more as the
  list grew (Wayne, 2026-12-15: a 25 MB Log4OM export). Each piece the web page sends (2000 entries) is now merged
  in one pass; on a PC 300,000 entries take 0.3 s in all. Copies take the master's entries the same way.
- **Shared worked-before list: one setting for which calls use it.** "Station calls that use the shared list" is now
  a plain list (e.g. AC9HP, AC9HP/M): a call in it uses its shared list, any other call (a club call, a special
  event call) only its own log. No more question when the call changes, and no "=1" / "=0" (Wayne, 2026-12-15).
  Each station call keeps its own list file, as before.

## 1.1.58-beta
- **Shared worked-before list** (Settings, Log, Worked before): Auto hunt skips a station already worked on the
  same band and mode (before: the same band, any mode). With several RigDecks, one is the master and keeps the list
  on its card (`worked_<CALL>.txt`); the others are copies that send it their new contacts and fetch everything
  else every 5 s on the home network, queue their contacts while away and catch up at home. A unit working a
  station claims it, so the others leave it alone meanwhile. One list per station call: 1x1 special event calls
  never use one, any other new call is asked about once ("No" for a club call; replaced in 1.1.59-beta). "A contact counts as worked":
  ever (default) or within a number of days / months / years. The master's web page imports an ADIF log of any
  size (the browser reads it and sends only call / band / mode / latest date) and downloads the list as CSV or
  ADIF. Not yet tried between real boards.
- **CW trainer keyboard on the touch screen:** one page with digits, capital letters and / ? . , = (no shift,
  no second page); the tick checks the answer.
- **APRS on SUB says what it sends:** while a packet goes out on the FTX-1's SUB, the TX line on the touch screen
  and the web page names it: "APRS on SUB: beacon", "APRS on SUB: message to AK9R: hello", "APRS on SUB: ack to
  AK9R" (several packets at once: separated by ";", cut at 64 characters). Plain APRS mode still shows "APRS".

## 1.1.57 (Stable)
- Stable release: everything from 1.1.39-beta to 1.1.57-beta below. The heap damage that restarted the mobile unit when certain APRS packets were heard
  (a C library bug, see 1.1.57-beta) is fixed; on 2026-12-15 the packet that caused it was heard three times on a
  drive with no restart.
- The heap check of 1.1.53-beta (guard words around each memory block) stays in Beta builds only: Stable builds
  leave it off and keep its 15 kB of internal RAM.

## 1.1.57-beta
- **Cause of the mobile unit's heap damage found: a C library bug.** In picolibc 1.8.10 (the C library of ESP-IDF
  6.1), fwrite can leave a file's 128-byte buffer exactly full, and the next fputc, fputs or fprintf then stores
  one byte past the end of the buffer. The APRS file log up to 1.1.54 wrote each line as fputs + fwrite + fputc,
  so a line of exactly 129 bytes overwrote the heap's guard word. KC9MWQ-1's beacon, digipeated by W9GO-3, makes
  such a line, and the heap check failed in fclose each time it was heard (2026-12-11 to 2026-12-14); seen in the
  library code of the firmware (disassembled), not yet reproduced on a board on purpose. 1.1.55 already writes the
  APRS file without stdio. Now every other place that writes with fwrite flushes right after it (QSO log
  rewrites and moves, the console log), so the buffer is never left full. The 3252 packets the mobile unit
  logged, replayed through RigDeck's APRS receive path on a PC under AddressSanitizer, gave no fault in
  RigDeck's own code.

## 1.1.56-beta
- **APRS day files can be downloaded from the web page:** all text logs on the microSD card are now in one folder,
  RigDeck/logs, and every file in it can be downloaded from Settings, Diagnostics, Log files: the console logs and
  the APRS packets heard and sent (aprs_YYYYMMDD.txt, one file a day). APRS files written by earlier versions in
  RigDeck/ itself are moved into RigDeck/logs at start-up.
- **Passwords blanked out of the console log:** the saved hotspot, home network and e-mail passwords are shown as
  **** wherever they would appear in a log line (serial port, recent log, console files, a crash report's last
  lines). No log line is known to print one; this keeps any future one out of the files.

## 1.1.55-beta
- **Log files written without stdio's buffer:** on the mobile unit (2026-12-11 and 2026-12-14) each time KC9MWQ-1's
  beacon was heard, the heap check failed in fclose() when the APRS file log closed its file: the guard word in
  front of the file's buffer had been overwritten between fopen and fclose. The APRS file log, the QSO logs, the
  deleted-QSO file and the list of sent QSOs now append each line with one open / write / close, so no stdio
  buffer is taken from the heap. What overwrote the guard word is not known yet; if the board still restarts on
  a failed heap check, the crash report names the new place.

## 1.1.54-beta
- **Crash report: the callers, not constants:** the report lists the words on the crashed task's stack that look
  like code addresses. It took anything in the code's address range, so text and data addresses filled the
  list and the callers were left out (2026-12-14, mobile unit: three restarts on the same failed heap check in
  free(), each with only the assert in the report). Now only addresses inside the program's code count, up to
  20 from 2 kB of stack. The report goes to the console log in pieces ("last crash (more): ..."), because a
  console log line holds 256 characters.

## 1.1.53-beta
- **Heap check, to find what damages memory on the mobile unit:** it restarted after faults on 2026-12-11,
  2026-12-13 and 2026-12-14. On 12-13 the once-a-minute memory report faulted while walking the internal memory
  heap, on a damaged block; on 12-14 a fault in the ipc0 system task, while waking a waiting task. In both, memory
  had been damaged earlier by something else. This beta turns on the ESP-IDF's light heap poisoning (a guard word
  before and after each block, checked when the block is freed), so damage is caught when that block is freed,
  with the caller in the crash report. The memory report first checks the internal heap and, if it is damaged,
  logs "memory: heap check failed in internal RAM" instead of walking it. Costs about 15 kB of internal RAM
  (mobile unit: 90 kB free instead of 105 kB, DMA-capable 52 kB instead of 67 kB).

## 1.1.52-beta
- **Looking for the radio sends much less:** an FTX-1 switched on while RigDeck was already running came up in its
  firmware-update mode (Wayne, 2026-12-14) until it was switched off and on again. Until a radio answers, RigDeck
  searched every serial port for Icom CI-V, Yaesu and Kenwood at six rates (about 40 s on the FTX-1's two ports),
  and started again 1 s later. Now RigDeck remembers the port and rate the radio last answered on (kept in the
  settings) and, after USB devices appear, waits 4 s, then tries only that one, every 5 s. The full search runs
  15 s after the radio appears and then every 5 minutes while nothing answers (with no radio found yet: 4 s after
  it appears, then 10 s after each search). The log says so: "USB devices changed: looking for the radio's CAT
  port in 4 s", "no radio answered on USB: next full search in ... s"; "CAT port found" also gives the rate.
- **Email: the reason it was not sent is in the console log too** ("current log not sent: the current log is
  empty: nothing to send"), with any e-mail address in a server's answer replaced by "(address)". Before, the
  log only said the reason was on the web page.

## 1.1.51-beta
- **Secure connections use PSRAM:** the update check, K0DOG, map download and email each took up to 27 kB of the
  internal RAM that USB and the Wi-Fi link also need (IC705B, 2026-12-14: down to 21 kB during an email). Their
  buffers now come from PSRAM (build setting CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC).
- **Email to Gmail:** the first try (IC705B, 2026-12-14) was refused before logging in: the board's certificate
  bundle had no root for smtp.gmail.com's certificate chain ("No matching trusted root certificate found"). When
  the bundle cannot check a mail server, RigDeck now tries again with Google's own root certificates (GTS Root R1,
  R3, R4) built in. The page now says when it is the server's certificate that could not be checked.

## 1.1.50-beta
- **Repeating CW macro stops when you take over** (Wayne, 2026-12-13: other buttons and the paddle did not stop
  it; the log shows only Stop CW ended it, after 8 of 99): pressing any other macro now stops it even when that
  macro cannot be sent (before, a macro that needed a callsign was refused and the repeat went on), and so do a
  frequency change and keying the radio with the paddle or key after a message has ended (seen from the radio's
  transmit state) or past where the message should have ended.
- **APRS on SUB only in FT8 / FT4:** the same log shows a beacon keyed on SUB (FT1, TX1) while the radio was in CW
  between two repeating CQs. Transmitting on SUB now waits while RigDeck is not in FT8 / FT4, while the radio is in
  CW and while a CW macro repeats.
- **Email the log** (web page, Log tab: **Email current log**, **Email archive**): the board sends the ADIF file
  as an attachment through your mail account (Settings, Log: mail server, port, login, password, send to). SSL/TLS
  on port 465 (e.g. Gmail with an app password); servers that only offer 587 (STARTTLS) are not supported yet. Waits
  for a receive slot when transmitting. The password is kept on the board, not shown or exported; the addresses
  are not written to the console log. The download buttons stay.
- **Share current log** (Log tab): the phone's share menu with the file attached, where the browser allows it
  (only on https pages, so hidden on the board's usual http address).
- **Update check and K0DOG download wait for a receive slot:** each HTTPS connection to the RigDeck site takes
  about 25-45 kB of the internal RAM that the USB host and the Wi-Fi link also need. On the mobile unit
  (2026-12-13) the update check and the K0DOG check ran while it was transmitting, and the DMA-capable internal
  RAM went down to 26 kB. These background checks now start right after a transmission ends (FT8 and FT4 send at
  most every other slot, so a receive slot follows), or after 20 s without transmitting.

## 1.1.49-beta
- **Icom: the mode after a mode change is checked and sent again** (IC-7100, 2026-12-12: switching to FT8/FT4 left
  the radio in USB without DATA, and switching to APRS left it in USB-D instead of FM-D). Changing band makes the
  radio load that band's last mode a moment after the frequency, over the mode RigDeck had just sent. RigDeck now
  reads the mode and DATA back 2.5 s later and sends USB-D / FM-D again, up to three times; each repeat is logged
  ("radio mode: reads mode 1 data 0, wanted USB-D: sent again"), and if the radio still has not taken it, the
  status line asks to set it on the radio.

## 1.1.48-beta
- **FTX-1 recognised by its PC answer, not only by ID 800:** the mobile FTX-1's console logs show no FT0 before
  TX1, so the FTX-1-only steps never ran on it: transmit on MAIN (FT0) before every FT8 transmission (added after
  the radio was found transmitting on 2 m), reading SUB's frequency and mode, and APRS transmit on SUB ("APRS on
  SUB: transmitting is for the FTX-1's SUB side only" in the log). The FTX-1's four-digit PC answer (head digit 1 or
  2) now marks it as an FTX-1 as well. A new log line after connecting says what the radio was taken for and its
  ID answer: "radio identified as FTX-1 (ID answer ..., PC head 1): FTX-1, transmits on MAIN (FT0 before TX1)".

## 1.1.47-beta
- **APRS stations heard kept in PSRAM:** the list of stations heard (up to 300) and the touch screen's copy of it
  were kept in the small internal RAM that the USB host (CAT, audio) and the Wi-Fi link need (small pieces of
  text go there unless kept in PSRAM on purpose). With APRS on, the mobile unit's free internal RAM went down
  about 3 kB every half hour as new stations were heard (2026-12-11), while a unit without packet stayed level.
  Both lists are now kept in PSRAM.

## 1.1.46-beta
- Home network status: the Wi-Fi event task, the retry timer, the join / leave task and the signal-strength task
  all changed the shared status text (state, reason, address) without a lock. Two tasks changing the same text at
  once can damage the memory heap. The status is now changed under a lock and handed to the rest of RigDeck as a
  copy.

## 1.1.45-beta
- **FT8 decoding slowed by APRS on the second receiver:** with it on (FTX-1, 2026-12-11) FT8 decodes took
  2.5-3 s and sometimes ran into the next slot, so a reply went out before the newest decodes were seen and the
  transmission started late; with it off, under 2.5 s and transmissions on time. The APRS receiver computed four
  sines/cosines per sample in double precision, which the ESP32-P4 does in software: now a 60-sample table (the
  same values). The left/right audio comparison (stereo radios, every block) and the APRS transmitter's tone also
  use single precision now. Also faster in APRS mode.

## 1.1.44-beta
- Crash report: besides the reason, the task, the program counter, the return address and the words on the
  task's stack that look like code addresses, so a crash without a caller (2026-12-11 on the mobile unit: a heap
  check failed, and a load access fault) can be looked up in the build's ELF.
- "decoding still running ... transmitting without waiting for it" logged once per slot (it was every 10 ms).

## 1.1.43-beta
- **Questions at power-up** (touch screen and web page), each on by default and switched off in Settings:
  - still calling CQ POTA (or any CQ other than plain) or logging a park reference: "Back to plain CQ, without
    a reference?" (Settings, Station: "At power-up, not plain CQ"). Plain CQ clears the CQ tag, MY_SIG and
    MY_SIG_INFO.
  - contacts in the current log: "Start a new log? They stay in the archive." (Settings, Logging: "At power-up,
    contacts in log").
- Touch screen Settings: new **APRS** tab (call-SSID, APRS on 2nd receiver, beacon interval, frequency, comment,
  symbol, path, audio level, fixed position). Before, the APRS settings were only on the web page, and "APRS on
  2nd receiver" sat in the Radio tab.
- **Transmit off after USB drops while transmitting:** when the USB link to the radio is lost during two
  transmissions in a row, Enable TX is switched off (also APRS beacons on SUB and a repeating CW macro), with a
  message on the screen and the web page ("RF in the USB cable?"). A transmission that ends normally starts the
  count again; Enable TX resumes. Seen 2026-12-10 on 10 m mobile with the FTX-1: the link died 0.4 s after
  keying, twice in a row, and Auto CQ kept keying into it after each reconnect.

## 1.1.42-beta
- **APRS on the FTX-1's SUB, transmitting too** (Settings, APRS: second receiver "Receive and transmit"): while
  FT8 / FT4 / FT-CW / PSK31 run on MAIN, position beacons (every "Beacon interval" minutes), messages and acks go
  out on SUB. FT comes first: only in the quiet end of a slot (from 13.0 s in FT8, 5.2 s in FT4, done 0.3 s before
  the next slot), never while RigDeck transmits, only on a clear channel. RigDeck sends FT1 (SUB transmits) before
  the TX1 and FT0 after it. SUB's frequency and mode are read (FB, MD1): nothing is sent unless SUB is on the
  APRS frequency in FM, and the log says why. Messages can be sent from the APRS page without switching to APRS.
  Not yet tried on the air.
- With APRS on the second receiver, the APRS map, stations and messages are there while FT keeps running: touch
  screen **APRS ›** on the main screen (the APRS screen's Enable TX is hidden then: it is FT's), web page APRS
  section below the FT8 list.
- Logger, CW macros: **long press** a macro to repeat it (touch screen and web page). It is sent again
  "Macro repeat: seconds between" (default 3) after it ends, "times in all" (default 99) times; Settings, CW. The
  Stop CW button shows how far (Stop 5/99) and ends it; so do another macro or text, a mode change, the radio
  leaving CW or disconnecting.
- Update page: "Install latest Stable/Beta" says "no stable release for this board yet" when the site has none,
  instead of "Could not reach the RigDeck site (Unexpected token '<' ...)". The NANO had no Stable on the site:
  it now has 1.1.38 (docs/nano/stable), on the flasher page too.

## 1.1.41-beta
- **Safety, FTX-1:** before every transmission RigDeck now sends FT0 (transmit on MAIN), the side it tunes. With
  SUB made the transmit side on the radio, TX1 keyed SUB: on 2026-12-07 the radio was found transmitting on 2 m
  (SUB) while RigDeck ran FT8 on 40 m (MAIN), with the board restarting over and over.
- **Safety, any radio:** when the radio's CAT port (re)connects, RigDeck sends "receive" at once, so a radio left
  transmitting by a restart in the middle of a transmission is released as soon as RigDeck is back.
- **Restart reports:** the console's last 2 KB are kept in RAM that a restart does not clear. After a fault or a
  restart RigDeck did not ask for, the next start logs "the last lines before this restart", and how many times
  in a row it restarted within a minute of starting. A software restart requested by something other than
  RigDeck (a library, e.g. after an error with the Wi-Fi chip or the USB host) is now reported like a crash: which
  task asked, from which address, how long after start. Before, such a restart left only "software restart".
- Mode change during a transmission: the radio now still moves to the new mode's frequency, once the
  transmission has stopped (2026-12-07: FT8 was left on 7.0475 MHz, the FT4 frequency). Band buttons pressed
  while transmitting also take effect when the transmission ends.
- The left / right audio log line also gives the right channel's quietest and loudest 10 ms block (a receiver with
  squelch and packets swings widely; a steady noise does not) and whether APRS on the second receiver is on.

## 1.1.40-beta
- **APRS on the second receiver** (Settings, Radio / APRS: "APRS on the second receiver"): APRS is decoded from
  the radio's right USB audio channel while FT8 / FT4 / FT-CW run on the left. On the FTX-1 the two channels carry
  different audio (1.1.39's comparison: left -32 to -35 dBFS, right -32.0, alike 0.00), most likely MAIN and SUB.
  Stations heard go to the APRS list and map, messages to you are shown, KISS clients get the frames. Receive
  only for now: beacons and messages out on SUB come next. The log says when the first packet is heard there.
- Tried on hardware: the 7B board speaker plays the CW trainer and the radio's receive audio (Spkr on) (a user,
  1.1.39-beta).

## 1.1.39-beta
- Log: the radio's audio, left and right channel compared (level of each and how alike they are), every minute
  for the first 10 minutes of the stream, then every 10. First step towards APRS on the FTX-1's SUB receiver
  while FT8 runs on MAIN: it shows whether the radio's USB audio carries SUB on its own channel.

## 1.1.38 (Stable)
- Stable release: everything from 1.0.0 to 1.1.37-beta below, tried on Wayne's boards (7B with FTX-1, 7B with GPS
  module, NANO). Not yet tried on hardware, but only active when used: the 7B board speaker, FTDI / RT Systems
  CAT cables and the Kenwood TS-2000 radio type, CH340 cables, the ESP32-P4 dev-kit case.

## 1.1.37-beta
- Changing the mode moves the radio too (touch screen and web page): to the new mode's frequency on the band it
  is on (FT8 on 40 m -> FT4: 7.0475 MHz; FT-CW and PSK31 likewise), in USB-D. APRS goes to the APRS frequency in
  FM-D as before; leaving APRS goes back to the band used before it, in the new mode, and in USB-D. A band without
  a frequency for that mode (FT4 on 160 m) keeps the dial. The log line names the frequency.
- FTX-1 position no longer read: with a GPS fix the radio's LATITUDE / LONGITUDE items still read 0, 0 (they are
  the position typed in for MY POSITION: MANUAL), and CAT has no command for the GPS position. The menu listing
  for the time zone is gone too (the radio's clock is taken as UTC). The FTX-1 still sets RigDeck's clock.

## 1.1.36-beta
- FTX-1 clock: the minute-change reading works on the radio (2026-12-07: "clock set from the radio's clock"), but
  with no clock set yet RigDeck used the TIME ZONE it read over CAT, "-1.0 h", and was an hour ahead: the radio's
  menu says 0.0 and its clock runs on UTC. Menu 05-01-01 is not the time zone on this firmware (05-01-08 was not
  MY POSITION either). The radio's clock is now taken as UTC when nothing else has set the clock; with a clock
  already set, the offset is worked out to the nearest quarter hour as before. The answers of 05-01-01..07 go to
  the log once (one every 2 s), to find the real TIME ZONE item.

## 1.1.35-beta
- Speaker (7B): the amplifier enable (GPIO 53, NS4150B) is now driven by RigDeck itself as well, and the codec is
  unmuted when opened. The log says when the speaker goes on (radio / tone, volume) and, when it goes off, how
  many 20 ms blocks were written, refused, and the loudest sample: to find out where the sound stops.
- Grid from GPS: a position is used only after it has been there for 2 minutes, and a new square only when two
  checks a minute apart agree. A first fix can be kilometres off (a GPS module set EM69MQ, then a minute later
  EM69OW, 2026-12-06; EM69OW was right).
- Grid from GPS while driving: over 10 km/h (worked out from the positions, any GPS source) the square is checked
  every 15 s and a new one taken at once; simulated at about 150 km/h it was never more than 13 s behind. The log
  line names the speed. Between contacts only, as before.

## 1.1.34-beta
- **CW macro sets**: up to 8 named sets of 6 macros, General and POTA to start with. Choose the set beside the
  macro buttons (web page list; touch screen amber button, each tap the next set). Settings, CW: New set (copies
  the six fields under a name), Rename, Delete; the six fields edit the chosen set. Macros you had become the
  General set.
- FTX-1 clock: the radio's DT1 gives whole minutes only (hh:mm:00; MAIN V01-10). RigDeck now takes the time
  from the moment the minute changes: DT1 once a second between the normal polls until the minute changes, then a
  minute later DT1 every 50 ms around the change, so the clock is set to about 50 ms. Every 10 minutes after that
  only the short window is needed.
- The radio's offset from UTC: with RigDeck's clock already set (chip clock, browser, internet), the nearest
  quarter hour to the difference is used, so the radio's TIME ZONE menu need not match (on Wayne's FTX-1 the menu
  shows 0.0 and the clock runs on UTC, but CAT answers "-010" for 05-01-01). The log names the offset. Without any
  clock set, the TIME ZONE as read over CAT. Simulated: the clock set about 1.5 minutes after start, 9 ms off.
- Console log: every FT8 / FT4 transmission ("TX: ...") and every received message to or from you or the station
  you are working ("RX -12 dB +0.1 s 1500 Hz: ..."), so a contact can be followed afterwards.

## 1.1.33-beta
- FTX-1 position: the radio (MAIN V01-10) answers MY POSITION / LATITUDE / LONGITUDE as menu **05-02-01..03**
  (found by 1.1.31's search), in the form "N 39-46-00" / "W 086-09-00". That form is now read (the dashes were
  taken for a minus sign). While the radio has no fix it answers 0, 0: logged as "no GPS position yet" and not
  used. The menu numbers that did not answer are no longer listed once one set answers.
- Contacts map: 30 m dots violet (they looked like 20 m on the screen).
- FTX-1 clock: when the radio's date or time cannot be used, the log shows its DT0 / DT1 answers (e.g. a date
  before 2020 while its clock has not been set by GPS).

## 1.1.32-beta
- **Contacts map** (touch screen, Logbook, **Map**): where the newest contacts in the log are, from their grid
  squares (FT8 / FT4 and any contact logged with a grid), coloured by band, your own square as a gold cross. Zoom
  from 1000 km to the whole world, Home, tap a dot for call, grid, band, mode, date, distance and bearing, tap the
  empty map to centre there. Settings, Logging, **Contacts on the map**: how many of the newest contacts (10 - 2000,
  default 200). The outlines are the APRS map file on the microSD card (world-wide countries, states, lakes), so
  nothing more to download.

## 1.1.31-beta
- FTX-1 clock and position: the log now says why a reading was not used. "radio clock: the radio's clock did not
  tick in 2.6 s (DT1 stayed hh:mm:ss ...)" (first 5 times), and "FTX-1 menu: the radio answers ? to EX..." when
  it refuses a menu read (TIME ZONE, MY POSITION, LATITUDE, LONGITUDE). Both also on the GPS status screen. The
  "clock set" line names the radio's TIME ZONE.
- FTX-1 position: the radio (MAIN V01-10) answered "?" to menu 05-01-08 MY POSITION. The CAT manual's table lists
  MY POSITION under a second sub-group that is also numbered 01, so the numbers may be misprinted: when 05-01-08 is
  refused, 05-02-01..03 and then 05-02-08..10 are tried. The "FTX-1 position:" log line names the numbers that
  answered.
- Speaker: with Spkr on, the codec stays open through a transmission (silence), instead of closing and opening at
  every FT8 transmission (a click and an I2S error line in the log each time).

## 1.1.30-beta
- **GPS and clock status**: touch screen, tap the clock (or the Clock light); web page, Settings, GPS / Clock. Each
  source (GPS module, USB GPS, the radio's GPS port, the radio's CI-V position, the FTX-1's clock) with its fix,
  satellites used and in view (by system), HDOP, position and grid, altitude, speed and time; and what the clock
  and APRS use now. The NMEA reader now also reads GSA and GSV for this.
- The radio's GPS port (IC-705, IC-7100) is also opened for a position, when Grid from GPS is on or APRS has no
  fixed position (and the radio gives none over CI-V), every 10 minutes; and kept open while the GPS status is shown.
- **Grid from GPS** (Settings, Station, off by default): the grid square is set from a GPS fix (module, USB GPS or
  the radio's GPS), 6 characters; FT8 sends the first 4. Checked once a minute, changed only between contacts;
  the settings file is written when the 4-character square changes (else at most every 10 minutes).
- **The board's speaker** (7-inch board: ES8311 codec, speaker connector): the radio's receive audio when
  switched on (**Spkr on / off** on the main, SSB / CW and trainer screens; Settings, Radio: switch and volume on
  the touch screen, Settings, Device on the web page), muted while transmitting. Nothing playing for 3 s: the
  codec and amplifier are switched off.
- **CW trainer on the touch screen** (Trainer button on the main screen): Characters (tap the character on a key
  pad; adaptive, Koch or A-Z order, auto add), Groups, Words, Callsigns, QSO and Send (straight key pad or DIT /
  DAH pads, decoded with your speed), played on the board's speaker. The logic is a C++ port of the web page's
  trainer (components/core/cwtrain, host test t_cwtrain); settings and character statistics are kept on the board.
  The main screen's slot button now reads Even / Odd to make room.
- Settings lines of any length load (they were cut at 200 characters).
- **FTDI USB-serial cables** (FT232R / FT231X), also **RT Systems** cables (FTDI chips with vendor ID 2100), for
  CAT and CI-V, next to CP210x and CH340. Not yet tried on hardware.
- Settings, Radio, **CAT cable RTS**: On keeps the CAT port's RTS line on, for a radio with a hardware handshake.
  The Kenwood TS-2000 answers on its serial port only while RTS is on. Not used when PTT is on RTS.
- 57600 baud added to the CAT rates RigDeck tries (and to "CAT rate tried first").
- **FTX-1 position** from its menu (05-01-08 MY POSITION: GPS, 05-01-09 LATITUDE, 05-01-10 LONGITUDE), read
  once a minute and used as the radio's GPS position (APRS, Grid from GPS, GPS status); the raw answers go to the
  console log, since the CAT manual does not give the value format. Not yet tried on an FTX-1.
- **Clock from the FTX-1's clock** (Settings, Clock, "Clock from radio's GPS: On"): an FTX-1 with its GPS and
  GPS TIME SET: AUTO keeps its clock on GPS time; RigDeck reads it with the DT command (date and local time, per
  the FTX-1 CAT manual) and menu 05-01-01 TIME ZONE every 10 minutes while there is no internet time and no GPS of its own, polling the time every
  50 ms until the seconds change, and sets its clock from that edge (source "radio-clock"). The browser's clock
  does not override it. A Yaesu that does not answer DT is not asked again until it reconnects. Not yet tried on
  an FTX-1.
- Settings, Radio, **Kenwood TS-2000**: Kenwood CAT only, the RTS handshake on by itself, rates tried in the order
  "CAT rate tried first", 9600, 57600, 38400, 19200, 4800, with 2 stop bits at 4800 (the TS-2000 manual: 8N2 at
  4800, 8N1 at the other rates). Keyed with plain TX; as before (no DA command). Not yet tried on a TS-2000.
- SSB / CW page **Listen** takes the best path that works and remembers it (in the browser): a WebSocket on port
  8002 first (new), then the plain stream, then polls of /api/audio. On a computer with Sophos the plain stream
  never reached the page; a WebSocket usually passes such scanners. Each is given up after 3 s without audio. The
  polls now start with less cushion (about 0.5 s behind instead of 0.75 s). The note names the path in use.

## 1.1.29-beta
- SSB / CW page **Listen** stayed at "connecting…" on a 7B with an IC-705 although the board had accepted the
  connection ("rxaudio: listener connected"): the audio did not reach the page. The page now shows each step
  (starting the browser's audio, connecting, connected and waiting, listening), and when no audio has arrived
  from port 8002 within 3 s it switches to short polls of /api/audio, as the Operate page's Listen does (about
  0.6 s behind; the note says "slower path").

## 1.1.28-beta
- **Update arrow**: a unit with a newer release shows a blue up arrow on the All stations page, on its status chip
  and in its tile's title bar (the summary counts them: "· 2 with an update"), and a pulsing up arrow in the header
  of its own web page; clicking that opens Settings, Device. It stays while the update exists ("Later" only hides
  the update notice). /api/health has "upd" (the version offered; empty when up to date).
- **Warning when the radio does not key up**: PTT set to serial RTS / DTR (or VOX) while the radio kept answering
  that it was receiving during the whole transmission: "The radio did not transmit: PTT is set to serial RTS. Check
  Settings, Radio, PTT". Seen with an IC-705 on a unit whose PTT was left on RTS after testing another radio.
- Console log: a line longer than 255 characters (the RAM low-point note) is cut with a line end, so it no longer
  runs into the next line in the downloaded log.

## 1.1.27-beta
- SSB / CW page **Listen**: no sound on 1.1.26 (the board did send: "listener connected"). The page now starts the
  browser's audio explicitly and plays at 24 kHz (it handed the browser 8 kHz pieces, which some browsers will not
  play), as the Operate page's Listen does; the note beside the button shows the audio level (dBFS, or "silent").

## 1.1.26-beta
- **Remote CW / SSB on the web page** (SSB / CW log tab, Radio panel), step 1:
  - **Listen**: the radio's receive audio in the browser, about 0.3-0.5 s behind (8 kHz, 16-bit, from TCP port
    8002; one listener at a time). Tested end to end in a browser with a test tone (about 0.35-0.4 s behind, no
    gaps); not yet with a radio.
  - **Tuning** buttons, frequency entry and mouse wheel; **filter width**, **CW pitch**, **break-in**, **preamp**,
    **ATT**, **NB**, **NR**, **AGC** and **RIT**, showing the radio's settings (the board reads them while the page
    is open). New for CI-V radios: filter width (1A 03), CW pitch (14 09), RIT (21 00 / 21 01).
  - **Send as I type**: each word goes to the radio's keyer as soon as it is typed.
  - Next (step 2): the same controls for Yaesu and Kenwood-style radios, and a USB key or paddle on the computer.

## 1.1.25-beta
- **CW decoder** (contributed by dbjones59, from github.com/dbjones59/RigDeck): plain Morse copy of one tone, with
  pitch tracking (200 Hz either way) and the sender's speed followed by itself. On the SSB/CW logger while the radio
  is in CW (pitch: Settings, CW decoder pitch, default 700 Hz) and as a strip under the band activity in FT-CW mode
  (pitch follows the waterfall tap); on the web page on the Operate (FT-CW) and SSB/CW log tabs. Its author tested it
  with an IC-7100. Integration here: the decoder's readings are copied under the app lock for the screens and the
  web page.
- **Xiegu in Settings, Radio**: CI-V like the Icoms, tried at the configured address and rate, then 0x70 and 0x88
  at the configured rate, 19200 and 9600. The X5105 (through a Digirig) works; other Xiegu models not tried yet.
- **All stations page: Add, Find stations, the station list, columns, zoom and Reload work again.** The status-row
  change of 1.1.12 had removed their code from the page by mistake.
- **Web page Settings in sections**: Station, Radio, FT8, CW, APRS / Packet, Logging, GPS / Clock, Network, Device,
  Diagnostics, as tabs under Settings (the last one used is remembered). Save settings stays at the bottom of every
  section and saves all of them. "Install" in an update notice opens the Device section.
- CAT trace in the log: only around the first three transmissions after a radio connects (was every
  transmission, which filled the 128 kB recent log in about 8 minutes of FT8). The Trace button still logs all CAT
  traffic for two minutes at any time.
- NANO: works on the air with an IC-705 (FT8). A new NANO's Wi-Fi chip runs older firmware (the hotspot worked, the
  web page over the home network timed out); after the Wi-Fi chip update to 3.1.0 from its hotspot it works. The
  guide says so in the NANO paragraph.
- Reports from the air (2026-11-28): FX-4CR works (CAT, FT8); Xiegu X5105 with a Digirig works (CAT, FT8); FTX-1
  works with FT8 and the CW macros; SSB/CW logging works. README and guide radio tables updated.

## 1.1.24-beta
- **FX-4CR transmits.** The radio's USB sound chip (C-Media CM108) was left at -28 dB, the quiet end of its volume
  range: the USB audio driver read the chip's range wrong, so its "100 %" was not the maximum, and the radio's input
  level stayed at a few percent. RigDeck now reads every playback volume control's maximum from the chip itself and
  sets it there when the control is more than 1 dB below (logged). Found with the 1.1.23 USB report; setting the
  chip's maximum by hand gave Level 100 % on the radio. The workarounds of 1.1.18-1.1.22 (0 % / 0 dB / mixer
  tries) are gone; the USB report of the sound chip still goes in the log when it connects.
- **FX-4CR in Settings, Radio**: Kenwood CAT, its 115200 tried first. Setup notes in the user guide (Connecting
  your radio, FX-4CR): radio in DIG-U; Aux-Input-Level on the radio for Level 100 %, fine-tuned with RigDeck's TX
  level.

## 1.1.23-beta
- **Radio diagnostics** (Settings, under Console logs), kept in every build for bringing up new radios:
  - **Recent log**: the last 128 kB of the console, kept in memory even without a microSD card, to download.
  - **CAT trace**: around every transmission the log shows the CAT messages of the 3 s before it and everything
    sent and received from TX start (4 s) and after TX end (2 s); a button logs all CAT traffic for 2 minutes.
  - **TX start / end lines**: radio, PTT method, dial frequency, mode, data flag, sound chip.
  - **USB report**: every USB device with its configuration descriptor, and the radio sound chip's volume, mute and
    mixer controls (current, minimum, maximum, step). The sound chip's part also goes in the log when it connects.
  - **Lab**: send one CAT command to the radio and see the answer; read or set any of the sound chip's controls.

## 1.1.22-beta
- FX-4CR (no transmit audio, still being worked on): 1.1.21 showed the radio's sound chip mixes the USB audio with
  its mic monitor in a mixer unit before the volume control. RigDeck now reads that mixer's gains, sets the USB
  inputs to 0 dB and logs the before / after values, plus the mute state on the playback path.

## 1.1.21-beta
- FX-4CR (low transmit level, still being worked on): the direct 0 dB write of 1.1.20 found no volume control. It
  now follows the sound chip's whole playback path (also through mixer and selector units) and logs the chip's
  audio layout and what each volume control took.
- Kenwood TS-590 / TS-990 and the FX-4CR: RigDeck now also sends the data-mode command (DA1) after setting USB, as
  flrig's USB-D does. Being tested on the FX-4CR, which transmits with full audio from flrig (USB-D) but not yet
  from RigDeck. TS-2000 and TS-480 are left as before.

## 1.1.20-beta
- FX-4CR (low transmit level, still being worked on): 1.1.19 showed the radio's USB sound chip reports a wrong volume
  range (0 % read back -28.0 dB, 100 % -31.8 dB), so its normal 0 dB was refused. When the chip is still more than
  10 dB below 0 dB, RigDeck now writes 0 dB to it directly (standard USB Audio request) and keeps it if the chip reads
  back louder. The console log says what the chip took.

## 1.1.19-beta
- FX-4CR (low transmit level, still being worked on): 1.1.18 showed RigDeck sends full audio but the radio's USB
  sound chip sits at -31.8 dB when set to 100 %, and refuses 0 dB. When 100 % reads back that low, RigDeck now also
  tries 0 % (for a chip that reports its volume range upside down) and keeps the louder setting. The console log says
  which.

## 1.1.18-beta
- FX-4CR (low transmit level, still being worked on): the console log now shows the volume the radio's USB sound chip
  is at after RigDeck sets it to 100 %. If that is more than 10 dB below 0 dB, RigDeck asks the chip for 0 dB and logs
  the result. After each transmission it also logs how much audio went to the radio and how loud it was.

## 1.1.17-beta
- Kenwood TS-480 / TS-590 / TS-990 and the FX-4CR: PTT is now "TX1;" (data send) instead of "TX;". TS-2000 and
  Elecraft keep "TX;".
- **USB GPS receiver** (u-blox "G-Mouse" VK172 / VK-162 and other u-blox USB receivers, ESP32-P4 boards): plug it
  into the USB port (next to the radio: through a USB hub) and it sets the clock (Clock dot "gps-usb") and the APRS
  position once it has a fix. No setting needed. It goes ahead of the radio's GPS; a header module goes first.

## 1.1.16-beta
- Firmware 125 kB smaller again (1.1.15 pulled in a large number-formatting library for one log line).

## 1.1.15-beta
- **Packet / BBS over the air with a handheld (tested with QTerm on a BTECH UV-Pro):**
  - Packet TX delay (Settings, APRS; default 600 ms, was 300 ms): the first frame of each transmission was lost,
    so a lone UA never arrived and the station kept reconnecting.
  - The channel no longer counts as busy on noise with the squelch open (it stopped RigDeck from sending at all).
  - The link waits for an answer long enough for its own burst to go out (a 4-frame answer takes about 5 s at
    1200 baud), instead of polling every 4 s meanwhile.
  - The monitor shows when frames actually go on the air ("on the air: 3 packet frame(s), 1.9 s").
  - A station using the same call as RigDeck's own terminal gets the BBS's answers over the air.

## 1.1.14-beta
- Packet: a frame already waiting to go out is not queued a second time (while the channel was busy, repeated
  polls and answers piled up and then went out together).
- **BBS on the same RigDeck**: a program on RigDeck's own KISS port (QTerm, Winlink Express …) or RigDeck's own
  packet terminal can connect to that RigDeck's BBS. A radio cannot hear its own transmission, so those frames go
  straight to the BBS and back, not on the air (Enable TX not needed for that).
- **Clear the band activity list**: a Clear button on the web page (that browser's list), and on the touch screen
  hold the list for a second. New decodes keep coming.
- **Web page: transmit controls above the waterfall** (Enable TX, Halt, Tune, Manual / Auto CQ / Auto answer,
  TX Hz, slot), in one row, so they are in view without scrolling.
- **All stations page: compact station view** (Compact, on by default): smaller header, buttons and waterfall,
  shorter band list, no help lines, so a station fits in its tile. A station's page opened with ?compact=1 looks
  the same.
- Checks for new RigDeck releases once at start-up and then once a day (was every 6 hours).
- The "Update available" box no longer comes back after pressing Install (it reappeared while the update was
  downloading and being sent).

## 1.1.13-beta
- **Fewer internet requests, less memory pressure**: the check for new RigDeck releases ran about every 2 minutes
  instead of every 6 hours, and the K0DOG game check about every 8 minutes instead of daily (a long wait
  overflowed the timer arithmetic). Each check is an https request that briefly takes the board's scarcest memory;
  on IC705A that memory's low point crept from 113 kB to 77 kB over 4 hours.

## 1.1.12-beta
- **Waveshare ESP32-P4-NANO** (no screen) as a second board: the same RigDeck without the touch screen, for
  16 MB of flash, operated from the web page and the All stations page. The flasher page has a board choice; each
  board finds its releases in its own folder (the NANO in nano/) and installs only firmware for its own board
  (firmware name rigdeck / rigdeck-nano). release.ps1 builds both (-Board 7b or nano for one).

## 1.1.11-beta
- **Wi-Fi update no longer hangs part-way** (seen stuck at 22 %): a piece whose answer never comes is sent again
  after a time limit, the board gives up on a stalled piece after about 90 s instead of 10 minutes and asks for
  it again, and an update session survives such a pause.

## 1.1.10-beta
- **All stations page: status row.** One light per station at the top, checked every 10 seconds: green (radio
  connected, clock set), amber (answering, something to look at; hover for what), red (not answering), with the
  band and TX. Each station's title bar shows its firmware version. New /api/health on the board (open to other
  pages, read-only).
- The crash report is repeated once the clock is set, so it is also in the dated console log (lines from before
  the clock is known go to the undated console file).

## 1.1.9-beta
- **Crash report in the console log**: after a crash, the next start logs "last crash:" with what failed (the
  failed check with file and line, abort or exception address), so it shows in the console log downloaded from
  the web page, not only on the USB console.

## 1.1.8-beta
- **Smaller firmware**: the web pages are kept gzip-compressed in flash (index page 137 kB → 49 kB) and sent
  compressed; about 97 kB more room in the 3 MB slot used by USB installs.
- **APRS map only on the microSD card**: the outline map built into the firmware is gone (about 196 kB more
  room). The map (countries, states, lakes, US counties, highways; 3.5 MB) is fetched once onto the card: Get map
  on the APRS screen (RigDeck on a home network with internet), Get the map from the RigDeck site on the web
  page, Load a map file on the web page, or rigdeck-map.rdm copied into the RigDeck folder on the card. Until
  then the APRS screen shows rings and stations only.
- **Yaesu FTX-1 over USB**: the board could not reach the FTX-1's serial port and sound chip (full-speed chips
  behind the radio's high-speed USB hub). The radio USB port now runs at full speed (12 Mbit/s) with a patched copy
  of the USB host library (components/espressif__usb); setting usbFullSpeed=0 goes back to high speed.
  Unplugging or swapping radios while running reconnects without a restart.
- **Tune with the radio's tuner (Yaesu)**: Settings "Tune button (Yaesu)": Tune sends AC002 so the radio's
  own tuner or ATAS tunes, instead of a 10-second carrier.
- **Packet BBS** on the microSD card (Settings, APRS: Packet BBS on): a small mailbox on its own call-SSID
  (default the packet call with -1), up to 3 users at once over AX.25 connected mode, with the classic commands
  (L, LM, LB, R n, RM, S call, SB ALL, K n, I, J, B, ?). Personal mail and bulletins, kept one file per message
  in RigDeck/bbs. It answers only in APRS mode with Enable TX on. The Packet tab shows the BBS: who is connected,
  the messages, read, kill and post as the sysop.

## 1.1.7-beta
- **Packet radio** on the APRS modem (switch to APRS): a Packet tab with a connected-mode AX.25 2.0 terminal (BBS,
  nodes, keyboard to keyboard, digipeaters; window 4, retries, REJ, polling), unproto UI frames, a TNC-style
  monitor of every frame, and buttons to tune between the packet and APRS frequencies (beacons pause away from
  APRS). **KISS TNC over TCP** (port 8001) for Winlink Express, Pat, YAAC and other programs; their frames go out
  only with Enable TX on. Incoming connections are answered only with Enable TX on. Settings: packet call-SSID,
  packet frequency, incoming connections, KISS port. The demodulator now also passes the shortest control
  frames (17 bytes).
- **K0DOG**, the QSL-card dog game, in the CW trainer (button in Audiowide, opens /k0dog): copy the call, RST and
  band from a CW QSO between your operator and a station on the air, fill out the QSL card and the dog stamps it
  "PSE QSL" with its paw and sends it out the mail slot. Random dogs (mostly Shih Tzu and Maltese), random OM/YL
  operator, radio display with band, frequency and S-meter, four levels (Puppy to Contest), sniff hints,
  streaks, sounds (barks, stamp, mail slot) and optional voice. Stations sometimes send their own QSL back,
  signed by a cat or dog paw; they go in an album on the microSD card (/api/album). Calls from your log appear
  on the air. The game is not in the firmware: RigDeck downloads it from the site (docs/k0dog/) to the microSD
  card on the home network and serves it from there; no card, no K0DOG button. Also playable from the site
  (docs/k0dog.html).
  Start screen: the K0DOG club card (Dog Day Radio Amateur Radio Club); every 10th card sent, the club sends
  its own QSL card for the album.

## 1.1.6-beta
- **Update available** notice (light blue box) on the touch screen and the web page, with the running and the new
  version; Install on the web page, OK on the screen (not shown again for that release). The board looks at the
  RigDeck site every 6 hours on a home network; the page also looks itself. **Beta release notice** (Settings,
  Device) adds new Betas; on by default in Beta builds, off in Stable.
- **All stations in one window:** http://<any RigDeck>/multi shows up to 10 RigDecks side by side, each its own
  full web page in a frame (nothing lost). Add stations by address and name; columns, size, order, fill-the-window,
  open in a tab, an answering light. The list is kept in the browser and can be copied or bookmarked. Also as
  docs/multi.html to save and open from a computer. Link in Settings, Device.
  **Find stations:** RigDecks on the same home network find each other (a short UDP broadcast every 30 s,
  port 47731, with address, callsign, version and RigDeck name; /api/peers), so the page fills its list itself.
- New units name their hotspot RigDeck-XXXXXX (from the board's MAC address) instead of RigDeck, so two units
  never share a name. Units that already have settings keep their hotspot name.
- APRS position from the radio's own GPS: Icoms with GPS (IC-705, IC-9700, IC-905) are asked for their position
  over CI-V (command 23 00) every 30 seconds; beacons use it instead of the grid square's centre. The APRS
  screen and log say "position from the radio's GPS". Radios that do not answer are not asked again.

## 1.1.5-beta
- The RigDeck name (Settings) shows in gold on the touch screen, after the radio model at the top and in the APRS
  screen's title, so you can tell the units apart.
- APRS screen: **Get detailed map** / **Update map** button. RigDeck downloads the detailed map from the RigDeck
  site itself when it is on a home network with internet, and shows the progress under the map. The web page's
  button still works for a hotspot-only unit (the browser downloads it).
- Hotspot name: a note on the web page, touch screen and guide to give each unit its own hotspot name.
- Console log: why the board started (power on, software restart, crash ...) and each step of handing a new map
  to the touch screen.

## 1.1.4-beta
- **APRS on the touch screen:** APRS is now on the mode row. It opens an APRS screen with a map of the stations
  heard (country, state/province and Great Lakes outlines from Natural Earth, built in; range 25-1600 km), a
  station list, messages with an on-screen keyboard, station details, Enable TX / HALT TX / Beacon now.
- **Detailed APRS map:** Settings, APRS, "Get detailed map from GitHub": the browser downloads the map from the
  RigDeck site (Natural Earth 1:10m with US counties and highways, about 3.5 MB) and RigDeck stores it on the
  microSD card as RigDeck/map.rdm; "Remove detailed map" goes back to the built-in outlines. Counties and
  secondary roads show at 200 km range and closer, highways at 800 km and closer.
- APRS packets heard and sent are written to the microSD card, one file a day: RigDeck/aprs_YYYYMMDD.txt.
- APRS: pressing Beacon now again replaces the waiting position report instead of queueing another; a message's
  30-second retry wait starts when it has actually gone out.
- QMX / QMX+: RigDeck asks the radio for its firmware version (CAT VN;), shows it next to the model on the web
  page and writes it to the console log ("radio firmware: QMX 1_04_003").
- Settings, Device (touch screen and web page) lists the RigDeck version, the Wi-Fi chip firmware, the radio and
  its firmware.
- The last console lines before a restart now reach the microSD card.

## 1.1.3-beta
- Before a planned restart (update, Restart button) RigDeck closes the radio's serial port and switches its USB
  port off, so the radio sees the host leave cleanly.
- A USB device that does not start (QMX+ after a RigDeck restart) gets one USB port off/on; if it still fails, the
  screen and web page say "The radio on USB is not answering properly: switch the radio off and on".

## 1.1.2-beta
- Console log downloads are named RIGNAME-CALLSIGN-YYYYMMDD-HHMM-console.txt (the files on the card keep their
  names); before, the board's own file name won over the page's.
- A USB device that fails to start at power-up (seen with a QMX+) gets the USB port switched off and on, up to
  3 times, instead of staying dead until it is power cycled.

## 1.1.1-beta
- The console log now notes APRS packets heard and sent, beacons, messages and acks, mode changes, the CW
  trainer's radio sidetone (break-in asked off, confirmed, set back) and when a page starts listening.
- Copying the console log to the microSD card is now on by default in Beta versions (their version ends in
  "-beta") and off by default in Stable versions. A choice made in Settings, Device is kept either way.

## 1.1.0 (Beta)
- **CH340 / CH341 USB-serial** (VID 1A86): CAT for the FX-4CR (set it to TS-590S, 115200) and CH340 CAT or
  CI-V cables; 115200 is now among the CAT rates tried. Untested on hardware.
- **APRS** (web page, mode APRS): 1200 baud AFSK modem on the radio's FM audio, the radio set to FM with DATA
  on the APRS frequency (144.390 MHz by default). Stations heard with type, distance, direction, comment and
  path (plain, compressed and Mic-E positions); messages with acks (sent up to 3 times); packets heard and
  sent. Position beacons while TX is enabled, from a fixed position, a GPS (module or radio), or the grid.
  Settings, APRS: call-SSID, frequency, interval, symbol, comment, path, position, audio level.
- **CW trainer** (web page tab): character recognition with timing and adaptive practice (Koch or A-Z,
  characters added automatically), random groups, words (common, ham, own list), callsigns, QSO copy,
  sending practice (straight key or iambic paddles, decoded). Sound in the browser, or the radio's sidetone
  with break-in switched off over CAT and confirmed (Icom, Yaesu).
- **Listen**: the radio's receive audio in the browser (button next to the band buttons, with volume).
- RigDeck name in gold Audiowide at the top right of the web page.

## 1.0.3 (Beta)
- 60 m band button for FT8 (dial 5.357 MHz, USB-D), on the touch screen and the web page. No FT4 or FT-CW
  frequency on 60 m.

## 1.0.2 (Beta)
- Fixed: Save settings on the web page failed in 1.0.1 (the new priority list's tick boxes were sent as
  settings). Larger settings commands are accepted.

## 1.0.1 (Beta)
- RigDeck name (Settings, Station): shown at the top right of the web page and in the browser tab, and used in
  download names: NAME-CALLSIGN-YYYYMMDD-HHMM-current.adi, -archive.adi, -console.txt.
- Do-not-work list (Settings, Choosing stations): listed stations are never called or answered, in any
  mode; W1ABC also covers W1ABC/P and VE3/W1ABC, XX9* a whole prefix. Their decodes are greyed out.
- Answer priority (off by default): when several stations call you or call CQ, pick by your order of
  POTA/WWFF, SOTA, DX (distance from the grid), special event (1x1 calls), weakest, strongest.
- Auto hunt answers CQ SOTA once per day, band and mode, like CQ POTA and CQ WWFF.
- The web page has an icon (browser tab, phone home screen).
- Settings export / import (web page, Settings, Device): a text file without passwords, named after the
  RigDeck; on import every change is listed and can be ticked off first (this unit's own items start unticked).

## 1.0.0 (2026-11-23) — first stable release
Highlights since the first public builds:
- FT8, FT4, FT-CW and PSK31; Auto CQ, Auto hunt, POTA mode ("Next QSO"), directed CQ, POTA/WWFF once per day.
- Radios: IC-7100, IC-705 (on the air), more Icom, Yaesu FTDX10 family, Kenwood/Elecraft (KX2/KX3/K3), QMX,
  No CAT sound cards (SignaLink) with RTS/DTR/VOX PTT (Digirig).
- Logging: per-station ADIF logs on the microSD card, Log4OM / UDP forwarding, editable logbook.
- Web page: everything the touch screen does, floating TX traffic light, TX watchdog (a visible control page is the
  operator present), dead man's switch (internet lost → finish the QSO and stop).
- Firmware updates over Wi-Fi (Stable / Beta, or a file), sent in CRC-checked pieces, with automatic rollback.
- Start-up screen with the station's callsign in gold, "RigDeck by AC9HP".
- Memory: LVGL and large allocations in PSRAM; internal RAM headroom ~190 kB.
- TX level remembered per radio; TX offset and even/odd remembered over a restart; DHCP host name from the hotspot
  name; callsign keyboard on the touch screen.

Known issues: see README → Status.
