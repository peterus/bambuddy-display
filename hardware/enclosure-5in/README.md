# Battery enclosure for the CrowPanel Advance 5"

A 3D-printable handheld case for the **bare** Elecrow CrowPanel Advance 5.0"
board (DIS02050A, hardware V1.3: PCB with the display and cover glass on its
front, no Elecrow housing). It is used as the battery variant
(`crowpanel_advance_5/esp32s3/procpu/battery`, see
[docs/zephyr.md](../../docs/zephyr.md), "Battery variant"). It holds:

- the board, screwed through its four plated corner holes onto standoffs with
  heat-set inserts. The cover glass rests on a foam gasket in the bezel and is
  never clamped at its edges;
- a 606090 LiPo pack (measured 93 x 60 x 6 mm including the protection PCB,
  4000 mAh, JST-PH 2.0 lead), held by two screwed bridges;
- an Adafruit MAX17048 fuel gauge (#5580, 25.4 x 20.3 mm) on two M2.5
  heat-set-insert standoffs, with two locating pins next to its JST sockets;
- an optional mini slide switch in the battery lead, or a printed blank plug;
- a 28 mm speaker (no flange) in a press-fit ring behind a rear grille;
- a separate charging cradle for the table. It holds the head of a magnetic
  USB-C cable (TOPK) on a printed spring arm, so the device charges when it is
  set in.

The case is 150.6 x 85.9 x 28.9 mm and lies flat on its back. Its walls are
closed: at the USB-C port there is only a small opening around the magnetic
tip (12.9 x 10.8 mm), in a shallow recess. The cradle is 203 x 110 x 64 mm and
holds the screen at 62° from the table. The magnetic cable is laid in from one side along its
whole path, from the head to the exit: there is no hole, tunnel or ring it has
to be threaded through.

Everything prints without supports. All screws go into heat-set inserts.

| Front | Back |
|---|---|
| ![front](images/render_front.png) | ![back](images/render_back.png) |

| Board on its standoffs (board see-through, screws red, battery bridges orange) | Section through a board corner |
|---|---|
| ![board mount](images/render_board_mount.png) | ![board mount section](images/render_board_mount_section.png) |

| Back cover from inside | Fuel-gauge standoffs, pins, socket recess and speaker ring |
|---|---|
| ![back cover inside](images/render_back_cover_inside.png) | ![gauge and speaker](images/render_gauge_speaker_detail.png) |

| USB side: closed opening around the magnetic tip | Charging cradle |
|---|---|
| ![usb side](images/render_usb_side.png) | ![cradle](images/render_cradle_front.png) |

| Cradle from behind | Section through the spring arm, device seated |
|---|---|
| ![cradle back](images/render_cradle_back.png) | ![flex arm](images/render_flexarm_section.png) |

| Head pocket open at the back, with the screwed cap (blue) | Cable path: arm (orange), cable (red), clamp (green); cradle see-through |
|---|---|
| ![arm exploded](images/render_arm_exploded.png) | ![cable path](images/render_cable_path.png) |

The section shows the arm and the head in their rest pose. When the device is
seated, the magnet pulls the head (and the arm) the last 1.2 mm onto the tip.

## Files

| Path | Content |
|---|---|
| `cad/enclosure-5in.sc` | parametric SolidCraft design (source of truth) |
| `cad/flexarm_sweep.py` | insertion sweep for the spring arm (see "Fit checks") |
| `cad/cable_layin_check.py` | checks that the finished cable can be laid in (see "Fit checks") |
| `cad/layin_stl.py` | STEP to print STL for a single part |
| `step/enclosure-5in-assembly.step` | case parts, assembled |
| `step/cradle-assembly.step` | cradle, spring arm, head cap and cable clamp, in table position |
| `step/*.step` | single parts |
| `stl/*.stl` | print files, in print orientation, standing on z = 0 |

### Coordinates and sources

The design uses the board's coordinates as seen from its back (component side):

- x along the long edge, USB-C at the right edge (x = 132);
- y up, origin at the lower-left PCB corner;
- the PCB back is z = 0, and the screen faces -z.

The board dimensions come from Elecrow's own files in
[Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480](https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480):

- `Eagle_SCH&PCB/Version 1.3/ESP32 Display 5.0 inch V1.3.brd`:
  - PCB 132.0 x 80.3 mm, corner radius 3 mm;
  - four plated holes, 3.2 mm drill, 5.0 mm pad, centred 3.0 mm from each edge
    (pitch 126.0 x 74.3 mm);
  - display outline 120.7 x 76.3 mm, centred, 5.65 mm from the left and right
    edges and 2.0 mm from the top and bottom edges.
- `Datasheet/P050B028-IPS-CTP-V2.pdf`: panel 120.7 x 75.8 x 5.1 mm, active area
  108.0 x 64.8 mm. The active area is not centred across the panel: its border
  is 3.29 mm on one long edge and 7.71 mm on the FPC edge (p. 14). The bezel
  window assumes the FPC edge at the bottom (toward the FPC slot in the PCB).
- `3D file/00-5_0-view-v12_10_asm(without shell).stp` (V1.2 board model):
  - stack height: cover glass at z = -7.3, so 5.7 mm in front of the PCB;
  - the tallest back-side parts, the HY2.0-4P sockets, at z = 8.0;
  - USB-C centre at y = 40.15, 1.1 mm above the PCB back.

Elecrow's model is not included in this repository. The cover glass and the PCB
appear in the design only as plain placeholder boxes (`GlassRef`, `PcbRef`).
These values are not measured on a V1.3 board yet. Check them before printing
(see "Measure before printing").

## Measure before printing

Check these values on your board with a caliper. If one differs, change the
parameter and re-export.

| # | What | Expected | Parameter |
|---|---|---|---|
| 1 | PCB outline | 132.0 x 80.3 mm | `modX1`, `modY1` |
| 2 | Corner holes: centre from the edges; drill | 3.0 mm; 3.2 mm (pitch 126.0 x 74.3) | `pcb_hx0`, `pcb_hy0`, `pcb_hdx`, `pcb_hdy` |
| 3 | Glass front to PCB front; tallest back part (with mated I2C-OUT plug) | 5.7 mm; 8.0 mm + plug | `glass_z`, `modZB` |
| 4 | USB-C centre: from the bottom PCB edge; above the PCB back | 40.15 mm; 1.1 mm | `usb_y`, `usb_z` |
| 5 | Magnetic tip face beyond the PCB edge, tip plugged in | 5.3 mm | `tip_out` |
| 6 | Glass outline and its offset from the PCB edges; which long edge has the wide black border | 120.7 x 75.8 mm; 5.65 / 2.25 mm; 7.7 mm border at the lower (FPC) edge, 3.3 mm at the upper | `GlassRef` (placeholder), `glass_y0`, `aa_b_fpc`; the window follows the active area, so it moves with the glass. If the wide border is at the upper edge, set `aa_b_fpc` to 3.29 mm |

Value 5 sets where the tip sits in its recess. It must stand 0 to 0.5 mm proud
of the recess floor.

## Parts and print settings

Material: PETG. Layer height 0.2 mm, 4 perimeters (the insert bosses need
them), 20-25 % gyroid infill. No supports.

| Part | STL | Qty | Orientation in the STL |
|---|---|---|---|
| Bezel (front frame and side walls) | `bezel.stl` | 1 | face down |
| Back cover | `back-cover.stl` | 1 | outer face down, standoffs up |
| Battery bridge | `battery-bridge.stl` | 2 | flat, counterbores down |
| Switch blank (only without a switch) | `switch-blank.stl` | 1 | body down, plug tab up |
| Charging cradle | `cradle.stl` | 1 | as it stands on the table; 15 % infill is enough |
| Cradle spring arm | `cradle-flex-arm.stl` | 1 | on its side, as in the STL (root, leaf, carrier and hood all 10 mm high on the bed; the open head pocket faces up); 100 % infill or 6 perimeters |
| Head cap for the spring arm | `arm-cap.stl` | 1 | flat, ribs up |
| Cable clamp for the cradle | `cable-clamp.stl` | 1 | flat, rib up |

Notes:

- The openings in the bezel walls (TF, BOOT/RESET, switch lever) are short
  bridges. So is the top of the tip recess: it spans about 25 mm (y) at the
  outer surface.
- The four board standoffs on the back cover are 16.4 mm tall pillars, Ø 5.6 mm.
- The spring arm is printed with its 10 mm wide leaf standing on edge. The
  layers then run along the leaf, which bends in their plane. Print it solid,
  in PETG (not PLA: PLA creeps and breaks sooner).

## Bill of materials

| Item | Qty | Where |
|---|---|---|
| Heat-set insert M3 x 5.7 (3DJake / ruthex type; hole Ø 4.0 mm, 6.7 mm deep) | 4 | bezel bosses |
| Countersunk screw M3 x 8 (ISO 10642 / DIN 7991) | 4 | back cover to bezel |
| Heat-set insert M2.5 x 4 x 3.5 (hole Ø 3.1 mm, 4.6 mm deep) | 10 | 4 board standoffs, 4 battery-bridge posts, 2 fuel-gauge standoffs |
| Low-head screw M2.5 x 6 (ISO 7380, head Ø ≤ 4.7 mm, ≤ 1.6 mm high) | 4 | board corners, from the front |
| Low-head screw M2.5 x 5 (ISO 7380) | 4 | battery bridges |
| Low-head screw M2.5 x 5 or x 6 (ISO 7380) | 2 | fuel gauge, plated holes at the header edge |
| Foam gasket, EVA or neoprene, 0.8-1 mm thick, single-sided adhesive | 1 set | glass border, between the window edge and the glass edge: strips about 2 mm wide along the upper edge (2.3 mm of border), 5 mm along the lower edge and the sides (6.7 / 5.35 mm of border) |
| LiPo 606090 (Hosify), 4000 mAh, PCM + JST-PH 2.0 lead | 1 | battery pocket |
| Foam ring, 1 mm, OD 28 / ID 25.5 mm (rim only; cut from single-sided foam) | 1 | between speaker rim and back cover |
| Adafruit MAX17048 fuel gauge #5580 (with its JST-PH jumper cable) | 1 | standoffs next to BAT |
| Mini slide switch SS12D00G (8.6 x 3.6 x 3.6 mm body, 4 mm lever), optional | 1 | bottom edge, in the battery lead |
| Speaker 28 mm, 8 Ω, about 5 mm thick | 1 | ring behind the rear grille |
| HY2.0-4P lead for I2C-OUT, PH 2.0 2-pin lead for BAT, thin silicone wire, heat-shrink | - | wiring |
| TOPK magnetic USB-C cable (oval head 6.7 x 11.7 mm) | 1 | tip stays in the device, head on the spring arm |
| Heat-set insert M3 x 5.7 | 2 | spring-arm root |
| Countersunk screw M3 x 14 (ISO 10642) | 2 | spring-arm root, from the front of the cradle tower |
| Heat-set insert M2 x 4 (hole Ø 3.2 mm, 4.2 mm deep) | 2 | head cap on the spring arm |
| Low-head screw M2 x 6 (button or thin head, head Ø ≤ 3.8 mm, ≤ 1.5 mm high; **not** DIN 912, its 2 mm head would rub on the tower) | 2 | head cap |
| Heat-set insert M2.5 x 4 x 3.5 | 2 | cable clamp on the tower's outer face |
| Low-head screw M2.5 x 6 (ISO 7380) | 2 | cable clamp |
| Gel-type cyanoacrylate, optional | - | one drop between head and pocket, if the cap's clamping is not enough |
| Self-adhesive rubber feet Ø 10 mm, 1.5-2 mm thick | 5 | cradle bottom (0.8 mm pockets, so they stand proud) |
| Steel flat bar 20 x 5 mm: 109 mm + 24 mm long (about 105 g; the pockets are 110 and 25 mm long), or steel/lead shot in epoxy; optional | - | weight pockets (21 x 7 mm section) under the seat and the tower, glued in |

The board screws are M2.5 on purpose. The hole would take M3, but the hole
centres are only 2.65 mm from the glass edge, and an M3 head (Ø 5.5-5.7 mm)
would overlap the glass by 0.1-0.2 mm. An M2.5 low head (Ø 4.7 mm) keeps
0.3 mm. M3 is not offered as an option: it would need its own insert-hole
diameter, depth and boss parameters for the board standoffs (the M2.5 ones also
drive the bridge posts and the gauge standoffs) and heads of Ø 5.0 mm or less.

Use M2.5 x 6 at most for the board: after the 1.6 mm PCB it reaches 4.4 mm into
the 4.6 mm insert hole, 0.2 mm above its bottom. M2.5 x 5 also holds (3.4 mm in
the 4 mm insert).

Insert sizes come from the parameters `ins3_d`, `ins3_depth`, `boss3_d`,
`ins25_d`, `ins25_depth`, `boss25_d`, `ins2_d` and `ins2_depth`. Change them to match other inserts;
the insert maker's hole diameter applies.

**Switch current.** The SS12D00 family is rated 0.5 A, and the switch carries
the whole battery current, including Wi-Fi bursts at full brightness and the
TP4059 charge current. Measure these currents first. If they come near 0.5 A,
use a switch rated 1-2 A with the same body size, or adjust `sw_l` / `sw_w` /
`sw_h` / `sw_slot` to a larger one. The battery charges only while the switch
is on. While it is off, the fuel gauge (VDD from VIN) is unpowered as well.

## Wiring

```
battery JST-PH ──► fuel gauge JST-PH, either socket ("Batt"/"Load" are the same net)
fuel gauge 2nd JST-PH ──(switch, optional)──► CrowPanel BAT (PH 2.0), with the JST-PH jumper cable
fuel gauge VIN / GND / SCL / SDA ──► CrowPanel I2C-OUT (HY2.0-4P: 3V3, GND, SCL = IO16, SDA = IO15)
speaker solder tabs ──► SPK (PH 2.0); never connect a speaker terminal to GND (bridge-tied amplifier)
```

- The gauge sits above the ESP32 module, with its two JST-PH sockets facing
  the battery. The pack's lead (from the PCM at the lower-x end) reaches it,
  and so does the short jumper to BAT (x 28, y 22.5).
- Plug both JST-PH cables in before you screw the gauge on.
  - The sockets are 5.6 mm tall. The back cover has a 1 mm recess over them and
    over the mated plugs, which leaves 0.4 mm of clearance.
  - Measure the socket height on your board first (clone connectors vary). If
    it is more than 5.6 mm, set `fg_h` to the measured value; the recess `fg_rec`
    follows. Then re-export.
  - The gauge is screwed at the two plated holes at the header edge. The two
    holes at the JST edge sit on locating pins (Ø 2.3 mm, shoulder Ø 3.2 mm),
    because a screw boss there would hit the sockets.
- I2C: cut the CrowPanel's supplied HY2.0-4P cable (2.0 mm pitch) and solder its
  free end to the VIN, GND, SCL and SDA holes on the opposite long edge. VIN
  goes to the 3.3 V pin of I2C-OUT. The STEMMA QT sockets stay unused.
  - Insert the wires from the component side and lead them straight out past
    the board edge at x = 12, toward the left bezel wall. Keep them away from
    the screw standoffs next to the VIN and QST pads.
  - Trim the pins flush on the underside.
- On the back of the gauge:
  - cut the LED jumper, so the power LED (about 0.1 mA from the 3.3 V rail)
    stays dark;
  - set the VDD jumper (SJ2) to VIN; bridge it if it is open.
- With VDD on VIN, the gauge is powered from I2C-OUT 3.3 V:
  - it is off while the switch is off;
  - it re-learns (quick-start from the cell voltage) at every power-up.
- Setting VDD to Bat instead would keep its state across power-offs, at a few
  µA from the cell.
- Firmware: the default battery build (`crowpanel_advance_5/esp32s3/procpu/battery`)
  expects the MAX17048. For the MAX17043 overlay, see "Battery variant" in
  [docs/zephyr.md](../../docs/zephyr.md).
- **SparkFun LiPo Fuel Gauge (MAX17043) instead.** It needs its own mount
  (the standoffs above do not fit it). Its V1.1 also needs a modification:
  - remove the two 4.7 kΩ pull-ups on SDA/SCL;
  - leave VCC unconnected;
  - wire only SDA, SCL and GND.

  Never connect an unmodified V1.1. Details are in
  [docs/zephyr.md](../../docs/zephyr.md), "Board revision".
- Check the pin order of every JST plug against the silkscreen before the
  battery goes in.
- The DIP switch must stay at 0 0 (microphone and speaker) for the alarm sound.
- UART0-IN (bottom right) lies under the second battery bridge. Its socket
  clears the bridge by 0.4 mm, but no plug fits there while the bridge is on.

## Assembly

1. Press the inserts in with a soldering iron at about 230-245 °C for PETG:
   - 4 x M3 into the bezel bosses (from the back);
   - into the back cover: 4 x M2.5 into the board standoffs (from their tips),
     4 x M2.5 into the battery-bridge posts and 2 x M2.5 into the fuel-gauge
     standoffs;
   - the inserts of the cradle parts are listed in "Cradle assembly".

   Keep each insert flush with the surface or 0.1 mm below it.
2. Back cover, inside up:
   - Put the 1 mm foam ring into the speaker ring. Press the speaker in, rim
     first (cone toward the grille). The three crush ribs hold it. Turn it so
     that its soldered wires leave through the notch in the ring (4 mm wide,
     2.6 mm deep, on the side toward the switch).
   - Wire the fuel gauge (I2C lead soldered, JST-PH cables plugged in). Put its
     JST-edge holes onto the two locating pins and screw the header edge to the
     two standoffs, components toward the back cover.
   - Lay the cell into its rib pocket, flat on the back cover, protection PCB
     toward the fuel gauge (low x). No foam under it.
   - Put the two battery bridges over it, counterbores up, and screw each one
     down with 2 x M2.5 x 5. They leave 1 mm above the cell as swelling room;
     the cell is held sideways by the ribs and the two stop ribs on the bezel.
   - Push the switch into its pocket with the lever toward the bottom edge, or
     put the switch blank in instead.
   - Route the wires along the ribs. No wire may cross under the bridges.
3. Board:
   - Plug in BAT, SPK and the I2C-OUT lead.
   - Lay the board onto the four standoffs, back side down (screen up). The
     hole pattern is symmetric, so mind the direction: USB-C goes to the side
     away from the speaker ring. The standoffs meet the board at its four
     corner holes.
   - Screw it on with 4 x M2.5 x 6 low-head screws from the front. The heads sit
     on the PCB next to the glass; do not use washers.
4. Stick the foam gasket strips onto the bezel's front lip, around the window,
   where the glass border will rest (not over the window).
5. Put the bezel over the board: the locating strips of the back cover go
   inside the bezel walls and the switch lever into its slot. Fasten it with
   4 x M3 x 8 countersunk screws through the back cover. The glass now rests on
   the gasket, compressed by about 0-0.2 mm; its edges stay free.
6. Push the magnetic tip through the opening into the USB-C port.

### Openings

| Edge (back view) | Opening |
|---|---|
| right | closed opening (12.9 x 10.8 mm) for the magnetic tip, in a recess with 45° ramps above and below |
| left | BOOT and RESET (pin access slot), microphone hole |
| bottom | TF card slot, switch lever |

The opening also takes a normal USB-C plug whose housing is at most about
12.5 x 10.4 mm (most cables). The BAT and SPK connectors are inside the
case.

## Parameters

The main parameters of `cad/enclosure-5in.sc` (open it in SolidCraft and
change them in the parameter table):

| Parameter | Default | Meaning |
|---|---|---|
| `modX0`, `modX1`, `modY0`, `modY1` | 0, 132, -0.4, 80.3 mm | board outline (`modY0`: the TF slot sticks out 0.36 mm) |
| `glass_z`, `gasket_t` | -7.3, 0.8 mm | cover-glass front; gasket under the bezel lip (`modZF` = `glass_z - gasket_t`) |
| `modZB` | 8 mm | tallest back-side part (HY2.0 sockets) |
| `pcb_hx0`, `pcb_hy0`, `pcb_hdx`, `pcb_hdy` | 3, 3, 126, 74.3 mm | board holes: first hole, pitch |
| `win_x0`, `win_x1`, `win_y0`, `win_y1` | 11, 121, 8.96, 75.76 mm | bezel window: active area + `win_m` per side |
| `glass_y0`, `aa_b_fpc`, `aa_h`, `win_m` | 2.25, 7.71, 64.8, 1 mm | lower glass edge; black border on the FPC edge (the active area sits 2.21 mm off the glass centre, datasheet p. 14); active-area height; window margin |
| `bat_l`, `bat_w`, `bat_t` | 88, 60, 6 mm | cell length (without PCM), width, thickness |
| `bat_pcm` | 5 mm | protection PCB length (pack total `bat_l + bat_pcm` = 93 mm) |
| `bat_gap` | 2.4 mm | space between the cell and the tallest board parts; sets the case depth |
| `bat_x0`, `bat_y0` | 44.5, 10 mm | position of the pack (PCM end) |
| `br_x1`, `br_x2`, `br_w`, `br_t` | 82, 120.5, 10, 1.2 mm | battery bridges: centre lines, width, span thickness |
| `br_clr`, `br_end_t` | 1, 2.5 mm | swelling gap between cell and bridge; bridge end thickness (head counterbore) |
| `fg_l`, `fg_w`, `fg_t`, `fg_h` | 25.4, 20.32, 1.6, 5.6 mm | fuel-gauge PCB (long side along y), thickness, JST-PH socket height |
| `fg_x0`, `fg_y0` | 12, 40 mm | fuel-gauge corner; the JST-PH edge is at `fg_x0 + fg_w` |
| `fg_hole_in`, `fg_so`, `fg_rec` | 2.54, 5.0, 1.0 mm | hole inset, standoff height, socket recess (`fg_h` + 0.4 − `fg_so`) |
| `ins25_d`, `ins25_depth`, `boss25_d` | 3.1, 4.6, 5.6 mm | M2.5 insert holes and standoffs (board, bridges, gauge); the holes also for the cable clamp |
| `sw_l`, `sw_w`, `sw_h` | 8.6, 3.6, 3.6 mm | slide switch body |
| `sw_slot`, `sw_slot_h`, `sw_x` | 6, 2.2, 50 mm | lever slot and switch position |
| `spk_d`, `spk_t`, `spk_x`, `spk_y` | 28, 5, 11, 23 mm | speaker diameter, thickness, position (clear of BAT and the antenna) |
| `spk_fit`, `spk_gasket` | 0.3, 1 mm | ring = `spk_d + spk_fit`, foam ring under the rim |
| `wall`, `lip`, `lid_t`, `clr` | 2.2, 2, 2.4, 0.4 mm | walls, front lip, back cover, board clearance |
| `gapL`, `gapR` | 6.4, 7 mm | side space next to the board (screw bosses, battery overhang) |
| `ins3_d`, `ins3_depth`, `boss3_d` | 4, 6.7, 7.2 mm | M3 heat-set insert holes and bosses |
| `usb_y`, `usb_z` | 40.15, 1.1 mm | USB-C centre |
| `tip_out`, `tip_proud` | 5.3, 0.5 mm | magnetic tip beyond the PCB edge; how far it stands proud of the recess floor |
| `open_w`, `open_h`, `dock_wall` | 12.9, 10.8, 2.2 mm | closed opening around the tip (`open_h` also clears the arm's 10 mm hood); wall around it |
| `hood_off` | 0.6 mm | clearance of the recess's upper ramp to the arm's hood |
| `mag_w`, `mag_h`, `mag_l`, `mag_ovl` | 11.7, 6.7, 15.8, 1.1 mm | magnetic head: oval section, rigid length, depth the tip sinks into it |
| `relief_l`, `relief_d`, `cable_d` | 14.1, 6.6, 3.5 mm | strain relief and cable |
| `relief_w`, `cab_w` | `relief_d` + 0.6, `cable_d` + 0.9 mm | width of the open slots for the strain relief and the cable |
| `cab_r` | 18 mm | bend radius of the cable behind the strain relief (at least 15 mm); sets the tower width |
| `cap_t`, `ins2_d`, `ins2_depth` | 2, 3.2, 4.2 mm | head cap thickness, M2 insert holes in the arm |
| `clamp_y` | `usb_y` - 28 mm | height of the cable clamp on the tower (device y) |
| `arm_t`, `arm_y0`, `root_h` | 2, -10, 6.5 mm | spring leaf thickness, leaf root (device y), root block height |
| `arm_pre` | 1.2 mm | arm printed this far out from the docked pose; the magnet pulls the rest |
| `cr_angle` | 62° | cradle screen angle from the table |
| `guide_clr` | 1 mm | gap between the case and the side guide (the case is 0.9 mm from the tower face when docked) |
| `lip_h`, `lip_t`, `rest_h`, `rest_t`, `base_t` | 5, 3, 45, 5, 5 mm | cradle front lip (the bezel window starts about 12 mm above the case bottom), back rest, minimum base thickness |
| `foot_d`, `foot_h` | 10.5, 0.8 mm | rubber-foot pockets (feet 1.5-2 mm thick stand proud) |

Constraints when changing values:

- The pack must end before the right wall:
  `bat_x0 + bat_pcm + bat_l <= modX1 + clr + gapR - 0.5 mm`.
- The bridges must stay clear of the board standoffs (`br_x2 + br_w/2` at most
  about 126 mm), of I2C-OUT (x 60-72) and of UART0-IN.
- The fuel gauge needs `bat_t + bat_gap >= fg_so + fg_t + 1.6 mm (screw head) + 0.2 mm`.
- A thicker pack (`bat_t`) or a taller board (`modZB`) makes the case deeper
  automatically. The cradle follows the case depth.
- A thicker leaf (`arm_t`) raises the force with the cube of the thickness:
  2.5 mm gives about 3.8 N and 0.8 % strain.

After a change, re-export the STEP files, tessellate the STL files from them
and run the fit checks again.

## Fit checks

Everything in this section was checked in the model only, not on printed parts.
What is known from prints is in "Printed so far".

The checks use the design itself, with Elecrow's board model inserted locally
(not part of this repository) and placeholders for the cell, the screws, the
tip and the head.

- **Case:** the board, the glass, the four screws, the cell and both bridges
  do not touch the bezel, the back cover or each other. The only overlaps are
  inside Elecrow's model itself.
- **Cradle, seated:** the device copy at 62°, the tip, the arm in its rest pose
  and the cradle do not touch. Docked, the tip sinks 1.1 mm into the head, as
  intended; nothing else touches.
- **Insertion sweep** (`cad/flexarm_sweep.py`): the device is lowered in
  0.25 mm steps from 60 mm above the seat. For each step the script finds the
  smallest outward deflection of the arm that keeps it clear of the case. It
  checks three sections through the 10 mm arm band (`zc` − 4.5, `zc`,
  `zc` + 4.5 mm, where `zc` = `usb_z` + `cr_gap`).

  ![sweep](images/flexarm_sweep.png)

  - The arm starts to move 50 mm above the seat, when the case's bottom corner
    meets the hood ramp.
  - It rides along the side wall at 4.2 mm deflection and drops into the
    recess over the last 6 mm.
  - The steepest part of the path is 46°. Only the hood and the head touch the
    case, and the arm never touches the tower.
  - Docked, with the magnet pulling the head 1.2 mm further in, nothing
    overlaps.
- **Leaf:** 2 x 10 mm PETG, 42.7 mm free length. The script treats it as a
  cantilever with a rigid carrier loaded at the actual contact point (up to
  21 mm above the leaf top), including the rotation of the leaf end. At the
  maximum deflection of 4.2 mm the worst case is 0.64 % strain at the root and
  about 1.9 N contact force (E = 2000 MPa); a load at the leaf top would give
  the upper bound of 0.70 % and 2.2 N.
  PETG yields at about 4 %. The leaf is only bent while the device goes in or
  out, so it does not creep.
- **Laying the cable in** (`cad/cable_layin_check.py`): head, strain relief and
  cable are modelled as solids and moved along each assembly step. All 7 tests
  pass on this design; the previous cradle fails 3 of the 5 that apply to it.
  - The head drops into the open arm pocket, and the cap goes on over it.
  - The arm goes into the tower from the top with the whole cable attached. The
    cable drops into the open slot. The USB-A plug stays outside and never has
    to pass through anything.
  - The carrier, the cap with its screw heads, the head and the strain relief stay clear of the tower
    over the whole travel of the arm.
  - The clamp closes the slot. It leaves 3.65 mm for the 3.5 mm cable.
  - The ribs of the cap overlap a centred head by 0.1 mm and the soft strain
    relief by 0.3 mm. If the head lies on the pocket floor, 0.15 mm lower, the
    head rib misses it by 0.05 mm and the relief rib does the clamping.

  The flexing of the cable itself is not simulated. The script needs numpy,
  scipy, trimesh, rtree, gmsh and **embreex**. Without embreex the check would
  need tens of GB of memory, so the script refuses to start.

### Printed so far

- **Spring arm and head cap** (PETG): the magnetic head goes into the open
  pocket and is a very tight press fit, which holds it well. The model has
  0.3 mm of clearance in total (0.15 mm per side). To loosen the fit, raise the
  0.15 mm terms (and the matching 0.3 mm width) in the feature `ArmHeadPocket`
  and the 0.15 mm terms in `ArmCapBossTop` and `ArmCapBossBot`: the two bosses
  are added after the pocket and would fill it in again.
- Not confirmed on printed parts yet: that the cap closes flat over the head,
  and the new cradle and clamp with the cable in them.

## Cradle assembly

The cable stays as bought, with the head on one end and the USB-A plug on the
other. Every step lays it into an open slot from one side.

1. Press the inserts in:
   - 2 x M3 into the arm's root block, from the flat side that lay on the print
     bed;
   - 2 x M2 into the two bosses next to the arm's head pocket, from the open
     side of the pocket;
   - 2 x M2.5 into the outer face of the tower, left and right of the cable slot.
2. Glue the steel weights into the two weight pockets, then stick the five
   rubber feet into their pockets.
3. Lay the cable head into the arm:
   - Put the arm down with the open side of the pocket up. Press the head into
     the pocket, its long axis along the leaf, until its rear shoulder sits
     against the rear wall. The strain relief lies in the slot in that wall. The
     front 7 mm of the head stick out.
   - The fit is tight. Press evenly on the head, not on the cable.
4. Put the cap on, ribs down, and fasten it with 2 x M2 x 6 low-head
   screws (the cap has only 1.95 mm of room to the tower wall). Tighten the screws
   alternately and only until the cap sits on the bosses. Pull on the head: the
   magnet pulls it forwards when the device is taken out, so it must not slide.
   Only if it does, add a drop of gel CA between head and pocket.
5. Lower the arm into the tower from the top, together with the cable: hood
   toward the device, cap toward the back, root at the bottom of the bay. Let the
   cable drop into the open slot in the outer wall of the tower at the same time.
6. Fasten the root with 2 x M3 x 14 countersunk screws through the front of the
   tower. They pull the root onto a 0.5 mm pad, so the leaf and the carrier run
   0.5 mm clear of the bay wall. The heads end flush with the tower front.
7. Press the cable to the bottom of the slot. It bends down behind the strain
   relief, runs down the slot and leaves the tower at the side, at table height.
   Leave a little slack above the clamp, so the arm can move about 5 mm.
8. Put the clamp over the slot, rib inwards, and fasten it with 2 x M2.5 x 6. It
   keeps the cable in the slot but does not grip it (3.65 mm for a 3.5 mm
   cable). To make it hold against a pull, wrap a layer or two of tape around the
   cable under the clamp.

Move the arm by hand before you set the device in: it must swing outwards by
about 5 mm and spring back without the cable catching.

To take the cable out again, go through the steps in reverse.

## Charging cradle

The cradle holds the device on its bottom edge, leaning against a back rest at
`cr_angle` (62°). A 5 mm front lip stops it from sliding forward, below the
display window. The back rest is open over the speaker grille, and the seat
has a relief for the switch lever. BOOT/RESET and the microphone stay free.

**Magnetic connection.**
- The tip stays plugged into the device. Its face stands 0.5 mm proud of the
  floor of a recess in the right side wall. The recess has 45° ramps above and
  below the opening.
- The cable head sits on a PETG spring arm in the cradle tower. It is printed
  1.2 mm away from the docked position. A ramped hood above the head pushes the
  arm outwards when the device comes down.
- While the device is lowered, the head slides along the side wall. Over the
  last 6 mm it drops into the recess, and the magnet pulls it the last 1.2 mm
  onto the tip; it pulls in from about 3.5 mm.
- The head mates only at 0°/180°, so it is mounted with its long axis along the
  tip's.

**Setting the device in.** Lower it straight down into the cradle, back against
the back rest. A side guide at the right end of the seat (seen from the front; the
tower is on the left) keeps the case within 1 mm (`guide_clr`) of its
position, well inside the range the magnet pulls in (3.5 mm minus the 1.2 mm
`arm_pre`).

**Taking it out.** Lift it straight up. The lower ramp of the recess pushes the
head outwards, and the magnet shears off the tip. The weights and rubber feet
keep the cradle on the table.

**Stability.** The cradle weighs about 120-150 g at 15 % infill. Two weight
pockets hold about 100 g of steel: one under the seat, and a smaller one under
the tower, where the release force acts. The tower pocket sits beside the
spring-arm bay, not under it, so the weights can be glued in before the arm.

**Why a spring arm.** Two other mounts were considered:
- a fixed head with the device slid sideways onto it on an inclined seat;
- the head on a hinged lever, pressed in by the device's weight.

The spring arm is one printed part with no hinge or pin to wear. It needs no
aiming or second movement from the user, and every contact runs over a 45°
ramp. Its force does not depend on the device's weight or on the cable
stiffness.

## Open points

- Measure the values in "Measure before printing" on the real board.
- Confirm the parts listed as open in "Printed so far".
- The microphone hole and the BOOT/RESET slot (left wall) and the TF slot
  (bottom wall) are placed from the V1.2 model. Check them against the board.
- The switch is still the SS12D00G default (see "Switch current" above).
- Check the pull-in and release on the real cable. If the release is too stiff,
  make the lower ramp shallower. If the arm presses too lightly against the
  wall, use `arm_t` 2.2-2.5 mm.
