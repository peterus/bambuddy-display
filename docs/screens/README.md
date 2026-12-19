# GUI screenshots

Rendered by the real LVGL GUI from the Bambuddy 1.4.0 fixtures
(`test/fixtures/`) at both resolutions:

- [`320x240/`](320x240/) — compact layout (no supported board any more;
  to be removed)
- [`800x480/`](800x480/) — wide layout, size Normal (CrowPanel Advance 5")
- [`800x480-compact/`](800x480-compact/) — wide layout, size Kompakt
  (CrowPanel Advance 7", 133 dpi)
- [`800x480-large/`](800x480-large/) — wide layout, size Groß

The size of the wide layout is the setting Einstellungen → Anzeige →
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

| Name | Description | 320x240 | 800x480 | Kompakt | Groß |
|---|---|---|---|---|---|
| `01_connect_progress` | Verbindung: WLAN ok, checking the server | [png](320x240/01_connect_progress.png) | [png](800x480/01_connect_progress.png) | [png](800x480-compact/01_connect_progress.png) | [png](800x480-large/01_connect_progress.png) |
| `02_connect_key_rejected` | Verbindung failed: API key rejected, "Erneut" / "Weiter" | [png](320x240/02_connect_key_rejected.png) | [png](800x480/02_connect_key_rejected.png) | [png](800x480-compact/02_connect_key_rejected.png) | [png](800x480-large/02_connect_key_rejected.png) |
| `03_overview` | Übersicht: two printers with progress ring, remaining time and ETA | [png](320x240/03_overview.png) | [png](800x480/03_overview.png) | [png](800x480-compact/03_overview.png) | [png](800x480-large/03_overview.png) |
| `04_overview_four_alert` | Übersicht: four printers (failed, offline), banner "3 neue Meldungen", bell with count | [png](320x240/04_overview_four_alert.png) | [png](800x480/04_overview_four_alert.png) | [png](800x480-compact/04_overview_four_alert.png) | [png](800x480-large/04_overview_four_alert.png) |
| `05_overview_stale` | Übersicht with stale data: amber "veraltet · Stand 14:02 · offline" | [png](320x240/05_overview_stale.png) | [png](800x480/05_overview_stale.png) | [png](800x480-compact/05_overview_stale.png) | [png](800x480-large/05_overview_stale.png) |
| `06_overview_no_data` | Übersicht before the first successful poll ("Noch keine Daten") | [png](320x240/06_overview_no_data.png) | [png](800x480/06_overview_no_data.png) | [png](800x480-compact/06_overview_no_data.png) | [png](800x480-large/06_overview_no_data.png) |
| `07_printer_running` | Drucker: running print, printer chips, progress ring, times, layer | [png](320x240/07_printer_running.png) | [png](800x480/07_printer_running.png) | [png](800x480-compact/07_printer_running.png) | [png](800x480-large/07_printer_running.png) |
| `07b_printer_running_scrolled` | Drucker scrolled down: temperatures (current → target), AMS swatches | [png](320x240/07b_printer_running_scrolled.png) | [png](800x480/07b_printer_running_scrolled.png) | [png](800x480-compact/07b_printer_running_scrolled.png) | [png](800x480-large/07b_printer_running_scrolled.png) |
| `08_printer_pause` | Drucker: second printer, paused | [png](320x240/08_printer_pause.png) | [png](800x480/08_printer_pause.png) | [png](800x480-compact/08_printer_pause.png) | [png](800x480-large/08_printer_pause.png) |
| `09_printer_hms` | Drucker scrolled to "MELDUNGEN DES DRUCKERS": several HMS errors | [png](320x240/09_printer_hms.png) | [png](800x480/09_printer_hms.png) | [png](800x480-compact/09_printer_hms.png) | [png](800x480-large/09_printer_hms.png) |
| `10_printer_finish` | Drucker: print finished, door open | [png](320x240/10_printer_finish.png) | [png](800x480/10_printer_finish.png) | [png](800x480-compact/10_printer_finish.png) | [png](800x480-large/10_printer_finish.png) |
| `11_printer_offline` | Drucker: printer not connected to Bambuddy | [png](320x240/11_printer_offline.png) | [png](800x480/11_printer_offline.png) | [png](800x480-compact/11_printer_offline.png) | [png](800x480-large/11_printer_offline.png) |
| `12_queue` | Warteschlange: pending jobs, "Als nächstes" highlighted, waiting reasons | [png](320x240/12_queue.png) | [png](800x480/12_queue.png) | [png](800x480-compact/12_queue.png) | [png](800x480-large/12_queue.png) |
| `13_queue_empty` | Warteschlange empty ("Warteschlange leer") | [png](320x240/13_queue_empty.png) | [png](800x480/13_queue_empty.png) | [png](800x480-compact/13_queue_empty.png) | [png](800x480-large/13_queue_empty.png) |
| `14_today` | Heute: prints that ended today with result, duration and end time | [png](320x240/14_today.png) | [png](800x480/14_today.png) | [png](800x480-compact/14_today.png) | [png](800x480-large/14_today.png) |
| `15_today_empty` | Heute: nothing printed yet ("Heute noch nichts gedruckt") | [png](320x240/15_today_empty.png) | [png](800x480/15_today_empty.png) | [png](800x480-compact/15_today_empty.png) | [png](800x480-large/15_today_empty.png) |
| `16_alert_failed` | Alert modal: "Druck fehlgeschlagen" with the big "OK" button | [png](320x240/16_alert_failed.png) | [png](800x480/16_alert_failed.png) | [png](800x480-compact/16_alert_failed.png) | [png](800x480-large/16_alert_failed.png) |
| `17_alert_finished_more` | Alert modal: "Druck fertig", "+ 3 weitere Meldungen", button "Alle bestätigen" | [png](320x240/17_alert_finished_more.png) | [png](800x480/17_alert_finished_more.png) | [png](800x480-compact/17_alert_finished_more.png) | [png](800x480-large/17_alert_finished_more.png) |
| `18_settings` | Einstellungen: grouped list of the sub pages | [png](320x240/18_settings.png) | [png](800x480/18_settings.png) | [png](800x480-compact/18_settings.png) | [png](800x480-large/18_settings.png) |
| `19_settings_display` | Anzeige: brightness slider, "Display drehen", Anzeigegröße (800x480), Startseite, Display aus, "Touch kalibrieren" | [png](320x240/19_settings_display.png) | [png](800x480/19_settings_display.png) | [png](800x480-compact/19_settings_display.png) | [png](800x480-large/19_settings_display.png) |
| `20_settings_startpage_dropdown` | Anzeige with the "Startseite" dropdown open | [png](320x240/20_settings_startpage_dropdown.png) | [png](800x480/20_settings_startpage_dropdown.png) | [png](800x480-compact/20_settings_startpage_dropdown.png) | [png](800x480-large/20_settings_startpage_dropdown.png) |
| `21_settings_alerts` | Alarme: beep switches and one switch per alert type | [png](320x240/21_settings_alerts.png) | [png](800x480/21_settings_alerts.png) | [png](800x480-compact/21_settings_alerts.png) | [png](800x480-large/21_settings_alerts.png) |
| `22_settings_quiet_picker` | Ruhezeiten: time roller for "Beginn" | [png](320x240/22_settings_quiet_picker.png) | [png](800x480/22_settings_quiet_picker.png) | [png](800x480-compact/22_settings_quiet_picker.png) | [png](800x480-large/22_settings_quiet_picker.png) |
| `23_settings_refresh` | Aktualisierung: poll interval, Netzbetrieb and its refresh | [png](320x240/23_settings_refresh.png) | [png](800x480/23_settings_refresh.png) | [png](800x480-compact/23_settings_refresh.png) | [png](800x480-large/23_settings_refresh.png) |
| `24_settings_alert_log` | Meldungen: alert log, newest first, "Alle bestätigen" | [png](320x240/24_settings_alert_log.png) | [png](800x480/24_settings_alert_log.png) | [png](800x480-compact/24_settings_alert_log.png) | [png](800x480-large/24_settings_alert_log.png) |
| `25_update_available` | Firmware-Update: version 0.4.0 available, "Installieren" | [png](320x240/25_update_available.png) | [png](800x480/25_update_available.png) | [png](800x480-compact/25_update_available.png) | [png](800x480-large/25_update_available.png) |
| `26_update_downloading` | Firmware-Update: download at 42 % | [png](320x240/26_update_downloading.png) | [png](800x480/26_update_downloading.png) | [png](800x480-compact/26_update_downloading.png) | [png](800x480-large/26_update_downloading.png) |
| `27_info` | Info: firmware, IP, WLAN, server, uptime, free heap, counters | [png](320x240/27_info.png) | [png](800x480/27_info.png) | [png](800x480-compact/27_info.png) | [png](800x480-large/27_info.png) |
| `28_factory_reset` | Werkseinstellungen: confirmation dialog "Zurücksetzen?" | [png](320x240/28_factory_reset.png) | [png](800x480/28_factory_reset.png) | [png](800x480-compact/28_factory_reset.png) | [png](800x480-large/28_factory_reset.png) |
| `29_touch_calibration` | Touch kalibrieren: first of four crosshairs | [png](320x240/29_touch_calibration.png) | [png](800x480/29_touch_calibration.png) | [png](800x480-compact/29_touch_calibration.png) | [png](800x480-large/29_touch_calibration.png) |
| `30_camera_loading` | Kamera: snapshot being fetched | [png](320x240/30_camera_loading.png) | [png](800x480/30_camera_loading.png) | [png](800x480-compact/30_camera_loading.png) | [png](800x480-large/30_camera_loading.png) |
| `31_camera_snapshot` | Kamera: 1280x720 test JPEG decoded onto the panel | [png](320x240/31_camera_snapshot.png) | [png](800x480/31_camera_snapshot.png) | [png](800x480-compact/31_camera_snapshot.png) | [png](800x480-large/31_camera_snapshot.png) |
| `32_camera_error` | Kamera: Bambuddy has no camera for the printer ("Keine Kamera verfügbar") | [png](320x240/32_camera_error.png) | [png](800x480/32_camera_error.png) | [png](800x480-compact/32_camera_error.png) | [png](800x480-large/32_camera_error.png) |

## Examples

![03_overview 320x240](320x240/03_overview.png)
![16_alert_failed 320x240](320x240/16_alert_failed.png)

![07_printer_running 800x480](800x480/07_printer_running.png)
![07_printer_running 800x480 Kompakt](800x480-compact/07_printer_running.png)
