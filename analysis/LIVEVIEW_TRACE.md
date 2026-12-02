# LiveView & ViewParamManager Trace (`gang100.bin`)

## 1. Key Symbols & Addresses

| Symbol / Role | Address | Notes |
|---|---|---|
| `g_ViewParamManager` (RAM struct) | `0x00030C44` | `+0x00` = `initialized` (`0x00030C44`), `+0x04` = `ready` (`0x00030C48`) |
| Dirty bitmask / view table | `0x00178120` | Zeroed by `0xE07ABFF6` inside `InitializeViewParamManager()` |
| ClientView array `[0..1]` | `0x001782D0` | `+0xE98` bitmask, `+0xF70` lock counter, `+0xF74..0xF78` flags; default template `0x00177288` (`0xE98` bytes) |
| ViewParam count check | `0x00032C4C + 0x724` (`0x00033370`) | Must equal `0x343` (835), else asserts line `0x9c` in `0xE07AB0EE` |
| `InitializeViewParamManager()` | `0xE07AB0EE` | `void fn(void)` — initializes `0x00178120` & `0x001782D0`, verifies `0x343`, sets `[0x00030C44] = 1` |
| `ViewParamManager_SetReady()` | `0xE07AB154` | `void fn(void)` — copies `0x00177288` -> `0x001782D0` (`0xE98` B), sets `[0x00030C44 + 4] = 1` |
| `ViewParamManager_LockCopying()` | `0xE07ABA6C` | Checks `[0x00030C44] != 0` (else asserts `"ViewParamManager_LockCopying() Not initialized!"` @ `0xE07ABDBC`) |
| GUIShootInfo/View init wrapper | `0xE05ABEE0` | One-shot guard `[0x0001EDC8]`; calls `0xE07AB0EE`, ~30 service initializers, then `0xE07AB154`, sets `[0x0001EDC8] = 1` |
| Thunk to `0xE05ABEE0` | `0xE052950C` | Called at `0xE0A15BFA` |
| `process_StarLiveViewApp` | `0xE0A15BE2` | Checks `GUI_LOCK_OFF` (`0x100000B3`), calls `0xE052950C`, then transitions to LiveView |
| `StartLiveViewApp` | `0xE064B4F6` | Main LiveView app entry (continues at `0xE064B78C`) |

---

## 2. Disassembly Summary

### 2.1 `InitializeViewParamManager()` (`0xE07AB0EE..0xE07AB152`)
1. Reads `r0 = [0x00030C44]`; returns immediately if already non-zero (`0xE07AB0F8`).
2. Calls `0xE07ABFF6(0x00178120)` to zero `0x1B * 4 = 108` bytes at `+0x00` and `+0x6C`.
3. Initializes `0x001782D0` (`r5`): zeroes `+0xF70` (lock counter), `+0xF74..0xF78`, and `+0xE98` bitmask via `0xE07ABFF6`.
4. Verifies `[0x00032C4C + 0x724] == 0x343` (`0xE07AB130..0xE07AB13C`, else asserts).
5. Sets `[0x00030C44] = 1` (`0xE07AB14E`).

### 2.2 `ViewParamManager_SetReady()` (`0xE07AB154..0xE07AB178`)
1. Copies `0xE98` bytes from ROM/RAM template `0x00177288` into `0x001782D0` (`0xE07AB16A`).
2. Sets `[0x00030C44 + 4] = 1` (`0xE07AB176`).

### 2.3 Boot / Startup Caller Chain (`gang100.bin`)
ROM-wide `BL` and literal-pool scan shows `0xE07AB0EE` and `0xE07AB154` each have **exactly one** caller:
- `0xE05ABEE0` (`[0x0001EDC8]` one-shot):
  - `0xE05ABEEA`: `bl 0xE07AB0EE` (`InitializeViewParamManager`)
  - `0xE05ABEEE..0xE05ABF52`: 30+ `GUI` Shoot/ViewParam info sub-initializers (`0xE0887D62..0xE05F2564`)
  - `0xE05ABF56`: `bl 0xE07AB154` (ready = `1`)
  - `0xE05ABF60`: `[0x0001EDC8] = 1`
- Called via thunk `0xE052950C` (`BL @ 0xE0A15BFA`) inside **`process_StarLiveViewApp` (`0xE0A15BE2`)**:
  - Callers of `process_StarLiveViewApp`: `0xE043C1B8` and `0xE0A15FB6`.

**Why QEMU skipped initialization:**
In QEMU boot (and when bypassing sequencer startup directly via `R8_OPEN_MENU`), `process_StarLiveViewApp` (`0xE0A15BE2`) did not run (`0xE043C184..0xE043C1B6` checks mode/state flags from camera sequencer/hardware). Calling `StartLiveViewApp` (`0xE064B4F6`) directly therefore left `[0x0001EDC8]`, `[0x00030C44]`, `[0x00030C48]`, and the ~30 GUI ShootInfo services uninitialized, triggering `"ViewParamManager_LockCopying() Not initialized!"` (`0xE07ABDBC`).

---

## 3. Initial `StartLiveViewApp` (`0xE064B4F6 -> 0xE064B78C`) Guards Observed
- `0xE064B504..0xE064B51A`: Initializes `"GUILiveViewTSM"` and `"GuiDialItemInfo"` once (`[0x000153EC + 0x60]`).
- `0xE064B7C0..0xE064B7D2`: Checks `[0x000153EC + 4] & 1` via `0xE0AEA906(0xE064A639)`; returns `1` early if busy/aborted.
- `0xE064B7EE..0xE064B84C`: Mode & state checks (`0xE0887146`, `0xE0828AB2`, `0xE07E15BC`, `0xE0AC18EC`, `0xE0648DF4`, `0xE052951A` -> `0xE05ABF64(2)`, `0xE0648D5C` timer/dialog judge).
- `0xE064B8B4..0xE064B8CA`: Creates LiveView HUD dialog via `0xE065FCF2` (`DlgLiveView.c`).

---

## 4. Recommended Strategy for Step 2.2
In the `R8_OPEN_MENU=3` / `'L'` key handler (`wake__` in `cpu-exec.c`), call **`0xE052950D`** (`0xE052950C | 1`, Thumb — runs `0xE05ABEE0()` idempotently via `[0x0001EDC8]`) right before calling **`StartLiveViewApp`** (`0xE064B4F7`), instead of only setting `[0x00030C44] = 1` manually. This initializes **all ~30 GUI ShootInfo/ViewParam services** together with `ViewParamManager` cleanly. Then capture a 20s headless log and resolve any remaining downstream LiveView/EVF guards (`0xE064B7C0`, `0xE0648D5C`, EVF/LCD switch, NoLens, Card) one small patch at a time.

---

## 5. Step 2.2b — ROOT CAUSE của race `ViewParamManager_LockCopying() Not initialized!` (ĐÃ SỬA)

### Nguyên nhân thật (đọc từ ROM, không phải suy đoán)
| Địa chỉ | Vai trò | Guard đọc từ literal |
|---|---|---|
| `0xE05ABEE0` | wrapper khởi tạo (gọi `0xE07AB0EE` + ~30 service khác) | **`[0x0001EDC8]`** (`0xE05ABF70`) |
| `0xE07AB0EE` | `InitializeViewParamManager` | **`[0x00030C44]`** (`0xE07AB4D0`) |
| `0xE07ABA6C` | `ViewParamManager_LockCopying` | **`[0x00030C44]`** (`0xE07ABC10`) → nếu 0 thì assert `0xE07ABDB8` |

⇒ **Hai cờ khác nhau.** Khi `[0x0001EDC8]` đã != 0 (được set bởi đường khác) thì
`0xE05ABEE0` **return sớm**, `0xE07AB0EE` **không chạy**, nên `[0x00030C44]` vẫn = 0.
Sau đó `StartLiveViewApp` (`0xE064B4F6`) → `0xE064B850` → `0xE052951A` → `0xE05ABE3E`
→ `0xE07B4752` → `0xE07B4578` → `LockCopying` → **assert `GUI::ViewParamManager.c:1265`**.
Đây là lý do **ngẫu nhiên theo timing** (34ms vs 35ms `gfx_tick #1`).

### Cách sửa (trong `cpu-exec.c`, stub `lv_stub__` @ `0xE0044700`)
Gọi thẳng `0xE07AB0EE` **trước** mọi thứ — nó có guard riêng `[0x00030C44]` nên **idempotent**,
đảm bảo cờ init đúng bất kể `[0x0001EDC8]` ra sao. Stub 30 byte:

```
push {r4, lr}
bl   0xE07AB0EE   @ InitializeViewParamManager (guard [0x30C44]) <-- CHỐT RACE
bl   0xE0825718   @ LV_ACTIVE = 1, LV_PAUSED = 0
bl   0xE0886C76   @ populate INFO screen defaults
bl   0xE052950C   @ 30 ViewParam calculators + SetReady
movs r0,#0 ; movs r1,#0 ; movs r2,#0
bl   0xE064B4F6   @ StartLiveViewApp
pop  {r4, pc}
```

> Ghi chú: bản stub 14 byte chỉ gọi `StartLiveViewApp` (thiếu 3 bước init) render ra
> `nonzero_rgb=0`; phải dùng stub đầy đủ 30 byte ở trên.

### Verify — 3/3 lần liên tiếp
```
run 1: ASSERT4=0 nonzero_rgb=5845 tick=34ms
run 2: ASSERT4=0 nonzero_rgb=5845 tick=35ms
run 3: ASSERT4=0 nonzero_rgb=5845 tick=34ms
```
`gfx_tick #1` lệch nhau 34/35ms mà **không còn assert** ⇒ race đã bị loại.

---

## 6. Step 2.3 — Regression 3 màn hình `720×480` (3:2) — 3/3 PASS

| Màn hình | Biến môi trường | ASSERT4 | nonzero_rgb | Ảnh |
|---|---|---|---|---|
| Menu | `R8_OPEN_MENU=1 R8_TABID=9` | 0 | 241117 | `analysis/frame_menu_final.png` |
| Quick Control | `R8_OPEN_MENU=2 R8_OLC_FORCE=1 R8_NO_ALERT=1` | 0 | 205498 | `analysis/frame_olc_final.png` |
| **LiveView** | `R8_OPEN_MENU=3 R8_OLC_FORCE=1 R8_NO_ALERT=1` | **0** | **5845** | `analysis/frame_lv_final.png` |

Crop kiểm chứng: `/tmp/r8_native_fb.ppm` → `(152, 30, 872, 510)` = `720×480` (3:2).

LiveView render được: `P`, `[ ] 0`, icon pin, `AWB`, IS `OFF`, zoom `OFF`, thang đo
`-|-|-|-|-`, `FHD`, `DISP`.

### Chưa làm (Task 2 — tuỳ chọn)
`Tv`/`Av`/`ISO` ở cạnh dưới chưa hiện vì phụ thuộc tham số ống kính/máy ảnh
(`GuiParam(0x12B)` `0xE05EE57C`, `GuiParam(0x12F)` `0xE07C5742`) — model chưa có lens.
