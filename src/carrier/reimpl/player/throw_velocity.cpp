// Player_ComputeThrowVelocity — see throw_velocity.hpp.

#include "reimpl/player/throw_velocity.hpp"

#include <cmath>

#include "game/weapons.hpp"

namespace mc2vr::reimpl {

using namespace game;

namespace {

constexpr float kDegToRad = 0.017453292f;  // 0x00dfad60
constexpr float kRadToDeg = 57.295776f;    // 0x00dfad64
constexpr float kHalfPi = 1.5707964f;      // 0x00dfad5c

float f32(const uint8_t *p, uintptr_t off) { return *reinterpret_cast<const float *>(p + off); }

} // namespace

void Player_ComputeThrowVelocity(const uint8_t *player, uint32_t weapon, const float aim[3], float dir[3],
                                 float *speed)
{
    dir[0] = 0.0f;
    dir[1] = -1.0f;
    dir[2] = 0.0f;
    *speed = 0.0f;
    const uint8_t *row = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_WeaponThrown), weapon);
    if (row == nullptr) return;
    dir[0] = aim[0];
    dir[1] = aim[1];
    dir[2] = aim[2];
    const float horizontal = std::sqrt(dir[0] * dir[0] + dir[2] * dir[2]);
    float pitch = 0.0f;
    if (horizontal > 0.0001f) {
        const float len = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        pitch = std::asin(dir[1] / len);
        float thrown = f32(row, weapon_thrown::kThrowAngle) * kDegToRad + pitch;
        if (thrown < -kHalfPi) thrown = -kHalfPi;
        else if (thrown > kHalfPi) thrown = kHalfPi;
        const float k = std::cos(thrown) / horizontal;
        dir[0] *= k;
        dir[2] *= k;
        dir[1] = std::sin(thrown);
    }
    const float low = f32(row, weapon_thrown::kPitchLowest), mid = f32(row, weapon_thrown::kPitchMiddle),
                high = f32(row, weapon_thrown::kPitchHighest);
    float t, a, b;
    if (mid < pitch) {
        const float d = high - mid;
        t = d <= 0.0001f ? 0.0f : (kRadToDeg * pitch - mid) / d;
        if (d <= 0.0001f || t < 0.0f) t = 0.0f;
        else if (t > 1.0f) t = 1.0f;
        a = f32(row, weapon_thrown::kVelocityMiddle);
        b = f32(row, weapon_thrown::kVelocityHighest);
    } else {
        const float d = mid - low;
        if (d <= 0.0001f) {
            t = 1.0f;
        } else {
            t = (kRadToDeg * pitch - low) / d;
            if (t < 0.0f) t = 0.0f;
            else if (t > 1.0f) t = 1.0f;
        }
        a = f32(row, weapon_thrown::kVelocityLowest);
        b = f32(row, weapon_thrown::kVelocityMiddle);
    }
    float v = (b - a) * (t * -2.0f + 3.0f) * t * t + a;
    if (*reinterpret_cast<const int32_t *>(player) != 1) v *= 0.14285715f;
    *speed = v;
}

} // namespace mc2vr::reimpl
