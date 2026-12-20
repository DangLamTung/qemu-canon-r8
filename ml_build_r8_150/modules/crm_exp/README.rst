CRM experiment (Phase 2)
========================

Probe + opt-in writes for the dormant CRM (Cinema RAW Light) path.
"log state" is read-only: MOVIE_MODE_DX / MOVIE_CONTROL_PARAM, MVR row, prop
0x17 rawmovie table, prop 0x12 mechaless define, LvEncode raw flag.
Writes (need crm.enable=1, prop.extra=1, Movie mode, not recording):
install rawmovie table (3840x2160, prop 0x17 or RAM mgr+0x780),
write MOVIE_CONTROL_PARAM=CRM (Container=3, BitDepth=12), PROP_MECHALESS,
LvEncode raw flag. Optional stock-checked RAM/MMU patches (mechaless switch /
set_mvr0=6); no flash writes.
Details: analysis/CRM_PHASE1_STATIC_DIG.md.

:Author: qemu-r8 project
:License: GPL
:Summary: Read-only CRM probe + property/table writes

crm.arm (default 1)
-------------------

FULL SETUP also sets ``[*(0x8E60)+0x18]=1`` (LvEncodeController raw arm, same
effect as arm fn 0xE0A9E032) after setting rawflag bit0.  This makes the raw
worker gate (rawflag bit0 && st(+8) && st(+0x18)) pass so the LvEncode raw loop
runs: ``0xE0A9D9D8 -> 0xE07BB066 -> SetCvram 0xE05CFD18`` and delivers the
Cvram plan that EDW/EncDrvWrapperRaw needs for the 6 Bayer buffers (analysis sec. 38).  Set ``crm.arm = 0`` to skip it.

REC auto-arm watcher
--------------------

Menu ``CRM: start REC auto-arm watcher (task)`` spawns task ``crm_arm`` (priority
0x1e, 4 KB).  While ``RECORDING`` it re-applies the MVR row (kind/bpp/idx) and
LvEncode rawflag|1 + st(+18)=1 (+ st(+8)=0 when ``crm.lv_stop=1``) every 50 ms
and logs ``auto-arm (REC) n=..`` once per second.  It exists because
MVR/ImgSche/LvEncode may reset those fields when REC starts, so pre-REC FULL
SETUP values may not survive.  ``task_create`` is done from the menu action,
never from MODULE_INIT (task_create in MODULE_INIT is known to trip
Prima::SensorDriverState INT-10h).  Stop it from the menu or reboot.

crm.arm_gate_patch (default 0)
------------------------------

FULL SETUP applies a RAM/MMU patch at 0xE0CA13E8 (ImgSche arm gate):
``bl 0xE073103E`` (stock 0xF629F68F) -> ``movs r0,#1; nop`` (0xBF002001), so the
natural arm branch ``0xE0A9E032`` (LvEncodeController st(+18)=1) is always taken
regardless of state 0xE0773E04(1).  Menu: "CRM: apply/revert arm-gate patch".

Notes (review 2026-12-16)
---------------------------

* ``crm.lv_stop`` only takes effect when ``crm.arm=1`` (FULL SETUP) or the
  REC watcher is used, because the write lives in ``crm_do_arm()``.
* The watcher self-exits after REC ends (or ~120 s without REC), uses its own
  log buffer, and ``crm_mod_deinit`` waits up to ~500 ms for it to leave module
  code before unload.
* The probe's StateObject calls (``0xE0773E04``) are guarded by a table-entry-10
  readiness check (``crm_state10_ready``) to avoid the assert in ``0xE08518AE``
  when the state table is not initialised.
