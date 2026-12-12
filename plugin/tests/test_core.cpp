// Native (Linux) tests for the portable core: presets.ini parsing, the value
// formula against tools/compose.py vectors, and the state file.
//   test_core <presets.ini> <vectors.txt>
#include "../src/play_as.hpp"
#include "../src/shape_core.hpp"
#include "../src/sig_match.hpp"
#include "../src/key_map.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <utility>

namespace {

int g_fail = 0;
int g_pass = 0;

#define CHECK(cond)                                                                  \
    do {                                                                             \
        if (cond) {                                                                  \
            ++g_pass;                                                                \
        } else {                                                                     \
            ++g_fail;                                                                \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);     \
        }                                                                            \
    } while (0)

std::string read_file(const char* path)
{
    std::ifstream f(path, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// tools/compose.py's stand-in for "the game's value" of unlisted controls.
const std::map<uint32_t, double> kLuciaGameValues = {
    {0x0978bf99u, 0.25}, {0x2267feebu, 0.1}, {0x525a6395u, 0.3}, {0xb65f7951u, 0.3}, {0xefc858c0u, 0.1},
};

std::string compose(const ls::Config& cfg, const std::string& args_line)
{
    std::istringstream in(args_line);
    std::string preset_name;
    in >> preset_name;
    double scale = cfg.settings.scale_default;
    double bust_scale = cfg.settings.scale_default;
    int bust = -1;
    int base = -1;
    double amounts[ls::kMaxRegions] = {};
    std::string tok;
    while (in >> tok) {
        const auto eq = tok.find('=');
        const std::string k = tok.substr(0, eq);
        const std::string val = tok.substr(eq + 1);
        double v = 0;
        ls::parse_double(val, v);
        if (k == "scale") {
            scale = v;
        } else if (k == "bust_scale") {
            bust_scale = v;
        } else if (k == "bust_preset") {
            bust = cfg.find_bust_preset(val);
            if (bust < 0) return "<no bust preset " + val + ">";
        } else if (k == "character") {
            base = cfg.find_base(val);
            if (base < 0) return "<no character base " + val + ">";
        } else {
            const int r = cfg.find_region(k);
            if (r >= 0) amounts[r] = v;
        }
    }
    const int p = cfg.find_preset(preset_name);
    if (p < 0) return "<no preset " + preset_name + ">";
    ls::Plan plan;
    ls::build_plan(cfg, p, scale, bust, bust_scale, amounts, ls::kMaxRegions, plan, base);
    double game[ls::kMaxControls] = {};
    double finals[ls::kMaxControls] = {};
    for (std::size_t i = 0; i < plan.count; ++i) {
        const auto it = kLuciaGameValues.find(plan.entries[i].control);
        game[i] = it == kLuciaGameValues.end() ? 0.0 : it->second;
    }
    plan.finals(game, finals);
    std::string out = preset_name + ":";
    char buf[64];
    for (std::size_t i = 0; i < plan.count; ++i) {
        std::snprintf(buf, sizeof buf, "%s%08x=%.4g", i ? "," : "", plan.entries[i].control, finals[i]);
        out += buf;
    }
    return out;
}

void test_vectors(const char* ini_path, const char* vec_path)
{
    ls::Config cfg;
    CHECK(ls::parse_config(read_file(ini_path), cfg));
    for (const auto& w : cfg.warnings) std::fprintf(stderr, "presets.ini warning: %s\n", w.c_str());
    CHECK(cfg.warnings.empty());
    CHECK(cfg.regions.size() == 9);   // butt hips thighs calves breasts cleavage waist belly torso
    CHECK(cfg.find_bust_preset("vicki") > 0 && cfg.find_bust_preset("mandy") > 0);
    CHECK(cfg.presets.size() >= 5);
    CHECK(cfg.find_preset("base") == 0);
    CHECK(cfg.presets[0].values.empty());
    CHECK(cfg.bust_presets.size() >= 5);
    CHECK(cfg.find_bust_preset("base") == 0);
    CHECK(cfg.bust_presets[0].values.empty());
    CHECK(cfg.find_bust_preset("BIG") == cfg.find_bust_preset("big"));   // case-insensitive fallback
    // [bust_size]: bust_scale multiplies only the volume controls; their sum is budgeted.
    // [limits] caps only controls that pushed skin through a dress at 1.0, below
    // where any preset puts them at its own size (0.8 at most).
    CHECK(cfg.limits.size() == 2);
    for (const auto& l : cfg.limits) {
        CHECK(l.value >= 0.8 && l.value < 1.0);
        for (const auto* list : {&cfg.presets, &cfg.bust_presets})
            for (const auto& p : *list)
                for (const auto& w : p.values)
                    if (w.control == l.control) CHECK(w.value <= l.value);
    }
    CHECK(cfg.settings.bust_scale_max < cfg.settings.scale_max);
    CHECK(cfg.bust_size_controls.size() == 3 && cfg.bust_budget > 0.0);
    {
        auto sum_size = [&](const ls::Plan& plan, const double* finals) {
            double t = 0.0;
            for (std::size_t i = 0; i < plan.count; ++i)
                if (plan.entries[i].budgeted) t += finals[i];
            return t;
        };
        double amounts[ls::kMaxRegions] = {};
        for (std::size_t r = 0; r < cfg.regions.size(); ++r) amounts[r] = cfg.settings.region_max;
        double game[ls::kMaxControls], finals[ls::kMaxControls];
        for (double& v : game) v = 1.0;
        // The worst case the menu allows stays within the budget, and keeps 'max''s proportions.
        ls::Plan plan;
        ls::build_plan(cfg, cfg.find_preset("max"), cfg.settings.scale_max, cfg.find_bust_preset("max"),
                       cfg.settings.scale_max, amounts, ls::kMaxRegions, plan);
        plan.finals(game, finals);
        CHECK(sum_size(plan, finals) <= cfg.bust_budget + 1e-9);
        // A dancer bust (sum <= 1.0) is applied unchanged at 1.0x.
        double none[ls::kMaxRegions] = {};
        ls::build_plan(cfg, 0, 1.0, cfg.find_bust_preset("dancer_lifted"), 1.0, none, ls::kMaxRegions, plan);
        for (double& v : game) v = 0.0;
        plan.finals(game, finals);
        const int i8a = plan.find(0x8a7d0c78u);
        CHECK(i8a >= 0 && std::fabs(finals[i8a] - 0.7) < 1e-12);
        // bust_scale leaves shape and torso controls alone (vicki's cinched waist 9ffec641 = 0.4).
        ls::build_plan(cfg, 0, 1.0, cfg.find_bust_preset("vicki"), 2.5, none, ls::kMaxRegions, plan);
        plan.finals(game, finals);
        const int iw = plan.find(0x9ffec641u);
        CHECK(iw >= 0 && std::fabs(finals[iw] - 0.4) < 1e-12);
    }
    // [character_bases]: Vicki's and Mandy's own bodies, which replace the game's
    // values for Lucia (0 where only Lucia's base record sets a control).
    {
        CHECK(cfg.bases.size() == 2 && cfg.find_base("vicki") == 0 && cfg.find_base("Mandy") == 1);
        CHECK(cfg.find_base("lucia") == -1);
        const int m = cfg.find_base("mandy");
        double none[ls::kMaxRegions] = {};
        double game[ls::kMaxControls], finals[ls::kMaxControls];
        for (double& v : game) v = 0.9;   // whatever the game had: Lucia's own values
        ls::Plan plan;
        ls::build_plan(cfg, 0, 2.0, 0, 2.0, none, ls::kMaxRegions, plan, m);   // 'base' presets: her own body
        plan.finals(game, finals);
        for (const auto& w : cfg.bases[m].values) {
            const int i = plan.find(w.control);
            CHECK(i >= 0 && plan.entries[i].has_base && std::fabs(finals[i] - w.value) < 1e-12);
        }
        for (uint32_t c : {0x0978bf99u, 0x2267feebu, 0x525a6395u, 0xb65f7951u, 0xefc858c0u})
            CHECK(plan.find(c) >= 0);   // every control of Lucia's base is set for her
        // A preset still wins over her base, regions add on top.
        double amounts[ls::kMaxRegions] = {};
        amounts[cfg.find_region("butt")] = 0.1;
        ls::build_plan(cfg, cfg.find_preset("dancer_full"), 1.0, 0, 1.0, amounts, ls::kMaxRegions, plan, m);
        plan.finals(game, finals);
        const int ib = plan.find(0xb65f7951u), ie = plan.find(0x083e8443u);
        CHECK(ib >= 0 && std::fabs(finals[ib] - 0.7) < 1e-12);   // dancer_full 0.6 + butt 0.1
        CHECK(ie >= 0 && std::fabs(finals[ie] - 0.2) < 1e-12);   // her own back muscle (only her base lists it)
        // Without a character, nothing changes from before.
        ls::build_plan(cfg, 0, 1.0, 0, 1.0, none, ls::kMaxRegions, plan);
        for (std::size_t i = 0; i < plan.count; ++i) CHECK(!plan.entries[i].has_base);
    }
    // Region groups come from the file, not from guessing: 5 lower-body, 4 upper.
    {
        int upper = 0;
        for (const auto& r : cfg.regions) upper += r.upper ? 1 : 0;
        CHECK(upper == 4);
        CHECK(cfg.find_region("belly") >= 0 && !cfg.regions[cfg.find_region("belly")].upper);
        CHECK(cfg.find_region("waist") >= 0 && cfg.regions[cfg.find_region("waist")].upper);
    }

    std::ifstream vf(vec_path);
    std::string line;
    int n = 0;
    while (std::getline(vf, line)) {
        const auto bar = line.find(" | ");
        if (bar == std::string::npos) continue;
        const std::string args = line.substr(0, bar);
        const std::string want = line.substr(bar + 3);
        const std::string got = compose(cfg, args);
        if (got != want) {
            std::fprintf(stderr, "vector mismatch for '%s'\n  want %s\n  got  %s\n", args.c_str(), want.c_str(), got.c_str());
        }
        CHECK(got == want);
        ++n;
    }
    std::printf("compose.py vectors checked: %d\n", n);
    CHECK(n >= 50);
}

void test_lenient_parse()
{
    const char* text =
        "; header comment\n"
        "  [Settings]  \n"
        "scale_default = 1.2 ; trailing comment\n"
        "scale_step=0.25\n"
        "region_min = -0.4\n"
        "bogus = 7\n"
        "scale_max = abc\n"
        "[REGIONS]\n"
        "Butt = B65F7951 : 1 , 0x5a502ae2:0.5,, 1d70bfc2:-1, zz:1, 123:1:2\n"
        "hips = 0978bf99:1\n"
        "hips = 0978bf99:2, 6c83d62b:1   ; duplicate key: last wins\n"
        "[presets]\n"
        "base =\n"
        "\tcurvy = b65f7951=0.5, B65F7951=0.6, 2267FEEB = 0.25 , bad, 525a6395==1\n"
        "no_equals_line\n"
        "[presets]\n"
        "late = efc858c0=1\n";
    ls::Config cfg;
    CHECK(ls::parse_config(text, cfg));
    CHECK(std::fabs(cfg.settings.scale_default - 1.2) < 1e-12);
    CHECK(std::fabs(cfg.settings.scale_step - 0.25) < 1e-12);
    CHECK(std::fabs(cfg.settings.region_min + 0.4) < 1e-12);
    CHECK(cfg.settings.scale_max == 2.5);   // bad value keeps the default
    CHECK(cfg.settings.bust_scale_max == 2.5);   // not set: follows scale_max
    {
        ls::Config b;
        CHECK(ls::parse_config("[settings]\nscale_max = 3\nbust_scale_max = 2.25\n[presets]\np =\n", b));
        CHECK(b.settings.bust_scale_max == 2.25 && b.warnings.empty());
        CHECK(ls::parse_config("[settings]\nscale_max = 2\nbust_scale_max = 9\n[presets]\np =\n", b));
        CHECK(b.settings.bust_scale_max == 2.0);   // never above scale_max
    }
    CHECK(cfg.regions.size() == 2);
    CHECK(cfg.regions[0].name == "Butt");
    CHECK(cfg.regions[0].weights.size() == 3);
    CHECK(cfg.regions[0].weights[0].control == 0xb65f7951u);
    CHECK(cfg.regions[0].weights[1].control == 0x5a502ae2u && cfg.regions[0].weights[1].value == 0.5);
    CHECK(cfg.regions[0].weights[2].value == -1.0);
    CHECK(cfg.regions[1].name == "hips");
    CHECK(cfg.regions[1].weights.size() == 2 && cfg.regions[1].weights[0].value == 2.0);
    CHECK(cfg.presets.size() == 3);
    CHECK(cfg.presets[1].name == "curvy");
    CHECK(cfg.presets[1].values.size() == 2);
    CHECK(cfg.presets[1].values[0].control == 0xb65f7951u && cfg.presets[1].values[0].value == 0.6);
    CHECK(cfg.presets[2].name == "late");
    CHECK(cfg.find_preset("CURVY") == 1);
    CHECK(cfg.warnings.size() >= 5);   // bogus key, bad number, zz, 123:1:2, bad, 525a6395==1

    // Formula on the parsed config: base preset + region amounts keep the
    // game's value for unlisted controls and add weighted amounts.
    double amounts[ls::kMaxRegions] = {0.1, -0.05};
    ls::Plan plan;
    ls::build_plan(cfg, 0, 1.0, amounts, 2, plan);
    CHECK(plan.count == 5);   // b65f7951 5a502ae2 1d70bfc2 0978bf99 6c83d62b
    const int i = plan.find(0x0978bf99u);
    CHECK(i >= 0 && std::fabs(plan.final_value(i, 0.25) - (0.25 - 0.1)) < 1e-12);
    const int j = plan.find(0x1d70bfc2u);
    CHECK(j >= 0 && plan.final_value(j, 0.05) == 0.0);   // 0.05 - 0.1 clamps to 0
    ls::build_plan(cfg, 1, 2.0, amounts, 2, plan);
    const int k = plan.find(0xb65f7951u);
    CHECK(k >= 0 && plan.final_value(k, 0.3) == 1.0);    // 0.6*2 + 0.1 clamps to 1
    const int m = plan.find(0x2267feebu);
    CHECK(m >= 0 && std::fabs(plan.final_value(m, 0.9) - 0.5) < 1e-12);   // preset wins over game value
}

void test_empty_and_garbage()
{
    ls::Config cfg;
    CHECK(!ls::parse_config("", cfg));
    CHECK(!ls::parse_config("[presets]\n; nothing\n", cfg));
    CHECK(!ls::parse_config("\xff\xfe garbage = [[[\n", cfg));
    ls::Plan plan;
    ls::build_plan(cfg, 5, 1.0, nullptr, 0, plan);   // out-of-range preset, no regions
    CHECK(plan.count == 0);
}

void test_plan_capacity()
{
    std::string text = "[presets]\nhuge = ";
    char buf[32];
    for (int i = 0; i < 100; ++i) {
        std::snprintf(buf, sizeof buf, "%s%08x=0.5", i ? "," : "", 0x10000000 + i);
        text += buf;
    }
    text += "\n";
    ls::Config cfg;
    CHECK(ls::parse_config(text, cfg));
    ls::Plan plan;
    ls::build_plan(cfg, 0, 1.0, nullptr, 0, plan);
    CHECK(plan.count == ls::kMaxControls);
    CHECK(plan.truncated);
}

void test_numbers()
{
    uint32_t h = 0;
    CHECK(ls::parse_hex_u32("0x0978BF99", h) && h == 0x0978bf99u);
    CHECK(ls::parse_hex_u32(" efc858c0 ", h) && h == 0xefc858c0u);
    CHECK(!ls::parse_hex_u32("123456789", h));
    CHECK(!ls::parse_hex_u32("12g4", h));
    CHECK(!ls::parse_hex_u32("", h));
    double d = 0;
    CHECK(ls::parse_double("+0.5", d) && d == 0.5);
    CHECK(ls::parse_double(" -1 ", d) && d == -1.0);
    CHECK(ls::parse_double("1e-2", d) && d == 0.01);
    CHECK(!ls::parse_double("--1", d));
    CHECK(!ls::parse_double("0.5x", d));
    CHECK(!ls::parse_double("", d));

    // Stepping 0.1 ten times lands exactly on 2.0 and clamps at the ends.
    double s = 1.0;
    for (int i = 0; i < 10; ++i) s = ls::step_value(s, 0.1, 1, 0.5, 2.5);
    CHECK(s == 2.0);
    for (int i = 0; i < 20; ++i) s = ls::step_value(s, 0.1, 1, 0.5, 2.5);
    CHECK(s == 2.5);
    double a = 0.0;
    for (int i = 0; i < 3; ++i) a = ls::step_value(a, 0.05, -1, -0.5, 0.5);
    CHECK(a == -0.15);
    CHECK(ls::clamp(-0.0, 0.0, 1.0) == 0.0);
    CHECK(ls::clamp(1.5, 0.0, 1.0) == 1.0);
}

void test_state_roundtrip()
{
    ls::State s;
    s.enabled = false;
    s.preset = "dancer_bubble";
    s.scale = 1.7;
    s.set_amount("butt", 0.15);
    s.set_amount("hips", -0.05);
    s.bust_preset = "dancer_round";
    s.bust_scale = 1.3;
    s.set_amount("breasts", 0.2);
    s.presets_path = "Z:\\home\\me\\presets.ini";
    const std::string text = ls::format_state(s);
    ls::State t;
    CHECK(ls::parse_state(text, t));
    CHECK(!t.enabled);
    CHECK(t.preset == "dancer_bubble");
    CHECK(std::fabs(t.scale - 1.7) < 1e-9);
    CHECK(t.bust_preset == "dancer_round");
    CHECK(std::fabs(t.bust_scale - 1.3) < 1e-9);
    CHECK(std::fabs(t.amount("breasts") - 0.2) < 1e-9);
    CHECK(std::fabs(t.amount("butt") - 0.15) < 1e-9);
    CHECK(std::fabs(t.amount("hips") + 0.05) < 1e-9);
    CHECK(t.amount("calves") == 0.0);
    CHECK(t.presets_path == s.presets_path);

    // Play as: each character's own sections in the same file, and [play].
    ls::State v;
    v.preset = "dancer_full";
    v.bust_preset = "vicki";
    v.bust_scale = 0.8;
    v.set_amount("waist", -0.1);
    ls::play::PlayState ps;
    ps.as = 2;
    ps.lucia_look = {0x0000000012345678ULL, 0xA1B2C3D4E5F60718ULL};
    ps.lucia_story_outfit = 0xDEADBEEFu;
    const std::string all = text + ls::format_state(v, "vicki") + ls::play::format_play(ps);
    ls::State lucia, vicki, mandy;
    CHECK(ls::parse_state(all, lucia) && lucia.preset == "dancer_bubble" && !lucia.enabled);
    CHECK(lucia.amount("waist") == 0.0);   // Vicki's adjustments stay hers
    CHECK(ls::parse_state(all, vicki, "vicki") && vicki.preset == "dancer_full" && vicki.bust_preset == "vicki");
    CHECK(std::fabs(vicki.bust_scale - 0.8) < 1e-9 && std::fabs(vicki.amount("waist") + 0.1) < 1e-9);
    CHECK(vicki.amount("butt") == 0.0 && vicki.presets_path.empty());
    CHECK(!ls::parse_state(all, mandy, "mandy") && mandy.preset.empty());   // never saved: her defaults
    ls::play::PlayState back;
    CHECK(ls::play::parse_play(all, back));
    CHECK(back.as == 2 && back.lucia_look == ps.lucia_look && back.lucia_story_outfit == 0xDEADBEEFu);
    CHECK(back.lucia_preset_outfit == 0);
    ls::play::PlayState none;
    CHECK(!ls::play::parse_play(text, none) && none.as == 0 && none.lucia_look.empty());   // older files
    CHECK(ls::play::parse_play("[PLAY]\nas = mandy\n", none) && none.as == 2);
    ls::play::PlayState jason;
    CHECK(!ls::play::parse_play("[play]\nas = jason\n", jason) && jason.as == 0);   // not a character: ignored

    ls::State u;
    CHECK(!ls::parse_state("garbage\n[state]\nscale = x\n", u));
    CHECK(u.enabled && u.scale == 1.0 && u.preset.empty());
    CHECK(u.bust_preset.empty() && u.bust_scale == 1.0);   // old state files have no bust keys
    CHECK(ls::parse_state("[STATE]\nenabled = off\n", u));
    CHECK(!u.enabled);
}

}  // namespace

// larp rewrites `mov rax, gs:[0x58]` as `call thunk; nop4` when it maps the
// title; the TryGetFloat signature must still match (it was rejected in game).
void test_sig_match()
{
    // TryGetFloat (RVA 04EFD710) as in game_scarlett_master.exe 1.0.2.1.
    static const uint8_t exp[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55,
                                  0x53, 0x48, 0x83, 0xEC, 0x28, 0x4C, 0x8B, 0x71, 0x18, 0x65, 0x48,
                                  0x8B, 0x04, 0x25, 0x58, 0x00, 0x00, 0x00, 0x4C, 0x89, 0xC7};
    const std::size_t n = sizeof exp;
    uint8_t mem[sizeof exp];

    std::memcpy(mem, exp, n);  // untouched image
    CHECK(ls::sig_match(mem, exp, n));

    std::memcpy(mem, exp, n);  // larp's rewrite: E8 rel32 0F 1F 40 00 at +20
    const uint8_t call[9] = {0xE8, 0x12, 0x34, 0x56, 0x78, 0x0F, 0x1F, 0x40, 0x00};
    std::memcpy(mem + 20, call, 9);
    CHECK(ls::sig_match(mem, exp, n));
    // Truncated signature ending mid-load (the original 24-byte one) also matches.
    CHECK(ls::sig_match(mem, exp, 24));

    mem[30] ^= 0xFF;  // a real difference after the rewritten load
    CHECK(!ls::sig_match(mem, exp, n));

    std::memcpy(mem, exp, n);
    std::memcpy(mem + 20, call, 9);
    mem[26] = 0x90;  // call without the nop4 is not larp's rewrite
    CHECK(!ls::sig_match(mem, exp, n));

    std::memcpy(mem, exp, n);
    mem[3] = 0x00;  // difference outside any TLS load
    CHECK(!ls::sig_match(mem, exp, n));

    // A lone 0x65 byte that does not start a gs:[0x58] load must match exactly.
    static const uint8_t other[] = {0x65, 0x48, 0x8B, 0x0C, 0x25, 0x30, 0x00, 0x00, 0x00};
    uint8_t m2[sizeof other];
    std::memcpy(m2, other, sizeof other);
    CHECK(ls::sig_match(m2, other, sizeof other));
    m2[0] = 0xE8;
    CHECK(!ls::sig_match(m2, other, sizeof other));
}

// Body and bust presets that list the same control: the bust preset wins (compose.py order),
// with bust_scale applied only to [bust_size] controls; the budget scales its controls together.
void test_overlap_and_budget()
{
    ls::Config cfg;
    CHECK(ls::parse_config(
        "[regions]\nr = 00000001:1\n"
        "[presets]\nbody = 00000001=0.2, 00000002=0.3, 00000003=0.4\n"
        "[bust_presets]\nbust = 00000002=0.6, 00000003=0.5, 00000009=0.25\n"
        "[bust_size]\ncontrols = 00000002, 0x3\nbudget = 0.8\n", cfg));
    CHECK(cfg.warnings.empty());
    double amounts[ls::kMaxRegions] = {};
    ls::Plan plan;
    ls::build_plan(cfg, 0, 1.0, 0, 2.0, amounts, ls::kMaxRegions, plan);
    double game[ls::kMaxControls] = {}, finals[ls::kMaxControls] = {};
    plan.finals(game, finals);
    const int c1 = plan.find(1), c2 = plan.find(2), c3 = plan.find(3), c9 = plan.find(9);
    CHECK(c1 >= 0 && std::fabs(finals[c1] - 0.2) < 1e-12);    // body only
    CHECK(c9 >= 0 && std::fabs(finals[c9] - 0.25) < 1e-12);   // bust, not a size control: unscaled
    // bust wins over body and is scaled by 2: 1.2 and 1.0, sum 2.2 > 0.8 -> x(0.8/2.2), then clamp
    CHECK(c2 >= 0 && std::fabs(finals[c2] - 1.2 * 0.8 / 2.2) < 1e-12);
    CHECK(c3 >= 0 && std::fabs(finals[c3] - 1.0 * 0.8 / 2.2) < 1e-12);
    // A size control the game lacks (skipped) takes no budget: c3 alone is 1.0 > 0.8, so it becomes 0.8.
    bool skip[ls::kMaxControls] = {};
    skip[c2] = true;
    plan.finals(game, finals, skip);
    CHECK(std::fabs(finals[c3] - 0.8) < 1e-12);
    // With both skipped nothing is scaled; c2 still gets its (clamped) value, it is just never written.
    skip[c3] = true;
    plan.finals(game, finals, skip);
    CHECK(std::fabs(finals[c3] - 1.0) < 1e-12 && std::fabs(finals[c2] - 1.0) < 1e-12);
    // Without [bust_size], bust_scale multiplies every bust preset control and nothing is budgeted.
    ls::Config cfg2;
    CHECK(ls::parse_config("[presets]\nbody = 00000001=0.2\n[bust_presets]\nbust = 00000009=0.25\n", cfg2));
    ls::build_plan(cfg2, 0, 1.0, 0, 2.0, amounts, ls::kMaxRegions, plan);
    plan.finals(game, finals);
    CHECK(std::fabs(finals[plan.find(9)] - 0.5) < 1e-12);
    // Bad values are skipped with a warning, never applied.
    ls::Config cfg3;
    CHECK(ls::parse_config("[presets]\np = 00000001=nan, 00000002=0.5\n[regions]\nr = 00000003:inf\n"
                           "[bust_size]\nbudget = -1\nfoo = 1\n", cfg3));
    CHECK(cfg3.presets[0].values.size() == 1 && cfg3.regions[0].weights.empty() && cfg3.bust_budget < 0.0);
    CHECK(cfg3.warnings.size() == 4);
}

// The value store keys are not the game-data control hashes: Lucia's base
// record 63C708E9 as read from live memory (1.0.2.1) must map exactly.
void test_key_map()
{
    struct Pair { uint32_t control; uint64_t key; };
    static const Pair lucia[] = {
        {0xEFC858C0u, 0x833288FB3CE443F0ull}, {0xB65F7951u, 0x833288FB7D605FDCull},
        {0x0978BF99u, 0x833288FB15D0A4A8ull}, {0x525A6395u, 0x833288FB8AB16CDEull},
        {0x2267FEEBu, 0x833288FB1342F586ull},
    };
    for (const Pair& p : lucia) {
        uint64_t k = 0;
        CHECK(ls::shape_key(p.control, k) && k == p.key);
    }
    uint64_t k = 0;
    CHECK(!ls::shape_key(0x596B89F1u, k));   // not seen in memory yet: must be skipped, not guessed
    CHECK(!ls::shape_key(0x00000000u, k));
    CHECK(!ls::shape_key(0xFFFFFFFFu, k));
    const std::size_t n = sizeof(ls::kKeyMap) / sizeof(ls::kKeyMap[0]);
    bool sorted = true;
    for (std::size_t i = 1; i < n; ++i) sorted = sorted && ls::kKeyMap[i - 1].control < ls::kKeyMap[i].control;
    CHECK(sorted);   // binary search needs strictly increasing controls
    for (std::size_t i = 0; i < n; ++i) {   // every entry is found by the search
        uint64_t kk = 0;
        CHECK(ls::shape_key(ls::kKeyMap[i].control, kk) && (kk & 0xFFFFFFFFu) == ls::kKeyMap[i].low);
    }
}

// "Play as": model hashes and the request state machine (play_as.hpp).
void test_play_as()
{
    using namespace ls::play;
    // Model hashes, against vise-menu's ped catalog and tail lengths 0..16+.
    CHECK(model_hash64("cs_vicki") == 0x63073D1EE4A0783AULL);
    CHECK(model_hash64("CS_Mandy") == 0x95460BFDB3907738ULL);           // case-insensitive
    CHECK(model_hash64("player_story000_00") == 0x6B13B6B43F959856ULL);  // one block + 2-byte tail
    CHECK(kCharacters[0].hash == 0 && kCharacters[0].model == nullptr && kCharacters[0].outfit == 0 &&
          kCharacters[0].outfit_key == 0);
    CHECK(kCharacters[2].outfit == 0x181B1544u && kCharacters[2].outfit_key == 0x022CF4F6u &&
          std::string(kCharacters[2].base) == "mandy");
    CHECK(kCharacters[1].outfit == 0x8999E3BCu && kCharacters[1].outfit_key == 0x31979DC0u &&
          std::string(kCharacters[1].base) == "vicki");
    CHECK(joaat32("player_lucia") == 0xD058819Fu && joaat32("Hair") == 0x864B03AEu);
    CHECK(is_identity_category(0x378AD10Cu) && is_identity_category(0x864B03AEu) &&
          is_identity_category(0x3817131Du) && is_identity_category(0x44925BFDu));
    CHECK(!is_identity_category(0u) && !is_identity_category(joaat32("shirts")) &&
          !is_identity_category(joaat32("pants")));

    // Outfit item pairs: the state file's format, matching by item hash, set equality, and merging.
    const std::vector<uint64_t> pairs = {0x00000000AABBCCDDULL, 0x1122334455667788ULL};
    CHECK(format_pairs(pairs) == "00000000aabbccdd,1122334455667788");
    CHECK(parse_pairs(" 00000000aabbccdd , 0x1122334455667788,junk,,0000000500000000,123") == pairs);
    CHECK(parse_pairs("").empty());
    CHECK(items_present(pairs, {0x9999999955667788ULL}) == 1);   // same item, another variant
    CHECK(items_present(pairs, {}) == 0 && items_present({}, pairs) == 0);
    // Live 1.0.2.1: Lucia is controllable even when the PersChar lookup fails.
    CHECK(is_lucia_player(0xD058819Fu, 0x6B13B6B43F959856ULL));
    CHECK(is_lucia_player(0xD058819Fu, 0xA6B910D64A400959ULL));
    CHECK(!is_lucia_player(joaat32("player_jason"), 0x6B13B6B43F959856ULL));
    CHECK(!is_lucia_player(0, 0x6B13B6B43F959856ULL));
    CHECK(!is_lucia_player(kLuciaPersChar, 0));
    CHECK(!is_lucia_player(kLuciaPersChar, kCharacters[2].hash)); // VISE model swap
    CHECK(lucia_outfit_id(0x022CF4F6u) == 0);
    CHECK(lucia_outfit_id(0x31979DC0u) == 0);
    CHECK(lucia_outfit_id(0xDEADBEEFu) == 0xDEADBEEFu);
    PlayState stale;
    CHECK(parse_play("[play]\nas = Mandy\nlucia_story_outfit = 022cf4f6\n", stale) &&
          stale.as == 2 && stale.lucia_story_outfit == 0);
    // Replaying a copied NPC collection can lose the head and clothes even
    // though apply succeeds. A second direct request may be identical.
    const std::vector<uint64_t> mandy = {0x44e21c90191c995cULL, 0x44e21c90da41b1aeULL,
                                         0x44e21c90662d9bf7ULL, 0x44e21c904f8b73ebULL};
    const std::vector<uint64_t> vicki = {0x44e21c90c679fde8ULL, 0x44e21c90e76ee9ccULL,
                                         0x44e21c900505c0fbULL, 0x44e21c901e21faa6ULL};
    CHECK(has_default_look(kCharacters[1], vicki));
    CHECK(has_default_look(kCharacters[2], mandy));
    CHECK(!has_default_look(kCharacters[1], mandy));
    CHECK(!has_default_look(kCharacters[2], vicki));
    for (size_t i = 0; i < mandy.size(); ++i) {
        auto partial = mandy;
        partial[i] = vicki[i];
        CHECK(!has_default_look(kCharacters[2], partial));
    }
    {
        std::vector<uint64_t> merged = {0x00000000AABBCCDDULL};
        merge_unique_pairs(merged, {0x99999999AABBCCDDULL, 0x1122334455667788ULL, 0x1234567800000000ULL});
        CHECK(merged.size() == 2 && merged[0] == 0x00000000AABBCCDDULL && merged[1] == 0x1122334455667788ULL);
    }

    const double dt = 1.0 / 60.0;
    // Ticks for `secs`; a request it submits (ticket 77) reads as `st` (running by default).
    auto run = [&](Switcher& w, double secs, int actual, bool can = true, bool slipped = false, int32_t st = kRunning) {
        Step last;
        int acts = 0;
        for (double t = 0; t < secs; t += dt) {
            Step o = w.step(dt, actual, can, slipped, w.ticket ? st : kUnknown);
            if (o.act != Act::None) {
                ++acts;
                last = o;
                w.submitted(77);
            }
            if (o.finished || o.gave_up) last = o;
        }
        return std::make_pair(acts, last);
    };

    {   // pick Vicki: waits for presses to pause, one request, done
        Switcher w;
        w.pick(1);
        CHECK(w.shown(0) == 1);
        Step o = w.step(0.3, 0, true, false, kUnknown);
        CHECK(o.act == Act::None);
        o = w.step(0.31, 0, true, false, kUnknown);
        CHECK(o.act == Act::Become && o.target == 1);
        w.submitted(5);
        CHECK(w.ticket == 5 && w.busy());
        o = w.step(dt, 0, true, false, kRunning);
        CHECK(o.act == Act::None && !o.finished);
        o = w.step(dt, 1, true, false, kDone);
        CHECK(o.finished && o.ok && o.target == 1);
        CHECK(w.ticket == 0);
        o = w.step(dt, 1, true, false, kUnknown);   // reached: the pick clears
        CHECK(o.act == Act::None && w.desired == -1 && !w.busy());
        CHECK(w.shown(1) == 1);
    }
    {   // scrolling Lucia -> Vicki -> Mandy switches once, to Mandy
        Switcher w;
        w.pick(1);
        CHECK(w.step(0.2, 0, true, false, kUnknown).act == Act::None);
        w.pick(2);
        auto [acts, last] = run(w, 1.0, 0);
        CHECK(acts == 1 && last.act == Act::Become && last.target == 2);
    }
    {   // picked away and back before the pause: nothing to do
        Switcher w;
        w.pick(2);
        w.pick(0);
        auto [acts, last] = run(w, 1.0, 0);
        CHECK(acts == 0 && w.desired == -1);
    }
    {   // back to Lucia is a restore
        Switcher w;
        w.pick(0);
        auto [acts, last] = run(w, 1.0, 2);
        CHECK(acts == 1 && last.act == Act::Restore && last.target == 0 && !last.heal);
    }
    {   // failed: not retried, the row goes back to who the player is
        Switcher w;
        w.pick(1);
        run(w, 1.0, 0);
        CHECK(w.ticket == 77);
        Step o = w.step(dt, 0, true, false, kFailed);
        CHECK(o.finished && !o.ok && o.target == 1);
        CHECK(w.desired == -1 && w.shown(0) == 0);
        auto [acts, last] = run(w, 2.0, 0);
        CHECK(acts == 0);
    }
    {   // "done" but the game disagrees: a failure
        Switcher w;
        w.pick(2);
        run(w, 1.0, 0);
        Step o = w.step(dt, 0, true, false, kDone);
        CHECK(o.finished && !o.ok);
    }
    {   // no answer for 30 s, or the ticket vanished: a failure
        Switcher w;
        w.pick(1);
        run(w, 1.0, 0);
        auto [acts, last] = run(w, 29.0, 0, true, false, kQueued);
        CHECK(acts == 0 && w.ticket == 77);
        auto [acts2, last2] = run(w, 2.0, 0, true, false, kRunning);
        CHECK(last2.finished && !last2.ok && w.ticket == 0);
        Switcher v;
        v.pick(1);
        run(v, 1.0, 0);
        Step o = v.step(dt, 0, true, false, kUnknown);
        CHECK(o.finished && !o.ok);
    }
    {   // another change running (ticket 0): tried again after kRetry
        Switcher w;
        w.pick(1);
        Step o;
        for (int i = 0; i < 120 && o.act == Act::None; ++i) o = w.step(dt, 0, true, false, kUnknown);
        CHECK(o.act == Act::Become);
        w.submitted(0);
        CHECK(w.ticket == 0 && w.desired == 1 && w.target == -1);
        CHECK(w.step(0.5, 0, true, false, kUnknown).act == Act::None);
        CHECK(w.step(0.6, 0, true, false, kUnknown).act == Act::Become);
    }
    {   // Lucia cannot be changed (not there, dead, game switch): waits, gives up after 15 s
        Switcher w;
        w.pick(1);
        auto [acts, last] = run(w, 10.0, 0, false);
        CHECK(acts == 0 && w.desired == 1);
        auto [acts2, last2] = run(w, 10.0, 0, false);
        CHECK(acts2 == 0 && last2.gave_up && last2.target == 1 && w.desired == -1);
        Switcher v;   // ...or goes ahead once possible
        v.pick(1);
        run(v, 5.0, 0, false);
        auto [acts3, last3] = run(v, 0.1, 0, true);
        CHECK(acts3 == 1 && last3.act == Act::Become);
    }
    {   // a pick while a request runs goes next
        Switcher w;
        w.pick(1);
        run(w, 1.0, 0);
        w.pick(2);
        CHECK(w.shown(0) == 2);
        Step o = w.step(dt, 0, true, false, kRunning);
        CHECK(o.act == Act::None);
        o = w.step(dt, 1, true, false, kDone);
        CHECK(o.finished && o.ok && w.desired == 2);
        auto [acts, last] = run(w, 1.0, 1);
        CHECK(acts == 1 && last.act == Act::Become && last.target == 2);
    }
    {   // her face and hair slipped: put back (Become the same one), at most every 5 s,
        // never while she cannot be changed, never as Lucia herself
        Switcher w;
        auto [acts, last] = run(w, 0.5, 2, true, true);
        CHECK(acts == 1 && last.act == Act::Become && last.target == 2 && last.heal);
        Step o = w.step(dt, 2, true, false, kDone);
        CHECK(o.finished && o.ok && o.target == 2);
        auto [acts2, last2] = run(w, 3.0, 2, true, true, kUnknown);
        CHECK(acts2 == 0);
        auto [acts3, last3] = run(w, 3.0, 2, true, true, kRunning);
        CHECK(acts3 == 1 && last3.act == Act::Become && last3.heal);
        Switcher v;
        auto [acts4, last4] = run(v, 1.0, 2, false, true);
        CHECK(acts4 == 0);
        Switcher u;
        auto [acts5, last5] = run(u, 1.0, 0, true, true);
        CHECK(acts5 == 0);
        Switcher x;   // a pick goes first
        x.pick(0);
        auto [acts6, last6] = run(x, 1.0, 2, true, true);
        CHECK(acts6 == 1 && last6.act == Act::Restore && !last6.heal);
    }
    {   // out-of-range picks are ignored
        Switcher w;
        w.pick(-1);
        w.pick(kCharacterCount);
        CHECK(w.desired == -1 && !w.busy());
    }
}

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <presets.ini> <vectors.txt>\n", argv[0]);
        return 2;
    }
    test_vectors(argv[1], argv[2]);
    test_lenient_parse();
    test_empty_and_garbage();
    test_plan_capacity();
    test_numbers();
    test_state_roundtrip();
    test_sig_match();
    test_key_map();
    test_overlap_and_budget();
    test_play_as();
    std::printf("%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
