// PgMaterial_UnpackFlags (0x0084f0e0) — reimplementation.
//
// STATUS: transcribed (2026-12-25) from the disassembly.
// Ghidra plate: PgMaterial_UnpackFlags. Notes:
// docs/reverse_engineering/asset_pipeline.md "Material flags".
// Original: ECX = the serialized u16 (sign-extended by PgMaterial_Read's
// MOVSX), returns EAX (stored as AX at PgMaterial +0xa0); plain ret. From
// PgMaterial_Read only (0x00858e02). Entry: game::PgMaterial_UnpackFlags
// (hooks/reimpl.cpp).
//
// The serialized word's bits move to the runtime word: the blend mode 1-4 one
// hot (0x1 / 0x2 / 0x4 / 0x8; 0 and 5-7: opaque), 0x8 -> 0x40 alpha test,
// 0x10 -> 0x80 two-sided, bits 5-6 -> 0x10 / 0x20 (the source factor),
// 0x80..0x400 -> 0x100..0x800 (cast shadow, refraction, hidden, no fade
// blend), 0x800 -> 0x4000 stencil mask. The original drops bits 12-15.
//
// Engine change: serialized 0x1000 -> runtime 0x8000, first_person_hidden
// (game::kMaterialFirstPersonHidden; vr/head_hide.hpp). PgMaterial_CopyFrom
// copies the whole word, so instance-owned copies keep it.
//
// Calls: nothing. Writes no globals.
#pragma once

#include <cstdint>

namespace mc2vr::reimpl {

uint32_t PgMaterial_UnpackFlags(uint32_t serialized);

}  // namespace mc2vr::reimpl
