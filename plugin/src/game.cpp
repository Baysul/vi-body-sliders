#include "game.hpp"
#include "sig_match.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <cstdio>
#include <cstring>

namespace ls::game {

namespace {

constexpr uintptr_t kMaxUser = 0x00007FFFFFFEFFFFull;

bool user_ptr(uintptr_t p) noexcept
{
    return p >= 0x10000u && p <= kMaxUser;
}

// The read happens inside a call that is never inlined: clang's __try only
// guards faults raised inside calls unless built with /EHa (build.sh passes
// /EHa as well), and an inlined memcpy would be a bare load. Found by the
// wine smoke test (tests/smoke_host.cpp).
__declspec(noinline) void raw_copy(void* dst, const volatile uint8_t* src, std::size_t n) noexcept
{
    auto* d = static_cast<uint8_t*>(dst);
    for (std::size_t i = 0; i < n; ++i) d[i] = src[i];
}

// Copies `n` bytes from `src`; false if it faults.
bool seh_copy(void* dst, uintptr_t src, std::size_t n) noexcept
{
    if (!user_ptr(src) || src + n < src || src + n > kMaxUser + 1) return false;
    __try {
        raw_copy(dst, reinterpret_cast<const volatile uint8_t*>(src), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <typename T>
bool rd(uintptr_t addr, T& out) noexcept
{
    return seh_copy(&out, addr, sizeof(T));
}

bool pe_matches(uintptr_t base) noexcept
{
    IMAGE_DOS_HEADER dos{};
    if (!rd(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew <= 0 || dos.e_lfanew > 0x1000)
        return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!rd(base + static_cast<uintptr_t>(dos.e_lfanew), nt)) return false;
    return nt.Signature == IMAGE_NT_SIGNATURE && nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
           nt.OptionalHeader.SizeOfImage == kImageSize && nt.FileHeader.TimeDateStamp == kTimeDateStamp;
}

uintptr_t find_image() noexcept
{
    // The game image is loaded by larp.exe, so it is not the main module: walk
    // the address space for a mapping whose PE header matches this build.
    uintptr_t cursor = 0x10000u;
    MEMORY_BASIC_INFORMATION mbi{};
    while (VirtualQuery(reinterpret_cast<const void*>(cursor), &mbi, sizeof(mbi)) != 0) {
        const uintptr_t b = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t next = b + mbi.RegionSize;
        if (mbi.State == MEM_COMMIT && mbi.AllocationBase == mbi.BaseAddress &&
            (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) == 0 && mbi.RegionSize >= 0x1000 && pe_matches(b))
            return b;
        if (next <= cursor) break;
        cursor = next;
    }
    return 0;
}

struct Sig {
    const char* name;
    uintptr_t rva;
    const uint8_t* bytes;
    std::size_t len;
};

// Bytes copied from game_scarlett_master.exe 1.0.2.1 (see RE.md).
// None of these contain `gs:[0x58]` TLS loads; sig_match still tolerates larp's
// TLS rewrite if one ever appears.
constexpr uint8_t kPedResolve[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0x86, 0x8F,
                                   0x1C, 0xFB, 0x48, 0x85, 0xC0, 0x74, 0x1E, 0x48};
// mov rax, [rcx + 0xD8]; ret
constexpr uint8_t kPedGetCreature[] = {0x48, 0x8B, 0x81, 0xD8, 0x00, 0x00, 0x00, 0xC3};
// lea rax, [rip -> 0x0A95DF30]; ret
constexpr uint8_t kRigCompGetType[] = {0x48, 0x8D, 0x05, 0x29, 0x9F, 0x1A, 0x06, 0xC3};
// crCreatureComponentRig ctor: mov dl, 0x0C; call base_ctor; lea r14,[rsi+0x20];
// lea rax, [rip -> 0x0667AC30]; mov rcx, r14; mov [rsi], rax
constexpr uint8_t kRigCompCtor[] = {
    0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x4C, 0x89, 0xC3, 0x49, 0x89,
    0xD0, 0xB2, 0x0C, 0x4C, 0x89, 0xCF, 0x48, 0x89, 0xCE, 0xE8, 0x02, 0xC2, 0x8D, 0x04, 0x4C, 0x8D,
    0x76, 0x20, 0x48, 0x8D, 0x05, 0x87, 0x4C, 0xDF, 0x05, 0x4C, 0x89, 0xF1, 0x48, 0x89, 0x06,
};
// call PedGetCreature; movzx ecx, byte [rip -> 0x0A95DF30]; movzx ecx, byte [rax+rcx+0xC0];
// cmp cl, 0xFF; je ...; movzx ecx, cl; mov rcx, [rax+8*rcx+0x10]
constexpr uint8_t kRigCompLookupSite[] = {
    0xE8, 0x46, 0x34, 0x09, 0x00, 0x0F, 0xB6, 0x0D, 0x0F, 0x8E, 0x9C, 0x05, 0x0F,
    0xB6, 0x8C, 0x08, 0xC0, 0x00, 0x00, 0x00, 0x80, 0xF9, 0xFF, 0x0F, 0x84, 0x1F,
    0x01, 0x00, 0x00, 0x0F, 0xB6, 0xC9, 0x48, 0x8B, 0x4C, 0xC8, 0x10,
};
// Prologue + cmp byte [rcx+0xE8], 1; jne ...; cmp byte [rcx+0xE9], 1
constexpr uint8_t kSetRigFloat[] = {
    0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC,
    0x58, 0xC5, 0xF8, 0x29, 0x7C, 0x24, 0x40, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x30, 0x80, 0xB9,
    0xE8, 0x00, 0x00, 0x00, 0x01, 0x75, 0x3A, 0x80, 0xB9, 0xE9, 0x00, 0x00, 0x00, 0x01,
};
// crFrame::GetFloat(buf, dofs, count, track, control, float* out)
constexpr uint8_t kCrFrameGetFloat[] = {
    0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x44, 0x89, 0xC8, 0x44, 0x8B, 0x4C,
    0x24, 0x60, 0x48, 0x89, 0xCE, 0x48, 0x89, 0xD7, 0x48, 0x89, 0xD1, 0x44,
};
// Verifies [frame+0] buf, [frame+8] frameData, [frameData+0] dofs, [frameData+0x30] count,
// track 0x2DEEFADD, and call CrFrameGetFloat.
constexpr uint8_t kRigEvalGetNumber[] = {
    0x48, 0x83, 0xEC, 0x38, 0x48, 0x85, 0xC9, 0x74, 0x3C, 0x48, 0x8B, 0x01, 0x48, 0x8B,
    0x49, 0x08, 0x4C, 0x8B, 0x09, 0x44, 0x8B, 0x41, 0x30, 0x48, 0x8D, 0x4C, 0x24, 0x34,
    0x89, 0x54, 0x24, 0x20, 0x48, 0x89, 0x4C, 0x24, 0x28, 0x48, 0x89, 0xC1, 0x4C, 0x89,
    0xCA, 0x41, 0xB9, 0xDD, 0xFA, 0xEE, 0x2D, 0xE8, 0xCA, 0xF0, 0x25, 0xFB,
};
// LookupRecordRigParams(u32 record) -> &slot + 0x20 (Array 2)
constexpr uint8_t kLookupRecordRigParams[] = {
    0x56, 0x48, 0x8B, 0x05, 0x88, 0x91, 0x03, 0x05, 0x44, 0x8B, 0x00, 0x45,
    0x85, 0xC0, 0x0F, 0x84, 0xB2, 0x00, 0x00, 0x00, 0x41, 0x89, 0xC9, 0x48,
};
// cmp [rcx+4], 0x1856A200; jne ...; vmovss xmm2,[rcx+0x10]; mov edx,[rcx]; mov rcx,rax; jmp SetRigFloat
constexpr uint8_t kRigParamApply[] = {
    0x48, 0x83, 0xEC, 0x68, 0x48, 0x89, 0xD0, 0x8B, 0x51, 0x04, 0x81, 0xFA, 0x00,
    0xA2, 0x56, 0x18, 0x75, 0x13, 0xC5, 0xFA, 0x10, 0x51, 0x10, 0x8B, 0x11, 0x48,
    0x89, 0xC1, 0x48, 0x83, 0xC4, 0x68, 0xE9, 0xCB, 0x50, 0xA7, 0xFF,
};
// cmp edx, 0x1856A200; jne ...; vxorps xmm2,xmm2,xmm2; mov rcx,r9; mov edx,eax; jmp SetRigFloat
constexpr uint8_t kRigParamRemove[] = {
    0x48, 0x83, 0xEC, 0x68, 0x4D, 0x89, 0xC1, 0x89, 0xC8, 0x81, 0xFA, 0x00,
    0xA2, 0x56, 0x18, 0x75, 0x12, 0xC5, 0xE8, 0x57, 0xD2, 0x4C, 0x89, 0xC9,
    0x89, 0xC2, 0x48, 0x83, 0xC4, 0x68, 0xE9, 0x7D, 0xA8, 0xFC, 0x02,
};
// OutfitCollectionPool slot lookup (0x02772490): checks count at +0x4 (0x078A34D4),
// stride 0x80 from +0x8 (0x078A34D8), generation u16 at +0x78.
constexpr uint8_t kOutfitCollectionLookup[] = {
    0x0F, 0xB7, 0xC1, 0x3B, 0x05, 0x3B, 0x10, 0x13, 0x05, 0x73, 0x21, 0xC1, 0xE0, 0x07, 0x48,
    0x8D, 0x15, 0x2B, 0x10, 0x13, 0x05, 0xC1, 0xE9, 0x10, 0x48, 0x8D, 0x54, 0x10, 0x08, 0x31,
    0xC0, 0x44, 0x0F, 0xB7, 0x42, 0x78, 0x44, 0x39, 0xC1, 0x48, 0x0F, 0x44, 0xC2, 0xC3,
};
// OutfitItemLookup(u8 body, u32 item_hash) (0x00065FB0): indexes [0x0AB566C0] + body*0x30 -> jmp 0x03E24460.
constexpr uint8_t kOutfitItemLookup[] = {
    0x0F, 0xB6, 0xC1, 0x48, 0x8D, 0x0C, 0x40, 0xC1, 0xE1, 0x04, 0x48,
    0x03, 0x0D, 0xFF, 0x06, 0xAF, 0x0A, 0xE9, 0x9A, 0xE4, 0xDB, 0x03,
};
// BuildModelOutfitReq(OutfitReq12* out, u64 model, u32 outfit_key) (0x027946F0).
constexpr uint8_t kBuildModelOutfitReq[] = {
    0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0x48, 0xB8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x03, 0xFF, 0x44, 0x89, 0x01, 0x48, 0x89, 0x41, 0x04, 0x45, 0x85, 0xC0, 0x74, 0x2E, 0x48, 0x89,
    0xD1, 0x31, 0xD2, 0x45, 0x31, 0xC0, 0xE8, 0xF5, 0xB0, 0x92, 0xFD, 0x48, 0x85, 0xC0, 0x74, 0x1C,
};
// RequestOutfit(OutfitReq12* out, const OutfitReq12* in, u32 owner, const void* z16, z32a, z32b) (0x007A0E80).
constexpr uint8_t kRequestOutfit[] = {
    0x56, 0x57, 0x48, 0x83, 0xEC, 0x78, 0x4C, 0x89, 0xC8, 0x4C, 0x8B, 0x8C, 0x24, 0xB8, 0x00, 0x00,
    0x00, 0x48, 0x89, 0xCF, 0x48, 0x8B, 0x8C, 0x24, 0xB0, 0x00, 0x00, 0x00, 0x48, 0x89, 0xD6, 0x48,
    0x8D, 0x54, 0x24, 0x50, 0xC4, 0xC1, 0x7C, 0x10, 0x01, 0x4C, 0x8D, 0x4C, 0x24, 0x30, 0xC5, 0xFC,
};

const Sig kSigs[] = {
    {"PedResolve", kRvaPedResolve, kPedResolve, sizeof kPedResolve},
    {"PedGetCreature", kRvaPedGetCreature, kPedGetCreature, sizeof kPedGetCreature},
    {"RigCompGetType", kRvaRigCompGetType, kRigCompGetType, sizeof kRigCompGetType},
    {"RigCompCtor", kRvaRigCompCtor, kRigCompCtor, sizeof kRigCompCtor},
    {"RigCompLookupSite", kRvaRigCompLookupSite, kRigCompLookupSite, sizeof kRigCompLookupSite},
    {"SetRigFloat", kRvaSetRigFloat, kSetRigFloat, sizeof kSetRigFloat},
    {"CrFrameGetFloat", kRvaCrFrameGetFloat, kCrFrameGetFloat, sizeof kCrFrameGetFloat},
    {"RigEvalGetNumber", kRvaRigEvalGetNumber, kRigEvalGetNumber, sizeof kRigEvalGetNumber},
    {"LookupRecordRigParams", kRvaLookupRecordRigParams, kLookupRecordRigParams, sizeof kLookupRecordRigParams},
    {"RigParamApply", kRvaRigParamApply, kRigParamApply, sizeof kRigParamApply},
    {"RigParamRemove", kRvaRigParamRemove, kRigParamRemove, sizeof kRigParamRemove},
    {"OutfitCollectionLookup", kRvaOutfitCollectionLookup, kOutfitCollectionLookup, sizeof kOutfitCollectionLookup},
    {"OutfitItemLookup", kRvaOutfitItemLookup, kOutfitItemLookup, sizeof kOutfitItemLookup},
    {"BuildModelOutfitReq", kRvaBuildModelOutfitReq, kBuildModelOutfitReq, sizeof kBuildModelOutfitReq},
    {"RequestOutfit", kRvaRequestOutfit, kRequestOutfit, sizeof kRequestOutfit},
};

using PedResolveFn = uintptr_t (*)(const void* handle16);
using LookupRigParamsFn = uintptr_t (*)(uint32_t record);
using SetRigFloatFn = void (*)(void* rig_comp, uint32_t control, float value);
using CrFrameGetFloatFn = bool (*)(const void* buf, const void* dofs, uint32_t count,
                                   uint32_t track, uint32_t control, float* out);
struct alignas(8) OutfitReq12 {
    uint64_t lo = 0;
    uint32_t hi = 0;
    uint32_t pad = 0;
};
using OutfitItemLookupFn = uintptr_t (*)(uint8_t body_type, uint32_t item_hash);
using BuildModelOutfitReqFn = void* (*)(OutfitReq12* out, uint64_t model_hash, uint32_t outfit_key);
using RequestOutfitFn = void (*)(OutfitReq12* out, const OutfitReq12* in, uint32_t owner,
                                 const void* zero16, const void* zero32a, const void* zero32b);

// crCreature holds component pointers at [+0x10 .. +0xB8] (22 slots before the
// type->slot map at +0xC0); 0xFF means absent.
constexpr uint8_t kMaxCreatureSlots = 22;

uintptr_t seh_resolve(uintptr_t base, const uint64_t* handle16) noexcept
{
    alignas(16) uint64_t h[2] = {handle16[0], handle16[1]};
    __try {
        return reinterpret_cast<PedResolveFn>(base + kRvaPedResolve)(h);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

uintptr_t seh_lookup_rig_params(uintptr_t base, uint32_t record) noexcept
{
    __try {
        return reinterpret_cast<LookupRigParamsFn>(base + kRvaLookupRecordRigParams)(record);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

int seh_crframe_get_float(uintptr_t base, uintptr_t buf, uintptr_t dofs, uint32_t count,
                          uint32_t control, float* out) noexcept
{
    __try {
        const bool ok = reinterpret_cast<CrFrameGetFloatFn>(base + kRvaCrFrameGetFloat)(
            reinterpret_cast<const void*>(buf), reinterpret_cast<const void*>(dofs), count,
            kRigTrackNumber, control, out);
        return ok ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool seh_set_rig_float(uintptr_t base, uintptr_t rig, uint32_t control, float value) noexcept
{
    __try {
        reinterpret_cast<SetRigFloatFn>(base + kRvaSetRigFloat)(reinterpret_cast<void*>(rig), control, value);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uintptr_t seh_lookup_outfit_item(uintptr_t base, uint8_t body_type, uint32_t item_hash) noexcept
{
    __try {
        return reinterpret_cast<OutfitItemLookupFn>(base + kRvaOutfitItemLookup)(body_type, item_hash);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool seh_request_model_outfit(uintptr_t base, uint64_t model_hash, uint32_t outfit_key,
                              uint64_t& req_lo, uint32_t& req_hi) noexcept
{
    OutfitReq12 in{};
    OutfitReq12 out{};
    alignas(16) uint8_t zero16[16] = {};
    alignas(32) uint8_t zero32a[32] = {};
    alignas(32) uint8_t zero32b[32] = {};
    __try {
        reinterpret_cast<BuildModelOutfitReqFn>(base + kRvaBuildModelOutfitReq)(&in, model_hash, outfit_key);
        // Failure writes g_DefaultOutfitRequest ({lo=0, hi=0xFF030025}); kind nibble at byte 8 must be 4.
        if (in.lo == 0 || (in.hi & 0x0Fu) != 4u) return false;
        reinterpret_cast<RequestOutfitFn>(base + kRvaRequestOutfit)(&out, &in, 6u, zero16, zero32a, zero32b);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    if (out.lo == 0 || out.lo != in.lo || out.hi != in.hi) return false;
    req_lo = out.lo;
    req_hi = out.hi;
    return true;
}

bool lookup_collection_slot(const Api& api, uint32_t coll, uintptr_t& slot_out) noexcept
{
    slot_out = 0;
    if (!api.ready || (coll & 0xFFFFu) == 0xFFFFu) return false;
    const uintptr_t pool = api.base + kRvaOutfitCollectionPool;
    uint32_t slots = 0;
    if (!rd(pool + 0x4u, slots) || slots == 0 || slots > 4096u) return false;
    const uint32_t index = coll & 0xFFFFu;
    if (index >= slots) return false;
    const uintptr_t slot = pool + 0x8u + static_cast<uintptr_t>(index) * 0x80u;
    uint16_t gen = 0;
    uint8_t ready = 0;
    if (!rd(slot + 0x78u, gen) || gen != static_cast<uint16_t>(coll >> 16)) return false;
    if (!rd(slot + 0x7Bu, ready) || ready != 1u) return false;
    slot_out = slot;
    return true;
}

// [CPed+0xD8] crCreature* -> slot at [creature + rigType + 0xC0] -> [creature + 8*slot + 0x10].
// Verifies the component's vtable matches crCreatureComponentRig.
uintptr_t rig_for_cped(const Api& api, uintptr_t cped, uintptr_t& creature_out,
                       char* why = nullptr, std::size_t why_len = 0) noexcept
{
    auto fail = [&](const char* fmt, auto... args) noexcept -> uintptr_t {
        if (why && why_len) std::snprintf(why, why_len, fmt, args...);
        return 0;
    };
    creature_out = 0;
    uintptr_t creature = 0;
    if (!rd(cped + 0xD8u, creature) || !user_ptr(creature))
        return fail("CPed+0xD8 crCreature invalid (%p)", reinterpret_cast<void*>(creature));
    uint8_t rig_type = 0;
    if (!rd(api.base + kRvaRigCompType, rig_type))
        return fail("%s", "kRvaRigCompType unreadable");
    uint8_t slot = 0xFFu;
    if (!rd(creature + static_cast<uintptr_t>(rig_type) + 0xC0u, slot) || slot >= kMaxCreatureSlots)
        return fail("crCreature %p has no rig component (type=%u slot=%u)",
                    reinterpret_cast<void*>(creature), static_cast<unsigned>(rig_type), static_cast<unsigned>(slot));
    uintptr_t rig = 0;
    if (!rd(creature + 8u * slot + 0x10u, rig) || !user_ptr(rig))
        return fail("crCreature %p slot %u ptr invalid (%p)",
                    reinterpret_cast<void*>(creature), static_cast<unsigned>(slot), reinterpret_cast<void*>(rig));
    uintptr_t vtbl = 0;
    const uintptr_t expected = api.base + kRvaRigCompVtbl;
    if (!rd(rig, vtbl) || vtbl != expected)
        return fail("rigComp %p vtable mismatch: got %p (rva %+lld), expected %p (rva %08llX)",
                    reinterpret_cast<void*>(rig), reinterpret_cast<void*>(vtbl),
                    static_cast<long long>(vtbl - api.base), reinterpret_cast<void*>(expected),
                    static_cast<unsigned long long>(kRvaRigCompVtbl));
    creature_out = creature;
    return rig;
}

}  // namespace

int init(Api& api, char* why, std::size_t why_len) noexcept
{
    api = Api{};
    const uintptr_t base = find_image();
    if (!base) {
        std::snprintf(why, why_len, "game image (1.0.2.1, stamp %08X) not found yet", kTimeDateStamp);
        return 0;
    }
    for (const Sig& s : kSigs) {
        uint8_t buf[64] = {};
        if (!seh_copy(buf, base + s.rva, s.len) || !sig_match(buf, s.bytes, s.len)) {
            // Show what is there, to tell a different build from a runner's code rewrite.
            char seen[3 * 64 + 1] = {};
            for (std::size_t i = 0; i < s.len && i < 64; ++i)
                std::snprintf(seen + 3 * i, sizeof seen - 3 * i, "%02X ", buf[i]);
            std::snprintf(why, why_len,
                          "signature mismatch at %s (RVA %08llX); this is not the expected 1.0.2.1 build. Found: %s",
                          s.name, static_cast<unsigned long long>(s.rva), seen);
            return -1;
        }
    }
    // crCreatureComponentRig's vtable (0x0667AC30): slot 0 = dtor (0x00B0AAE0), slot 11 = RigCompGetType.
    uintptr_t slots[12] = {};
    if (!seh_copy(slots, base + kRvaRigCompVtbl, sizeof slots) ||
        slots[0] != base + kRvaRigCompVtbl0 || slots[11] != base + kRvaRigCompGetType) {
        std::snprintf(why, why_len, "crCreatureComponentRig vtable at RVA %08llX does not match",
                      static_cast<unsigned long long>(kRvaRigCompVtbl));
        return -1;
    }
    api.base = base;
    api.ready = true;
    std::snprintf(why, why_len, "game image at %p, all %zu signatures match", reinterpret_cast<void*>(base),
                  sizeof(kSigs) / sizeof(kSigs[0]));
    return 1;
}

bool verify_base_record(const Api& api, char* msg, std::size_t msg_len) noexcept
{
    if (!api.ready) return false;
    // Lucia's base record: the raw RIG0 controls it sets and their values (from the game data).
    struct Known {
        uint32_t control;
        float value;
    };
    static constexpr Known kKnown[] = {
        {0x0978BF99u, 0.25f}, {0x2267FEEBu, 0.1f}, {0x525A6395u, 0.3f}, {0xB65F7951u, 0.3f}, {0xEFC858C0u, 0.1f},
    };
    // LookupRecordRigParams dereferences [kRvaRecordTable] without a null check;
    // the table is created during loading (0x05B05B70).
    uintptr_t table = 0;
    if (!rd(api.base + kRvaRecordTable, table) || !user_ptr(table)) {
        std::snprintf(msg, msg_len, "value record table not created yet");
        return false;
    }
    const uintptr_t list = seh_lookup_rig_params(api.base, kLuciaBaseRecord);
    if (!list) {
        std::snprintf(msg, msg_len, "value record %08X not loaded yet", kLuciaBaseRecord);
        return false;
    }
    uint32_t count = 0;
    uintptr_t entries = 0;
    if (!rd(list + 4, count) || !rd(list + 8, entries) || count == 0 || count > 64 || !user_ptr(entries)) {
        std::snprintf(msg, msg_len, "value record %08X: unexpected rig-param list (count %u)", kLuciaBaseRecord, count);
        return false;
    }
    // Array 2 entries are 0x20 bytes: { u32 control @+0, u32 track_type @+4, pad @+8..+F, float/vec4 @+0x10 }.
    struct RigParamEntry {
        uint32_t control;
        uint32_t track_type;
        uint32_t pad0;
        uint32_t pad1;
        float value;
        uint32_t tail[3];
    };
    static_assert(sizeof(RigParamEntry) == 0x20);

    int floats = 0, found = 0;
    char seen[240] = {};
    int sn = 0;
    for (uint32_t i = 0; i < count; ++i) {
        RigParamEntry ent{};
        if (!rd(entries + sizeof(RigParamEntry) * i, ent)) {
            std::snprintf(msg, msg_len, "value record %08X: rig-param entry %u unreadable", kLuciaBaseRecord, i);
            return false;
        }
        if (sn >= 0 && static_cast<std::size_t>(sn) < sizeof seen)
            sn += std::snprintf(seen + sn, sizeof seen - sn, " %08X(%08X)=%.3f", ent.control, ent.track_type, ent.value);
        if (ent.track_type != kRigParamFloatType) continue;
        ++floats;
        for (const Known& k : kKnown) {
            if (ent.control == k.control && ent.value > k.value - 1e-4f && ent.value < k.value + 1e-4f)
                ++found;
        }
    }
    const bool ok = found >= 4;   // all 5 expected; allow one override
    std::snprintf(msg, msg_len, "value record %08X: %u rig entries, %d float, %d of %zu known controls -> %s%s%s",
                  kLuciaBaseRecord, count, floats, found, sizeof(kKnown) / sizeof(kKnown[0]),
                  ok ? "OK" : "REJECTED", ok ? "" : "; entries:", ok ? "" : seen);
    return ok;
}

bool resolve_ped_rig(const Api& api, const uint64_t handle[2], PedRig& out,
                     char* why, std::size_t why_len) noexcept
{
    out = PedRig{};
    if (why && why_len) why[0] = '\0';
    if (!api.ready) {
        if (why && why_len) std::snprintf(why, why_len, "game api not ready");
        return false;
    }
    const uintptr_t cped = seh_resolve(api.base, handle);
    uint32_t ecs = 0;
    if (!user_ptr(cped) || !rd(cped + 0x9Cu, ecs)) {
        if (why && why_len) std::snprintf(why, why_len, "PedResolve failed (cped=%p)", reinterpret_cast<void*>(cped));
        return false;
    }
    uintptr_t creature = 0;
    const uintptr_t rig = rig_for_cped(api, cped, creature, why, why_len);
    if (!rig) return false;
    out.cped = cped;
    out.ecs = ecs;
    out.creature = creature;
    out.rig = rig;
    return true;
}

bool still_valid(const Api& api, const PedRig& pr) noexcept
{
    if (!api.ready || !pr.rig) return false;
    uint32_t ecs = 0;
    if (!rd(pr.cped + 0x9Cu, ecs) || ecs != pr.ecs) return false;
    uintptr_t creature = 0;
    return rig_for_cped(api, pr.cped, creature) == pr.rig && creature == pr.creature;
}

bool rig_info(const Api& api, uintptr_t rig, uint8_t& enabled, uint8_t& frame_ready, uint32_t& dof_count) noexcept
{
    enabled = 0;
    frame_ready = 0;
    dof_count = 0;
    if (!api.ready || !user_ptr(rig)) return false;
    uint8_t flags[2] = {};
    if (!seh_copy(flags, rig + 0xE8u, sizeof flags)) return false;
    enabled = flags[0];
    frame_ready = flags[1];
    if (frame_ready == 1) {
        uintptr_t frame_data = 0;
        if (rd(rig + 0x70u, frame_data) && user_ptr(frame_data)) {
            uint32_t c = 0;
            if (rd(frame_data + 0x30u, c)) dof_count = c;
        }
    }
    return true;
}

bool rig_get(const Api& api, uintptr_t rig, uint32_t control, float& value, bool& present) noexcept
{
    value = 0.0f;
    present = false;
    if (!api.ready || !user_ptr(rig)) return false;
    uint8_t ready = 0;
    if (!rd(rig + 0xE9u, ready)) return false;
    if (ready != 1) return true;
    uintptr_t buf = 0;
    uintptr_t frame_data = 0;
    if (!rd(rig + 0x68u, buf) || !rd(rig + 0x70u, frame_data)) return false;
    if (!user_ptr(buf) || !user_ptr(frame_data)) return true;
    uintptr_t dofs = 0;
    uint32_t count = 0;
    if (!rd(frame_data, dofs) || !rd(frame_data + 0x30u, count)) return false;
    if (count == 0 || !user_ptr(dofs)) return true;
    float v = 0.0f;
    const int r = seh_crframe_get_float(api.base, buf, dofs, count, control, &v);
    if (r < 0) return false;
    present = (r == 1);
    value = present ? v : 0.0f;
    return true;
}

bool rig_set(const Api& api, uintptr_t rig, uint32_t control, float value) noexcept
{
    if (!api.ready || !user_ptr(rig)) return false;
    return seh_set_rig_float(api.base, rig, control, value);
}

bool collection_pairs(const Api& api, uint32_t coll, uint64_t* out, uint32_t cap, uint32_t& count) noexcept
{
    count = 0;
    uintptr_t slot = 0;
    if (!lookup_collection_slot(api, coll, slot)) return false;
    uint32_t n = 0;
    uintptr_t pairs = 0;
    if (!rd(slot + 0x4Cu, n) || !rd(slot + 0x50u, pairs)) return false;
    if (n > 256u) return false;   // not a collection's item count
    count = n;
    const uint32_t take = n < cap ? n : cap;
    if (take == 0) return true;
    return seh_copy(out, pairs, static_cast<std::size_t>(take) * 8u);
}

bool collection_request(const Api& api, uint32_t coll, uint64_t& req_lo, uint32_t& req_hi) noexcept
{
    req_lo = 0;
    req_hi = 0;
    uintptr_t slot = 0;
    if (!lookup_collection_slot(api, coll, slot)) return false;
    uint8_t armed_c = 0, armed_d = 0;
    if (!rd(slot + 0x7Cu, armed_c) || !rd(slot + 0x7Du, armed_d) || armed_c != 1u || armed_d != 1u) return false;
    uint64_t lo = 0;
    uint32_t hi = 0;
    if (!rd(slot + 0x00u, lo) || !rd(slot + 0x08u, hi) || lo == 0) return false;
    req_lo = lo;
    req_hi = hi;
    return true;
}

bool item_category(const Api& api, uint32_t item_hash, uint32_t& category_out) noexcept
{
    category_out = 0;
    if (!api.ready || item_hash == 0) return false;
    uint32_t cat_count = 0;
    uintptr_t cats_ptr = 0;
    if (!rd(api.base + kRvaOutfitItemCatCount, cat_count) || cat_count == 0 || cat_count > 4u ||
        !rd(api.base + kRvaOutfitItemCatPtr, cats_ptr) || !user_ptr(cats_ptr))
        return false;
    for (uint32_t body = 0; body < cat_count; ++body) {
        uint8_t ready = 0;
        if (!rd(cats_ptr + static_cast<uintptr_t>(body) * 0x30u + 0x28u, ready) || ready != 1u) continue;
        const uintptr_t item = seh_lookup_outfit_item(api.base, static_cast<uint8_t>(body), item_hash);
        if (!user_ptr(item)) continue;
        uint32_t slot = 0;
        if (rd(item + 0x18u, slot) && slot != 0) {
            category_out = slot;
            return true;
        }
    }
    return false;
}

bool request_model_outfit(const Api& api, uint64_t model_hash, uint32_t outfit_key,
                          uint64_t& req_lo, uint32_t& req_hi) noexcept
{
    req_lo = 0;
    req_hi = 0;
    if (!api.ready || model_hash == 0 || outfit_key == 0) return false;
    return seh_request_model_outfit(api.base, model_hash, outfit_key, req_lo, req_hi);
}

}  // namespace ls::game
