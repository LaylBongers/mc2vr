// debug_weapon_nodes — see weapon_nodes.hpp.

#include "debug/weapon_nodes.hpp"

#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "game/animation.hpp"
#include "game/weapons.hpp"
#include "hooks/frame_tick.hpp"
#include "log.hpp"
#include "vr/weapons.hpp"

namespace mc2vr::weapon_nodes {

namespace {

using namespace game;

bool g_enabled = false;
constexpr int kMaxTemplates = 64;
uint32_t g_seen[kMaxTemplates];
int g_seen_n = 0;

// Foregrip candidates: ahead of the grip by at least kCandMinZ, behind the
// muzzle (kCandMaxFrac of its z), within kCandMaxX of the centre plane, at
// most kCandAbove above and kCandBelow below the grip -> muzzle line (m,
// weapon space: +Z forward along the barrel, +Y up).
constexpr float kCandMinZ = 0.12f;
constexpr float kCandMaxFrac = 0.92f;
constexpr float kCandMaxX = 0.06f;
constexpr float kCandAbove = 0.01f;
constexpr float kCandBelow = 0.15f;

bool readable(const void *p, size_t n) { return p != nullptr && !IsBadReadPtr(p, n); }

template <class T>
T rd(const uint8_t *p, uintptr_t off)
{
    T v;
    memcpy(&v, p + off, sizeof(T));
    return v;
}

const char *safe_name(const char *s, char (&buf)[48])
{
    if (!readable(s, 1)) return "?";
    size_t i = 0;
    for (; i + 1 < sizeof(buf); i++) {
        if (!readable(s + i, 1)) return "?";
        buf[i] = s[i];
        if (s[i] == '\0') return buf;
    }
    buf[i] = '\0';
    return buf;
}

// Candidate node names, to label a hash (prefix x word; the hash ignores case).
struct Label {
    uint32_t hash;
    char name[40];
};
Label g_labels[256];
int g_labels_n = 0;

void build_labels()
{
    if (g_labels_n != 0) return;
    static const char *const kPrefixes[] = {"", "HP_", "Hardpoint_", "Bone_", "Node_", "Null_"};
    static const char *const kWords[] = {
        "Offhand",     "OffhandGrip", "Offhand_Grip", "Foregrip",   "Fore_Grip",  "LeftHand",  "Left_Hand",
        "LHand",       "SupportHand", "Support",      "Hand",       "Grip",       "Handle",    "Muzzle",
        "MuzzleFlash", "Muzzle_Flash", "Flash",       "ShellEject", "Shell_Eject", "Eject",    "Shell",
        "Barrel",      "Scope",       "Sight",        "Magazine",   "Mag",        "Clip",      "Stock",
        "Trigger",     "Root",        "Weapon",       "Gun",        "Pump",       "Bolt",      "Laser",
        "Rocket",      "Missile",     "Grenade",      "Holster",    "Back",       "Hip"};
    for (const char *p : kPrefixes) {
        for (const char *w : kWords) {
            if (g_labels_n >= (int)(sizeof(g_labels) / sizeof(g_labels[0]))) return;
            Label &l = g_labels[g_labels_n++];
            snprintf(l.name, sizeof(l.name), "%s%s", p, w);
            l.hash = bone_name_hash(l.name);
        }
    }
}

const char *label(uint32_t hash)
{
    for (int i = 0; i < g_labels_n; i++)
        if (g_labels[i].hash == hash) return g_labels[i].name;
    return "";
}

struct alignas(16) Mat {
    float m[16];
};

bool local(uint32_t gun, uint32_t hash, Mat &out)
{
    memset(&out, 0, sizeof(out));
    return hash != 0 && Object_GetHardpointLocalMatrix(hash, gun, out.m) != 0;
}

struct Muzzle {
    bool ok;
    float p[3];
};

bool candidate(const float *p, const Muzzle &mz)
{
    if (p[2] < kCandMinZ || std::fabs(p[0]) > kCandMaxX) return false;
    float line_y = 0.0f;
    if (mz.ok && mz.p[2] > kCandMinZ) {
        if (p[2] > kCandMaxFrac * mz.p[2]) return false;
        line_y = mz.p[1] * p[2] / mz.p[2];
    }
    return p[1] <= line_y + kCandAbove && p[1] >= line_y - kCandBelow;
}

struct Summary {
    int nodes, candidates;
    char cand[384];
    int k;
};

void node(uint32_t gun, const char *kind, uint32_t hash, int index, int parent, const char *name, const Muzzle &mz,
          Summary &s)
{
    Mat m;
    s.nodes++;
    if (!local(gun, hash, m)) {
        MC2VR_LOG("wnodes:   %s %08X idx %d parent %d %s%s: unresolved", kind, hash, index, parent, name, label(hash));
        return;
    }
    const float *p = &m.m[12];
    const bool cand = candidate(p, mz);
    MC2VR_LOG("wnodes:   %s %08X idx %d parent %d %s%s%s: (%.3f %.3f %.3f) |%.3f| fwd (%.2f %.2f %.2f) up (%.2f %.2f "
              "%.2f)%s",
              kind, hash, index, parent, name, *name && *label(hash) ? " " : "", label(hash), p[0], p[1], p[2],
              std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]), m.m[8], m.m[9], m.m[10], m.m[4], m.m[5], m.m[6],
              cand ? " CANDIDATE" : "");
    if (cand) {
        s.candidates++;
        if (s.k >= 0 && (size_t)s.k < sizeof(s.cand))
            s.k += snprintf(s.cand + s.k, sizeof(s.cand) - s.k, " %08X@(%.3f %.3f %.3f)", hash, p[0], p[1], p[2]);
    }
}

void dump(uint32_t gun, uint32_t tmpl)
{
    build_labels();
    MC2VR_LOG("wnodes: ==== gun %08X template %08X (frame %llu) ====", gun, tmpl,
              (unsigned long long)hooks::frame_count());
    const uint8_t *eq = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_Equipment), gun);
    const uint8_t *wc = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_WeaponComponent), gun);
    uint32_t off_l = 0;
    if (eq != nullptr) {
        off_l = rd<uint32_t>(eq, equipment::kOffhandLocal);
        MC2VR_LOG("wnodes: equipment type %u grip (EquipLocal) %08X hand (EquipRemote) %08X Offhand Local %08X Offhand "
                  "Remote %08X dual %u",
                  rd<uint32_t>(eq, equipment::kType), rd<uint32_t>(eq, equipment::kLocalHardpoint),
                  rd<uint32_t>(eq, equipment::kRemoteHardpoint), off_l, rd<uint32_t>(eq, equipment::kOffhandRemote),
                  rd<uint8_t>(eq, equipment::kDualWield));
    }
    Mat m;
    if (off_l != 0) {
        if (local(gun, off_l, m))
            MC2VR_LOG("wnodes: Offhand Local %08X at (%.3f %.3f %.3f)", off_l, m.m[12], m.m[13], m.m[14]);
        else
            MC2VR_LOG("wnodes: Offhand Local %08X doesn't resolve on the gun", off_l);
    }
    Muzzle mz{};
    const uint32_t muzzle = wc != nullptr ? rd<uint32_t>(wc, weapon_component::kMuzzleHash) : 0;
    if (local(gun, muzzle, m)) {
        mz.ok = true;
        memcpy(mz.p, &m.m[12], sizeof(mz.p));
    }
    MC2VR_LOG("wnodes: muzzle %08X%s (%.3f %.3f %.3f) %.3f m from the grip", muzzle, mz.ok ? "" : " (unresolved)",
              mz.p[0], mz.p[1], mz.p[2], std::sqrt(mz.p[0] * mz.p[0] + mz.p[1] * mz.p[1] + mz.p[2] * mz.p[2]));
    float op[3] = {};
    const char *src = nullptr;
    const uint32_t found = weapons::offhand_point(gun, op, &src);

    Summary s{};
    const uint8_t *rec = PoseStore_GetOwnerObject(gun);
    const uint8_t *map = readable(rec, 8) ? rd<const uint8_t *>(rec, anim_pose_record::kNameMap) : nullptr;
    if (!readable(map, 0x28)) {
        MC2VR_LOG("wnodes: no pose record / name map (record %p map %p)", (const void *)rec, (const void *)map);
    } else {
        const uint8_t *skel = rd<const uint8_t *>(map, bone_name_map::kSkeleton);
        int32_t bones = 0;
        const uint8_t *const *bone_ptrs = nullptr;
        char nb[48];
        if (readable(skel, 0x24)) {
            bones = rd<int32_t>(skel, hka_skeleton::kBoneCount);
            bone_ptrs = rd<const uint8_t *const *>(skel, hka_skeleton::kBones);
            MC2VR_LOG("wnodes: skeleton %p \"%s\" bones %d", (const void *)skel,
                      safe_name(rd<const char *>(skel, hka_skeleton::kName), nb), bones);
        }
        // The skeleton's bones, through the name map (key = name hash, value = bone index).
        const uint32_t cap = rd<uint32_t>(map, bone_name_map::kCapacity);
        const int32_t *values = rd<const int32_t *>(map, bone_name_map::kValues);
        const uint32_t *keys = rd<const uint32_t *>(map, bone_name_map::kKeys);
        if (cap > 0 && cap < 0x4000 && readable(keys, cap * 4) && readable(values, cap * 4)) {
            for (uint32_t i = 0; i < cap; i++) {
                if (keys[i] == 0) continue;
                const int32_t bi = values[i];
                const char *name = "";
                if (bi >= 0 && bi < bones && readable(bone_ptrs, (size_t)bones * 4) && readable(bone_ptrs[bi], 4))
                    name = safe_name(rd<const char *>(bone_ptrs[bi], hka_bone::kName), nb);
                node(gun, "bone", keys[i], bi, -1, name, mz, s);
            }
        } else {
            MC2VR_LOG("wnodes: name map capacity %u unreadable", cap);
        }
        // The PgHardpoints set.
        const uint8_t *set = rd<const uint8_t *>(map, pg_hardpoints::kInNameMap);
        if (!readable(set, pg_hardpoints::kCount + 4)) {
            MC2VR_LOG("wnodes: no hardpoint set (%p)", (const void *)set);
        } else {
            const int32_t n = rd<int32_t>(set, pg_hardpoints::kCount);
            const uint8_t *entries = rd<const uint8_t *>(set, pg_hardpoints::kEntries);
            const uint8_t *records = rd<const uint8_t *>(set, pg_hardpoints::kRecords);
            MC2VR_LOG("wnodes: hardpoint set %p: %d entries", (const void *)set, n);
            if (n > 0 && n < 1024 && readable(entries, (size_t)n * 8)) {
                for (int32_t i = 0; i < n; i++) {
                    const uint32_t h = rd<uint32_t>(entries, i * 8);
                    const int32_t ri = rd<int32_t>(entries, i * 8 + 4);
                    int parent = -2;
                    const uint8_t *r = records != nullptr && ri >= 0 ? records + ri * pg_hardpoints::kRecordSize : nullptr;
                    if (readable(r, pg_hardpoints::kRecordSize)) {
                        parent = rd<int16_t>(r, pg_hardpoints::kRecParent);
                        if (rd<uint32_t>(r, pg_hardpoints::kRecHash) != h)
                            MC2VR_LOG("wnodes:   (record %d hash %08X != entry %08X)", ri,
                                      rd<uint32_t>(r, pg_hardpoints::kRecHash), h);
                    }
                    node(gun, "hardpoint", h, ri, parent, "", mz, s);
                }
            }
        }
    }
    if (found != 0) {
        MC2VR_LOG("wnodes: gun %08X template %08X: off-hand point FOUND %08X (%s) at (%.3f %.3f %.3f) | %d nodes, %d "
                  "foregrip candidates:%s",
                  gun, tmpl, found, src, op[0], op[1], op[2], s.nodes, s.candidates, s.candidates ? s.cand : " none");
    } else {
        MC2VR_LOG("wnodes: gun %08X template %08X: off-hand point NOT FOUND | %d nodes, %d foregrip candidates:%s", gun,
                  tmpl, s.nodes, s.candidates, s.candidates ? s.cand : " none");
    }
}

} // namespace

bool set_enabled(const char *value)
{
    if (strcmp(value, "on") == 0) g_enabled = true;
    else if (strcmp(value, "off") == 0) g_enabled = false;
    else return false;
    MC2VR_LOG("wnodes: debug_weapon_nodes=%s", value);
    return true;
}

void observe(uint32_t gun)
{
    if (!g_enabled || gun == 0) return;
    const uint8_t *so = ComponentStore_FindData(reinterpret_cast<const void *>(g_Store_SceneObject), gun);
    const uint32_t tmpl = so != nullptr ? rd<uint32_t>(so, scene_object::kTemplate) : gun;
    for (int i = 0; i < g_seen_n; i++)
        if (g_seen[i] == tmpl) return;
    if (g_seen_n >= kMaxTemplates) return;
    g_seen[g_seen_n++] = tmpl;
    dump(gun, tmpl);
}

} // namespace mc2vr::weapon_nodes
