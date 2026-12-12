// Byte-signature comparison that tolerates runner code rewrites.
//
// larp maps the title as a DLL, so the OS gives its static TLS another index
// and larp rewrites every `mov r64, gs:[0x58]` (65 48|4C 8B /r 25 58 00 00 00)
// as `call thunk; nop4` (E8 rel32 0F 1F 40 00) at load time
// (larp-xmem crates/larp-loader/src/tls.rs). Wherever the expected bytes begin
// such a load, accept either form; everything else must match exactly.
// Header-only and platform-neutral so the native unit tests cover it.
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ls {

inline constexpr std::size_t kTlsLoadLen = 9;

// Whether `e` (with `avail` bytes left in the signature) starts a
// `mov r64, gs:[0x58]`. Needs at least the first 4 bytes to decide.
inline bool starts_tls_load(const uint8_t* e, std::size_t avail) noexcept
{
    static constexpr uint8_t kTail[5] = {0x25, 0x58, 0x00, 0x00, 0x00};
    if (avail < 4 || e[0] != 0x65 || (e[1] != 0x48 && e[1] != 0x4C) || e[2] != 0x8B || (e[3] & 0xC7) != 0x04)
        return false;
    const std::size_t tail = avail - 4 < 5 ? avail - 4 : 5;
    return std::memcmp(e + 4, kTail, tail) == 0;
}

inline bool sig_match(const uint8_t* mem, const uint8_t* expected, std::size_t n) noexcept
{
    static constexpr uint8_t kNop4[4] = {0x0F, 0x1F, 0x40, 0x00};
    std::size_t i = 0;
    while (i < n) {
        if (starts_tls_load(expected + i, n - i)) {
            const std::size_t k = n - i < kTlsLoadLen ? n - i : kTlsLoadLen;
            const bool original = std::memcmp(mem + i, expected + i, k) == 0;
            // E8 rel32 (any target: the thunk block's address varies), then nop4.
            const bool rewritten = mem[i] == 0xE8 && (k <= 5 || std::memcmp(mem + i + 5, kNop4, k - 5) == 0);
            if (!original && !rewritten) return false;
            i += k;
            continue;
        }
        if (mem[i] != expected[i]) return false;
        ++i;
    }
    return true;
}

}  // namespace ls
