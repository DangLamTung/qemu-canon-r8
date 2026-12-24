# Canon EOS R8 (`1.5.0`) — QEMU Emulation + Magic Lantern Port

A QEMU machine (`-M canon-r8`) and a working **Magic Lantern** port for the **Canon EOS R8** on
firmware **`1.5.0`** (`gang100.bin`, DIGIC X / Prima, dual Cortex-A9). Everything here was
developed against a real body and a real NAND dump — the emulator exists so that ML can be
developed and regression-tested without touching the camera.

> **No Canon firmware is distributed in this repository.** You must supply your own
> `gang100.bin` dump of firmware `1.5.0` from the camera you own. See
> [Legal](#legal--no-firmware-included).

---

## What is verified working

| Area | State |
|---|---|
| QEMU `-M canon-r8` boot → Canon UI → LiveView | ✅ runs, boots the stock firmware from ROM |
| `autoexec.bin` → Magic Lantern | ✅ **runs on real R8 `1.5.0`** |
| Magic Lantern core (menu, tasks, modules, FIO to SD) | ✅ boots to LiveView, writes `MAGIC.CFG` |
| Global Draw + Cropmarks (`XPan 2.71:1`) | ✅ on emulator and real hardware |
| Dedicated compositor layer (`XCM[2]`, `900×600` RGBA) | ✅ Zico / `XimrExe` path reversed and used |
| White Balance Shift (`PROP_WBS_BA` / `PROP_WBS_GM`) | ✅ closed loop, write **only on `SET`** |
| `fsgui` module — Film Shelf / Colour Creator / White Balance UI | ✅ runs, injects Picture Style via `0x04010001` |
| No-mouse-lock Web GUI for the R8 body | ✅ `scripts/r8_gui.py` (MJPEG + clickable rear panel) |

### Full Demo Video (Boot → Canon Menu → LiveView → Magic Lantern + XPan `2.71:1` → Film Simulation)

* **[`docs/r8_full_demo.mp4`](docs/r8_full_demo.mp4)** *(62 s, H.264 — recorded directly from QEMU `-M canon-r8`)*

### Screenshots (from the emulator)

LiveView, stock firmware | LiveView with the `XPan 2.71:1` cropmark
---|---
![LiveView](docs/img/liveview.png) | ![XPan 2.71:1](docs/img/xpan271.png)

LiveView HUD with the Magic Lantern status bar:

![LiveView HUD](docs/img/liveview_hud.png)

`fsgui` module — Film Shelf, Colour Creator and White Balance Shift:

![Film Shelf](docs/img/film_shelf.png)
![Colour Creator](docs/img/colour_creator.png)
![White Balance](docs/img/white_balance.png)

---

## Quick start

```bash
# 1. build QEMU (macOS arm64; see BUILD.md for Linux)
./scripts/bootstrap_macos.sh

# 2. put your own ROM dump here (NOT committed)
#    qemu_model/flash/gang100.bin      - 64 MiB, mapped at 0xE0000000

# 3. run the emulator
./scripts/run_r8.sh                      # or: ./scripts/run_r8_gui.sh  -> http://127.0.0.1:8787

# 4. regression suite (must stay PASS=7 FAIL=0)
./scripts/test_r8_suite.sh
```

### Building Magic Lantern

```bash
./scripts/build_r8_ml.sh        # core autoexec.bin + R8_150.sym + 5 modules, then ROM boot audit
```

The script installs a **single synchronised artefact set** so `R8_150.sym` can never be newer
than the `.mo` files compiled against it, and finishes with the ROM boot audit
(`checks OK=24`).

### Building the `fsgui` module

```bash
make -C ml_build_r8_150/modules/fsgui CROSS_COMPILE=arm-none-eabi-
```

---

## Repository layout

```
qemu-eos-master/           QEMU 6.1.93 fork; the R8 machine is hw/arm/r8.c
qemu_model/                machine model data (ROM/flash is NOT committed)
scripts/                   build, run, GUI, ROM audit helpers
sd_card/                   virtual SD-card tree used by the emulator + ML assets
ml_build_r8_150/           Magic Lantern source tree configured for R8 1.5.0 (not committed)
build_R8_150_menu/         built ML artefact (committed so emulator runs out of the box)
docs/img/                  screenshots used by this README
analysis/                  reverse-engineering notes, addresses, audits, plans
```

Key documents:

* [`BUILD.md`](BUILD.md) — toolchain and build instructions
* [`RUN_MACOS.md`](RUN_MACOS.md) — running on macOS (arm64)
* [`FINDINGS.md`](FINDINGS.md) — what the ROM does, and what was measured
* [`analysis/ZICO_ARCHITECTURE.md`](analysis/ZICO_ARCHITECTURE.md) — Zico / `XCM` / `XimrExe` architecture
* [`analysis/R8_150_AUDIT.md`](analysis/R8_150_AUDIT.md) — address audit + real-hardware bring-up findings
* [`analysis/R8_RF_LENS_TO_AF_END_TO_END.md`](analysis/R8_RF_LENS_TO_AF_END_TO_END.md) —
  RF lens → AF end-to-end chain on R8 `1.5.0`: mount detect, Vdd2/MIF power-up, handshake
  (MIF/FSCU/UART), lens ID/EEPROM/adapter, DAF data, `Tvaf` AF state machine, `EFLensLib`
  EMD motor commands, `AfStart NG` failure codes, the ML property API, and the `FA_*` factory surface
* [`analysis/KEYMAP.md`](analysis/KEYMAP.md) — QEMU key mapping for the R8 body
* [`analysis/REF_CANON_R5_MOD.md`](analysis/REF_CANON_R5_MOD.md) — reference card for
  [`WhiteAvocad0/canon-r5-mod`](https://github.com/WhiteAvocad0/canon-r5-mod) (EOS R5 `2.2.1`
  resident XPan mod): addresses, the `frame_native` + `0xE20CFC64` framing-table mechanism,
  and its evidence boundaries

---

## C-RAW / CRX / CRM research (Canon EOS R8 `1.5.0`)

Static ROM work and camera tests on the three ways the R8 can store raw movie data. Every claim in these notes is tagged
`[V]` verified, `[I]` inferred or `[U]` unknown. No video files are published here; the notes quote sizes read from the
clips.

| Format | What it is | State |
|---|---|---|
| Uncompressed 14-bit `.MLV` | no compression | records |
| CRX lossless (14/12/10-bit, `.MLV`) | prediction + short codes, same numbers back out | records and decodes |
| **CRM (lossy CRX, `.CRM`)** | wavelet + rounding, Canon "Cinema RAW Light" container | **records on the camera** (first clips 2026-12-24: 31 frames, and 118 s at about 32 MB/s); picture quality not yet judged |

Start with [`analysis/RAW_CRX_CRM_COMPARISON.md`](analysis/RAW_CRX_CRM_COMPARISON.md): how each format works, measured
sizes, whether the lossy bitrate can be set, and 4K without the crop. Lossy details are in
[`analysis/CLAUDE_CRAW12_ROUND4.md`](analysis/CLAUDE_CRAW12_ROUND4.md) (profile 5, 12-bit and QP),
[`analysis/CRM_FINAL_REVIEW_AND_PLAN.md`](analysis/CRM_FINAL_REVIEW_AND_PLAN.md) and
[`analysis/CRM_FINISH_PLAN.md`](analysis/CRM_FINISH_PLAN.md). Other notes: `CRX_R8_RESULTS.md`, `R8_CRX_LOSSLESS_RE.md`,
`CRX_6K_FEASIBILITY.md`, `CRX_TEST_GUIDE.md`, `RAW_4K_FULL_WIDTH.md`, `CRM_*` and `CLAUDE_CRX_*` in `analysis/`.

### Viewing the clips: my MLV App fork

**[github.com/DangLamTung/MLV-App](https://github.com/DangLamTung/MLV-App)** (fork of
[ilia3101/MLV-App](https://github.com/ilia3101/MLV-App), branch `claude/crx-r8`) decodes the R8's CRX clips. The patches that
also open `.CRM` files and add R8 colour data are in [`analysis/mlvapp_crm/`](analysis/mlvapp_crm/) and are not yet pushed to
the fork. The built app opened two CRM clips without crashing; whether the picture is right is not yet checked.

---

## The R8 body Web GUI

`scripts/r8_gui.py` serves a zero-mouse-lock control surface for the emulated R8 at
`http://127.0.0.1:8787`: a clickable rear panel (D-Pad, `SET`, dials, `MENU`, `TRASH`), a live
status bar, restart, and an MJPEG LiveView stream.

```bash
./scripts/run_r8_gui.sh                      # default: LiveView
./scripts/run_r8_gui.sh --mode ml-menu       # boot straight into the ML menu
```

---

## Real-hardware bring-up fixes (Canon EOS R8 `1.5.0`)

Testing the QEMU-verified build on a real Canon EOS R8 (`1.5.0`, internal `5.7.9 0022(0b)`)
surfaced four hardware-only issues that are now fixed in the synchronized build (`PASS=7 FAIL=0`):

1. **`Prima::SensorDriverState.c:2858 / 2841` boot race:** Disabled `SENSOR_DRIVER_STATE`,
   `CONFIG_RAW_LIVEVIEW`, `CONFIG_MMU_REMAP`, and `CONFIG_SGI_HANDLERS` during bring-up; wait for
   Canon's `0x16038` / `0x1603C` sensor-driver pointers before `ml_init` and pace `task_create()`
   with `msleep(40)`.
2. **ML Menu auto-closing after ~1 s:** `menu_ensure_canon_dialog()` checked
   `CURRENT_GUI_MODE != 0xC053`; on R8 (`XCM[2]` dedicated layer), bypassed that check and kept
   `XCM[2]` gently refreshed while the menu is open.
3. **LiveView freeze / FPS drop:** Lowered `livev_hiprio_task` priority to `0x1d` (below Canon
   `ImgSche` / `GuiMainTask`) and reduced its cadence to `5 Hz` (`msleep(200)`).
4. **XPan `2.71:1` vs Canon HUD controls:** Pressing Canon's `INFO` button cleanly toggles
   between Canon's HUD overlays (`LV_OVERLAYS_MODE != 3`) and clean LiveView with solid-black
   XPan `2.71:1` bars (`LV_OVERLAYS_MODE == 3`).

---

## Legal — no firmware included

* This repository contains **only** original source code, build scripts and documentation.
* It does **not** contain, and must not contain, any Canon firmware image (`gang100.bin`),
  Canon binaries, Canon fonts/icons extracted from ROM, or third-party commercial film LUTs.
* To run the emulator you need firmware `1.5.0` dumped from **your own** camera body.
* Magic Lantern is licensed under the **GNU GPL v2**; see `ml_build_r8_150/COPYING` in a
  fetched tree. QEMU is licensed under GPLv2 as well.
* "Canon", "EOS" and "Picture Style" are trademarks of Canon Inc. This project is not
  affiliated with or endorsed by Canon Inc.
