# R8 CRM: Bayer-to-memory path and the variables still unknown (v2.2.1, Engine::RawPro & PprchMvRawPro front-end breakthrough + review fixes)

Date: 2026-12-20. Static analysis of `qemu_model/flash/gang100.bin` (FW 1.5.0, base 0xE0000000, Thumb-2).

This v2 replaces v1. v1 mixed verified facts with guesses and contained errors; section 7 lists them.

Every claim below carries a tag:

- **[V]** verified instruction by instruction in the ROM, with the address given;
- **[I]** inferred from verified facts but not proven;
- **[U]** unverified or open.

---

## 1. Bottom line

1. **[V]** The CRM back-end runs when forced: MVR SetIns CRM → EDW type 3 → StartupEncoder → ALGSMGR PrepareEncode. Run logs run19–42 and run51 show `SetIns CRM`, `EDW Create [3,…]` and `algsmgrPrepareEncode 18`.
2. **[V]** No CRM frame gets encoded with real Bayer pixels.
   - `0xE05AF624` operates on a 1,632-byte (`0x660`) slot entry in `edw+0x130` (returned by `0xE05AF35E`, **not** the 56-byte `work+0x48` Bayer array) and skips `ALGSMGR_StartEncode` only when `[r4+0x84]!=0 && [r4+0x40]==0 && [r4+0x28]==0`.
   - In stock state (without `rawflag bit0`), `GetRawMovieMainAddr` (`0xE0A9EC0C`) returns 0 via branch A of `0xE0CA4044`.
   - On hardware when `crm_exp` forces `rawflag bit0` + `PROP 0x0A` (Tests #55, #57c, #57e), **non-zero Pool 10 addresses** (`0x1393EC00`, `0x15013A00`, `0x1A867200`) **do** reach `EncDrvWrapperRaw` (`work+0x48`), **but the buffer bytes remain untouched `0xFFFFFFFF`**, proving the ISP front-end never DMA'd Bayer pixels into them.
3. **[V]** `GetRawMovieMainAddr` returns 0 unless both of these hold:
   - `[[0x8E60]+0x6C]` bit0 (rawflag bit0) = 1;
   - the global `[0x8E7C]` ≠ 2.

   When both hold, it returns the u64 at `0x108C78 + [0x8E78]*40 + 8`.
4. **[V]** There are **two** stock writers of rawflag bit0:
   - **`0xE0A9D6E2`** (RecReady; callers `0xE0720D80`, `0xE0721CFE`, `0xE0721D9A`): reads a **PPROP_MOVIE_CONTROL_PARAM_T** block (layout in section 2). It sets bit0 iff `(bMainValid==1 && Main.MovieSize==10) || (b2ndValid==1 && 2nd.MovieSize==10)`. If `dwExecuteMode & 0x800` is set, it clears bit0 and sets bit1 instead.
   - **`0xE0A9E12A`** (`"AllocateMovieBuffer"`; single caller ImgSche `0xE0CA3EDE`): clears `[ctrl+0x6C] = 0`, sets bit1 (`2`) if any valid stream has `MovieSize != 10`, and at **`0xE0A9E1B8`** sets **bit0 (`1`)** iff **`[M + 0x6C] == 1`** (unless `dwExecuteMode & 0x800`, which clears bit0 and sets bit1).
5. **[V]** crm_exp forces bit0 in two ways, and neither changes `MovieSize` or `Gmt row[2] + 0x6C`:
   - by patching `orr #2 → orr #1` at 0xE0A9D714 (`crm.rawpath`);
   - by OR-ing `ctrl+0x6C` (`crm.lvraw`).

   The run logs show MovieSize as 0 or 5 only.
6. **[U]** Whether R8 can record CRM at all is **still open**, with one concrete untested switch left:
   - **U2 is now closed `[V]`** (§2.1): `MovieSize == 10` does **not** select a separate CMOS sensor readout table in `Gmt` or ImgSche's `MovieParam` callers, **but `0xE071B532` converts `MovieSize == 10` into `Gmt row[2] + 0x6C = 1`**, which flows into ISP job fields `[job+0x1C0]` and `[job+0x2A8]` that `crm_exp` has never set.
   - **U8 is now closed `[V]`**: `analysis/runs/run51/CRASH07.LOG` + `CRDM07.LOG` (2026-12-17) proved `SensorDriverState.c:2858` (`Prev-Job Not Complete 0x56`) was caused by forcing `PROP 0x0A = 1` at `0xE0CA2152` (`J314` bit0) during idle 4K LV. Masking `p0a_mask=6` eliminated `:2858` in Tests #52/#53/#55.

---

## 2. PPROP_MOVIE_CONTROL_PARAM_T layout [V]

Source: Canon's own debug dump in OrcaCtrl init, 0xE014EDD0..0xE014F340. It prints each field by name, for example "MovieElementMain.MovieSize". Offsets are from the start of the struct.

| Off | Field (Canon name) |
|---|---|
| +0x00 u32 | dwFrameRate |
| +0x04 u32 | MovieElementMain.dwFileFrameRate |
| +0x08 | Main.MovieSize |
| +0x09 | Main.GopStructure |
| +0x0A | Main.Container |
| +0x0B | Main.Quality |
| +0x0C | Main.FrameField |
| +0x0D | Main.ChromaSample |
| +0x0E | Main.BitDepth |
| +0x10..+0x1A | MovieElement2nd, same order (MovieSize at +0x14) |
| +0x1C..+0x26 | MovieElementStreming, same order (MovieSize at +0x20) |
| +0x28 u32 | dwExecuteMode |
| +0x2C | RawSize (crm_exp calls it "rawidx") |
| +0x2D | PlayRate |
| +0x2E | DZoomMode |
| +0x30 | FieldFrequency |
| +0x31 | bMainValid |
| +0x32 | b2ndValid |
| +0x33 | bStreamingValid |

The struct is 0x34 = 52 bytes. That matches PROP_MOVIE_CONTROL_PARAM (0x800000CC, len 52 in the run logs) field for field. One log example: MovieSize=5, Gop=3, Container=1, BitDepth=8, valid flags 1/0/0.

Where 0xE0A9D6E2 gets its input:

- **[V]** At RecReady (0xE0720D7C/80) the input is `gmt+0xA48`.
- **[V]** `gmt+0xA48` is a 0x34-byte memcpy of `E0537470()+0x1CC`. The memcpys are at 0xE071DB2E, 0xE071F0CE, 0xE0725B8A and 0xE0725C56.
- **[V]** CamConDataStore table 0xE134A794, entry 61, is offset 0x1CC, size 0x34, flags 0x12. The data-store size is 0xD84 (0xE03D3326), the same as a snapshot ring slot.
- **[I]** CamCon item 61 *is* the PROP_MOVIE_CONTROL_PARAM value. The size matches, the field semantics match, and the rawflag function uses the three valid flags exactly as Canon names them. The probe checks this on the camera with a byte-for-byte compare.
- **[U]** The meaning of MovieSize value 10. No size table has been decoded.
- **[V]** Other R8 code reacting to `MovieSize == 10`: **enumerated in full in §2.1**.

### 2.1 U2 resolved [V]: All `MovieSize == 10` readers in R8 1.5.0 ROM

A full-ROM scan of `ldrb [rN, #8|#20]` + `cmp #10` (13 hits total), all 10 callers of `0xE0773E98` (ImgSche `MovieParam`), and `ldrb.w [rN, #0x1D4|#0x1E0|#0x1EC]` (0 hits with `cmp #10`) found **exactly four** `MovieParam` readers of `MovieSize == 10`:

1. **`Gmt` MovieParam handler (`0xE071B532..0xE071B556`, `0xE071B5B6`)**:
   - Tests `(bMainValid (+0x31) == 1 && Main.MovieSize (+0x08) == 10) || (b2ndValid (+0x32) == 1 && 2nd.MovieSize (+0x14) == 10)`.
   - Sets `r6 = 1` (`0xE071B5B6`) else `r6 = 0` (`0xE071B54E`), calls `0xE079EDC2(2)` (Gmt row[2], Movie row), and executes **`str r6, [r0, #0x6C]`** (`0xE071B556`).
   - Thus **`Gmt row[2] + 0x6C` (`M + 0x6C`) IS Canon's internal `isRawMovieSize` flag**.
   - **Downstream consumers of `M + 0x6C` [V]:**
     - **`0xE0CA1F18..0xE0CA1F22`** (ImgSche job builder): stores `(M + 0x6C == 1)` into **`[job + 0x1C0]`**. *(Verified in v2.2: the real consumer of `[job + 0x1C0]` is `0xE0C1AF34` / `0xE0C1B012` / `0xE0C1B256` → `Engine::PprchMvRawPro` / `Engine::RawPro`, see **§2.2**! The earlier v2.1 citations `0xE087A392` (`0x1C898`) and `0xE08E9B70` operate on a different callback/codec struct where `0xE05E7548` invokes `[hw_desc+0x3A8]` via `blx r1`.)*
     - **`0xE0CA203A..0xE0CA2048`** (ImgSche job builder): calls `0xE0731370(M, dwExecuteMode)` (returns `2` if `dwExecuteMode & 0x800`, else `M + 0x6C != 0`) and stores into **`[job + 0x2A8]`**. *(v2.2 note: `0xE0CA74AE` reads `[r0 + 0x12A8]`, since `r1 = r0 + 0x1000`, not `[job + 0x2A8]`.)*
     - **`0xE0A9E12A`** (`0xE0A9E1B8`, see #3 below): sets `rawflag bit0` iff `[M + 0x6C] == 1`.
     - **`0xE0CA40E8..0xE0CA40F6`** (Branch B of `0xE0CA4044`, RAW burst): also passes `M + 0x6C` through `0xE0731370`.
2. **`LvEncodeController` RecReady rawflag writer (`0xE0A9D6E2`)**: 3 callers (`0xE0720D80`, `0xE0721CFE`, `0xE0721D9A`). Sets bit0 iff Main/2nd valid && `MovieSize == 10` && `!(dwExecuteMode & 0x800)`.
3. **`LvEncodeController` AllocateMovieBuffer rawflag writer (`0xE0A9E12A`)**: single caller ImgSche `0xE0CA3EDE`. Clears `[ctrl+0x6C] = 0`, checks `Main/2nd/Streaming MovieSize != 10` for bit1 (`2`), and at **`0xE0A9E1B8`** ORs **bit0 (`1`)** iff `[M + 0x6C] == 1` (unless `dwExecuteMode & 0x800`).
4. **`OrcaDS::OrcaCtrlCodecMgr.c` (`0xE09EA3D8`)**: 3 callers (`0xE09EA364`, `0xE09EA450`, `0xE09EA4C8`), near strings `"MovieRawSize %d"` and `"AresCbr A:%d M:%d B:%d Chr:%d F:%d Com%d"`. Checks `Main.MovieSize == 10` and `r4 in {1, 4}` to return `1`.

*(Remaining 4 raw-scan hits — `0xE089BF96`, `0xE09D17A6`, `0xE1E6ECC8`, `0xE235DE7E` — are non-MovieParam structs/data.)*

**Key U2 conclusion [V]:** `MovieSize == 10` drives **`Gmt row[2] + 0x6C` → `[job + 0x1C0]` → `Engine::PprchMvRawPro` / `Engine::RawPro` (`0x181550`)**, which enables the RAW-movie DMA channel (see §2.2).

### 2.2 Complete Front-End DMA Chain [V]: `Gmt row[2]+0x6C` → `Engine::PprchMvRawPro` → `Engine::RawPro` (`0x181550`)

1. **`0xE071B532..0xE071B556`**: `MovieSize == 10` sets `Gmt row[2] + 0x6C = 1` → `0xE0CA1F18` stores `(M + 0x6C == 1)` into `[job + 0x1C0]`.
2. **`0xE0CA318A` → `0xE07745FC`**: copies `[0xF544]` (`pprch_mode`, chosen by `0xE07308C0` and stored via `0xE0773CB2`) into `[job + 0x324]`.
3. **`0xE0CA19AE`**: copies `P + 0x40` (`GetRawMovieMainAddr`) into `[job + 0x168]`.
4. **`0xE0C1AF26..0xE0C1AF38`**: copies `[job + 0x324]` → `[r6 + 0]` and `[job + 0x1C0]` → `[r6 + 12]`. At `0xE0C1B012`, sets `[r4 + 0x8C] = 1` when `[job + 0x1C0] != 0 || [job + 0x1C8] == 3`. At `0xE0C1B256`, calls `0xE0BE4002` → `0xE0C09088` (`0xE0C612A2` + `0xE0C60CDE(0, 1, 0)`; asserts `Engine::RawPro.c:2243` if `[0x181550 + 0x1C] == 4`) **only when `[job + 0x1C0] != 0`**.
5. **`0xE0C1B100` → `0xE0BE2D3E`**: calls `0xE0C0B89C([r6 + 0])` (`Engine::PprchMvRawPro.c`, Case-0 table `0xE224315C` → descriptors `0xE22434E0`, DMA ch table `0xE22439E4`):
   - At `0xE0BE2ED4`: **`cfg+0x1C = ([r6 + 12] == 1) ? rp[1] : 4`**.
   - Calls `0xE0C076B0(cfg, 1)` (`Engine::RawPro.c`), copying the 56-byte config into **`0x181550`**. When `[0x181550 + 0x1C] != 4` (`1/2/3`), `0xE0C0772A..0xE0C077A8` opens DMA channel `[0x181550 + 0x0C]`.
   - Per frame: `0xE0C1B3F8` → `0xE0BE3DA6` → `0xE0C08CEA` (`0xE0C08D18`): if `[0x181550 + 0x1C] != 4` and `[job + 0x168] != 0`, programs `[job + 0x168]` into DMA channel `[0x181550 + 0x0C]` via `0xE0847518`.
6. **R8 ROM table discovery (`0xE224315C` / `0xE22434E0`) [V]**:
   - R8 **ships intact RAW-movie `PprchMvRawPro` descriptors**:
     - `desc[3]` / `desc[4]` (6K FF `6192×3496`, active `6024×3388`, stock modes `3, 13, 14`): `rp[1] = 3` (ON), `r7[1] = [55, 3, 1, 9, 10, 7, 93, 94]` (DMA ch 1 & 3 swapped).
     - `desc[5]` / `desc[6]` (4K Crop `3760×2116`, stock modes `15, 16`): `rp[1] = 3` (ON), `r7[1]`.
   - Full 260-byte (65-word) diff **`desc[0]` vs `desc[4]`**: **60/65 words identical** — only `+0x04: 4->3`, `+0x28: 0->1`, `+0x2C: 0->2`, `+0x30: 0->1`, `+0x100: 0->1`.
   - Full 260-byte diff **`desc[8]` vs `desc[5]`**: **61/65 words identical** — only `+0x04: 4->3`, `+0x28: 0->1`, `+0x30: 0->1`, `+0x100: 0->1`.
   - Canon stubbed `t1` (`0xE1397580`) entries `[36..47]` to `86` (`INVALID`), leaving normal 4K FF (`modes 0..2, 4..6`) on `desc[0]` (`rp[1] = 4`) + `r7[0]`, and 4K Crop (`modes 17..19`) on `desc[8]` (`rp[1] = 4`) + `r7[0]`.
7. **Front-end unlock (`crm.rawpro_unlock`) & decisive hardware test (v2.2.1, review-hardened & QEMU-verified)**:
   - `crm.rawpro_unlock = 1` (boot-time ROM patch in `crm_exp.c`, `static struct patch ps[32]` = 0 B stack, all addresses matched with `unpatch_memory()` in `crm_mod_deinit()`):
     - `0xE071B54C` (`0xE0710000`): `0x2600D033` → `0x2601D033` (forces `Gmt row[2] + 0x6C = 1`).
     - **Boot-timing RAM sync**: immediately writes `Gmt row[2] + 0x6C = 1` in RAM after `apply_patches()` if `[0x12A68 + 0x14]` is already valid.
     - **`0xE0C09094` guard (`0xE0C00000`)**: `0xF463D107` (`bne 0xe0c090a6 ; bl assert`) → `0xBD70D107` (`bne 0xe0c090a6 ; pop {r4,r5,r6,pc}`), preventing `Engine::RawPro.c:2243` assert on FHD/Photo modes (`md1 == 4`) while 4K (`md1 == 3`) executes stock.
     - **`0xE224315C` (`0xE2240000`)**: remaps **15** Case-0 modes — all 12 `desc[0]` 4K FF modes (`0, 1, 2, 4, 5, 6, 25, 26, 27, 28, 29, 30` → `desc[4], r7[1]`) plus 3 4K Crop modes (`17, 18, 19` → `desc[5], r7[1]`).
   - **Total boot budget with full Test #60 config**: `11` pages (limit `28`), `11` L2 tables (limit `24`), `58` patches (limit `96`).
   - **Verification (2026-12-20)**: `0` `%u` in `crm_exp.c`, `lint_ml_modules.py` PASS, `build_r8_ml.sh` audit **24/24**, QEMU `test_crm_probe.sh` **5/5** (`ro`, `auto`, `init`, `hang`, `rawpro` — readback `g6c=2601D033 grd=BD70D107 m0=4/1 m25=4/1`, 0 crash/assert).
   - **Build MD5s**: `crm_exp.mo` = `dcaf8f0fd76e76c749fd54148d37e707`, `autoexec.bin` = `3f5e623dc11d00b4cb3a742d32f8867d`.
   - **Pass criterion on camera (4K 25p FF, NOT FHD)**: `RP m=0..6/25..30/17..19 ch=55/3/1 md=1/3 6c=1` (or `md=2/3`) AND **`B0=1393EC00:XXXXXXXX != FFFFFFFF`**. If `RP` confirms `md=*/3 ch=55/3/1` yet `B0` stays `FFFFFFFF`, Branch A is definitively blocked below `Engine::RawPro` (ISP/sensor microcode or silicon).

---

## 3. Front-end wrapper 0xE0CA4044 [V]

**Early exit** (address = 0) in either case:

- `(E0773CBE() & 0xF) == 4`;
- `E0773E98(1)+0x28` bit 11 is set. That word is dwExecuteMode; see section 2.

**Branch A** requires both of these:

- `M[0]==1` (0xE0731028, with M = E0773890(1));
- `PROP 0x0A == 1` (0xE073103E, read through ImgSche handle 1).

It then calls E0774336, reads the PROP 0x1B buffer fields +0x1460/+0x1464, calls `GetRawMovieBuffer` (0xE0A9E8AA) and `GetRawMovieMainAddr` (0xE0A9EC0C), and stores the result to out+0.

**Branch B** is taken when the branch-A gates fail and requires `M+0x50 == 2` (0xE0731382). It then:

1. calls `E0731370`, which returns 2 if MovieParam bit 11 is set, otherwise `M+0x6C != 0`;
2. passes that to `E0614D0A`, which gives 0x800, 0x400 or 0x200;
3. stores the result to `0x108E18 + [0x8E9C]*4`;
4. calls E0774036(1);
5. writes `out+8` and `out+0x10` from `0x108CE8 + [0x8E9C]*72`.

If neither branch applies, the wrapper returns zeros.

crm_exp `crm.rawpath` nops the two branch-A gates (0xE0CA4078 / 0xE0CA4084). Branch A still returns 0 unless rawflag bit0 is set.

---

## 4. Gmt LV record and PROP 0x0A

- **[V]** G = 0x12A68.
  - The current index is at `[G+0x10]` (0xE079EDD4 / 0xE079EDDA).
  - Rows are at `[G+0x14] + idx*0xB8`: 15 rows, from the template at ROM 0xE1349CC0, copied at 0xE079ED44.
  - The snapshot ring is at `[G+4]` (push 0xE079ED08, get 0xE079ED7A).
- **[V]** Only GmtLibConductor writes PROP 0x0A.
  - RecReady (0xE0516EE4..0xE0516F5A) sets it to `(row+0x50 != 2)`.
  - RecStop (0xE0516FEC) sets it to 0.
- **[V]** `row+0x50`:
  - 0xE0725E30 writes rows 0 and 1 as `(ctx[0x9E4]==1)`, with log `RawBurst:%d->%d`;
  - template row 11 holds 2;
  - the RawBurst event handler 0xE0725074 (log `RawBurst(%d, %d)`) selects row 11 at 0xE07250BC.
- **[I]** +0x50 therefore means 0 = RAW burst off, 1 = armed, 2 = capturing.
- **[V]** The ImgSche job kind is 3 iff `M+0x50 == 2` (0xE0C9E4D0), otherwise 1.
- **[I]** Kind 3 is therefore the RAW-burst job, not CRM.
- **[V]** `row+4` is what ImgSche prints as "FrameRate".
  - 0xE07738BE logs `UpdateLvModeInfo:CapMode[%d] FrameRate[%d]` with CapMode = S+0x64 and FrameRate = S+4.
  - `[0xF538]` overwrites it when the value is < 17 ("### FrameRate Overwrite").
- **[I]** FrameRate code values, from the debug command `lv_changemoviemode` (0xE04C22AA), which stores +4 together with fps×100 at +0x60: 0=60, 1=50, 2=30, 3=25, 4=24, 10=120, 11=100.
- **[U]** Codes 13 to 16 are unidentified. 0xE073134A checks {13,15,16}.
- **[V]** `row+8` = `E0B1B0CC(CapMode)`, a lookup into table 0xE138E17C (`Prima::LVProductParam.c`). The value 20 triggers an assert.
- **[I]** `row+0` is the LV usage class, with 1 = movie. Template rows 2, 3 and 13, and the movie cases of the debug command, all have 1. Not proven.
- **[V]** `GetSensorDriveType` (0xE04C2142) reads table 0xE1032230, which is empty in ROM (first entry −1). It always returns the default, 1.
- **[I]** In normal movie recording, PROP 0x0A should be 1 and branch A should be taken.
- **[U]** Neither of these has been measured on the camera.

---

## 5. ImgSche handle (M) [V]

- Base address 0xF4C8. `[0xF520]` = S, the Gmt snapshot (0xE07738BC). `[0xF528]` / `[0xF52C]` are handles 0 and 1.
- M = E0773890(h) = handle record T[4]. 0xE0845A92 stores S there.
- If `[0xF4DC] != 0`, M becomes a static record at 0xF590, and E0773E98 (MovieParam) returns a static block too.
- E0773E98(h) = E0845CF2(h) + 0x1CC, which is the MovieParam inside the handle's CamCon snapshot.

---

## 6. Variables still undetermined

| # | What | Where (read-only) | Decides |
|---|---|---|---|
| U1 | MovieParam bytes in LV idle, MP4 recording, RAW burst and a CRM attempt | live CamCon `[0x12A90]+0x1CC`; PROP 0x800000CC | confirms or refutes the section 2 [I] claim on the camera |
| U2 | Any reader of MovieSize==10 outside 0xE0A9D6E2 | static | **CLOSED [V]** (§2.1): 4 sites total (`0xE071B532` → `Gmt row[2]+0x6C`, `0xE0A9D6E2`, `0xE0A9E12A`, `0xE09EA3D8`). No separate CMOS readout table; drives `[job+0x1C0]` & `[job+0x2A8]`. |
| U3 | Gmt index and row fields during a CRM attempt | `[0x12A78]`, `[0x12A7C]+idx*0xB8` | whether the branch-A gates pass naturally |
| U4 | ImgSche S and override knobs | `[0xF520]`, `[0xF4DC]`, `[0xF538]` | whether M equals the Gmt row |
| U5 | LvEncode state | `[0x8E60]+0x6C`, `[0x8E78]`, `[0x8E7C]`, `[0x8E70]` | whether GetRawMovieMainAddr can return an address |
| U6 | Raw-movie slot contents | `0x108C78 + [0x8E78]*40` | whether anything ever fills in a raw buffer address |
| U7 | Writer of CamCon item 61 | static (the CamCon API at 0xE03D3452 has 3 callers, not decoded) | the correct hook point |
| U8 | What `SensorDriverState.c:2858` checks | static + hardware logs | **CLOSED [V]**: `analysis/runs/run51/CRASH07.LOG` + `CRDM07.LOG` (2026-12-17) proved `Prev-Job Not Complete 0x56` from forcing `PROP 0x0A = 1` at `0xE0CA2152` (`J314` bit0) in idle 4K LV; `p0a_mask=6` eliminated `:2858` in Tests #52/#53/#55. |
| U9 | Meaning of MovieSize 10 and FrameRate codes 13–16 | static | which configuration a raw movie expects |

---

## 7. Errors in v1 (corrected above)

1. **Wrong:** "ImgSche job kind 3 = raw movie job". Kind 3 is selected by `M+0x50==2`, which is the RAW-burst state.
2. **Wrong:** "M+4 is a mode row". It is the FrameRate code.
3. **Wrong:** the byte compared with 10 was called a "codec byte". Canon names it **MovieSize**. Also, +0x28 was called a "flags halfword"; Canon names it **dwExecuteMode** (u32), and the code tests its bit 11.
4. **Wrong:** "GetRawMovieMainAddr uses `ctrl+0x18` / `ctrl+0x1C`". It uses the globals `0x8E78` / `0x8E7C`. `ctrl+0x08` / `ctrl+0x18` belong to the worker gates: `0xE0A9D750` is the **MP4 bit1** worker gate (`rawflag bit1`), while **`0xE0A9E706`** is the **RAW bit0** worker gate (`rawflag bit0`).
5. **Overclaimed:** the property/rawflag mismatch was called "the most likely reason" for the 2858 assert. It is only a hypothesis, and no supporting code has been found.
6. **Overclaimed:** RAW burst was called "the only stock path that DMAs Bayer at video rate". No other path has been ruled out.
7. **Stated too strongly:** "crm.rawpath nops do nothing in a real movie record". That holds only if M[0]==1 and PROP 0x0A==1, and neither has been measured.

---

## 8. Code added (read-only probe)

`ml_build_r8_150/modules/crm_exp/crm_exp.c` (`crm_bp_*`) gained three menu items: "CRM: Bayer probe snapshot", and start/stop for a watcher task `crm_bp`. It also gained one config, `crm.bp_hud`.

- The probe reads U1, U3, U4, U5, U6, and raw `PROP 0x0A` (`[0x12A84] + 10*16`, bypassing any `0xE08519EE` hook) into `CRM.LOG`.
- It compares CamCon item 61 with `PROP 0x800000CC` byte for byte.
- It writes no Canon memory.
- Fixes applied in v2.1: replaced all `%u` specifiers with `%d`/`%X`, switched `mp_flags` (`dwExecuteMode`) to `u32`, added MVR-aware REC detection (`crm_bp_is_rec()`), and made `crm_bp_task()` **Zero-FIO during REC** (buffers lines in static RAM `crm_bp_rbuf[4096]` and flushes on REC stop / watcher stop).

Not yet run on the camera.
