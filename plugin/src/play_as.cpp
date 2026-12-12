#include "play_as.hpp"

#include "shape_core.hpp"   // section parsing helpers: trim, parse_hex_u32

namespace ls::play {

std::string format_pairs(const std::vector<uint64_t>& pairs)
{
    std::string out;
    char buf[24];
    for (std::size_t i = 0; i < pairs.size(); ++i) {
        std::snprintf(buf, sizeof buf, "%s%016llx", i ? "," : "", static_cast<unsigned long long>(pairs[i]));
        out += buf;
    }
    return out;
}

std::vector<uint64_t> parse_pairs(std::string_view text)
{
    std::vector<uint64_t> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        std::size_t end = text.find(',', start);
        if (end == std::string_view::npos) end = text.size();
        std::string_view tok = trim(text.substr(start, end - start));
        if (tok.size() > 2 && tok[0] == '0' && (tok[1] == 'x' || tok[1] == 'X')) tok.remove_prefix(2);
        uint32_t hi = 0, lo = 0;
        if (tok.size() == 16 && parse_hex_u32(tok.substr(0, 8), hi) && parse_hex_u32(tok.substr(8), lo) && lo != 0)
            out.push_back((static_cast<uint64_t>(hi) << 32) | lo);
        if (end == text.size()) break;
        start = end + 1;
    }
    return out;
}

bool parse_play(std::string_view text, PlayState& out)
{
    // The plugin's state file: only the [play] section is ours here.
    bool in = false, any = false;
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
            std::string_view name = trim(line.substr(1, line.size() - 2));
            in = name.size() == 4 && (name[0] | 0x20) == 'p' && (name[1] | 0x20) == 'l' && (name[2] | 0x20) == 'a' &&
                 (name[3] | 0x20) == 'y';
            continue;
        }
        const std::size_t eq = line.find('=');
        if (!in || eq == std::string_view::npos) continue;
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view val = trim(line.substr(eq + 1));
        if (key == "as") {
            for (int i = 0; i < kCharacterCount; ++i) {
                const std::string_view n = kCharacters[i].name;
                bool same = n.size() == val.size();
                for (std::size_t k = 0; same && k < n.size(); ++k) same = (n[k] | 0x20) == (val[k] | 0x20);
                if (same) {
                    out.as = i;
                    any = true;
                }
            }
        } else if (key == "lucia_look") {
            out.lucia_look = parse_pairs(val);
            any = true;
        } else if (key == "lucia_story_outfit") {
            uint32_t v = 0;
            if (parse_hex_u32(val, v)) out.lucia_story_outfit = lucia_outfit_id(v);
        } else if (key == "lucia_preset_outfit") {
            uint32_t v = 0;
            if (parse_hex_u32(val, v)) out.lucia_preset_outfit = v;
        }
    }
    return any;
}

std::string format_play(const PlayState& s)
{
    std::string out;
    char buf[64];
    out += "; Play as: who Lucia looks like, and her own look to go back to\n";
    out += "[play]\n";
    const int as = s.as >= 0 && s.as < kCharacterCount ? s.as : 0;
    out += std::string("as = ") + kCharacters[as].name + "\n";
    out += "lucia_look = " + format_pairs(s.lucia_look) + "\n";
    std::snprintf(buf, sizeof buf, "lucia_story_outfit = %08x\n", s.lucia_story_outfit);
    out += buf;
    std::snprintf(buf, sizeof buf, "lucia_preset_outfit = %08x\n", s.lucia_preset_outfit);
    out += buf;
    return out;
}

}  // namespace ls::play
