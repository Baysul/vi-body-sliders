// Portable core of the lucia-shape plugin: presets.ini parsing, the value
// formula (must match tools/compose.py), and the plugin's own state file.
// No Windows or game code here; tests/ builds it natively on Linux.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ls {

inline constexpr std::size_t kMaxRegions = 12;    // regions the menu and plan handle (9 in use)
inline constexpr std::size_t kMaxControls = 96;   // controls one plan may write (body + bust + regions + a
                                                  // character base: ~60)

struct Weighted {
    uint32_t control = 0;
    double value = 0.0;   // weight (regions) or value (presets)
};

struct Region {
    std::string name;
    std::vector<Weighted> weights;   // file order, later duplicates replace earlier
    bool upper = false;              // from [upper_regions]: listed with the bust in the menu
};

struct Preset {
    std::string name;
    std::vector<Weighted> values;    // file order, later duplicates replace earlier
};

struct Settings {
    double scale_default = 1.0;
    double scale_min = 0.5;
    double scale_max = 2.5;
    double scale_step = 0.1;
    double bust_scale_max = 2.5;     // bust_scale's ceiling; scale_max when presets.ini does not set it
    double region_min = -0.5;
    double region_max = 0.5;
    double region_step = 0.05;
};

struct Config {
    Settings settings;
    std::vector<Region> regions;       // file order (compose.py iterates dict order)
    std::vector<Preset> presets;       // [presets]: lower body, file order
    std::vector<Preset> bust_presets;  // [bust_presets]: chosen independently; overrides [presets]
    // [character_bases]: the body a character played with "Play as" starts from,
    // in place of the game's values (Lucia has none: hers are the game's).
    std::vector<Preset> bases;
    std::vector<Weighted> limits;      // [limits]: control -> highest value ever written (0..1)
    // [bust_size]: the bust volume controls. bust_scale multiplies only these
    // (all bust preset controls when empty); their sum is capped at bust_budget
    // (none when negative) by scaling them down together.
    std::vector<uint32_t> bust_size_controls;
    double bust_budget = -1.0;
    std::vector<std::string> warnings;

    [[nodiscard]] double limit_of(uint32_t control) const noexcept;   // 1.0 when not listed

    [[nodiscard]] int find_preset(std::string_view name) const noexcept;
    [[nodiscard]] int find_bust_preset(std::string_view name) const noexcept;
    [[nodiscard]] int find_base(std::string_view name) const noexcept;   // -1 when absent
    [[nodiscard]] int find_region(std::string_view name) const noexcept;
};

// Parses presets.ini text the way tools/compose.py does: ';' starts a comment,
// sections are case-insensitive, keys are trimmed, the last duplicate wins.
// Lenient where compose.py would raise: a malformed token is skipped and a
// warning recorded. Control hashes are hex, case-insensitive, optional 0x.
// Returns false only when nothing usable was found (no [presets] entries).
bool parse_config(std::string_view text, Config& out);

// User-facing state (persisted in lucia-shape-state.ini).
struct State {
    bool enabled = true;
    std::string preset;              // empty = first preset in the file
    double scale = 1.0;
    std::string bust_preset;         // empty = first bust preset in the file
    double bust_scale = 1.0;
    // Region amounts by region name; names not in the config are kept so a
    // temporarily missing region does not lose its value.
    std::vector<std::pair<std::string, double>> amounts;
    std::string presets_path;        // optional override

    [[nodiscard]] double amount(std::string_view region) const noexcept;
    void set_amount(std::string_view region, double v);
};

// `who` names a character's own sections ("[state.vicki]", "[amounts.vicki]");
// empty: Lucia's, "[state]" and "[amounts]" (the original format).
bool parse_state(std::string_view text, State& out, std::string_view who = {});
std::string format_state(const State& s, std::string_view who = {});


// One control the plan writes. Final value for a game value g:
//   v = has_preset ? preset_scaled : has_base ? base_value : g;
//   for r in regions: v += terms[r];  clamp 0..1
// terms are amount[r] * weight[r][c] (0 when the region lacks c), kept per
// region so the summation order is exactly compose.py's.
struct PlanEntry {
    uint32_t control = 0;
    bool has_preset = false;
    double preset_scaled = 0.0;
    bool has_base = false;           // the played character's [character_bases] body lists it
    double base_value = 0.0;
    double terms[kMaxRegions] = {};
    double limit = 1.0;              // [limits] cap; final value is clamped to 0..limit
    bool budgeted = false;           // one of the [bust_size] controls
};

struct Plan {
    PlanEntry entries[kMaxControls];
    std::size_t count = 0;
    std::size_t region_count = 0;
    bool truncated = false;          // more than kMaxControls controls were asked for
    double budget = -1.0;            // [bust_size] budget over the budgeted entries (none when negative)

    // Every entry's final value, given each entry's game value (game[i], i < count):
    // preset or game value plus region terms, floored at 0; the budgeted entries
    // scaled down together if they sum above the budget; then clamped to 0..limit.
    // Entries with skip[i] set (controls the game does not have) are left out of
    // the budget sum; skip may be null.
    void finals(const double* game, double* out, const bool* skip = nullptr) const noexcept;
    // One entry without the budget (only meaningful when it is not budgeted).
    [[nodiscard]] double final_value(std::size_t i, double game_value) const noexcept;
    [[nodiscard]] int find(uint32_t control) const noexcept;
};

// Builds the plan for preset index `preset` (−1 = no preset overrides) with the
// lower-body `scale`, bust preset index `bust` (−1 = none) with `bust_scale`
// (a control both list takes the bust preset's value), and the region amounts
// in config region order, on top of character base `base` (cfg.bases index,
// −1 = the game's values). Entries are sorted by control hash.
void build_plan(const Config& cfg, int preset, double scale, int bust, double bust_scale, const double* amounts,
                std::size_t amount_count, Plan& out, int base = -1);
// The same without a bust preset.
void build_plan(const Config& cfg, int preset, double scale, const double* amounts,
                std::size_t amount_count, Plan& out);

// Clamps and snaps a stepped value to 4 decimals so repeated +/- steps do not drift.
double step_value(double v, double step, int steps, double lo, double hi) noexcept;
double clamp(double v, double lo, double hi) noexcept;

// Small helpers shared with the plugin.
std::string_view trim(std::string_view s) noexcept;
bool parse_hex_u32(std::string_view s, uint32_t& out) noexcept;
bool parse_double(std::string_view s, double& out) noexcept;

}  // namespace ls
