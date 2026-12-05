"""Derive the Skyrix theme motifs from the dark/light bases and check WCAG contrast.

Usage: python -I tools/derive_themes.py design/tokens.json [--write]
"""
import colorsys
import json
import sys

NEUTRAL = [
    "bgApp", "bgSidebar", "bgSurface", "bgElevated", "bgInput", "bgHover", "bgActive",
    "bgKeycap", "border", "borderStrong", "textPrimary", "textSecondary", "textMuted",
    "primaryFill", "primaryHover", "primaryText", "codeBg", "codeInlineBg", "synText",
    "synComment", "synPunct", "termBlack", "termWhite", "termBrightBlack", "termBrightWhite",
]

# id: base, label, hue (deg), saturation of neutrals, lightness remap (a, b): L' = a + b*L,
# text lightness remap for text-ish tokens, accent, accentAlt.
# Motifs: each one a dark and a light variant of the same idea. "Classic" is the base
# (dark / light tokens: graphite black and plain white with the blue signal).
#  - Midnight: navy-tinted neutrals, indigo signal. Cool and quiet, for long night sessions.
#  - Ember: warm sepia neutrals, burnt-orange signal. Less cold blue on screen; paper by day.
#  - Forest: green-grey neutrals, emerald signal. Calm, low-saturation, easy on the eyes.
# Status colours (success / warning / danger) stay the base ones in every motif, so their
# meaning never changes; a motif's signal never sits on a status hue.
THEMES = {
    "midnight": dict(motif="midnight", base="dark", label="Midnight", hue=224, sat=0.28,
                     bg=(0.03, 0.98), accent="#818CF8", alt="#38BDF8"),
    "midnightLight": dict(motif="midnight", base="light", label="Midnight", hue=220, sat=0.20,
                          bg=(-0.025, 1.0), accent="#4F46E5", alt="#0284C7"),
    "ember": dict(motif="ember", base="dark", label="Ember", hue=28, sat=0.13,
                  bg=(0.02, 1.0), accent="#F97316", alt="#FB7185"),
    "emberLight": dict(motif="ember", base="light", label="Ember", hue=38, sat=0.28,
                       bg=(-0.025, 1.0), accent="#C2410C", alt="#BE123C"),
    "forest": dict(motif="forest", base="dark", label="Forest", hue=156, sat=0.14,
                   bg=(0.02, 1.0), accent="#34D399", alt="#2DD4BF"),
    "forestLight": dict(motif="forest", base="light", label="Forest", hue=150, sat=0.14,
                        bg=(-0.025, 1.0), accent="#047857", alt="#0F766E"),
}
ORDER = ["dark", "light", "midnight", "midnightLight", "ember", "emberLight", "forest",
         "forestLight", "highContrast"]

TEXTISH = {"textPrimary", "textSecondary", "textMuted", "primaryFill", "synText",
           "termWhite", "termBrightWhite", "primaryHover"}
# Tokens that are "the background" a dark theme's primary button text sits on.
BGISH = set(NEUTRAL) - TEXTISH


def rgb(h):
    h = h.lstrip("#")
    if len(h) == 8:
        h = h[2:]
    return tuple(int(h[i:i + 2], 16) / 255 for i in (0, 2, 4))


def hexc(c, alpha=None):
    s = "#" + "".join(f"{round(max(0, min(1, v)) * 255):02X}" for v in c)
    return s if alpha is None else "#" + alpha + s[1:]


def lum(c):
    def ch(v):
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    r, g, b = (ch(v) for v in c)
    return 0.2126 * r + 0.7152 * g + 0.0722 * b


def contrast(a, b):
    la, lb = lum(rgb(a)), lum(rgb(b))
    hi, lo = max(la, lb), min(la, lb)
    return (hi + 0.05) / (lo + 0.05)


def mix(a, b, t):
    ca, cb = rgb(a), rgb(b)
    return hexc(tuple(x + (y - x) * t for x, y in zip(ca, cb)))


def tint(base_hex, hue, sat, remap, text_scale):
    _, l, _ = colorsys.rgb_to_hls(*rgb(base_hex))
    return l


def derive(tokens, spec):
    base = spec["base"]
    dark = base == "dark"
    out = {}
    a, b = spec["bg"]
    text_scale = spec.get("text", 1.0)
    for name in NEUTRAL:
        _, l, _ = colorsys.rgb_to_hls(*rgb(tokens[name][base]))
        if name in TEXTISH:
            nl = l * text_scale if dark else l
            s = spec["sat"] * 0.35
        else:
            nl = a + b * l
            s = spec["sat"]
        # Very light/dark ends carry less colour, as real paper or night does.
        out[name] = hexc(colorsys.hls_to_rgb(spec["hue"] / 360, max(0, min(1, nl)), s))
    acc, alt = spec["accent"], spec["alt"]
    bg = out["bgApp"]
    out["accent"] = acc
    out["accentHover"] = mix(acc, "#FFFFFF" if dark else "#000000", 0.16)
    out["accentMuted"] = mix(bg, acc, 0.20 if dark else 0.14)
    out["accentAlt"] = alt
    out["signalStart"] = acc
    out["signalEnd"] = alt
    out["focusRing"] = mix(acc, "#FFFFFF", 0.12) if dark else acc
    out["info"] = out["focusRing"]
    white_ok = contrast("#FFFFFF", acc)
    ink = out["bgApp"] if dark else "#111111"
    out["textOnAccent"] = "#FFFFFF" if white_ok >= contrast(ink, acc) else mix(ink, "#000000", 0.3)
    r, g, bb = rgb(acc)
    out["termSelection"] = hexc((r, g, bb), "59" if dark else "40")
    for k in ("bgOverlay", "shadow", "success", "warning", "danger", "synKeyword", "synType",
              "synString", "synNumber", "synFunction", "synAdded", "synRemoved", "termRed",
              "termGreen", "termYellow", "termBlue", "termMagenta", "termCyan",
              "termBrightRed", "termBrightGreen", "termBrightYellow", "termBrightBlue",
              "termBrightMagenta", "termBrightCyan"):
        out[k] = tokens[k][base]
    return out


CHECKS = [  # fg, bg, minimum
    ("textPrimary", "bgApp", 12), ("textPrimary", "bgSurface", 11),
    ("textSecondary", "bgApp", 6), ("textSecondary", "bgElevated", 5.5),
    ("textMuted", "bgApp", 4.5), ("textMuted", "bgHover", 4.0),
    ("accent", "bgApp", 4.5), ("accent", "bgSurface", 4.5),
    ("textOnAccent", "accent", 3), ("primaryText", "primaryFill", 12),
    ("borderStrong", "bgApp", 1.35), ("focusRing", "bgApp", 3),
    ("success", "bgApp", 4.5), ("warning", "bgApp", 4.5), ("danger", "bgApp", 4.5),
    ("synText", "codeBg", 9), ("synKeyword", "codeBg", 4.5), ("synType", "codeBg", 4.5),
    ("synString", "codeBg", 4.5), ("synNumber", "codeBg", 4.5),
    ("synFunction", "codeBg", 4.5), ("synComment", "codeBg", 3), ("synPunct", "codeBg", 4.5),
    ("textPrimary", "accentMuted", 9),
]


ADJUSTABLE = {"textPrimary", "textSecondary", "textMuted", "synText", "synKeyword", "synType",
              "synString", "synNumber", "synFunction", "synComment", "synPunct", "primaryFill",
              "success", "warning", "danger", "borderStrong"}


def tune(pal, dark):
    """Nudges foregrounds away from the background until every check passes."""
    for _ in range(3):
        for fg, bg, need in CHECKS:
            if fg not in ADJUSTABLE:
                continue
            steps = 0
            while contrast(pal[fg], pal[bg]) < need and steps < 60:
                pal[fg] = mix(pal[fg], "#FFFFFF" if dark else "#000000", 0.03)
                steps += 1
    pal["primaryHover"] = mix(pal["primaryFill"], "#FFFFFF" if dark else "#3A3A3A", 0.5 if dark else 0.15)
    return pal


def check(name, pal):
    bad = []
    for fg, bg, need in CHECKS:
        c = contrast(pal[fg], pal[bg])
        if c < need:
            bad.append(f"{fg}/{bg} {c:.2f}<{need}")
    print(f"{name:12} {'OK' if not bad else 'FAIL ' + '; '.join(bad)}")
    return not bad


def main():
    path = sys.argv[1]
    with open(path, encoding="utf-8") as f:
        tokens = json.load(f)
    colors = tokens["color"]
    base = {k: {t: v[t] for t in ("dark", "light", "highContrast")} for k, v in colors.items()}
    ok = True
    for t in ("dark", "light", "highContrast"):
        ok &= check(t, {k: v[t] for k, v in base.items()})
    flat = {k: v["dark"] for k, v in base.items()}
    flat_l = {k: v["light"] for k, v in base.items()}
    for tid, spec in THEMES.items():
        pal = tune(derive({k: v for k, v in base.items()}, spec), spec["base"] == "dark")
        ok &= check(tid, pal)
        for k in colors:
            colors[k][tid] = pal[k]
        print("   ", {k: pal[k] for k in ("bgApp", "bgSidebar", "bgSurface", "border", "borderStrong",
                                         "textPrimary", "textSecondary", "textMuted", "accent",
                                         "accentMuted", "textOnAccent", "codeBg")})
    if "--write" in sys.argv:
        tokens["themes"] = ORDER
        meta = {"dark": {"label": "Classic", "dark": True, "motif": "classic"},
                "light": {"label": "Classic", "dark": False, "motif": "classic"},
                "highContrast": {"label": "High contrast", "dark": True,
                                 "motif": "highContrast"}}
        for tid, spec in THEMES.items():
            meta[tid] = {"label": spec["label"], "dark": spec["base"] == "dark",
                         "motif": spec["motif"]}
        for name in colors:  # themes that are gone
            for t in list(colors[name]):
                if t not in ORDER:
                    del colors[name][t]
        tokens["themeMeta"] = meta
        # Keep the key order: themes, themeMeta, color, …
        ordered = {}
        for k in tokens:
            if k == "themeMeta":
                continue
            ordered[k] = tokens[k]
            if k == "themes":
                ordered["themeMeta"] = meta
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            json.dump(ordered, f, indent=2, ensure_ascii=False)
            f.write("\n")
        print("written")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
