# Battery enclosure for the CrowPanel Advance 5"

A 3D-printable handheld case for the Elecrow CrowPanel Advance 5.0" (ESP32-S3,
800x480, hardware V1.3), used as the battery variant
(`crowpanel_advance_5/esp32s3/procpu/battery`, see
[docs/zephyr.md](../../docs/zephyr.md), "Battery variant"). It holds:

- the display module, kept in its stock Elecrow housing;
- a 606090 LiPo pack (measured 93 x 60 x 6 mm including the protection PCB,
  4000 mAh, JST-PH 2.0 lead);
- a SparkFun "LiPo Fuel Gauge" (MAX17043, 24.5 x 10 mm, no mounting holes) in
  a snap-in cradle;
- an optional mini slide switch in the battery lead, or a printed blank plug;
- a 28 mm speaker (no flange) in a press-fit ring behind a rear grille;
- a fold-out kickstand for the table.

The case is 151.6 x 89.9 x 28.2 mm. The kickstand hinge adds 10.5 mm at the
top edge (38.7 mm there), so the case does not lie flat on its back.
Everything prints without supports, and all screws go into heat-set inserts.

| Front | Back, kickstand folded |
|---|---|
| ![front](images/render_front.png) | ![back](images/render_back.png) |

| Back cover from inside | Fuel-gauge cradle and speaker ring |
|---|---|
| ![back cover inside](images/render_back_cover_inside.png) | ![gauge and speaker](images/render_gauge_speaker_detail.png) |

The bezel from inside, with its insert bosses, is in
[render_bezel_inside.png](images/render_bezel_inside.png). That render is from
before the depth change and shows the walls 0.8 mm lower.

Concept renders (standing on the table, layout of the parts inside):
[front](images/concept_front_table.png), [back](images/concept_back_kickstand.png),
[inside](images/concept_inside_back.png).

## Files

| Path | Content |
|---|---|
| `cad/enclosure-5in.sc` | parametric SolidCraft design (source of truth) |
| `step/enclosure-5in-assembly.step` | all parts, assembled |
| `step/*.step` | single parts |
| `stl/*.stl` | print files, in print orientation, standing on z = 0 |

The design uses the coordinates of Elecrow's STEP model
(`3D file/advance-hmi5_0-20260116.stp` in
[Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480](https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480)):

- x and y as seen from the back of the board;
- the screen faces -z.

The Elecrow model itself is not included in this repository. It was used
locally for an interference check, together with placeholder boxes for the
cell, the fuel gauge (PCB and JST), the speaker, the switch and the mated BAT,
SPK and I2C-OUT plugs. Only two intended contacts remain:

- the speaker crush ribs on the speaker rim;
- the module pads on the stock back cover.

The STL files are tessellated from the STEP files with gmsh (OpenCASCADE). All
of them are watertight, and their volumes match the CAD within 0.1 %.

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
| Switch blank (only without a switch) | `switch-blank.stl` | 1 | body down, plug tab pointing up |

Notes:

- The openings in the bezel walls (USB-C, TF, BOOT/RESET, switch lever) are
  short bridges.
- The insert holes in the back cover for the hinge blocks open on the bed
  side. Their 4 mm ceiling is a short bridge.
- The snap lips of the fuel-gauge cradle overhang 0.6-0.9 mm.

## Bill of materials

| Item | Qty | Where |
|---|---|---|
| Heat-set insert M3 x 5.7 (3DJake / ruthex type; hole Ø 4.0 mm, 6.7 mm deep) | 10 | 4 bezel bosses, 4 back cover (hinge blocks), 2 hinge knuckles (kickstand axles) |
| Countersunk screw M3 x 8 (ISO 10642 / DIN 7991) | 8 | back cover to bezel (4), hinge blocks to back cover (4) |
| Socket or button head screw M3 x 14 | 2 | kickstand axles |
| PTFE, fibre or rubber washer M3, 0.3-0.5 mm | 2 | between barrel and knuckles (friction) |
| LiPo 606090 (Hosify), 4000 mAh, PCM + JST-PH 2.0 lead | 1 | back cover pocket |
| EVA or neoprene foam, 1 mm, about 90 x 60 mm, self-adhesive | 1 | between back cover and cell |
| Foam ring, 1 mm, OD 28 / ID about 22 mm (cut from the same foam) | 1 | between speaker rim and back cover |
| SparkFun LiPo Fuel Gauge (MAX17043) | 1 | cradle next to the speaker |
| Mini slide switch SS12D00G (8.6 x 3.6 x 3.6 mm body, 4 mm lever), optional | 1 | bottom edge, in the battery lead |
| Speaker 28 mm, 8 Ω, about 5 mm thick | 1 | ring behind the rear grille |
| HY2.0-4P lead for I2C-OUT, PH 2.0 2-pin lead for BAT, thin silicone wire, heat-shrink | - | wiring |

Insert sizes come from the parameters `ins3_d`, `ins3_depth` and `boss3_d`.
Change them to match other inserts; the insert maker's hole diameter applies.

**Switch current.** The SS12D00 family is rated 0.5 A, and the switch carries
the whole battery current, including Wi-Fi bursts at full brightness and the
TP4059 charge current. Measure these currents first. If they come near 0.5 A,
use a switch rated 1-2 A with the same body size, or adjust `sw_l` / `sw_w` /
`sw_h` / `sw_slot` to a larger one. The battery charges only while the switch
is on. While it is off, the fuel gauge still draws a few µA from the cell.

## Wiring

```
battery JST-PH ──► fuel gauge JST (battery input, short end of the board)
fuel gauge "+" ──(switch, optional)──► CrowPanel BAT + (PH 2.0, on the back of the board)
fuel gauge "−" ──────────────────────► CrowPanel BAT −
fuel gauge SDA / SCL / VCC / GND ────► CrowPanel I2C-OUT (HY2.0-4P: SDA = IO15, SCL = IO16, 3V3, GND)
speaker solder tabs ──► SPK (PH 2.0); never connect a speaker terminal to GND (bridge-tied amplifier)
```

- The cradle holds the gauge between the BAT connector and I2C-OUT, with its JST
  end facing the speaker. The battery lead from the pack's protection PCB
  (lower-x end of the pack) is about 25 mm away from it.
- Solder the wires to the gauge's through-holes before you snap it in. The
  cradle leaves both long edges free, and a 1.2 mm recess in the back cover
  takes the solder tails.
- Check the pin order of every JST plug against the silkscreen before the
  battery goes in.
- The DIP switch must stay at 0 0 (microphone and speaker) for the alarm sound.
- The firmware's battery variant currently drives a MAX17048. Support for the
  MAX17043 on this board is a separate firmware topic.

## Assembly

1. Press the inserts in with a soldering iron at about 230-245 °C for PETG:
   - 4 x M3 into the bezel bosses (from the back);
   - 4 x M3 into the back cover from the outside (hinge blocks);
   - 1 x M3 into each hinge knuckle, from the outer side.

   Keep each insert flush with the surface or 0.1 mm below it.
2. Back cover:
   - Stick the foam pad into the battery pocket and lay the cell in, with the
     protection PCB toward the fuel gauge (low x).
   - Put the 1 mm foam ring into the speaker ring. Press the speaker in, rim
     first (cone toward the grille). The three crush ribs hold it, and the
     magnet side stays free toward the module.
   - Snap the wired fuel gauge into its cradle, components (JST) facing away
     from the cover: slide the far end under its lip, then press the JST end
     past the two corner lips. A dab of hot glue on a short end is optional.
   - Push the switch into its pocket with the lever toward the bottom edge, or
     put the switch blank in instead.
3. Lay the module face down into the bezel. Its front M3 corner screws sit in
   the recesses of the front lip, and the four bosses locate it sideways.
   Plug in BAT, SPK and the I2C-OUT lead.
4. Route the wires along the ribs. No wire may cross the battery pocket under
   the cell.
5. Close the back cover. The locating strips go inside the bezel walls and the
   switch lever goes into its slot. Fasten it with 4 x M3 x 8 countersunk
   screws.
   - Four pads press the module against the front lip. They reach 0.2 mm below
     the nominal module back, which is about 0.1 mm into the actual cover
     surface.
   - The cell lies flat on the stock back cover of the module. Above it are
     1 mm of foam and about 1 mm of free swelling room (`bat_gap` = 2 mm).
6. Kickstand:
   - screw the two hinge blocks to the back cover (M3 x 8 countersunk);
   - hold the kickstand between the knuckles, with a thin washer on each side;
   - screw the two M3 x 14 axles in from outside.

   The screws thread into the inserts in the fixed knuckles, so they do not
   turn when the stand moves. The barrel turns on the screw shanks in plain
   3.4 mm bores.

   When the case stands on the table, its weight pushes the stand against the
   stop bar: about 22° open, about 60° screen angle. The washers give it enough
   friction to stay closed when you hold the case.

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
| `bat_l`, `bat_w`, `bat_t` | 88, 60, 6 mm | cell length (without PCM), width, thickness |
| `bat_pcm` | 5 mm | protection PCB length (pack total `bat_l + bat_pcm` = 93 mm) |
| `bat_gap` | 2 mm | foam + swelling allowance above the cell; sets the case depth |
| `bat_x0`, `bat_y0` | 44.5, 10 mm | position of the pack (PCM end) |
| `fg_l`, `fg_w`, `fg_t`, `fg_h` | 24.5, 10, 1.6, 7.3 mm | fuel-gauge PCB, PCB thickness, total height at the JST end |
| `fg_x0`, `fg_y0` | 14, 42 mm | fuel-gauge position (JST end) |
| `fg_clr`, `fg_lip` | 0.3, 0.6 mm | cradle clearance, snap-lip overlap |
| `sw_l`, `sw_w`, `sw_h` | 8.6, 3.6, 3.6 mm | slide switch body |
| `sw_slot`, `sw_slot_h`, `sw_x` | 6, 2.2, 50 mm | lever slot and switch position |
| `spk_d`, `spk_t`, `spk_x`, `spk_y` | 28, 5, 16, 18 mm | speaker diameter, thickness, position |
| `spk_fit`, `spk_gasket` | 0.3, 1 mm | ring = `spk_d + spk_fit`, foam ring under the rim |
| `wall`, `lip`, `lid_t`, `clr` | 2.2, 2, 2.4, 0.4 mm | walls, front lip, back cover, module clearance |
| `gapL`, `gapR` | 5.4, 7 mm | side space next to the module (screw bosses, battery overhang) |
| `ins3_d`, `ins3_depth`, `boss3_d` | 4, 6.7, 7.2 mm | heat-set insert holes and bosses |
| `kick_l` | 70 mm | kickstand length |

Constraints when changing values:

- The pack must end before the right wall:
  `bat_x0 + bat_pcm + bat_l <= modX1 + clr + gapR - 0.5 mm`.
- The fuel gauge needs `bat_t + bat_gap >= fg_h + 0.3 mm`. The gauge hangs
  from the back cover, so its JST is closest to the module.
- A thicker pack (`bat_t`) makes the case deeper automatically.

After a change, re-export the STEP files and tessellate the STL files from
them.

## Open points

- The switch is still the SS12D00G default (see "Switch current" above).
- The kickstand has one stop angle. Two detents or a separate table wedge are
  possible additions.
