# GUI screenshots

Rendered by the real LVGL GUI from the Bambuddy 1.4.0 fixtures
(`test/fixtures/`) in each GUI size:

- [`800x480/`](800x480/) — size Normal (CrowPanel Advance 5")
- [`800x480-compact/`](800x480-compact/) — size Kompakt
  (CrowPanel Advance 7", 133 dpi)
- [`800x480-large/`](800x480-large/) — size Groß

The size is the setting Einstellungen → Anzeige →
Anzeigegröße; the board's default comes from `POCKET_UI_DENSITY`
(src/ui/theme.h).

Regenerate with

```sh
cmake -S test -B build/test && cmake --build build/test -j --target test_gui
build/test/test_gui
```

(`test_render_all_screens` in `test/test_gui/test_main.cpp`; the list is
`shots()` there). Do not edit the PNGs by hand. When a shot is added or
renamed, update the table below.

| Name | Description | 800x480 (Normal) | Kompakt | Groß |
|---|---|---|---|---|
| `01_connect_progress` | Verbindung: WLAN ok, checking the server | [png](800x480/01_connect_progress.png) | [png](800x480-compact/01_connect_progress.png) | [png](800x480-large/01_connect_progress.png) |
| `02_connect_key_rejected` | Verbindung failed: API key rejected, "Erneut" / "Weiter" | [png](800x480/02_connect_key_rejected.png) | [png](800x480-compact/02_connect_key_rejected.png) | [png](800x480-large/02_connect_key_rejected.png) |
| `03_overview` | Übersicht: two printers with progress bar, remaining time and ETA | [png](800x480/03_overview.png) | [png](800x480-compact/03_overview.png) | [png](800x480-large/03_overview.png) |
| `04_overview_four_alert` | Übersicht: four printers (failed, offline), banner "3 neue Meldungen", bell with count | [png](800x480/04_overview_four_alert.png) | [png](800x480-compact/04_overview_four_alert.png) | [png](800x480-large/04_overview_four_alert.png) |
| `05_overview_stale` | Übersicht with stale data: amber "veraltet · Stand 14:02 · offline" | [png](800x480/05_overview_stale.png) | [png](800x480-compact/05_overview_stale.png) | [png](800x480-large/05_overview_stale.png) |
| `06_overview_no_data` | Übersicht before the first successful poll ("Noch keine Daten") | [png](800x480/06_overview_no_data.png) | [png](800x480-compact/06_overview_no_data.png) | [png](800x480-large/06_overview_no_data.png) |
| `07_printer_running` | Drucker: running print, printer chips, progress ring, times, layer | [png](800x480/07_printer_running.png) | [png](800x480-compact/07_printer_running.png) | [png](800x480-large/07_printer_running.png) |
| `07b_printer_running_scrolled` | Drucker scrolled down (the printer chips stay): temperatures (current → target), AMS swatches | [png](800x480/07b_printer_running_scrolled.png) | [png](800x480-compact/07b_printer_running_scrolled.png) | [png](800x480-large/07b_printer_running_scrolled.png) |
| `08_printer_pause` | Drucker: second printer, paused | [png](800x480/08_printer_pause.png) | [png](800x480-compact/08_printer_pause.png) | [png](800x480-large/08_printer_pause.png) |
| `09_printer_hms` | Drucker scrolled to "MELDUNGEN DES DRUCKERS": several HMS errors | [png](800x480/09_printer_hms.png) | [png](800x480-compact/09_printer_hms.png) | [png](800x480-large/09_printer_hms.png) |
| `10_printer_finish` | Drucker: print finished, door open | [png](800x480/10_printer_finish.png) | [png](800x480-compact/10_printer_finish.png) | [png](800x480-large/10_printer_finish.png) |
| `11_printer_offline` | Drucker: printer not connected to Bambuddy | [png](800x480/11_printer_offline.png) | [png](800x480-compact/11_printer_offline.png) | [png](800x480-large/11_printer_offline.png) |
| `12_queue` | Warteschlange: pending jobs, "Als nächstes" highlighted, waiting reasons | [png](800x480/12_queue.png) | [png](800x480-compact/12_queue.png) | [png](800x480-large/12_queue.png) |
| `13_queue_empty` | Warteschlange empty ("Warteschlange leer") | [png](800x480/13_queue_empty.png) | [png](800x480-compact/13_queue_empty.png) | [png](800x480-large/13_queue_empty.png) |
| `14_today` | Heute: prints that ended today with result, duration and end time | [png](800x480/14_today.png) | [png](800x480-compact/14_today.png) | [png](800x480-large/14_today.png) |
| `15_today_empty` | Heute: nothing printed yet ("Heute noch nichts gedruckt") | [png](800x480/15_today_empty.png) | [png](800x480-compact/15_today_empty.png) | [png](800x480-large/15_today_empty.png) |
| `16_alert_failed` | Alert modal: "Druck fehlgeschlagen" with the big "OK" button | [png](800x480/16_alert_failed.png) | [png](800x480-compact/16_alert_failed.png) | [png](800x480-large/16_alert_failed.png) |
| `17_alert_finished_more` | Alert modal: "Druck fertig", "+ 3 weitere Meldungen", button "Alle bestätigen" | [png](800x480/17_alert_finished_more.png) | [png](800x480-compact/17_alert_finished_more.png) | [png](800x480-large/17_alert_finished_more.png) |
| `18_settings` | Einstellungen: grouped list of the sub pages (Netzwerk and Bambuddy on top) | [png](800x480/18_settings.png) | [png](800x480-compact/18_settings.png) | [png](800x480-large/18_settings.png) |
| `19_settings_display` | Anzeige: brightness slider, "Display drehen", Anzeigegröße (800x480), Startseite, Display aus, "Touch kalibrieren" | [png](800x480/19_settings_display.png) | [png](800x480-compact/19_settings_display.png) | [png](800x480-large/19_settings_display.png) |
| `20_settings_startpage_dropdown` | Anzeige with the "Startseite" dropdown open | [png](800x480/20_settings_startpage_dropdown.png) | [png](800x480-compact/20_settings_startpage_dropdown.png) | [png](800x480-large/20_settings_startpage_dropdown.png) |
| `21_settings_alerts` | Alarme: beep switches, tone output (Summer) with Testton, one switch per alert type | [png](800x480/21_settings_alerts.png) | [png](800x480-compact/21_settings_alerts.png) | [png](800x480-large/21_settings_alerts.png) |
| `21b_settings_alerts_speaker` | Alarme with the speaker chosen: Lautstärke slider | [png](800x480/21b_settings_alerts_speaker.png) | [png](800x480-compact/21b_settings_alerts_speaker.png) | [png](800x480-large/21b_settings_alerts_speaker.png) |
| `22_settings_quiet_picker` | Ruhezeiten: time roller for "Beginn" | [png](800x480/22_settings_quiet_picker.png) | [png](800x480-compact/22_settings_quiet_picker.png) | [png](800x480-large/22_settings_quiet_picker.png) |
| `23_settings_refresh` | Aktualisierung: poll interval, Netzbetrieb and its refresh | [png](800x480/23_settings_refresh.png) | [png](800x480-compact/23_settings_refresh.png) | [png](800x480-large/23_settings_refresh.png) |
| `24_settings_alert_log` | Meldungen: alert log, newest first, "Alle bestätigen" | [png](800x480/24_settings_alert_log.png) | [png](800x480-compact/24_settings_alert_log.png) | [png](800x480-large/24_settings_alert_log.png) |
| `25_update_available` | Firmware-Update: version 0.4.0 available, "Installieren" | [png](800x480/25_update_available.png) | [png](800x480-compact/25_update_available.png) | [png](800x480-large/25_update_available.png) |
| `26_update_downloading` | Firmware-Update: download at 42 % | [png](800x480/26_update_downloading.png) | [png](800x480-compact/26_update_downloading.png) | [png](800x480-large/26_update_downloading.png) |
| `27_info` | Info: firmware, IP, WLAN, server, uptime, free heap, counters | [png](800x480/27_info.png) | [png](800x480-compact/27_info.png) | [png](800x480-large/27_info.png) |
| `28_factory_reset` | Werkseinstellungen: confirmation dialog "Zurücksetzen?" | [png](800x480/28_factory_reset.png) | [png](800x480-compact/28_factory_reset.png) | [png](800x480-large/28_factory_reset.png) |
| `29_touch_calibration` | Touch kalibrieren: first of four crosshairs | [png](800x480/29_touch_calibration.png) | [png](800x480-compact/29_touch_calibration.png) | [png](800x480-large/29_touch_calibration.png) |
| `30_camera_loading` | Kamera: snapshot being fetched | [png](800x480/30_camera_loading.png) | [png](800x480-compact/30_camera_loading.png) | [png](800x480-large/30_camera_loading.png) |
| `31_camera_snapshot` | Kamera: 1280x720 test JPEG decoded onto the panel | [png](800x480/31_camera_snapshot.png) | [png](800x480-compact/31_camera_snapshot.png) | [png](800x480-large/31_camera_snapshot.png) |
| `32_camera_error` | Kamera: Bambuddy has no camera for the printer ("Keine Kamera verfügbar") | [png](800x480/32_camera_error.png) | [png](800x480-compact/32_camera_error.png) | [png](800x480-large/32_camera_error.png) |
| `40_setup_wifi_scan` | Setup wizard, step 1: Wi-Fi scan list (signal colour, lock, WPA-Enterprise not supported), "Anderes Netzwerk …" | [png](800x480/40_setup_wifi_scan.png) | [png](800x480-compact/40_setup_wifi_scan.png) | [png](800x480-large/40_setup_wifi_scan.png) |
| `41_setup_password_hidden` | Keyboard: Wi-Fi password, hidden (dots), eye button, hint | [png](800x480/41_setup_password_hidden.png) | [png](800x480-compact/41_setup_password_hidden.png) | [png](800x480-large/41_setup_password_hidden.png) |
| `42_setup_password_shown` | Keyboard: the same password shown in clear text | [png](800x480/42_setup_password_shown.png) | [png](800x480-compact/42_setup_password_shown.png) | [png](800x480-large/42_setup_password_shown.png) |
| `43_setup_server` | Setup wizard, step 2: Bambuddy server URL | [png](800x480/43_setup_server.png) | [png](800x480-compact/43_setup_server.png) | [png](800x480-large/43_setup_server.png) |
| `44_setup_api_key` | Setup wizard, step 3: API key, masked | [png](800x480/44_setup_api_key.png) | [png](800x480-compact/44_setup_api_key.png) | [png](800x480-large/44_setup_api_key.png) |
| `45_setup_test_running` | Setup wizard, step 4: test running (Wi-Fi ✔, server being checked) | [png](800x480/45_setup_test_running.png) | [png](800x480-compact/45_setup_test_running.png) | [png](800x480-large/45_setup_test_running.png) |
| `46_setup_test_ok` | Setup wizard, step 4: all ✔, "Fertig" | [png](800x480/46_setup_test_ok.png) | [png](800x480-compact/46_setup_test_ok.png) | [png](800x480-large/46_setup_test_ok.png) |
| `47_setup_test_key_rejected` | Setup wizard, step 4: API key ✖ (HTTP 401), "Später" / "Ändern" / "Erneut testen" | [png](800x480/47_setup_test_key_rejected.png) | [png](800x480-compact/47_setup_test_key_rejected.png) | [png](800x480-large/47_setup_test_key_rejected.png) |
| `48_keyboard_letters` | Keyboard: QWERTZ lower case with umlauts, server URL | [png](800x480/48_keyboard_letters.png) | [png](800x480-compact/48_keyboard_letters.png) | [png](800x480-large/48_keyboard_letters.png) |
| `49_keyboard_shift` | Keyboard: shift held (upper case, Ä Ö Ü) | [png](800x480/49_keyboard_shift.png) | [png](800x480-compact/49_keyboard_shift.png) | [png](800x480-large/49_keyboard_shift.png) |
| `50_keyboard_symbols` | Keyboard: symbols layer, password shown | [png](800x480/50_keyboard_symbols.png) | [png](800x480-compact/50_keyboard_symbols.png) | [png](800x480-large/50_keyboard_symbols.png) |
| `51_keyboard_error` | Keyboard: rejected value ("Mindestens 8 Zeichen") | [png](800x480/51_keyboard_error.png) | [png](800x480-compact/51_keyboard_error.png) | [png](800x480-large/51_keyboard_error.png) |
| `52_settings_network` | Einstellungen → Netzwerk: WLAN, Passwort (masked), Verbindung testen, Zeitzone, NTP | [png](800x480/52_settings_network.png) | [png](800x480-compact/52_settings_network.png) | [png](800x480-large/52_settings_network.png) |
| `52b_settings_network_scrolled` | Netzwerk with another time zone: name, UTC offset stepper, EU DST switch | [png](800x480/52b_settings_network_scrolled.png) | [png](800x480-compact/52b_settings_network_scrolled.png) | [png](800x480-large/52b_settings_network_scrolled.png) |
| `53_settings_wifi_pick` | Einstellungen → Netzwerk → WLAN wählen: the scan list | [png](800x480/53_settings_wifi_pick.png) | [png](800x480-compact/53_settings_wifi_pick.png) | [png](800x480-large/53_settings_wifi_pick.png) |
| `54_settings_bambuddy_test` | Einstellungen → Bambuddy: URL, API key (masked), test result (server ✖), Abfrage | [png](800x480/54_settings_bambuddy_test.png) | [png](800x480-compact/54_settings_bambuddy_test.png) | [png](800x480-large/54_settings_bambuddy_test.png) |
| `55_phone_setup` | "Am Handy eingeben" (setup wizard, API key): address as text and QR code, PIN, time left | [png](800x480/55_phone_setup.png) | [png](800x480-compact/55_phone_setup.png) | [png](800x480-large/55_phone_setup.png) |
| `56_phone_setup_no_wifi` | "Am Handy eingeben" without Wi-Fi: what to do first | [png](800x480/56_phone_setup_no_wifi.png) | [png](800x480-compact/56_phone_setup_no_wifi.png) | [png](800x480-large/56_phone_setup_no_wifi.png) |

## Examples

Setup wizard and keyboard (Kompakt, the 7"):

![40_setup_wifi_scan Kompakt](800x480-compact/40_setup_wifi_scan.png)
![41_setup_password_hidden Kompakt](800x480-compact/41_setup_password_hidden.png)
![47_setup_test_key_rejected Kompakt](800x480-compact/47_setup_test_key_rejected.png)

![07_printer_running 800x480](800x480/07_printer_running.png)
![07_printer_running 800x480 Kompakt](800x480-compact/07_printer_running.png)
