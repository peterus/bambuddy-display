# Battery enclosure for the CrowPanel Advance 5"

A 3D-printable handheld case for the Elecrow CrowPanel Advance 5.0" (ESP32-S3,
800x480, hardware V1.3), used as the battery variant
(`crowpanel_advance_5/esp32s3/procpu/battery`, see
[docs/zephyr.md](../../docs/zephyr.md), "Battery variant"). It holds:

- the display module, kept in its stock Elecrow housing;
- a 606090 LiPo pack (measured 93 x 60 x 6 mm including the protection PCB,
  4000 mAh, JST-PH 2.0 lead);
- an Adafruit MAX17048 fuel gauge (#5580, 25.4 x 20.3 mm). Two M2.5
  heat-set-insert standoffs hold it, and two locating pins sit next to its JST
  sockets;
- an optional mini slide switch in the battery lead, or a printed blank plug;
- a 28 mm speaker (no flange) in a press-fit ring behind a rear grille;
- a separate charging cradle for the table that holds a magnetic USB-C cable
  (TOPK), so that the device charges when it is set in.

The case is 151.6 x 89.9 x 28.6 mm and lies flat on its back. The cradle is
190 x 110 x 65 mm and holds the screen at 62° from the table.

Everything prints without supports, except a painted support enforcer under
the magnetic-cable slot roof (see "Parts and print settings"). All screws go into
heat-set inserts.

| Front | Back |
|---|---|
| ![front](images/render_front.png) | ![back](images/render_back.png) |

| Back cover from inside | Fuel-gauge standoffs, pins, socket recess and speaker ring |
|---|---|
| ![back cover inside](images/render_back_cover_inside.png) | ![gauge and speaker](images/render_gauge_speaker_detail.png) |

The bezel from inside, with its insert bosses, is in
[render_bezel_inside.png](images/render_bezel_inside.png). That render is from
before the depth change and shows the walls 0.8 mm lower.

| Charging cradle | Cradle from behind |
|---|---|
| ![cradle](images/render_cradle_front.png) | ![cradle back](images/render_cradle_back.png) |

| Magnetic slot in the case, head seated | Head in the cradle tower (see-through) |
|---|---|
| ![slot](images/render_case_mag_slot.png) | ![mating](images/render_cradle_mating_detail.png) |

Earlier concept renders: cradle
([front](images/concept_cradle_front.png), [back](images/concept_cradle_back.png),
[slot](images/concept_cradle_side_slot.png), [mating](images/concept_cradle_mating_detail.png)),
and the first enclosure concept with the since-dropped kickstand:
[front](images/concept_front_table.png), [back](images/concept_back_kickstand.png),
[inside](images/concept_inside_back.png).

## Files

| Path | Content |
|---|---|
| `cad/enclosure-5in.sc` | parametric SolidCraft design (source of truth) |
| `step/enclosure-5in-assembly.step` | case parts, assembled |
| `step/cradle-assembly.step` | cradle and clamp bar, in table position |
| `step/*.step` | single parts |
| `stl/*.stl` | print files, in print orientation, standing on z = 0 |

The design uses the coordinates of Elecrow's STEP model
(`3D file/advance-hmi5_0-20260116.stp` in
[Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480](https://github.com/Elecrow-RD/CrowPanel-Advance-5-HMI-ESP32-S3-AI-Powered-IPS-Touch-Screen-800x480)):

- x and y as seen from the back of the board;
- the screen faces -z.

The Elecrow model itself is not included in this repository. It was used
locally for an interference check, together with placeholder boxes for the
cell (on its foam, 1 mm above the module), the fuel gauge (PCB, both JST-PH
sockets with mated plugs, the M2.5 screw heads under the board), the speaker, the switch and the mated
BAT, SPK and I2C-OUT plugs. Only two intended contacts remain:

- the speaker crush ribs on the speaker rim;
- the module pads on the stock back cover.

The cradle was checked the same way: the device copy seated at 62° with
placeholders for the module, the tip, the head and the strain relief. The only
overlaps are the intended ones: the tip in the port, and the tip 1.1 mm into the
head.

The STL files are tessellated from the STEP files with gmsh (OpenCASCADE). All
of them are watertight, and their volumes match the CAD within 0.1 %.

## Parts and print settings

Material: PETG. Layer height 0.2 mm, 4 perimeters (the insert bosses need
them), 20-25 % gyroid infill. No supports, except the enforcer under the
magnetic-cable slot roof (below).

| Part | STL | Qty | Orientation in the STL |
|---|---|---|---|
| Bezel (front frame and side walls) | `bezel.stl` | 1 | face down |
| Back cover | `back-cover.stl` | 1 | outer face down, ribs up |
| Switch blank (only without a switch) | `switch-blank.stl` | 1 | body down, plug tab pointing up |
| Charging cradle | `cradle.stl` | 1 | as it stands on the table; 15 % infill is enough |
| Cradle clamp bar | `cradle-clamp-bar.stl` | 1 | flange down |

Notes:

- The openings in the bezel walls (TF, BOOT/RESET, switch lever) are short
  bridges.
- The magnetic-cable slot runs from the bottom edge to the USB-C port. Its
  roof is a bridge about 50 mm long (y), 2.2 mm wide (the outer wall) plus
  the screw boss above it. Its lower end hangs from the bottom wall. The
  entry is 2 mm wider in the bottom wall and leads in with a 45° chamfer.
- **Paint a support enforcer under the slot roof** (only there). The roof also
  guides the head, so it should not sag.
- Cradle: the head and cable channels open upwards or sideways. The cable
  groove (5.5 mm wide, 4.5 mm deep, closed on both sides), the weight pockets and the foot
  pockets are on the bottom and print as short bridges.

## Bill of materials

| Item | Qty | Where |
|---|---|---|
| Heat-set insert M3 x 5.7 (3DJake / ruthex type; hole Ø 4.0 mm, 6.7 mm deep) | 4 | bezel bosses |
| Countersunk screw M3 x 8 (ISO 10642 / DIN 7991) | 4 | back cover to bezel |
| LiPo 606090 (Hosify), 4000 mAh, PCM + JST-PH 2.0 lead | 1 | back cover pocket |
| EVA or neoprene foam, 1 mm, about 90 x 60 mm, adhesive on both sides | 1 | holds the cell on the back cover |
| Foam ring, 1 mm, OD 28 / ID 25.5 mm (rim only; cut from single-sided foam) | 1 | between speaker rim and back cover |
| Adafruit MAX17048 fuel gauge #5580 (with its JST-PH jumper cable) | 1 | standoffs next to BAT |
| Heat-set insert M2.5 x 4 x 3.5 (hole Ø 3.1 mm) | 2 | fuel-gauge standoffs |
| Low-head screw M2.5 x 5 or x 6 (ISO 7380, head ≤ 1.6 mm) | 2 | fuel gauge, plated holes at the header edge; only 0.2-0.3 mm stays below the heads. x 6 fits as well: 4.4 mm below the 1.6 mm board, the insert hole is 4.6 mm deep |
| Hot glue | - | cable at the cradle exit |
| Mini slide switch SS12D00G (8.6 x 3.6 x 3.6 mm body, 4 mm lever), optional | 1 | bottom edge, in the battery lead |
| Speaker 28 mm, 8 Ω, about 5 mm thick | 1 | ring behind the rear grille |
| HY2.0-4P lead for I2C-OUT, PH 2.0 2-pin lead for BAT, thin silicone wire, heat-shrink | - | wiring |
| TOPK magnetic USB-C cable (oval head 6.7 x 11.7 mm) | 1 | tip stays in the device, head in the cradle |
| Heat-set insert M3 x 5.7 | 2 | cradle tower (clamp bar) |
| Socket head screw M3 x 8 | 2 | clamp bar |
| Self-adhesive rubber feet Ø 10 mm, 1.5-2 mm thick | 5 | cradle bottom (0.8 mm pockets, so they stand proud) |
| PVC electrical tape, 0.13-0.18 mm, 2 layers about 6.5 x 25 mm | 1 | on the head's top face, clamped by the bar |
| Steel flat bar 20 x 5 mm: 110 mm + 25 mm long (about 105 g), or steel/lead shot in epoxy; optional | - | weight pockets (21 x 7 mm section) under the seat and the tower, glued in |

Insert sizes come from the parameters `ins3_d`, `ins3_depth` and `boss3_d`.
Change them to match other inserts; the insert maker's hole diameter applies.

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

- The gauge sits next to the BAT connector, with its two JST-PH sockets facing
  the battery. The pack's lead (from the PCM at the lower-x end) reaches it,
  and so does the short jumper to BAT.
- Plug both JST-PH cables in before you screw the board on.
  - The sockets are 5.6 mm tall. The back cover has a 1 mm recess over them and
    over the mated plugs, which leaves 0.4 mm of clearance.
  - Measure the socket height on your board first (clone connectors vary). If
    it is more than 5.6 mm, set `fg_h` to the measured value; the recess `fg_rec`
    follows. Then re-export.
  - The board is screwed at the two plated holes at the header edge. The two
    holes at the JST edge sit on locating pins (Ø 2.3 mm, shoulder Ø 3.2 mm),
    because a screw boss there would hit the sockets.
- I2C: cut the CrowPanel's supplied HY2.0-4P cable (2.0 mm pitch) and solder its
  free end to the VIN, GND, SCL and SDA holes on the opposite long edge. VIN
  goes to the 3.3 V pin of I2C-OUT. The STEMMA QT sockets stay unused.
  - Insert the wires from the component side and lead them straight out past
    the board edge at x = 12, toward the left bezel wall. Keep them away from
    the screw standoffs next to the VIN and QST pads.
  - Trim the pins flush on the underside. Only 1.8 mm is left below the board.
- On the back of the board:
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

## Assembly

1. Press the inserts in with a soldering iron at about 230-245 °C for PETG:
   - 4 x M3 into the bezel bosses (from the back);
   - 2 x M2.5 x 4 into the fuel-gauge standoffs in the back cover;
   - 2 x M3 into the top of the cradle tower (behind the head channel).

   Keep each insert flush with the surface or 0.1 mm below it.
2. Back cover:
   - Stick the double-sided foam pad into the battery pocket and press the cell
     onto it, protection PCB toward the fuel gauge (low x). The cell hangs from
     the cover; the ribs locate it sideways. Two ribs on the bezel's right side
     stop it at the far end.
   - Put the 1 mm foam ring into the speaker ring. Press the speaker in, rim
     first (cone toward the grille). The three crush ribs hold it, and the
     magnet side stays free toward the module.
   - Wire the fuel gauge: I2C lead soldered, JST-PH cables plugged in. Then
     put its JST-edge holes onto the two locating pins and screw the header
     edge to the two standoffs with 2 x M2.5 x 5 (or x 6) low-head screws. Its components
     face the back cover, and the JST-PH sockets point toward the battery.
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
   - The cell sits on 1 mm of foam on the cover. Below it is about 1 mm of free
     swelling room to the module's flat stock back cover (`bat_gap` = 2.4 mm), so
     the cell does not rest on the module.
### Openings

| Edge (back view) | Opening |
|---|---|
| right | USB-C with the magnetic tip; open slot from the port to the bottom edge for the cradle's cable head |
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
| `bat_gap` | 2.4 mm | foam + swelling allowance above the cell; sets the case depth |
| `bat_x0`, `bat_y0` | 44.5, 10 mm | position of the pack (PCM end) |
| `fg_l`, `fg_w`, `fg_t`, `fg_h` | 25.4, 20.32, 1.6, 5.6 mm | fuel-gauge PCB (long side along y), thickness, JST-PH socket height |
| `fg_x0`, `fg_y0` | 12, 40 mm | fuel-gauge corner; the JST-PH edge is at `fg_x0 + fg_w` |
| `fg_hole_in`, `fg_so`, `fg_rec` | 2.54, 5.0, 1.0 mm | hole inset (20.32 x 15.24 pattern), standoff height, socket recess in the back cover (`fg_h` + 0.4 − `fg_so`) |
| `ins25_d`, `ins25_depth`, `boss25_d` | 3.1, 4.6, 5.6 mm | M2.5 insert holes and standoffs |
| `sw_l`, `sw_w`, `sw_h` | 8.6, 3.6, 3.6 mm | slide switch body |
| `sw_slot`, `sw_slot_h`, `sw_x` | 6, 2.2, 50 mm | lever slot and switch position |
| `spk_d`, `spk_t`, `spk_x`, `spk_y` | 28, 5, 16, 18 mm | speaker diameter, thickness, position |
| `spk_fit`, `spk_gasket` | 0.3, 1 mm | ring = `spk_d + spk_fit`, foam ring under the rim |
| `wall`, `lip`, `lid_t`, `clr` | 2.2, 2, 2.4, 0.4 mm | walls, front lip, back cover, module clearance |
| `gapL`, `gapR` | 5.4, 7 mm | side space next to the module (screw bosses, battery overhang) |
| `ins3_d`, `ins3_depth`, `boss3_d` | 4, 6.7, 7.2 mm | heat-set insert holes and bosses |
| `tip_out`, `tip_w`, `tip_h` | 4.3, 10.8, 7.7 mm | magnetic tip: protrusion beyond the housing edge (5.3 mm beyond the PCB edge), oval collar |
| `mag_w`, `mag_h`, `mag_l`, `mag_ovl` | 11.7, 6.7, 15.8, 1.1 mm | magnetic head: oval section, rigid length, depth the tip sinks into it |
| `relief_l`, `relief_d`, `cable_d` | 14.1, 6.6, 3.5 mm | strain relief and cable |
| `mag_clr` | 0.4 mm | slot clearance per side |
| `cr_angle` | 62° | cradle screen angle from the table |
| `lip_h`, `lip_t`, `rest_h`, `rest_t`, `base_t` | 5, 3, 45, 5, 5 mm | cradle front lip, back rest, minimum base thickness |
| `foot_d`, `foot_h` | 10.5, 0.8 mm | rubber-foot pockets (feet 1.5-2 mm thick stand proud) |

Constraints when changing values:

- The pack must end before the right wall:
  `bat_x0 + bat_pcm + bat_l <= modX1 + clr + gapR - 0.5 mm`.
- The fuel gauge needs `bat_t + bat_gap >= fg_so + fg_t + 1.6 mm (screw head) + 0.2 mm`.
- A thicker pack (`bat_t`) makes the case deeper automatically.

After a change, re-export the STEP files and tessellate the STL files from
them.

## Cradle assembly

1. Press 2 x M3 inserts into the top of the tower (see Assembly step 1).
2. Glue the steel weights into the two weight pockets, then stick the five
   rubber feet into their pockets.
3. Lay the cable head into its pocket, long axis along the channel and front
   face toward the device side, with the strain relief behind it.
4. Lay the cable in: down the side slot, then along the groove under the base
   to the back. Add a drop of hot glue at the exit.
5. Put two layers of PVC tape on the head's top face. Then screw the bar on with
   2 x M3 x 8.

## Charging cradle

The cradle holds the device on its bottom edge, leaning against a back rest at
`cr_angle` (62°). A 5 mm front lip stops it from sliding forward, below the
display window. The back rest is open over the speaker grille, and the seat
has a relief for the switch lever. BOOT/RESET and the microphone stay free.

**Magnetic cable.**
- The tip stays plugged into the device. It ends 4.3 mm beyond the module
  edge, inside the case.
- The cable head is clamped in the tower on the left side (seen from the
  front), with its long axis parallel to the tip's (the head mates only at
  0°/180°).
- The case has a slot from the USB-C port down to its bottom edge, 7.5 mm
  wide (head 6.7 + clearance), with a 45° lead-in at the bottom edge.
- When the device is set into the cradle, the head slides up this slot.
  The magnet pulls the tip onto it over the last few millimetres; it pulls in
  from about 3.5 mm.
- A normal USB-C cable still fits through the same slot, as long as its plug
  housing is at most 7.5 mm thick.

**Cable path.**
- The head (15.8 mm), strain relief (14.1 mm) and cable lie in a channel that
  is open at the top of the tower.
- The clamp bar closes the channel; two M3 x 8 go into the inserts behind
  the channel. The bar's cavity leaves 0.15 mm around the head. Put two layers
  of PVC tape (0.13-0.18 mm each, about 6.5 x 25 mm) on the head's top face,
  the 7 mm face under the bar. That gives about 0.1-0.2 mm interference, so the
  bar clamps the head when screwed down.
- The head cannot move backwards, because the narrower strain-relief channel
  forms a shoulder behind it.
- The magnet pulls the head forwards (toward the device), and only the clamp
  holds it there. If it creeps, add a drop of hot glue between the head's rear
  shoulder and the pocket.
- The head pocket sits 0.3 mm (`cr_gap`) toward the back rest, where the
  device actually rests.
- The cable leaves the tower's left end and runs down a slot open to the side
  (8 mm deep, so it can bend gently). A widened corner at the bottom leads it
  into the groove under the base, which runs to the back. Lay it in and fix it
  with a drop of hot glue at the exit.

**Setting the device in.** Lower it into the cradle with its left (USB) side
next to the tower but **3-4 mm away from it**. That leaves 1-2 mm between the
tip and the head's rim, and stays inside the magnet's 3.5 mm pull-in range.
- The head enters the slot from below. Once the bottom edge rests on the seat,
  the magnet pulls the device the last millimetres onto the tip.
- Do not push it against the tower while lowering it. The tip sinks 1.1 mm into
  the head, so it would catch on the head's rim. Mated, the case is 0.9 mm from
  the tower face, so it catches whenever it is closer than 0.9 + 1.1 = 2.0 mm.

**Taking it out (one hand).** Push the device about 3 mm to the right along the
seat, away from the tower, so the magnet lets go. Then lift it out.
- The cradle has nothing on the device's right side, so it slides freely.
- A tilting peel is not possible in this cradle. The tip sits 1.1 mm deep in
  the head's recess, and every tilt the cradle allows would first move it
  sideways inside that recess.
- Lifting the USB end first is therefore not recommended. It loads the head
  sideways and can lift the tower end of the cradle.
- If the straight pull turns out too stiff on the real cable, a later version
  could mount the head so it can tilt.

**Stability.** The cradle weighs about 120-150 g at 15 % infill. Two weight
pockets hold about 100 g of steel: one under the seat, and a smaller one under
the tower, where the release force acts. With the five rubber feet they keep
the cradle on the table when the magnet lets go.

## Open points

- The switch is still the SS12D00G default (see "Switch current" above).
- Check the pull-in on the real parts. If the magnet does not pull the device
  the last millimetres, make the seat slope slightly toward the tower, or
  reduce `cr_gap`.
