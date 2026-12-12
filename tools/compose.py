"""Reference implementation of the presets.ini value formula.

python3 -I compose.py <presets.ini> <preset> [scale=1.0] [bust_preset=NAME] [bust_scale=1.0]
                      [character=NAME] [<region>=amount ...] [--label NAME]

Prints a shape-export preset spec: `<label>:control=value,...` with the
controls the plugin would write. The game's own values for Lucia (her base
record 63c708e9) stand in for "the game's value" of unlisted controls.
character=NAME (Play as) puts that [character_bases] body in their place and
writes it too. The lucia-shape plugin must produce the same numbers (see its tests).
"""
import math
import sys

LUCIA_GAME_VALUES = {"0978bf99": 0.25, "2267feeb": 0.1, "525a6395": 0.3, "b65f7951": 0.3, "efc858c0": 0.1}


def norm(c):
    """A control hash as 8 lowercase hex digits (accepts 0x and short forms, like the C++ parser)."""
    c = c.strip().lower()
    if c.startswith("0x"):
        c = c[2:]
    return f"{int(c, 16):08x}"


def finite(v):
    v = float(v)
    if not math.isfinite(v):
        raise ValueError("not finite")
    return v


def parse(path):
    sections, cur = {}, None
    for raw in open(path, encoding="utf-8"):
        line = raw.split(";", 1)[0].strip()
        if not line:
            continue
        if line.startswith("[") and line.endswith("]"):
            cur = sections.setdefault(line[1:-1].strip().lower(), {})
            continue
        if cur is None or "=" not in line:
            continue
        k, v = line.split("=", 1)
        cur[k.strip()] = v.strip()
    settings = {k: float(v) for k, v in sections.get("settings", {}).items()}

    def pairs(spec, sep):
        out = {}
        for p in spec.split(","):
            if p.strip():
                c, v = p.split(sep)
                out[norm(c)] = finite(v)
        return out

    regions = {}
    for section in ("regions", "upper_regions"):   # file order: lower body, then bust/torso
        for name, spec in sections.get(section, {}).items():
            regions[name] = pairs(spec, ":")

    def presets_of(section):
        return {name: pairs(spec, "=") for name, spec in sections.get(section, {}).items()}

    limits = {norm(c): min(1.0, max(0.0, finite(v))) for c, v in sections.get("limits", {}).items()}
    bs = sections.get("bust_size", {})
    bust_size = {
        "controls": [norm(c) for c in bs.get("controls", "").split(",") if c.strip()],
        "budget": finite(bs["budget"]) if "budget" in bs else None,
    }
    return (settings, regions, presets_of("presets"), presets_of("bust_presets"), limits, bust_size,
            presets_of("character_bases"))


def compose(regions, preset, scale, amounts, game_values, bust=None, bust_scale=1.0, limits=None, bust_size=None,
            base=None):
    bust = bust or {}
    limits = limits or {}
    base = base or {}
    bust_size = bust_size or {"controls": [], "budget": None}
    scaled = set(bust_size["controls"])   # empty: bust_scale multiplies every bust preset control
    controls = set(preset) | set(bust) | set(base) | {c for r in regions.values() for c in r}
    out = {}
    for c in sorted(controls):
        v = game_values.get(c, 0.0)
        if c in base:   # the character played: their body in place of the game's values for Lucia
            v = base[c]
        if c in preset:
            v = preset[c] * scale
        if c in bust:   # the bust preset overrides the body preset
            v = bust[c] * (bust_scale if (not scaled or c in scaled) else 1.0)
        for r, weights in regions.items():
            v += amounts.get(r, 0.0) * weights.get(c, 0.0)
        out[c] = max(0.0, v)
    # The bust volume budget, before the upper clamp so a preset keeps its proportions:
    # its controls are scaled down together when they sum above the budget.
    budget = bust_size["budget"]
    if budget is not None:
        total = sum(out[c] for c in bust_size["controls"] if c in out)
        if total > budget:
            f = budget / total
            for c in bust_size["controls"]:
                if c in out:
                    out[c] *= f
    for c in out:
        out[c] = min(limits.get(c, 1.0), 1.0, out[c])
    return out


if __name__ == "__main__":
    args = sys.argv[1:]
    label = None
    if "--label" in args:
        i = args.index("--label")
        label = args[i + 1]
        del args[i : i + 2]
    settings, regions, presets, bust_presets, limits, bust_size, bases = parse(args[0])
    name = args[1]
    scale = settings.get("scale_default", 1.0)
    bust_scale = settings.get("scale_default", 1.0)
    bust = None
    base = None
    amounts = {}
    for a in args[2:]:
        k, v = a.split("=")
        if k == "scale":
            scale = float(v)
        elif k == "bust_scale":
            bust_scale = float(v)
        elif k == "bust_preset":
            bust = bust_presets[v]
        elif k == "character":
            base = bases[v]
        else:
            amounts[k] = float(v)
    vals = compose(regions, presets[name], scale, amounts, LUCIA_GAME_VALUES, bust, bust_scale, limits, bust_size,
                   base)
    print(f"{label or name}:" + ",".join(f"{c}={v:.4g}" for c, v in vals.items()))
