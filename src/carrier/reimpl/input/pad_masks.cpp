// PadState_UpdateMasks — see pad_masks.hpp.

#include "reimpl/input/pad_masks.hpp"

#include <cstdint>

#include "vr/controls.hpp"
#include "vr/satellite_designator.hpp"
#include "vr/vr_menu.hpp"

namespace mc2vr::reimpl {

using namespace game;

void PadState_UpdateMasks(PadState *pad)
{
    controls::on_pad_bytes(pad);
    vr_menu::on_pad_bytes(pad);
    satellite_designator::on_pad_bytes(pad);

    uint64_t held = 0;
    for (int i = 0; i < pad_id::kCount; i++) {
        if (pad->value[i] > 0x80) held |= uint64_t{1} << i;
    }
    const uint64_t prev = pad->held;
    pad->pressed = ~prev & held;
    pad->released = ~held & prev;
    pad->held = held;
    pad->any_input = g_PadAnyInput::get();

    // Something besides id 0 (always down) pressed: latch the input device.
    bool latch;
    if (pad->pressed != 0 && held > 1) {
        if (g_PadAnyInput::get() == 0) {
            g_PadInputActive::set(0);
            g_PadInputDevice::set(0);
            return;
        }
        g_PadInputActive::set(1);
        latch = true;
    } else {
        latch = g_PadInputActive::get() != 0;
    }
    if (latch) {
        g_PadInputDevice::set(*reinterpret_cast<const int32_t *>(g_PadDeviceOwner::get() + 0x3b4) != -1 ? 2 : 1);
    } else {
        g_PadInputDevice::set(0);
    }
}

} // namespace mc2vr::reimpl
