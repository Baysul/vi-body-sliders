// "Play as": the characters Lucia can become, and the state machine that turns
// menu picks into look changes and reads back how they ended. Pure logic (no
// Windows, no game calls), so the native tests cover it; plugin.cpp makes the
// game calls.
//
// Lucia stays the player the whole time: becoming Vicki or Mandy puts that
// character's whole look (face, hair, nails, default outfit) on Lucia's own
// ped and her body from [character_bases], so Lucia's weapons, tools, money,
// wardrobe and story state stay hers. The look is requested directly from the
// character's ped composition on every switch.
#pragma once

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>
#include <vector>

namespace ls::play {

// A ped model's 64-bit hash: MurmurHash3 x64-128 of the lower-cased name, low
// half (as vise-menu's natives::model_hash64 and GET_ENTITY_MODEL).
constexpr uint64_t model_hash64(std::string_view text) noexcept
{
    constexpr uint64_t c1 = 0x87c37b91114253d5ULL;
    constexpr uint64_t c2 = 0x4cf5ad432745937fULL;
    auto rotl = [](uint64_t x, int r) { return (x << r) | (x >> (64 - r)); };
    auto fmix = [](uint64_t k) {
        k ^= k >> 33;
        k *= 0xff51afd7ed558ccdULL;
        k ^= k >> 33;
        k *= 0xc4ceb9fe1a85ec53ULL;
        k ^= k >> 33;
        return k;
    };
    auto byte = [&](std::size_t i) -> uint64_t {
        char c = text[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        return static_cast<unsigned char>(c);
    };
    const std::size_t len = text.size();
    const std::size_t blocks = len / 16;
    uint64_t h1 = 0, h2 = 0;
    for (std::size_t i = 0; i < blocks; ++i) {
        uint64_t k1 = 0, k2 = 0;
        for (std::size_t b = 0; b < 8; ++b) {
            k1 |= byte(i * 16 + b) << (b * 8);
            k2 |= byte(i * 16 + 8 + b) << (b * 8);
        }
        k1 *= c1; k1 = rotl(k1, 31); k1 *= c2; h1 ^= k1;
        h1 = rotl(h1, 27); h1 += h2; h1 = h1 * 5 + 0x52dce729;
        k2 *= c2; k2 = rotl(k2, 33); k2 *= c1; h2 ^= k2;
        h2 = rotl(h2, 31); h2 += h1; h2 = h2 * 5 + 0x38495ab5;
    }
    const std::size_t tail = blocks * 16;
    const std::size_t rest = len & 15;
    uint64_t k1 = 0, k2 = 0;
    for (std::size_t i = rest; i > 8; --i) k2 ^= byte(tail + i - 1) << ((i - 9) * 8);
    if (rest > 8) {
        k2 *= c2; k2 = rotl(k2, 33); k2 *= c1; h2 ^= k2;
    }
    for (std::size_t i = rest < 8 ? rest : 8; i > 0; --i) k1 ^= byte(tail + i - 1) << ((i - 1) * 8);
    if (rest > 0) {
        k1 *= c1; k1 = rotl(k1, 31); k1 *= c2; h1 ^= k1;
    }
    h1 ^= len;
    h2 ^= len;
    h1 += h2;
    h2 += h1;
    h1 = fmix(h1);
    h2 = fmix(h2);
    return h1 + h2;
}

// The game's 32-bit hash of a name (lower-cased JOAAT): outfit categories,
// persistent characters.
constexpr uint32_t joaat32(std::string_view text) noexcept
{
    uint32_t h = 0;
    for (char c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        h += static_cast<unsigned char>(c);
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

// Actor and model both matter. A VISE model swap can leave the actor hash
// set to Lucia, and her persistent character can be unavailable while playing.
inline constexpr uint32_t kLuciaPersChar = joaat32("player_lucia");
constexpr bool is_lucia_player(uint32_t actor, uint64_t model) noexcept
{
    return actor == kLuciaPersChar &&
           (model == model_hash64("player_story000_00") || model == model_hash64("player_lucia"));
}

struct Character {
    const char* name;      // menu label
    const char* model;     // ped model; nullptr: Lucia herself
    uint64_t hash;         // model_hash64(model), 0 for Lucia
    uint32_t outfit;       // their default outfit variation hash (+0x04 in g_PedCompositions / shape-dump outfits.tsv)
    uint32_t outfit_key;   // their default outfit key hash (+0x00 in g_PedCompositions, for BuildModelOutfitReq)
    const char* base;      // their [character_bases] entry and state-file section
    uint32_t required[4];  // default outfit item hashes: head, hair, top, bottoms
};

inline constexpr Character kCharacters[] = {
    {"Lucia", nullptr, 0, 0, 0, "", {}},
    // 31979dc0 / 8999e3bc: cs_vicki's default outfit (shorts, cropped tank, aviators, flip-flops).
    {"Vicki", "cs_vicki", model_hash64("cs_vicki"), 0x8999E3BCu, 0x31979DC0u, "vicki",
     {0xE76EE9CCu, 0x1E21FAA6u, 0x0505C0FBu, 0xC679FDE8u}},
    // 022cf4f6 / 181b1544: cs_mandy's default outfit (bikini top and bottoms, flip-flops, pendant).
    {"Mandy", "cs_mandy", model_hash64("cs_mandy"), 0x181B1544u, 0x022CF4F6u, "mandy",
     {0xDA41B1AEu, 0x4F8B73EBu, 0x662D9BF7u, 0x191C995Cu}},
};
inline constexpr int kCharacterCount = static_cast<int>(sizeof kCharacters / sizeof kCharacters[0]);

// The hashes in vise-menu's ped catalog (ped_catalog_data.hpp).
static_assert(kCharacters[1].hash == 0x63073D1EE4A0783AULL);
static_assert(kCharacters[2].hash == 0x95460BFDB3907738ULL);

// A restored collection can leave the last requested NPC key in the
// persistent outfit field. Never save it as a Lucia story override.
constexpr uint32_t lucia_outfit_id(uint32_t id)
{
    for (const auto& ch : kCharacters)
        if (id == ch.outfit_key || id == ch.outfit) return 0;
    return id;
}

// Outfit categories (the game's MetaPed categories: JOAAT of the plural
// name) that make up who someone is rather than what they wear. A look's
// items in these categories are its "identity": put back when the game (a
// wardrobe, a mission) dresses Lucia in her own again. Hands and feet are
// the bare-skin parts (names not known: the hashes come from the outfits).
inline constexpr uint32_t kIdentityCategories[] = {
    joaat32("heads"), joaat32("eyes"),        joaat32("eyecaps"),  joaat32("teeth"),
    joaat32("brows"), joaat32("lashes"),      joaat32("hair"),     joaat32("fingernails"),
    joaat32("toenails"), 0x3817131Du /* hands */, 0x44925BFDu /* feet */,
};
// The hashes shape-dump read from cs_mandy's outfit slots (outfits.tsv).
static_assert(kIdentityCategories[0] == 0x378AD10Cu && kIdentityCategories[1] == 0xEA24B45Eu);
static_assert(kIdentityCategories[2] == 0xF87BA513u && kIdentityCategories[3] == 0x96EDAE5Cu);
static_assert(kIdentityCategories[4] == 0x7C50AD43u && kIdentityCategories[5] == 0x83A664E7u);
static_assert(kIdentityCategories[6] == 0x864B03AEu && kIdentityCategories[7] == 0xB7F3ECA1u);
static_assert(kIdentityCategories[8] == 0xC9469A2Bu);

// An outfit collection entry: item hash (low 32 bits) and variant (high 32).
inline constexpr uint32_t pair_item(uint64_t pair) noexcept { return static_cast<uint32_t>(pair); }

inline constexpr bool is_identity_category(uint32_t category) noexcept
{
    for (uint32_t c : kIdentityCategories)
        if (c == category) return true;
    return false;
}

// How many of `want`'s items (by item hash) are in `have`.
inline std::size_t items_present(const std::vector<uint64_t>& want, const std::vector<uint64_t>& have)
{
    std::size_t n = 0;
    for (uint64_t w : want)
        for (uint64_t h : have)
            if (pair_item(w) == pair_item(h)) {
                ++n;
                break;
            }
    return n;
}

// An apply can report success after dropping a head or garment. Check
// the requested parts, even when loading a save already wearing this look.
inline bool has_default_look(const Character& ch, const std::vector<uint64_t>& worn)
{
    for (uint32_t item : ch.required) {
        bool found = false;
        for (uint64_t pair : worn)
            if (pair_item(pair) == item) {
                found = true;
                break;
            }
        if (!found) return false;
    }
    return true;
}

// Appends pairs from `src` whose item hash is not already in `dst`.
inline void merge_unique_pairs(std::vector<uint64_t>& dst, const std::vector<uint64_t>& src)
{
    for (uint64_t p : src) {
        if (pair_item(p) == 0) continue;
        bool seen = false;
        for (uint64_t d : dst) {
            if (pair_item(d) == pair_item(p)) {
                seen = true;
                break;
            }
        }
        if (!seen) dst.push_back(p);
    }
}

// Pairs as comma-separated 16-digit hex (the state file); bad tokens are skipped.
std::string format_pairs(const std::vector<uint64_t>& pairs);
std::vector<uint64_t> parse_pairs(std::string_view text);

// The [play] section of the state file.
struct PlayState {
    int as = 0;                          // kCharacters index the user last chose
    std::vector<uint64_t> lucia_look;    // Lucia's own outfit items, saved before she first changed
    uint32_t lucia_story_outfit = 0;     // her persistent character's outfit override, cleared meanwhile
    uint32_t lucia_preset_outfit = 0;    // her ped's preset outfit, cleared meanwhile
};
bool parse_play(std::string_view text, PlayState& out);
std::string format_play(const PlayState& s);

// Request states of a look change (the plugin's job, by ticket).
enum RequestState : int32_t { kUnknown = 0, kQueued = 1, kRunning = 2, kDone = 3, kFailed = 4 };

enum class Act { None, Become, Restore };

struct Step {
    Act act = Act::None;     // submit this request now (then call Switcher::submitted)
    int target = -1;         // the character it switches to / that the finished request switched to
    bool finished = false;   // a request ended this tick
    bool ok = false;         //   ...and the player is now `target`
    bool gave_up = false;    // a pick waited kGiveUp for a moment the player could be switched
    bool heal = false;       // Become the character already played: her face and hair slipped (see step)
};

// One request at a time. A pick waits until Left/Right presses pause, so
// scrolling Lucia -> Vicki -> Mandy changes once, to Mandy. A failed pick is
// not retried; the menu row goes back to who Lucia looks like.
struct Switcher {
    static constexpr double kSettle = 0.6;     // after the last pick
    static constexpr double kRetry = 1.0;      // the plugin could not start the change (busy)
    static constexpr double kTimeout = 30.0;   // a change that never ends
    static constexpr double kGiveUp = 15.0;    // Lucia could not be changed (not the player, dead, switching)
    static constexpr double kHealGap = 5.0;    // between two repairs of a slipped look

    int desired = -1;      // the latest pick not reached yet, -1 none
    double settle = 0.0;
    double blocked = 0.0;
    uint32_t ticket = 0;   // the running request, 0 none
    int target = -1;       // what it switches to
    double waited = 0.0;
    double heal_wait = 0.0;

    void pick(int index)
    {
        if (index < 0 || index >= kCharacterCount) return;
        desired = index;
        settle = kSettle;
        blocked = 0.0;
    }

    // The request for the last Step's act was submitted (ticket), or refused (0).
    void submitted(uint32_t t)
    {
        ticket = t;
        waited = 0.0;
        if (t == 0) {
            target = -1;
            if (desired >= 0) settle = kRetry;
        }
    }

    // The character the menu row should show.
    int shown(int actual) const
    {
        if (desired >= 0) return desired;
        if (ticket != 0 && target >= 0) return target;
        return actual >= 0 ? actual : 0;
    }

    bool busy() const { return ticket != 0 || desired >= 0; }

    // One tick. actual: who Lucia looks like now (the last change that
    // worked). can_switch: Lucia is the player, alive, and no game switch is
    // running. slipped: the game dressed her in her own face or hair again (a
    // wardrobe, a mission), so the look played needs putting back: Become
    // `actual` with heal set. state: the running change's RequestState.
    Step step(double dt, int actual, bool can_switch, bool slipped, int32_t state)
    {
        Step o;
        if (heal_wait > 0.0) heal_wait -= dt;
        if (ticket != 0) {
            waited += dt;
            if (state == kQueued || state == kRunning) {
                if (waited <= kTimeout) return o;
            }
            o.finished = true;
            o.target = target;
            o.ok = state == kDone && actual == target;
            if (!o.ok && desired == target) desired = -1;   // not retried
            ticket = 0;
            target = -1;
            return o;
        }
        if (desired >= 0) {
            if (settle > 0.0) {
                settle -= dt;
                if (settle > 0.0) return o;
            }
            if (desired == actual) {
                desired = -1;
                return o;
            }
            if (!can_switch) {
                blocked += dt;
                if (blocked > kGiveUp) {
                    o.gave_up = true;
                    o.target = desired;
                    desired = -1;
                }
                return o;
            }
            o.act = desired == 0 ? Act::Restore : Act::Become;
            o.target = desired;
            target = desired;
            return o;
        }
        if (slipped && actual > 0 && can_switch && heal_wait <= 0.0) {
            heal_wait = kHealGap;
            o.act = Act::Become;
            o.target = actual;
            o.heal = true;
            target = actual;
        }
        return o;
    }
};

}  // namespace ls::play
