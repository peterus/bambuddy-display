# Battery enclosure for the CrowPanel Advance 5"

A 3D-printable handheld case for the Elecrow CrowPanel Advance 5.0" (ESP32-S3,
800x480, hardware V1.3), used as the battery variant
(`crowpanel_advance_5/esp32s3/procpu/battery`, see
[docs/zephyr.md](../../docs/zephyr.md), "Battery variant"). It holds:

- the display module, kept in its stock Elecrow housing;
- a 606090 LiPo pack (about 6 x 60 x 90 mm, 4000 mAh, with protection PCB and
  JST-PH 2.0 lead);
- a MAX17048 fuel-gauge breakout on the I2C-OUT port;
- an optional mini slide switch in the battery lead, or a printed blank plug;
- a 28 mm speaker on the SPK port, behind a rear grille;
- a fold-out kickstand for the table.

It is 151.6 x 89.9 x 27.4 mm without the kickstand. Everything prints
without supports, and all screws go into heat-set inserts.

| Front | Back, kickstand folded |
|---|---|
| ![front](images/render_front.png) | ![back](images/render_back.png) |

| Bezel from inside (insert bosses) | Back cover from inside |
|---|---|
| ![bezel inside](images/render_bezel_inside.png) | ![back cover inside](images/render_back_cover_inside.png) |

Concept renders (standing on the table, layout of the parts inside):
[front](images/concept_front_table.png), [back](images/concept_back_kickstand.png),
[inside](images/concept_inside_back.png).

## Files

| Path | Content |
|---|---|
| `cad/enclosure-5in.sc` | parametric SolidCraft design (source of truth) |
| `step/enclosure-5in-assembly.step` | all parts, assembled |
| `step/*.step` | single parts |
| `stl/*.stl` | print files, already in print orientation |

The design uses the coordinates of Elecrow's STEP model
(`3D file/advance-hmi5_0-20260116.stp` in
[Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480](https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480)):

- x and y as seen from the back of the board;
- the screen faces -z.

The Elecrow model itself is not included in this repository. It was only
used to check the fit; the parts do not interfere with it.

## Parts and print settings

Material: PETG. Layer height 0.2 mm, 4 perimeters (the insert bosses need
them), 20-25 % gyroid infill, no supports.

| Part | STL | Qty | Orientation in the STL |
|---|---|---|---|
| Bezel (front frame and side walls) | `bezel.stl` | 1 | face down |
| Back cover | `back-cover.stl` | 1 | outer face down, ribs up |
| Kickstand | `kickstand.stl` | 1 | flat, hinge barrel on the bed |
| Hinge block, left | `hinge-left.stl` | 1 | base down |
| Hinge block, right | `hinge-right.stl` | 1 | base down |
| Switch blank (only without a switch) | `switch-blank.stl` | 1 | as exported |

Notes:

- The openings in the bezel walls (USB-C, TF, BOOT/RESET, switch lever) are
  short bridges; no support is needed.
- The insert holes in the back cover for the hinge blocks open on the bed
  side. Their 4 mm ceiling is a short bridge.

## Bill of materials

| Item | Qty | Where |
|---|---|---|
| Heat-set insert M3 x 5.7 (3DJake / ruthex type; hole Ø 4.0 mm, 6.7 mm deep) | 10 | 4 bezel bosses, 4 back cover (hinge blocks), 2 kickstand barrel |
| Heat-set insert M2 x 3, OD 3.2 (from the M2-M6 kit; hole Ø 3.2 mm, 3.6 mm deep) | 2 | MAX17048 standoffs |
| Countersunk screw M3 x 8 (ISO 10642 / DIN 7991) | 8 | back cover to bezel (4), hinge blocks to back cover (4) |
| Socket or button head screw M3 x 14 + M3 washer | 2 | kickstand axles |
| Screw M2 x 4 | 2 | MAX17048 board |
| LiPo 606090 (Hosify), 4000 mAh, PCM + JST-PH 2.0 lead | 1 | back cover pocket |
| EVA or neoprene foam, 1 mm, about 90 x 60 mm, self-adhesive | 1 | between back cover and cell |
| MAX17048 breakout | 1 | standoffs in the top-left corner (back view) |
| Mini slide switch SS12D00G (8.6 x 3.6 x 3.6 mm body, 4 mm lever), optional | 1 | bottom edge, in the battery lead |
| Speaker 28 mm, 8 Ω, about 5 mm thick | 1 | ring behind the rear grille |
| HY2.0-4P lead (I2C-OUT to MAX17048), thin silicone wire | - | wiring |

Insert sizes come from the parameters `ins3_d`, `ins3_depth`, `boss3_d`
(M3) and `ins2_d`, `ins2_depth`, `boss2_d` (M2). Change them to match other
inserts; the insert maker's hole diameter applies.

## Wiring

```
battery + ──(switch, optional)── BAT connector + (PH 2.0, on the back of the board)
battery − ─────────────────────── BAT connector −
MAX17048  CELL+ / VBAT ── battery + (after the switch)
          GND ─────────── battery − (common with the board GND)
          VCC / 3V3, GND, SDA, SCL ── I2C-OUT (HY2.0-4P: 3V3, GND, SDA = IO15, SCL = IO16)
speaker ── SPK (PH 2.0); never connect a speaker terminal to GND (bridge-tied amplifier)
```

Check the pin order of each JST plug against the board silkscreen before you
plug in the battery. The DIP switch must stay at 0 0 (microphone and speaker)
for the alarm sound.

## Assembly

1. Press the inserts in with a soldering iron at about 230-245 °C for PETG:
   - 4 x M3 into the bezel bosses (from the back);
   - 4 x M3 into the back cover from the outside (hinge blocks);
   - 2 x M3 into the ends of the kickstand barrel;
   - 2 x M2 into the MAX17048 standoffs.

   Keep each insert flush with the surface or 0.1 mm below it.
2. Back cover:
   - stick the foam pad into the battery pocket;
   - lay the cell in, protection PCB toward the BAT connector side (low x);
   - press the speaker into its ring (a drop of hot glue keeps it from
     rattling);
   - screw the MAX17048 to its standoffs with M2 x 4 screws;
   - push the switch into its pocket with the lever toward the bottom edge,
     or put the switch blank in instead.
3. Solder the wiring described above. Route the wires along the ribs; no wire
   may cross the battery pocket under the cell.
4. Lay the module face down into the bezel. Its front M3 corner screws sit in
   the recesses of the front lip, and the four bosses locate it sideways.
   Plug in BAT, SPK and the I2C-OUT lead.
5. Close the back cover. The locating strips go inside the bezel walls and the
   switch lever goes into its slot. Fasten it with 4 x M3 x 8 countersunk
   screws. Four pads on the inside press the module against the front lip
   (0.1 mm preload).
6. Kickstand:
   - screw the two hinge blocks to the back cover (M3 x 8 countersunk);
   - hold the kickstand between the knuckles;
   - fasten it with the two M3 x 14 screws and washers from outside;
   - tighten them until the stand holds its angle by friction.

   The stop bar on the barrel limits the opening to about 22°, which tilts
   the screen to about 60° from the table.

Openings:

| Edge (back view) | Opening |
|---|---|
| right | USB-C (12.5 x 7 mm, fits normal plug overmolds) |
| left | BOOT and RESET (pin access slot), microphone hole |
| bottom | TF card slot, switch lever |

The BAT and SPK connectors are inside the case.

## Parameters

The main parameters of `cad/enclosure-5in.sc` (open it in SolidCraft and
change them in the parameter table):

| Parameter | Default | Meaning |
|---|---|---|
| `bat_l`, `bat_w`, `bat_t` | 90, 60, 6 mm | cell length (without PCM), width, thickness |
| `bat_pcm` | 5 mm | protection PCB length at the lead end |
| `bat_gap` | 1.2 mm | swelling allowance + foam; sets the case depth |
| `bat_x0`, `bat_y0` | 44.5, 10 mm | position of the pack (PCM end) |
| `max_l`, `max_w`, `max_x0`, `max_y0` | 20, 13, 8, 58 mm | MAX17048 board size and position |
| `max_hole_in`, `max_so` | 2.5, 4 mm | hole inset from the board corners (diagonal pair), standoff height |
| `sw_l`, `sw_w`, `sw_h` | 8.6, 3.6, 3.6 mm | slide switch body |
| `sw_slot`, `sw_slot_h`, `sw_x` | 6, 2.2, 47 mm | lever slot and switch position |
| `spk_d`, `spk_t`, `spk_x`, `spk_y` | 28, 5, 16, 18 mm | speaker diameter, thickness, position |
| `wall`, `lip`, `lid_t`, `clr` | 2.2, 2, 2.4, 0.4 mm | walls, front lip, back cover, module clearance |
| `gapL`, `gapR` | 5.4, 7 mm | side space next to the module (screw bosses, battery overhang) |
| `ins3_*`, `ins2_*`, `boss*_d` | see BOM | heat-set insert holes and bosses |
| `kick_l` | 70 mm | kickstand length |

Constraints when changing values:

- The pack must end before the right wall:
  `bat_x0 + bat_pcm + bat_l <= modX1 + clr + gapR - 0.5 mm`.
  Increase `gapR` for a longer pack.
- A thicker pack (`bat_t`) makes the case deeper automatically.

After a change, re-export the STEP and STL files.

## Open points

- The battery, MAX17048 and switch dimensions are defaults until they are
  measured; they are parameters.
- The kickstand has one stop angle (friction hinge). Two detents or a separate
  table wedge are possible additions.
