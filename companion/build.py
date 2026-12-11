"""Export component assets and an Eden Duo / Peanuts layout fixture."""
from __future__ import annotations

import argparse
import hashlib
import json
import shutil
import struct
import tempfile
from pathlib import Path
from zipfile import ZIP_DEFLATED, ZipFile

from PIL import Image, ImageDraw, ImageFont

from components import (COMPACT, CREAM, GOLD, GREY, INK, STANDARD, category_position,
                        command_position, label, place, return_position, surface, tile)

TITLE_ID = "0100CD4012DCA000"
BUILD_ID = "33E595CFF4FCB98133AEC71353632F036ACBB557000000000000000000000000"
CATEGORY_IDS = ("campaign", "appointments", "officers", "schemes", "diplomacy", "intelligence", "decisions")
COMMAND_SLOTS = 12
FACTION_SLOTS = 51
NAME = "San14Companion"
VERSION = "0.4.10"
ROOT = Path(__file__).resolve().parent
ICONS = ("clock", "fps", "cpu", "gpu", "battery", "gold", "food", "troops",
         "officers", "commands", "intel", "map", "orders")
RANK = "@flag:san14.rank"
SKINS = {
    "base": ("252d31", "151b1d", "505555"),
    "lacquer": ("38423d", "222c29", "65756a"),
    "well": ("283236", "1c2428", "434f51"),
    "paper": ("f8ecd3", "dcc094", "c29c66"),
    "gold": ("ffe2a7", "ddae63", "f9daa0"),
    "disabled": ("40474a", "34393c", "545e5f"),
    "hud": ("2d393e", "263036", "495960"),
    "heading": ("3d4141", "303736", "716857"),
    "funds": ("444034", "332f29", "75603d"),
    "provisions": ("35443a", "283730", "5e7555"),
    "army": ("4d3a3a", "392e30", "815749"),
    "staff": ("354650", "273942", "527286"),
    "primary": ("695035", "493623", "c39a5f"),
    "intel": ("344855", "253641", "5f8196"),
    "map": ("34514c", "253b39", "528579"),
}


def menu_catalog() -> dict:
    payload = (ROOT / "catalog.js").read_text(encoding="utf-8")
    prefix = "const SAN14_MENUS = "
    if not payload.startswith(prefix) or not payload.rstrip().endswith(";"):
        raise ValueError("Invalid catalog.js wrapper")
    return json.loads(payload.rstrip()[len(prefix):-1])


def tone(code: str) -> tuple[int, ...]:
    return tuple(bytes.fromhex(code))


def paint_assets(root: Path) -> None:
    art = root / "art"
    art.mkdir(parents=True, exist_ok=True)
    width, height = 256, 80
    for name, (start, end, rim) in SKINS.items():
        top, bottom = tone(start), tone(end)
        image = Image.new("RGBA", (width, height))
        pixels = image.load()
        for y in range(height):
            for x in range(width):
                grain = ((x * 13 + y * 7) % 17 - 8) / (3 if name == "paper" else 6)
                rgb = tuple(round(a + (b - a) * y / height + grain) for a, b in zip(top, bottom))
                pixels[x, y] = (*rgb, 255)
        draw = ImageDraw.Draw(image)
        draw.rectangle((0, 0, width - 1, height - 1), outline=(*tone(rim), 255))
        draw.line((1, 1, width - 2, 1), fill=(*top, 255))
        for corner in ((0, 0), (width - 1, 0), (0, height - 1), (width - 1, height - 1)):
            pixels[corner] = (0, 0, 0, 0)
        image.save(art / f"{name}.png", optimize=True)
    icons = root / "icons"
    icons.mkdir(parents=True, exist_ok=True)
    for name in ICONS:
        shutil.copyfile(ROOT / "assets" / "icons" / f"{name}.png", icons / f"{name}.png")


def make_font(root: Path, font_path: Path, texts: set[str]) -> None:
    """Rasterize just the required characters, with the runtime's alpha-mask metrics."""
    font = ImageFont.truetype(str(font_path), 58)
    glyphs = sorted({ord(char) for text in texts for char in text if ord(char) >= 32})
    width, padding = 1536, 2
    x = y = padding
    row_height = 0
    regions = []
    for codepoint in glyphs:
        left, top, right, bottom = font.getbbox(chr(codepoint), anchor="ls")
        w, h = right - left, bottom - top
        if x + w + padding > width:
            x = padding
            y += row_height + padding
            row_height = 0
        regions.append((codepoint, left, top, x, y, w, h))
        x += w + padding
        row_height = max(row_height, h)
    height = y + row_height + padding
    if height > 4096:
        raise ValueError("SAN14 font atlas exceeds the Companion image dimensions")
    atlas = Image.new("RGBA", (width, height))
    draw = ImageDraw.Draw(atlas)
    metrics = bytearray(96 + (glyphs[-1] - 32 + 2) * 14)
    metrics[:4] = b"MFNT"
    struct.pack_into("<II", metrics, 0x1C, 64, glyphs[-1] - 32 + 2)
    struct.pack_into("<I", metrics, 0x28, 96)
    for codepoint, left, top, x, y, w, h in regions:
        char = chr(codepoint)
        if w > 0 and h > 0:
            draw.text((x - left, y - top), char, anchor="ls", font=font, fill=(255, 255, 255, 255))
        struct.pack_into("<HHHHhhh", metrics, 96 + (codepoint - 31) * 14,
                         x, y, w, h, left, -top, round(font.getlength(char)))
    assets = root / "type"
    assets.mkdir(parents=True, exist_ok=True)
    atlas.save(assets / "serif.png", optimize=True)
    (assets / "serif.mfnt").write_bytes(metrics)


def live_rows(category_id: str, items: list[str], actions: dict) -> list[dict]:
    base_id = CATEGORY_IDS.index(category_id) * COMMAND_SLOTS
    names = {str(base_id + item): name for item, name in enumerate(items)}
    widgets = []
    for i in range(len(items)):
        binding = f"san14.row{base_id + i}"
        pos = command_position(i)
        action = f"open_{category_id}_{i}"
        actions[action] = {"kind": "module", "action": "open",
                           "argument": base_id + i, "enabled_bind": f"{binding}.ready"}
        for state, skin, color in (("ready", "paper", INK), ("current", "gold", INK), ("disabled", "disabled", GREY)):
            guard = f"{binding}.{state}"
            click = {"on_tap": action} if state == "ready" else {}
            widgets.append(surface(pos, skin, need_bind=guard, scroll="commands", **click))
            caption = label(pos.inset(14, 7), "", color=color, need_bind=guard,
                            text_center_h=min(pos.standard.h, pos.compact.h) - 14,
                            text_bind=f"{binding}.id", text_map=names, scroll="commands", scale=9)
            widgets.append(caption)
    return widgets


def status_bar(live: bool) -> list[dict]:
    metrics = (("clock", "—:—"), ("fps", "— FPS"), ("cpu", "CPU —"),
               ("gpu", "GPU —"), ("battery", "—%"))
    widgets = []
    for index, (key, fallback) in enumerate(metrics):
        x, nx = 38 + 242 * index, 29 + 170 * index
        widgets.append(surface(place((x, 24, 230, 57), (nx, 23, 162, 52)), "hud"))
        widgets.append(icon(place((x + 10, 33, 38, 38), (nx + 4, 33, 29, 29)), key))
        pos = place((x + 54, 25, 165, 56), (nx + 36, 23, 122, 52))
        sizing = {"wrap_width": 165, "wrap_width_alt": 122, "max_lines": 1, "text_center_h": 51}
        binding = {"bind_text": f"san14.hud.{key}"} if live else {}
        if live and key in ("cpu", "gpu"):
            for level, color in (("normal", "#FFDFE7E9"), ("warm", "#FFFFB466"), ("hot", "#FFFF7670")):
                widgets.append(label(pos, fallback, color=color, scale=5, **sizing,
                                     need_bind=f"san14.hud.{key}.{level}", **binding))
        else:
            widgets.append(label(pos, fallback, color="#FFDFE7E9", scale=4 if key == "fps" else 5,
                                 **sizing, **binding))
    return widgets


def icon(pos, name: str) -> dict:
    return {"type": "image", "src": f"file:icons/{name}.png", **pos.fields()}


def bound(pos, caption: str, key: str, live: bool, **fields) -> dict:
    binding = {"bind_text": f"san14.force.{key}"} if live else {}
    return label(pos, caption, wrap_width=pos.standard.w, wrap_width_alt=pos.compact.w,
                 max_lines=1, **binding, **fields)


def entry_tile(pos, icon_pos, title_pos, caption: str, image: str, skin: str,
               action: str, gate: str, live: bool) -> list[dict]:
    active = {"on_tap": action} if live or image == "commands" else {}
    if live:
        active["need_bind"] = gate
    widgets = [surface(pos, skin, **active)]
    if live:
        widgets.append(surface(pos, "disabled", need_bind=f"!{gate}"))
    widgets += [
        icon(icon_pos, image),
        label(title_pos, caption, color=CREAM, scale=11, align="center",
              wrap_width=title_pos.standard.w, wrap_width_alt=title_pos.compact.w, max_lines=1),
    ]
    return widgets


def home_page(title: str, live: bool) -> dict:
    widgets = [
        surface(place((12, 12, 1256, 936), (12, 12, 876, 1136)), "base"),
        *status_bar(live),
        surface(place((38, 110, 1198, 102), (29, 102, 842, 105)), "heading"),
        label(place((59, 110, 470, 102), (50, 102, 405, 105)), "势力概况",
              color=GOLD, scale=12, text_center_h=102),
        bound(place((778, 110, 425, 102), (456, 102, 391, 105)), "—", "date", live,
              color=CREAM, scale=8, align="center", text_center_h=102),
    ]
    metrics = (
        ("gold", "资金", "funds", "#FFF6DA93"),
        ("food", "兵粮", "provisions", "#FFD5E7AF"),
        ("troops", "兵力", "army", "#FFF8BAA9"),
        ("officers", "武将数量", "staff", "#FFC8E0EE"),
    )
    for index, (key, title_text, skin, color) in enumerate(metrics):
        x = 38 + 303 * index
        cx, cy = 29 + 428 * (index % 2), 223 + 163 * (index // 2)
        widgets += [
            surface(place((x, 228, 289, 230), (cx, cy, 414, 150)), skin),
            icon(place((x + 18, 252, 65, 65), (cx + 17, cy + 20, 55, 55)), key),
            label(place((x + 87, 263, 180, 44), (cx + 78, cy + 25, 296, 36)),
                  title_text, color=color, scale=7),
            bound(place((x + 23, 351, 243, 76), (cx + 78, cy + 70, 313, 53)), "—",
                  key, live, color=color, scale=13),
        ]
    widgets += [
        surface(place((38, 478, 1198, 93), (29, 550, 842, 86)), "well"),
        icon(place((58, 496, 56, 56), (44, 568, 48, 48)), "orders"),
        label(place((126, 501, 196, 42), (104, 572, 175, 38)), "剩余命令书", scale=7),
        bound(place((323, 492, 192, 55), (278, 564, 192, 55)), "—", "orders", live,
              color=GOLD, scale=11),
    ]
    widgets += entry_tile(place((38, 596, 460, 312), (29, 659, 842, 196)),
                          place((206, 617, 124, 124), (388, 666, 124, 124)),
                          place((61, 775, 412, 72), (54, 782, 793, 56)),
                          title, "commands", "primary", "show_officers", "san14.commands_ready", live)
    widgets += entry_tile(place((512, 596, 357, 312), (29, 877, 414, 242)),
                          place((633, 624, 115, 115), (182, 890, 112, 112)),
                          place((529, 775, 321, 72), (47, 1026, 379, 59)),
                          "地图显示", "map", "map", "show_faction_map", "san14.faction_map.available", live)
    widgets += entry_tile(place((883, 596, 353, 312), (457, 877, 414, 242)),
                          place((1002, 624, 115, 115), (608, 890, 112, 112)),
                          place((900, 775, 317, 72), (475, 1026, 379, 59)),
                          "情报", "intel", "intel", "open_information", "san14.information_ready", live)
    return {"id": "home", "widgets": widgets}


def subpage_header(title: str) -> list[dict]:
    back = return_position()
    caption = back.inset(14, 7)
    return [
        surface(back, "lacquer", on_tap="show_home"),
        label(caption, "← 返回首页", color=CREAM, scale=9, align="center",
              wrap_width=caption.standard.w, wrap_width_alt=caption.compact.w,
              text_center_h=min(caption.standard.h, caption.compact.h), max_lines=1),
        label(place((352, 103, 795, 66), (304, 95, 545, 62)), title,
              scale=11, color=GOLD, text_center_h=62),
    ]


def faction_map_page(live: bool) -> dict:
    area = place((465, 184, 635, 730), (172, 177, 556, 640))
    widgets = [
        surface(place((12, 12, 1256, 936), (12, 12, 876, 1136)), "base"),
        *status_bar(live),
        *subpage_header("势力地图"),
        surface(place((337, 173, 901, 753), (29, 169, 842, 656)), "well"),
        label(place((43, 185, 268, 41), (31, 833, 400, 43)), "势力颜色",
              color=GOLD, scale=8, text_center_h=41),
    ]
    if live:
        for key in ("previous", "source"):
            widgets.append({"type": "image", "src_bind": f"san14.faction_map.{key}",
                            "need_bind": "san14.faction_map.available", **area.fields()})
        for index in range(FACTION_SLOTS):
            y = 238 + 56 * index
            nx, ny = 29 + 424 * (index % 2), 886 + 56 * (index // 2)
            row = place((38, y, 270, 50), (nx, ny, 408, 50))
            chip = place((50, y + 12, 26, 26), (nx + 12, ny + 12, 26, 26))
            title = place((89, y + 1, 200, 48), (nx + 51, ny + 1, 340, 48))
            binding = f"san14.legend{index}"
            visible = f"{binding}.visible"
            parts = [
                surface(row, "well", need_bind=visible),
                surface(row, "primary", need_bind=f"{binding}.player"),
                {"type": "image", "src_bind": f"{binding}.color", "need_bind": visible,
                 **chip.fields()},
                label(title, "", color=CREAM, scale=8, bind_text=f"{binding}.name",
                      wrap_width=title.standard.w, wrap_width_alt=title.compact.w,
                      max_lines=1, text_center_h=48, need_bind=visible),
            ]
            widgets.extend(dict(part, repeat=1, scroll="legend") for part in parts)
    widgets.append(label(area, "等待战略地图", scale=8, color=GREY, align="center",
                         text_center_h=640, **({"need_bind": "!san14.faction_map.available"} if live else {})))
    scroll = {"id": "legend", "rect": [35, 235, 285, 690], "rect_alt": [28, 883, 844, 245],
              "bar": "#FFAF8756", "bar_w": 5, "content_h": 0,
              "content_h_bind": "san14.faction_legend.height"}
    return {"id": "faction_map", "widgets": widgets, "scrolls": [scroll]}


def build_menu(edition: str, library: Path | None = None) -> dict:
    catalog = menu_catalog()[edition]
    complete = edition == "complete"
    title = "势力命令" if complete else "势力指令"
    package_name = NAME + ("CE" if complete else "PK")
    ordered = sorted(catalog, key=lambda category: category["id"] != "officers")
    actions = {f"show_{category['id']}": {"kind": "page", "page": category["id"]}
               for category in ordered}
    actions["show_home"] = {"kind": "page", "page": "home"}
    actions["show_faction_map"] = {"kind": "page", "page": "faction_map"}
    rank = "san14.campaign_visible" if library else RANK
    actions["show_campaign"]["enabled_bind"] = rank

    live = library is not None
    pages = [home_page(title, live), faction_map_page(live)]
    for active in ordered:
        campaign = active["id"] == "campaign"
        campaign_gate = {"need_bind": rank} if campaign else {}
        widgets = [
            surface(place((12, 12, 1256, 936), (12, 12, 876, 1136)), "base"),
            *status_bar(live),
            *subpage_header(title),
            surface(place((337, 173, 901, 753), (29, 350, 842, 780)), "well"),
        ]
        for index, category in enumerate(catalog):
            category_id = category["id"]
            current = category_id == active["id"]
            skin, color = ("gold", INK) if current else ("lacquer", CREAM)
            action = f"show_{category_id}"
            widgets += tile(category_position(index), category["name"], skin,
                            action=action, color=color, scale=10, align="center", need_bind=rank)
            if category_id != "campaign":
                widgets += tile(category_position(index - 1), category["name"], skin,
                                action=action, color=color, scale=10, align="center", need_bind=f"!{rank}")
        if library:
            widgets += live_rows(active["id"], active["items"], actions)
        else:
            for index, item in enumerate(active["items"]):
                unavailable = complete and item == "介绍"
                pair = tile(command_position(index), item, "disabled" if unavailable else "paper",
                            color=GREY if unavailable else INK, **campaign_gate)
                widgets += [dict(widget, scroll="commands") for widget in pair]
        category_index = CATEGORY_IDS.index(active["id"])
        scroll = {"id": "commands", "rect": [337, 173, 901, 753],
                  "rect_alt": [33, 357, 834, 766], "bar": "#FFAF8756", "bar_w": 5,
                  "content_h": 753}
        if live:
            scroll["content_h_bind"] = f"san14.scroll{category_index}.height"
        pages.append({"id": active["id"], "widgets": widgets, "scrolls": [scroll]})

    manifest = {"format": 1, "title_id": TITLE_ID, "name": package_name, "min_runtime": 25,
            "canvas_w": STANDARD[0], "canvas_h": STANDARD[1],
            "canvas_alt": {"w": COMPACT[0], "h": COMPACT[1], "when": "narrow"},
            "background": "#FF211611", "font": "file:type/serif.mfnt", "font_atlas": "file:type/serif.png",
            "nav": {"enabled": False}, "actions": actions, "pages": pages}
    if library:
        actions["open_information"] = {"kind": "module", "action": "shortcut", "argument": 1,
                                       "enabled_bind": "san14.information_ready"}
        manifest["flags"] = {"san14.edition": 2 if complete else 1}
        manifest["requires_module"] = True
        manifest["module"] = {
            "abi": 1, "build_ids": [BUILD_ID],
            "libraries": {"android-arm64-v8a": {
                "path": f"modules/android-arm64-v8a/{TITLE_ID}.so",
                "sha256": hashlib.sha256(library.read_bytes()).hexdigest(),
            }},
        }
        manifest["enforce_gate"] = {"point": "san14.press_pending", "max": 1}
        manifest["enforce"] = []
        for token, state in (("Y", "y"), ("DUp", "up"), ("DDown", "down"), ("A", "a"), ("B", "b"),
                             ("ZR", "information")):
            key = f"san14.press.{state}"
            actions[key] = {"kind": "button", "button": token, "frames": 4, "enabled_bind": key}
            manifest["enforce"].append({"action": key, "every_ms": 1})
    return manifest


def collect_texts(manifest: dict) -> set[str]:
    texts = {"0123456789,:%—°C CPU GPU FPS -年月上中下旬充电上屏原生"}
    texts.add((ROOT / "assets" / "faction-name-glyphs.txt").read_text(encoding="utf-8"))
    for page in manifest["pages"]:
        for widget in page["widgets"]:
            texts.add(widget.get("text", ""))
            texts.update(widget.get("text_map", {}).values())
    return texts


def package_live(source: Path, output: Path, manifest: dict) -> Path:
    meta = {
        "format": 1, "type": "dual-screen-mod", "title_id": TITLE_ID,
        "name": manifest["name"], "version": VERSION, "min_runtime": manifest["min_runtime"],
    }
    archive = output / f"{TITLE_ID}-{manifest['name']}-{VERSION}.dsmod.zip"
    entries = [
        "dualscreen/manifest.json", "dualscreen/type/OFL.txt", "dualscreen/type/serif.mfnt",
        "dualscreen/type/serif.png", f"dualscreen/modules/android-arm64-v8a/{TITLE_ID}.so",
        *(f"dualscreen/art/{name}.png" for name in SKINS),
        *(f"dualscreen/icons/{name}.png" for name in ICONS),
    ]
    with tempfile.TemporaryDirectory(dir=output) as temp:
        pending = Path(temp) / archive.name
        with ZipFile(pending, "w", ZIP_DEFLATED) as bundle:
            bundle.write(ROOT.parent / "LICENSE", "LICENSE")
            bundle.writestr("package.json", json.dumps(meta, ensure_ascii=False))
            for entry in sorted(entries):
                bundle.write(source / entry, entry)
        pending.replace(archive)
    return archive


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--font", type=Path, required=True, help="NotoSerifSC-Bold.otf")
    parser.add_argument("--font-license", type=Path, required=True, help="Noto Serif CJK SIL OFL notice")
    parser.add_argument("--edition", choices=("complete", "pk"), default="complete")
    parser.add_argument("--android-module", type=Path, help="optional Android arm64 module for the live layout fixture")
    parser.add_argument("--package", action="store_true", help="export the Android live test package for the Complete Edition")
    parser.add_argument("--output", type=Path, default=ROOT.parent / "dist")
    args = parser.parse_args()
    if args.package and (not args.android_module or args.edition != "complete"):
        parser.error("--package requires the Complete Edition and --android-module")
    manifest = build_menu(args.edition, args.android_module)
    fixture = "live-layout-fixtures" if args.android_module else "layout-fixtures"
    ds = args.output.resolve() / fixture / args.edition / "dualscreen"
    ds.mkdir(parents=True, exist_ok=True)
    (ds / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False, separators=(",", ":")) + "\n", encoding="utf-8")
    paint_assets(ds)
    make_font(ds, args.font, collect_texts(manifest))
    shutil.copyfile(args.font_license, ds / "type" / "OFL.txt")
    if args.android_module:
        library = ds / f"modules/android-arm64-v8a/{TITLE_ID}.so"
        library.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(args.android_module, library)
    print(package_live(ds.parent, args.output.resolve(), manifest) if args.package else ds / "manifest.json")


if __name__ == "__main__":
    main()
