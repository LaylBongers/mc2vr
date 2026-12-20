// See site.hpp.

#include "hooks/site.hpp"

#include <utility>

#include "hooks/reimpl.hpp"
#include "log.hpp"

namespace mc2vr::hooks {

namespace {

void refuse_if_replaced(uintptr_t site, const char *what)
{
    const Replacement *r = replaced_at(site);
    if (r != nullptr) {
        fatal("hooks: REFUSED %s @ %08x: inside %s, which is reimplemented — move it into the "
              "reimplementation (src/carrier/reimpl/)",
              what, (unsigned)site, r->name);
    }
}

} // namespace

void create_mid(SafetyHookMid &out, uintptr_t site, safetyhook::MidHookFn fn, const char *what)
{
    refuse_if_replaced(site, what);
    auto hook = SafetyHookMid::create(reinterpret_cast<uint8_t *>(site), fn);
    if (!hook) {
        fatal("hooks: %s @ %08x failed (error %u)", what, (unsigned)site, (unsigned)hook.error().type);
    }
    out = std::move(*hook);
}

void create_inline(SafetyHookInline &out, uintptr_t target, void *fn, const char *what)
{
    refuse_if_replaced(target, what);
    auto hook = SafetyHookInline::create(reinterpret_cast<uint8_t *>(target), reinterpret_cast<uint8_t *>(fn));
    if (!hook) {
        fatal("hooks: %s @ %08x failed (error %u)", what, (unsigned)target, (unsigned)hook.error().type);
    }
    out = std::move(*hook);
}

} // namespace mc2vr::hooks
