// Original game functions as typed C++ callables.
//
// The engine passes arguments in registers more often than not (this in ESI,
// counts in EDX, floats in XMM0, ...). A Function declares one original
// function ONCE: its Ghidra name, its entry VA and where each parameter
// lives. Code then calls it like any C++ function:
//
//   inline constexpr Function<void(uint32_t, uint32_t)> Dx9_SetRenderState{
//       "Dx9_SetRenderState", 0x004843e0u, {STK, STK}};
//   Dx9_SetRenderState(D3DRS_CLIPPLANEENABLE, mask);
//
// The call shim (function.cpp) loads the registers and pushes the stack
// parameters from it. Parameter order is the C++ order; stack parameters are
// pushed in that order's sequence, first STK parameter at [esp+4] on entry.
//
// Only the inputs a callee actually reads are declared. Registers an original
// caller happens to leave set (leftovers from earlier code) are not modeled.
//
// A declaration also describes the entry of a reimplemented original
// (src/carrier/hooks/entry.hpp). That needs the bytes the original pops on return
// (`ret N`): pass Pops{N} after the parameters. Calls don't need it (the shim
// restores ESP either way), so it is only declared where an entry uses it.
#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace mc2vr::game {

constexpr size_t kMaxParams = 12;

// AL: EAX low byte only. XMMn: the register's low lane (a float).
enum class Loc : uint8_t { Stack, EAX, ECX, EDX, EBX, ESI, EDI, XMM0, AL, XMM1, XMM2, XMM3, XMM4, XMM5, XMM6, XMM7 };

struct Param {
    Loc loc = Loc::Stack;
    constexpr Param() = default;
    constexpr Param(Loc l) : loc(l) {}
};

inline constexpr Param STK{Loc::Stack};
inline constexpr Param EAX{Loc::EAX};
inline constexpr Param ECX{Loc::ECX};
inline constexpr Param EDX{Loc::EDX};
inline constexpr Param EBX{Loc::EBX};
inline constexpr Param ESI{Loc::ESI};
inline constexpr Param EDI{Loc::EDI};
inline constexpr Param XMM0{Loc::XMM0};
inline constexpr Param AL{Loc::AL};  // the callee reads only AL; the rest of EAX is not an input
inline constexpr Param XMM1{Loc::XMM1};
inline constexpr Param XMM2{Loc::XMM2};
inline constexpr Param XMM3{Loc::XMM3};
inline constexpr Param XMM4{Loc::XMM4};
inline constexpr Param XMM5{Loc::XMM5};
inline constexpr Param XMM6{Loc::XMM6};
inline constexpr Param XMM7{Loc::XMM7};

// Bytes of stack arguments the original pops itself (`ret N`); 0 = the caller pops.
struct Pops {
    uint16_t bytes;
};

// Where a float result comes back. Integer and pointer results are EAX (AL
// for bool) and need no declaration; a float result must declare one of these
// after the parameters (RET_ST0 pops the x87 stack, so it must be right).
enum class RetLoc : uint8_t { EAX, XMM0, ST0 };
struct Ret {
    RetLoc loc;
};
inline constexpr Ret RET_XMM0{RetLoc::XMM0};
inline constexpr Ret RET_ST0{RetLoc::ST0};

// Type-erased description of a Function (what the call shim needs).
struct FnInfo {
    enum class Kind : uint8_t {
        Direct,  // call `va`
        Method,  // COM-style: call [[arg0] + vtbl_offset], arg0 = this on the stack
    };
    const char *name;
    uintptr_t va;           // Direct: entry VA (0 for Method)
    uint16_t vtbl_offset;   // Method only
    Kind kind;
    uint8_t argc;
    Param params[kMaxParams];
    uint16_t pops;          // Pops; entries only
    RetLoc ret = RetLoc::EAX;
};

namespace abi {

// Register/stack image handed to the assembly shim (function.cpp; the asm
// hard-codes these offsets).
struct CallFrame {
    uint32_t target;                       // +0
    uint32_t eax, ecx, edx, ebx, esi, edi; // +4 .. +24
    uint32_t xmm0;                         // +28 (low lane)
    const uint32_t *stack;                 // +32 (first = [esp+4] at the callee)
    uint32_t nstack;                       // +36
    uint32_t xmm1_7[7];                    // +40 .. +64 (low lanes of XMM1..XMM7)
    uint32_t pop_st0;                      // +68 in: the callee returns in ST0 (the shim pops it)
    uint32_t xmm0_out;                     // +72 out: XMM0's low lane after the call
    uint32_t st0_out[3];                   // +76 out: ST0, 80-bit extended (if pop_st0)
};
static_assert(sizeof(CallFrame) == 88);

extern "C" uint32_t mc2vr_game_call(CallFrame *frame);  // the asm shim

struct CallResult {
    uint32_t eax;
    uint32_t xmm0;
    long double st0;  // x87 extended: callers that keep it on the x87 stack see every bit
};

// Executes a call: builds the register/stack image and calls the shim.
// Returns EAX, XMM0 and (for RET_ST0) ST0 after the call.
// Inlined into each Function call; `fn` is a constexpr declaration, so the
// parameter loop folds into direct stores.
[[gnu::always_inline]] inline CallResult invoke(const FnInfo &fn, const uint32_t *args)
{
    CallFrame f{};
    uint32_t stack[kMaxParams];
    for (uint8_t i = 0; i < fn.argc; i++) {
        const uint32_t v = args[i];
        switch (fn.params[i].loc) {
        case Loc::Stack: stack[f.nstack++] = v; break;
        case Loc::EAX: f.eax = v; break;
        case Loc::ECX: f.ecx = v; break;
        case Loc::EDX: f.edx = v; break;
        case Loc::EBX: f.ebx = v; break;
        case Loc::ESI: f.esi = v; break;
        case Loc::EDI: f.edi = v; break;
        case Loc::XMM0: f.xmm0 = v; break;
        case Loc::AL: f.eax = v & 0xff; break;
        case Loc::XMM1: case Loc::XMM2: case Loc::XMM3: case Loc::XMM4:
        case Loc::XMM5: case Loc::XMM6: case Loc::XMM7:
            f.xmm1_7[(int)fn.params[i].loc - (int)Loc::XMM1] = v;
            break;
        }
    }
    f.stack = stack;
    if (fn.kind == FnInfo::Kind::Method) {
        const uint32_t vtbl = *reinterpret_cast<const uint32_t *>((uintptr_t)args[0]);
        f.target = *reinterpret_cast<const uint32_t *>((uintptr_t)(vtbl + fn.vtbl_offset));
    } else {
        f.target = (uint32_t)fn.va;
    }
    f.pop_st0 = fn.ret == RetLoc::ST0;
    const uint32_t eax = mc2vr_game_call(&f);
    static_assert(sizeof(long double) == sizeof(f.st0_out));
    return {eax, f.xmm0_out, std::bit_cast<long double>(f.st0_out)};
}

template <class T>
constexpr uint32_t to_u32(T v)
{
    if constexpr (std::is_pointer_v<T> || std::is_null_pointer_v<T>) {
        return (uint32_t)(uintptr_t)v;
    } else if constexpr (std::is_same_v<T, float>) {
        return std::bit_cast<uint32_t>(v);
    } else {
        static_assert(std::is_integral_v<T> || std::is_enum_v<T>, "unsupported parameter type");
        return (uint32_t)v;
    }
}

template <class R>
R from_eax(uint32_t eax);

template <class R>
R result(const FnInfo &fn, const CallResult &r)
{
    if constexpr (std::is_floating_point_v<R>) {
        return fn.ret == RetLoc::ST0 ? (R)r.st0 : (R)std::bit_cast<float>(r.xmm0);
    } else {
        return from_eax<R>(r.eax);
    }
}

template <class R>
R from_eax(uint32_t eax)
{
    if constexpr (std::is_void_v<R>) {
        (void)eax;
    } else if constexpr (std::is_same_v<R, bool>) {
        return (eax & 0xff) != 0;  // the engine's bool returns are AL
    } else if constexpr (std::is_pointer_v<R>) {
        return reinterpret_cast<R>((uintptr_t)eax);
    } else {
        return (R)eax;
    }
}

} // namespace abi

template <class Sig>
struct Function;

template <class R, class... Args>
struct Function<R(Args...)> {
    static_assert(sizeof...(Args) <= kMaxParams);
    FnInfo info;

    template <size_t N>
    constexpr Function(const char *name, uintptr_t va, const Param (&params)[N])
        : info{name, va, 0, FnInfo::Kind::Direct, (uint8_t)N, {}}
    {
        static_assert(N == sizeof...(Args), "one Param per parameter");
        static_assert(!std::is_floating_point_v<R>, "a float result needs its location: RET_XMM0 or RET_ST0");
        for (size_t i = 0; i < N; i++) info.params[i] = params[i];
    }
    template <size_t N>
    constexpr Function(const char *name, uintptr_t va, const Param (&params)[N], Ret ret)
        : info{name, va, 0, FnInfo::Kind::Direct, (uint8_t)N, {}}
    {
        static_assert(N == sizeof...(Args), "one Param per parameter");
        static_assert(std::is_floating_point_v<R>, "Ret declares a float result");
        for (size_t i = 0; i < N; i++) info.params[i] = params[i];
        info.ret = ret.loc;
    }
    template <size_t N>
    constexpr Function(const char *name, uintptr_t va, const Param (&params)[N], Pops pops)
        : Function(name, va, params)
    {
        info.pops = pops.bytes;
    }
    template <size_t N>
    constexpr Function(const char *name, uintptr_t va, const Param (&params)[N], Ret ret, Pops pops)
        : Function(name, va, params, ret)
    {
        info.pops = pops.bytes;
    }
    constexpr Function(const char *name, uintptr_t va)
        : info{name, va, 0, FnInfo::Kind::Direct, 0, {}}
    {
        static_assert(sizeof...(Args) == 0, "parameters need their locations");
    }

    [[gnu::always_inline]] R operator()(Args... args) const
    {
        const uint32_t a[sizeof...(Args) + 1] = {abi::to_u32(args)..., 0};
        return abi::result<R>(info, abi::invoke(info, a));
    }
};

// A virtual method called through the object's vtable, `this` first. By
// default stdcall (everything on the stack, COM style); pass the locations to
// declare another convention, e.g. thiscall: {ECX}.
template <class Sig>
struct Method;

template <class R, class This, class... Args>
struct Method<R(This, Args...)> {
    static_assert(sizeof...(Args) + 1 <= kMaxParams);
    FnInfo info;

    constexpr Method(const char *name, uint16_t vtbl_offset)
        : info{name, 0, vtbl_offset, FnInfo::Kind::Method, (uint8_t)(sizeof...(Args) + 1), {}}
    {
        for (size_t i = 0; i <= sizeof...(Args); i++) info.params[i] = STK;
    }
    template <size_t N>
    constexpr Method(const char *name, uint16_t vtbl_offset, const Param (&params)[N])
        : info{name, 0, vtbl_offset, FnInfo::Kind::Method, (uint8_t)N, {}}
    {
        static_assert(N == sizeof...(Args) + 1, "one Param per parameter, `this` included");
        for (size_t i = 0; i < N; i++) info.params[i] = params[i];
    }
    template <size_t N>
    constexpr Method(const char *name, uint16_t vtbl_offset, const Param (&params)[N], Ret ret)
        : Method(name, vtbl_offset, params)
    {
        info.ret = ret.loc;
    }

    [[gnu::always_inline]] R operator()(This self, Args... args) const
    {
        const uint32_t a[] = {abi::to_u32(self), abi::to_u32(args)...};
        return abi::result<R>(info, abi::invoke(info, a));
    }
};

} // namespace mc2vr::game
