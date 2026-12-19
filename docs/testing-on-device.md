# First hardware test — checklist

Everything here was only verified on the host (unit tests, rendered
screenshots, firmware build). This checklist is the first contact with a
real Cheap Yellow Display running the touch GUI. Work top to bottom; note
the result of each step (✔ / ✖ + what you saw) for the report at the end.

Setup: build and flash as in [flashing.md](flashing.md), keep the serial
monitor open (`pio device monitor -e cyd`). `config::kSerialLogView` is on
by default, so each screen update is logged. Compare the screens with
[docs/screens/320x240/](screens/README.md).

The CYD has no battery: it runs in mains mode (always on, refresh every
30 s, display off in the quiet hours). The sleep/wake rules are only
reachable with "Netzbetrieb" switched off (step 24).

## A. Demo firmware (no Wi-Fi needed)

Flash `pio run -e cyd_demo -t upload` first: it checks display, colours,
touch and speaker without any configuration.

1. **Image and orientation.** After the reset the connection screen
   (WLAN ✔ "Demo", Server, API-Schlüssel, Daten) flashes by, then the
   Übersicht with three printers. Landscape, navigation rail on the left,
   text sharp and not mirrored.
2. **Colours.** Compare with
   [03_overview.png](screens/320x240/03_overview.png): dark background,
   **blue** "Druckt" badge and progress ring, **green** rail icon of the
   active page and ✔ marks. Red/blue swapped → add
   `-D TFT_RGB_ORDER=TFT_RGB` to the `cyd` env; inverted colours →
   `-D TFT_INVERSION_ON`; report which one was needed.
3. **Touch accuracy.** Tap each rail item (Übersicht, Drucker,
   Warteschlange, Heute, Einstellungen) and the refresh button at the top
   right: each hits on the first try. If taps land noticeably off, run
   step 15 (calibration) now and note how far off it was.
4. **Swipes and scrolling.**
   - Swipe left/right: the pages follow the finger in the rail order; a
     swipe never also taps a card underneath.
   - Swipe up/down on Drucker: the page scrolls with momentum to the
     temperatures, AMS swatches (Demo P1S one AMS, Demo A1 an AMS lite with
     an empty slot, Demo X1C only the external spool) and the camera
     button.
   - Tap a card on Übersicht: the Drucker page of that printer opens; the
     printer chips at the top switch between printers.
   - Warteschlange: "Als nächstes" on the first job. Heute: three prints
     (fertig / fehlgeschlagen / abgebrochen).
5. **Smoothness.** Note whether page swipes and scrolling look fluid or
   stutter / tear (one 320x30 band per flush over 40 MHz SPI). A rough
   impression ("fluid", "jerky while scrolling the printer page") is
   enough.
6. **Alerts and speaker.** Tap the refresh button repeatedly (each refresh
   is one story step; the story also advances every 30 s by itself).
   Within six steps: A1 paused (problem beep: 3 short), A1 HMS error, P1S
   "finishes in 4 min" (one short beep), P1S finished (rising two-tone), A1
   failed. Each shows the alert modal: **any touch silences the beep**, only
   the big "OK" (or "Alle bestätigen") acknowledges it. An unacknowledged
   problem/finish alert repeats its beep every 10 s for up to 2 min.
   During quiet hours (22:00–07:00 local) alerts do not beep. The demo
   clock starts at 11:00 local time after a power-on.
7. **Camera button.** On a printer page: "Lade Kamerabild …", then "Keine Kamera
   verfügbar" (the demo has none; log `[camera] HttpStatus http=404`); a tap
   closes it.

## B. Real firmware

Create `include/secrets.h` (see flashing.md) and flash `pio run -e cyd -t upload`.

8. **Connection screen.** After a reset: WLAN ✔ (SSID · dBm), Server ✔,
   API-Schlüssel ✔, Daten ✔, then the start page. Try one failure each if
   convenient — each stays on screen with a reason; "Erneut" retries,
   "Weiter" shows the last data marked stale:
   - wrong Wi-Fi password → "WLAN-Passwort falsch" (or "WLAN nicht
     gefunden" / timeout — note which one);
   - Bambuddy stopped → "Server nicht erreichbar";
   - wrong API key → "Schlüssel abgelehnt".
9. **Each page against Bambuddy's web UI:** printer state, progress,
   remaining time / ETA, layer, temperatures, HMS errors, AMS colours and
   remaining amounts, queue order, Heute. Times are local (CET/CEST).
10. **Stale marker.** Stop Bambuddy for a few minutes: the status bar turns
    amber "veraltet · Stand hh:mm" — never the old data as
    "aktualisiert". Start Bambuddy again: the next refresh shows
    "aktualisiert hh:mm".
11. **Camera.** On a printer with a camera: the snapshot appears within a
    few seconds, streamed in from top to bottom; note the time and whether
    the picture is correct. It closes on a tap or by itself.
12. **Info page.** Einstellungen → Info: firmware, IP-Adresse, WLAN (SSID,
    dBm), Server, Laufzeit, **Freier Speicher**, Abfragen, WLAN-Fehler,
    Zeit-Sync-Fehler, Starts, Watchdog, "Einstellungen: gespeichert"
    (report "Flash-Fehler"). Note the free heap now and again after step 23.
13. **Real alerts** (if a print is running): the pre-finish alert about 5
    min before the ETA, the finish alert at the end. Note how far off the
    real end it was.

## C. Touch and settings

14. **Settings controls.** Einstellungen → each sub page. Switches flip
    with one tap; the brightness slider follows the finger; the dropdowns
    (Startseite, Display aus, Vorwarnung, Abfrage, Am Netz) open, scroll and
    select with a finger; Ruhezeiten → Beginn/Ende opens the time roller,
    which can be turned and confirmed with "OK". Swipe right on a sub page
    goes back. Note any control that is hard to hit on the resistive panel.
15. **Touch calibration.** Anzeige → "Touch kalibrieren": tap the four
    crosshairs; the row shows "kalibriert". Taps in the rail corners now
    hit reliably. Deliberately tap far off once: "Ungenau – bitte noch
    einmal.". "Abbrechen" keeps the old calibration.
16. **Settings survive.** Change the poll interval and calibrate, wait 5 s,
    unplug USB and plug it in again: both are kept. Reflash with
    `pio run -e cyd -t upload`: still kept.
17. **Factory reset.** Werkseinstellungen → "Zurücksetzen?" →
    "Zurücksetzen": defaults restored, the touch calibration too (row shows
    "Standard").
18. **Brightness.** Helligkeit 10 % … 90 %: the backlight dims without
    flicker or whine; 100 % is full. "Automatisch" on: cover the LDR (on the front
    of the board) → dims within a few seconds; a lamp → brighter.
19. **Rotation.** "Display drehen" (um 180°): picture upside down, taps
    and swipe directions follow the picture.
20. **Alert switches.** Alarme: switch "Pausiert" off, pause a print: no
    alert, no beep. "Töne" off: alerts show silently.

## D. Mains operation

21. **Display timeout and wake.** With "Display aus" at 30 s, leave the
    device alone: the backlight goes off (`[view] display off`), refreshes
    continue in the log. Touch it: the display comes on and that touch
    does nothing else (no tap on what is underneath), even if the finger
    slides.
22. **Quiet hours** (Ruhezeiten, e.g. set Beginn/Ende to the next
    minutes): the display goes off at the start; polls continue; a touch
    switches it on for the display timeout; an alert switches it on without
    a beep; at the end the display comes back on by itself.
23. **Long run.** Leave it on overnight with page changes and a few camera
    snapshots in between: no `wake=Watchdog` in the log, Info → Watchdog
    still 0, "Freier Speicher" not steadily falling, still polling in the
    morning.
24. **Optional: battery rules.** Einstellungen → Aktualisierung →
    "Netzbetrieb" off: after the display timeout the device goes into deep
    sleep; a touch wakes it (connection screen, then the last page), and it
    wakes by itself at the poll interval (`wake=Timer` in the boot line).
    Switch "Netzbetrieb" on again afterwards.

## E. Firmware update

25. Publish a newer build as in [cyd.md](cyd.md#firmware-update), then
    Einstellungen → Firmware-Update: "Version … verfügbar", "Installieren",
    download percentage, restart; Info shows the new version.

## What to report back

- Steps 1–25: ✔ / ✖ with a sentence each; photos of any wrong-looking
  screen (next to the matching PNG in `docs/screens/320x240/`).
- Colour flags needed (step 2); touch accuracy before and after
  calibration (steps 3, 15).
- Smoothness impression (step 5) and controls that are hard to use
  (step 14).
- Camera time (step 11); free heap at start and after the long run
  (steps 12, 23).
- Serial log excerpt of anything unexpected (resets, `wake=Watchdog`,
  `INVALID`).
