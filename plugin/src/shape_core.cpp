#include "shape_core.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace ls {

namespace {

bool is_space(char c) noexcept
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

char lower(char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

std::string lowered(std::string_view s)
{
    std::string out(s);
    for (char& c : out) c = lower(c);
    return out;
}

bool iequals(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i)
        if (lower(a[i]) != lower(b[i])) return false;
    return true;
}

// Calls fn(piece) for each ',' separated piece that is not blank (compose.py
// skips pieces where p.strip() is empty).
template <typename Fn>
void for_each_piece(std::string_view spec, Fn&& fn)
{
    std::size_t start = 0;
    while (start <= spec.size()) {
        std::size_t end = spec.find(',', start);
        if (end == std::string_view::npos) end = spec.size();
        std::string_view piece = spec.substr(start, end - start);
        if (!trim(piece).empty()) fn(piece);
        if (end == spec.size()) break;
        start = end + 1;
    }
}

void put(std::vector<Weighted>& list, uint32_t control, double value)
{
    for (auto& w : list) {
        if (w.control == control) {
            w.value = value;   // dict semantics: keeps first position, last value
            return;
        }
    }
    list.push_back({control, value});
}

double weight_of(const Region& r, uint32_t control) noexcept
{
    for (const auto& w : r.weights)
        if (w.control == control) return w.value;
    return 0.0;
}

struct RawEntry {
    std::string key;
    std::string value;
};

struct RawSection {
    std::string name;   // lowercase
    std::vector<RawEntry> entries;

    void set(std::string k, std::string v)
    {
        for (auto& e : entries) {
            if (e.key == k) {
                e.value = std::move(v);
                return;
            }
        }
        entries.push_back({std::move(k), std::move(v)});
    }
};

std::vector<RawSection> parse_sections(std::string_view text)
{
    std::vector<RawSection> sections;
    RawSection* cur = nullptr;
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t nl = text.find('\n', pos);
        if (nl == std::string_view::npos) nl = text.size();
        std::string_view raw = text.substr(pos, nl - pos);
        pos = nl + 1;
        std::size_t semi = raw.find(';');
        std::string_view line = trim(semi == std::string_view::npos ? raw : raw.substr(0, semi));
        if (line.empty()) continue;
        if (line.front() == '[' && line.back() == ']') {
            std::string name = lowered(trim(line.substr(1, line.size() - 2)));
            cur = nullptr;
            for (auto& s : sections)
                if (s.name == name) cur = &s;
            if (!cur) {
                sections.push_back({name, {}});
                cur = &sections.back();
            }
            continue;
        }
        std::size_t eq = line.find('=');
        if (!cur || eq == std::string_view::npos) continue;
        cur->set(std::string(trim(line.substr(0, eq))), std::string(trim(line.substr(eq + 1))));
    }
    return sections;
}

const RawSection* section(const std::vector<RawSection>& s, std::string_view name)
{
    for (const auto& x : s)
        if (x.name == name) return &x;
    return nullptr;
}

}  // namespace

std::string_view trim(std::string_view s) noexcept
{
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}

bool parse_hex_u32(std::string_view s, uint32_t& out) noexcept
{
    s = trim(s);
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s.remove_prefix(2);
    if (s.empty() || s.size() > 8) return false;
    uint32_t v = 0;
    for (char c : s) {
        int d;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        else return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    out = v;
    return true;
}

bool parse_double(std::string_view s, double& out) noexcept
{
    s = trim(s);
    bool neg = false;
    if (!s.empty() && (s.front() == '+' || s.front() == '-')) {
        neg = s.front() == '-';
        s.remove_prefix(1);
    }
    if (s.empty() || s.front() == '+' || s.front() == '-') return false;
    double v = 0.0;
    auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || p != s.data() + s.size()) return false;
    out = neg ? -v : v;
    return true;
}

double clamp(double v, double lo, double hi) noexcept
{
    // Same comparison order as compose.py: min(hi, max(lo, v)).
    double m = (v > lo) ? v : lo;
    return (m < hi) ? m : hi;
}

double step_value(double v, double step, int steps, double lo, double hi) noexcept
{
    double r = v + step * steps;
    r = std::round(r * 10000.0) / 10000.0;
    if (r < lo) r = lo;
    if (r > hi) r = hi;
    return r;
}

int Config::find_preset(std::string_view name) const noexcept
{
    for (std::size_t i = 0; i < presets.size(); ++i)
        if (presets[i].name == name) return static_cast<int>(i);
    for (std::size_t i = 0; i < presets.size(); ++i)
        if (iequals(presets[i].name, name)) return static_cast<int>(i);
    return -1;
}

int Config::find_base(std::string_view name) const noexcept
{
    for (std::size_t i = 0; i < bases.size(); ++i)
        if (iequals(bases[i].name, name)) return static_cast<int>(i);
    return -1;
}

int Config::find_bust_preset(std::string_view name) const noexcept
{
    for (std::size_t i = 0; i < bust_presets.size(); ++i)
        if (bust_presets[i].name == name) return static_cast<int>(i);
    for (std::size_t i = 0; i < bust_presets.size(); ++i)
        if (iequals(bust_presets[i].name, name)) return static_cast<int>(i);
    return -1;
}

double Config::limit_of(uint32_t control) const noexcept
{
    for (const auto& l : limits)
        if (l.control == control) return l.value;
    return 1.0;
}

int Config::find_region(std::string_view name) const noexcept
{
    for (std::size_t i = 0; i < regions.size(); ++i)
        if (regions[i].name == name) return static_cast<int>(i);
    return -1;
}

bool parse_config(std::string_view text, Config& out)
{
    out = Config{};
    const auto sections = parse_sections(text);
    char buf[256];

    out.settings.bust_scale_max = std::nan("");   // not set yet
    if (const RawSection* s = section(sections, "settings")) {
        struct {
            const char* key;
            double* dst;
        } const fields[] = {
            {"scale_default", &out.settings.scale_default}, {"scale_min", &out.settings.scale_min},
            {"scale_max", &out.settings.scale_max},         {"scale_step", &out.settings.scale_step},
            {"region_min", &out.settings.region_min},       {"region_max", &out.settings.region_max},
            {"region_step", &out.settings.region_step},     {"bust_scale_max", &out.settings.bust_scale_max},
        };
        for (const auto& e : s->entries) {
            bool known = false;
            for (const auto& f : fields) {
                if (e.key != f.key) continue;
                known = true;
                double v;
                if (parse_double(e.value, v) && std::isfinite(v)) {
                    *f.dst = v;
                } else {
                    std::snprintf(buf, sizeof buf, "[settings] %s: not a number '%s'", e.key.c_str(), e.value.c_str());
                    out.warnings.emplace_back(buf);
                }
            }
            if (!known) {
                std::snprintf(buf, sizeof buf, "[settings] unknown key '%s' ignored", e.key.c_str());
                out.warnings.emplace_back(buf);
            }
        }
    }
    Settings& st = out.settings;
    if (!(st.scale_step > 0.0)) st.scale_step = 0.1;
    if (!(st.region_step > 0.0)) st.region_step = 0.05;
    if (st.scale_min > st.scale_max) std::swap(st.scale_min, st.scale_max);
    if (st.region_min > st.region_max) std::swap(st.region_min, st.region_max);
    st.bust_scale_max = std::isnan(st.bust_scale_max) ? st.scale_max : clamp(st.bust_scale_max, st.scale_min, st.scale_max);

    // [regions] (lower body) then [upper_regions] (bust/torso): compose.py merges them in that order.
    auto read_regions = [&](const char* name, bool upper) {
        const RawSection* s = section(sections, name);
        if (!s) return;
        for (const auto& e : s->entries) {
            if (out.regions.size() >= kMaxRegions) {
                std::snprintf(buf, sizeof buf, "[%s] more than %zu regions; '%s' ignored", name, kMaxRegions, e.key.c_str());
                out.warnings.emplace_back(buf);
                continue;
            }
            Region r{e.key, {}, upper};
            for_each_piece(e.value, [&](std::string_view piece) {
                std::size_t colon = piece.find(':');
                uint32_t c;
                double w;
                if (colon == std::string_view::npos || piece.find(':', colon + 1) != std::string_view::npos ||
                    !parse_hex_u32(piece.substr(0, colon), c) || !parse_double(piece.substr(colon + 1), w) ||
                    !std::isfinite(w)) {
                    std::snprintf(buf, sizeof buf, "[%s] %s: bad token '%.*s' skipped", name, e.key.c_str(),
                                  static_cast<int>(trim(piece).size()), trim(piece).data());
                    out.warnings.emplace_back(buf);
                    return;
                }
                put(r.weights, c, w);
            });
            out.regions.push_back(std::move(r));
        }
    };
    read_regions("regions", false);
    read_regions("upper_regions", true);

    auto read_presets = [&](const char* name, std::vector<Preset>& dst) {
        const RawSection* s = section(sections, name);
        if (!s) return;
        for (const auto& e : s->entries) {
            Preset p{e.key, {}};
            for_each_piece(e.value, [&](std::string_view piece) {
                std::size_t eq = piece.find('=');
                uint32_t c;
                double v;
                if (eq == std::string_view::npos || piece.find('=', eq + 1) != std::string_view::npos ||
                    !parse_hex_u32(piece.substr(0, eq), c) || !parse_double(piece.substr(eq + 1), v) ||
                    !std::isfinite(v)) {
                    std::snprintf(buf, sizeof buf, "[%s] %s: bad token '%.*s' skipped", name, e.key.c_str(),
                                  static_cast<int>(trim(piece).size()), trim(piece).data());
                    out.warnings.emplace_back(buf);
                    return;
                }
                put(p.values, c, v);
            });
            dst.push_back(std::move(p));
        }
    };
    read_presets("presets", out.presets);
    read_presets("bust_presets", out.bust_presets);
    read_presets("character_bases", out.bases);

    if (const RawSection* s = section(sections, "limits")) {
        for (const auto& e : s->entries) {
            uint32_t c;
            double v;
            if (!parse_hex_u32(e.key, c) || !parse_double(e.value, v) || !std::isfinite(v)) {
                std::snprintf(buf, sizeof buf, "[limits] bad entry '%s = %s' skipped", e.key.c_str(), e.value.c_str());
                out.warnings.emplace_back(buf);
                continue;
            }
            put(out.limits, c, clamp(v, 0.0, 1.0));
        }
    }

    if (const RawSection* s = section(sections, "bust_size")) {
        for (const auto& e : s->entries) {
            if (e.key == "controls") {
                for_each_piece(e.value, [&](std::string_view piece) {
                    uint32_t c;
                    if (!parse_hex_u32(piece, c)) {
                        std::snprintf(buf, sizeof buf, "[bust_size] controls: bad token '%.*s' skipped",
                                      static_cast<int>(trim(piece).size()), trim(piece).data());
                        out.warnings.emplace_back(buf);
                        return;
                    }
                    if (std::find(out.bust_size_controls.begin(), out.bust_size_controls.end(), c) ==
                        out.bust_size_controls.end())
                        out.bust_size_controls.push_back(c);
                });
            } else if (e.key == "budget") {
                double v;
                if (parse_double(e.value, v) && std::isfinite(v) && v >= 0.0) {
                    out.bust_budget = v;
                } else {
                    std::snprintf(buf, sizeof buf, "[bust_size] budget: not a number >= 0 '%s'", e.value.c_str());
                    out.warnings.emplace_back(buf);
                }
            } else {
                std::snprintf(buf, sizeof buf, "[bust_size] unknown key '%s' ignored", e.key.c_str());
                out.warnings.emplace_back(buf);
            }
        }
    }
    return !out.presets.empty();
}

double State::amount(std::string_view region) const noexcept
{
    for (const auto& a : amounts)
        if (a.first == region) return a.second;
    return 0.0;
}

void State::set_amount(std::string_view region, double v)
{
    for (auto& a : amounts) {
        if (a.first == region) {
            a.second = v;
            return;
        }
    }
    amounts.emplace_back(std::string(region), v);
}

bool parse_state(std::string_view text, State& out, std::string_view who)
{
    const auto sections = parse_sections(text);
    const std::string suffix = who.empty() ? std::string() : "." + lowered(who);
    bool any = false;
    if (const RawSection* s = section(sections, "state" + suffix)) {
        for (const auto& e : s->entries) {
            double v;
            if (e.key == "enabled") {
                out.enabled = !(e.value == "0" || iequals(e.value, "false") || iequals(e.value, "off"));
                any = true;
            } else if (e.key == "preset") {
                out.preset = e.value;
                any = true;
            } else if (e.key == "scale" && parse_double(e.value, v) && std::isfinite(v)) {
                out.scale = v;
                any = true;
            } else if (e.key == "bust_preset") {
                out.bust_preset = e.value;
                any = true;
            } else if (e.key == "bust_scale" && parse_double(e.value, v) && std::isfinite(v)) {
                out.bust_scale = v;
                any = true;
            } else if (e.key == "presets_path") {
                out.presets_path = e.value;
            }
        }
    }
    if (const RawSection* s = section(sections, "amounts" + suffix)) {
        for (const auto& e : s->entries) {
            double v;
            if (parse_double(e.value, v) && std::isfinite(v)) {
                out.set_amount(e.key, v);
                any = true;
            }
        }
    }
    return any;
}

std::string format_state(const State& s, std::string_view who)
{
    std::string out;
    char buf[160];
    const std::string suffix = who.empty() ? std::string() : "." + lowered(who);
    if (who.empty()) {
        out += "; lucia-shape plugin state. Written by the plugin; edit while the game is closed.\n";
        out += "[state]\n";
        out += s.enabled ? "enabled = 1\n" : "enabled = 0\n";
    } else {
        out += "; " + std::string(who) + " (Play as): her own presets and adjustments\n";
        out += "[state" + suffix + "]\n";
    }
    out += "preset = " + s.preset + "\n";
    std::snprintf(buf, sizeof buf, "scale = %.4f\n", s.scale);
    out += buf;
    out += "bust_preset = " + s.bust_preset + "\n";
    std::snprintf(buf, sizeof buf, "bust_scale = %.4f\n", s.bust_scale);
    out += buf;
    if (who.empty()) {
        out += "; presets_path = full Windows path to presets.ini (optional)\n";
        if (!s.presets_path.empty()) out += "presets_path = " + s.presets_path + "\n";
    }
    out += "[amounts" + suffix + "]\n";
    for (const auto& a : s.amounts) {
        std::snprintf(buf, sizeof buf, " = %.4f\n", a.second);
        out += a.first + buf;
    }
    return out;
}

namespace {
double raw_value(const PlanEntry& e, std::size_t region_count, double game_value) noexcept
{
    double v = e.has_preset ? e.preset_scaled : e.has_base ? e.base_value : game_value;
    for (std::size_t r = 0; r < region_count; ++r) v += e.terms[r];
    return v > 0.0 ? v : 0.0;
}
}  // namespace

double Plan::final_value(std::size_t i, double game_value) const noexcept
{
    const PlanEntry& e = entries[i];
    return clamp(raw_value(e, region_count, game_value), 0.0, e.limit < 1.0 ? e.limit : 1.0);
}

void Plan::finals(const double* game, double* out, const bool* skip) const noexcept
{
    double total = 0.0;
    for (std::size_t i = 0; i < count; ++i) {
        out[i] = raw_value(entries[i], region_count, game[i]);
        if (entries[i].budgeted && !(skip && skip[i])) total += out[i];
    }
    // compose.py: the budget applies before the upper clamp, so proportions survive.
    if (budget >= 0.0 && total > budget) {
        const double f = budget / total;
        for (std::size_t i = 0; i < count; ++i)
            if (entries[i].budgeted) out[i] *= f;
    }
    for (std::size_t i = 0; i < count; ++i)
        out[i] = clamp(out[i], 0.0, entries[i].limit < 1.0 ? entries[i].limit : 1.0);
}

int Plan::find(uint32_t control) const noexcept
{
    for (std::size_t i = 0; i < count; ++i)
        if (entries[i].control == control) return static_cast<int>(i);
    return -1;
}

void build_plan(const Config& cfg, int preset, double scale, const double* amounts,
                std::size_t amount_count, Plan& out)
{
    build_plan(cfg, preset, scale, -1, 1.0, amounts, amount_count, out);
}

void build_plan(const Config& cfg, int preset, double scale, int bust, double bust_scale, const double* amounts,
                std::size_t amount_count, Plan& out, int base)
{
    out.count = 0;
    out.truncated = false;
    out.region_count = std::min(cfg.regions.size(), kMaxRegions);
    out.budget = cfg.bust_budget;

    uint32_t controls[kMaxControls];
    std::size_t n = 0;
    auto add = [&](uint32_t c) {
        for (std::size_t i = 0; i < n; ++i)
            if (controls[i] == c) return;
        if (n >= kMaxControls) {
            out.truncated = true;
            return;
        }
        controls[n++] = c;
    };
    const Preset* p = (preset >= 0 && static_cast<std::size_t>(preset) < cfg.presets.size()) ? &cfg.presets[preset] : nullptr;
    const Preset* b =
        (bust >= 0 && static_cast<std::size_t>(bust) < cfg.bust_presets.size()) ? &cfg.bust_presets[bust] : nullptr;
    if (p)
        for (const auto& w : p->values) add(w.control);
    if (b)
        for (const auto& w : b->values) add(w.control);
    const Preset* cb = (base >= 0 && static_cast<std::size_t>(base) < cfg.bases.size()) ? &cfg.bases[base] : nullptr;
    if (cb)
        for (const auto& w : cb->values) add(w.control);
    for (std::size_t r = 0; r < out.region_count; ++r)
        for (const auto& w : cfg.regions[r].weights) add(w.control);
    std::sort(controls, controls + n);

    for (std::size_t i = 0; i < n; ++i) {
        PlanEntry& e = out.entries[i];
        e = PlanEntry{};
        e.control = controls[i];
        e.limit = cfg.limit_of(e.control);
        if (cb) {
            for (const auto& w : cb->values) {
                if (w.control == e.control) {
                    e.has_base = true;
                    e.base_value = w.value;
                }
            }
        }
        if (p) {
            for (const auto& w : p->values) {
                if (w.control == e.control) {
                    e.has_preset = true;
                    e.preset_scaled = w.value * scale;
                }
            }
        }
        const bool in_size = std::find(cfg.bust_size_controls.begin(), cfg.bust_size_controls.end(), e.control) !=
                             cfg.bust_size_controls.end();
        e.budgeted = in_size && cfg.bust_budget >= 0.0;
        if (b) {   // the bust preset overrides the body preset (compose.py: same order)
            // bust_scale multiplies only the [bust_size] controls (every control when none are listed).
            const double k = (cfg.bust_size_controls.empty() || in_size) ? bust_scale : 1.0;
            for (const auto& w : b->values) {
                if (w.control == e.control) {
                    e.has_preset = true;
                    e.preset_scaled = w.value * k;
                }
            }
        }
        for (std::size_t r = 0; r < out.region_count; ++r) {
            const double a = (amounts && r < amount_count) ? amounts[r] : 0.0;
            e.terms[r] = a * weight_of(cfg.regions[r], e.control);
        }
    }
    out.count = n;
}

}  // namespace ls
