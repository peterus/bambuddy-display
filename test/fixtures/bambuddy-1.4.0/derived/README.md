# Derived Bambuddy 1.4.0 status fixtures

Every file here is a copy of `../printer_1_status_running.json` (a real,
sanitized Bambuddy 1.4.0 `GET /api/v1/printers/1/status` response) with only
the fields listed below changed; everything else is identical. Files are
pretty-printed with 2-space indentation.

| File | Changes vs. `printer_1_status_running.json` |
|------|---------------------------------------------|
| `status_failed.json` | `state` = `"FAILED"` |
| `status_pause.json` | `state` = `"PAUSE"`, `stg_cur` = `6`, `stg_cur_name` = `"Paused due to filament runout"` (Bambu stage 6, filament runout pause; text chosen to match the Bambu stage naming, not captured from a live printer) |
| `status_finish.json` | `state` = `"FINISH"`, `progress` = `100.0`, `remaining_time` = `0`, `layer_num` = `235` (= `total_layers`) |
| `status_offline.json` | `connected` = `false` |
| `status_hms.json` | `hms_errors` = two entries in the real Bambuddy schema: `0x8004` / `03008004` (module 3, severity 2, "Filament ran out. Please load new filament.") and `0x3000a` / `050002000003000A` (module 5, severity 3, `description` null) |
| `status_many_hms.json` | `hms_errors` = six entries (alternating the two shapes above) with codes `0x8001`..`0x8006` / full codes `03008001`..`03008006`, to test truncation to `kMaxHmsErrors` |
| `status_near_finish.json` | `progress` = `98.0`, `remaining_time` = `4` (minutes), `layer_num` = `231` |
| `status_no_ams.json` | printer without AMS: `ams` = `[]`, `ams_exists` = `false`, `tray_now` = `254`; `vt_tray[0]` loaded (`tray_type` `"PETG"`, `tray_color` `"FF6A13FF"`, `remain` `-1`, `exists` `true`, `state` `11`) |
| `status_two_ams.json` | `ams` = the real unit 0, a copy as unit `1` (`humidity` 41, `temp` 22.5; slot 1 empty: `tray_type` `""`, `tray_color` `"00000000"`, `exists` `false`; slot 2 `"PLA-CF"` `"1E90FFFF"` `remain` 45) and an AMS HT unit `128` (`is_ams_ht` true, `humidity`/`temp` null, one tray `"TPU"` `"F5F5DCFF"` `remain` 80); `tray_now` = `6` (unit 1, slot 2) |

## Synthetic: `archives_prints_2026-12-15.json`

Not a captured response. It has the shape of `GET /api/v1/archives/prints`
(`PrintLogResponse` / `PrintLogEntrySchema` in Bambuddy's OpenAPI): an object
with `items`, `total` and `deleted_archive_ids`. The entries are built from
the real `../queue_all.json` (queue items 15, 13, 17, 18, 19, 20, 21, 16, 25
as `completed` prints with their real names, printer and timestamps;
`duration_seconds` = `completed_at` − `started_at`), plus three with
invented times:

| id | from queue item | status | completed_at (UTC) |
|----|-----------------|--------|--------------------|
| 110 | 14 | `failed`, `failure_reason` "Spaghetti detected" | 2026-12-15T11:42:10.5Z |
| 111 | 12 | `cancelled` | 2026-12-15T18:20:30Z |
| 112 | 11 | `completed` | 2026-12-14T22:30:00Z — 23:30 Vienna time on the 14th, i.e. *not* on 2026-12-15 (tests the device-side day filter) |

Every entry ends on 2026-12-15 in Europe/Vienna (CET, UTC+1) except 112.
