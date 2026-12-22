# Runtime-patched VM thunk slots

Found 2026-10-03 (carrier `debug_vm_dump=on`, `src/carrier/debug/vm_dump.cpp`). Boundary: [securom_vm.md](securom_vm.md).

The file image of a `jmp [slot]` thunk names a `.securom` VM stub, but the SecuROM loader rewrites the slot at startup. Static analysis of the file therefore shows the DEFAULT target; the live target can differ.

## Lazy patching (live 2026-12-22, `debug_weapon_census`)

**Slots are patched lazily, most likely on first call**, not at startup.
- A rescan of all 2448 thunk slots every 10 s through a gameplay run: 138 patched at the first scan (frame ~840), then 295, 433, 656, 1011 … **1454 patched (1047 into `.text`)** after about 4 minutes, still growing slowly.
- Each weapon-path slot flipped in the window its feature first ran:
  - `Weapon_FireShot`'s on the first shots;
  - `Weapon_Reload`'s on the first reload;
  - `Weapon_AddAmmo`, `Object_DestroyPickup` and `Human_PickupWeapon`'s right after the first take-ammo.
  
  Inferred mechanism: the stub runs once, resolves the native target and rewrites its slot.
- **The targets are native code that is plain in the file image:**
  - stolen-instruction gates in `.text` ([securom_vm.md](securom_vm.md));
  - native bodies in `.text`;
  - native functions inside `.securom` (e.g. `Weapon_PullTrigger` → `0x024e6a10`), byte-identical to the file.
  
  So the code behind such a "VM stub" is statically readable once its runtime target is known.
- **Consequence:** the startup census below says little; "unpatched" means "not called yet".
- **The accumulated table:** [data/vm_thunks_runtime.csv](data/vm_thunks_runtime.csv) merges every run (`observed` column: the run that resolved the slot).
  - **Look a slot up there before planning a live check.** A patched row's `runtime_target` is the native code to read statically.
  - An unpatched row only means no merged run has exercised that code yet.
  - 2026-12-22: see the merge tool's summary line for the current count (1408+ of 2448 after the October census, the weapon census log and two full `debug_vm_dump` gameplay runs).
- **Adding runs:** `debug_vm_dump=on` rescans every 10 s window after its first census and rewrites `vm_thunks.csv` (next to the carrier DLL, with `first_patched_frame`). After a run, `tools/merge_vm_thunks.py --label "<date> <what ran>" <GAME_DIR>/mc2vr/vm_thunks.csv` folds it in. A patched target is never overridden by an unpatched observation; conflicting targets are reported. Leave it on in runs that exercise new features. Weapon-path targets: [weapon_fire.md](weapon_fire.md), [weapon_inventory.md](weapon_inventory.md), [weapon_attachment.md](weapon_attachment.md).

- **Data slots too.** Native code reached through such slots also loads data (store pointers) from `.securom` slots, e.g. `Weapon_PullTrigger`'s `mov ecx,[0x024ddbc8]` (file value 0). Such a slot may still be 0 until the original runs: a reimplementation that read it from our code crashed on the first shot (2026-12-22). **A reimplementation never reads a runtime-filled slot; it uses the value** (here `RuntimeInventory` `0x017be3d8`, identified by the fields used).

## Census (startup snapshot)

(~15 s after attach; 2448 thunks = every `FF 25 <slot in 0x01a48000..0x03771f0f>` in `.text`; per-thunk data in [data/vm_thunks_runtime.csv](data/vm_thunks_runtime.csv)):

- 1887 unpatched (still VM stubs),
- 155 patched to another address still in the SecuROM range (target role unknown),
- **406 patched into `.text`** (distinct, native, SecuROM-mutated plaintext: junk-counter prologue `lea ebp/eax,[X]; dec [..]; je`, `push ret; jmp` call sites).

Proven cases: `GetD3DDevice` `0x0047f2f0` → `GetD3DDevice_Impl` `0x00403160` (`return g_LtiRenderer ? g_LtiRenderer->dx9State : NULL`); `RenderTask_RenderFrame`'s follow-up thunk `0x0046ab80` → `NodeArray_DecrementChildRefs` `0x00518fa0`. Some runtime targets are themselves mutated native code: `0x0050f660` (target of thunk `0x005a0360`) is `push esi; …; push 0x50f677; jmp 0x0085d760` — a mutated call into Lua's `index2adr`, i.e. a copy of `lua_insert` ([securom_vm.md](securom_vm.md)). Unaligned thunks are real too (mid-function VM calls, e.g. `0x0048bf06`).

## Rules

(a) A slot's runtime value is not in the file — read it live (carrier `debug_vm_dump`), do not conclude "opaque" from the `.securom` target.

(b) The 406 targets are mostly NOT disassembled in Ghidra: create the function at the target; mutated prologues decompile with a junk `DAT_0256xxxx` counter, `push X; jmp [IAT]` / `push X; push Y; ret` call sites stop the decompiler — resolve those by hand and check with `objdump`. DONE 2026-10-03: functions created at 396 of the 406 targets (9 already existed, 1 lands mid-instruction at `0x0040e586`), default `FUN_` names, bookmark category `Analysis`/`VMThunkTarget` on each (lists the thunk(s) that resolve there). Median body is only ~21 bytes: many targets are short mutated trampolines whose real body is a jump/call away (e.g. `0x004cc7a6` → `FUN_007f321b`), i.e. call-gate-like; 105 have multi-range bodies; four bodies exceed 2 KB because of far side blocks. Unaligned-target ones may be split-function blocks rather than whole functions — check before trusting a body as complete.

(c) The junk counters (`dec [ebp+off]; je` that reloads a constant and jumps back) are harmless noise.

## Flow modeling (`VmThunkFlowFix.py`, in git history: `git show 90f5205^:tools/ghidra/VmThunkFlowFix.py`)

The obfuscated call idioms hide the callee and return point from Ghidra, so decompiles stop at the first one.

- `push ret; push callee; RET` (P2) CAN be modeled: RET flow override CALL + fall-through override to `ret` + a CALL ref to `callee` persists and gives a correct decompile (93 sites, ~65 functions; `RET` + CALL override).
- `push ret; jmp X` (P1) CANNOT: the fall-through override on a CALL-overridden `jmp` is cleared by Ghidra within ~1 s of commit, leaving the function falling into junk (garbage decompile) — the first apply run did this and was reverted; always health-check AFTER commit, never only inside the transaction ([ghidra-reva.md](ghidra-reva.md)). P1 functions keep a truncated decompile; read them from the listing / `objdump`.
- Ghidra pre-marks many `jmp <function>` as `CALL_RETURN` (tail call, 294 here), which also drops the return point of a `push ret; jmp` idiom.
