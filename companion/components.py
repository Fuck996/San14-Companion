"""Reusable native widgets for the approved SAN14 layouts."""
from __future__ import annotations

from dataclasses import dataclass, replace


@dataclass(frozen=True)
class Rect:
    x: int
    y: int
    w: int
    h: int

    def inset(self, dx: int, dy: int = 0) -> Rect:
        return Rect(self.x + dx, self.y + dy, self.w - 2 * dx, self.h - 2 * dy)

    def as_list(self) -> list[int]:
        return [self.x, self.y, self.w, self.h]


@dataclass(frozen=True)
class Placement:
    standard: Rect
    compact: Rect

    def inset(self, dx: int, dy: int = 0) -> Placement:
        return Placement(self.standard.inset(dx, dy), self.compact.inset(dx, dy))

    def fields(self) -> dict:
        return {"rect": self.standard.as_list(), "rect_alt": self.compact.as_list()}


def place(standard: tuple[int, int, int, int], compact: tuple[int, int, int, int]) -> Placement:
    return Placement(Rect(*standard), Rect(*compact))


STANDARD = (1280, 960)
COMPACT = (900, 1160)
GOLD = "#FFF7D394"
CREAM = "#FFF5DFB8"
INK = "#FF3F2317"
GREY = "#FFE0D6CA"


def surface(placement: Placement, skin: str, **fields) -> dict:
    return {"type": "image", "src": f"file:art/{skin}.png", "fill": "slice",
            "slice": [4, 4, 4, 4], **placement.fields(), **fields}


def label(placement: Placement, text: str, *, scale: int = 7,
          color: str = CREAM, align: str = "left", **fields) -> dict:
    if align == "center":
        wide, tall = placement.standard, placement.compact
        placement = Placement(replace(wide, x=wide.x + wide.w // 2), replace(tall, x=tall.x + tall.w // 2))
    return {"type": "label", "text": text, "text_scale": scale,
            "color": color, "align": align, "fit_text": True, "text_min_scale": 3,
            **placement.fields(), **fields}


def tile(placement: Placement, text: str, skin: str, *, action: str | None = None,
         scale: int = 7, color: str = INK, align: str = "left", **fields) -> list[dict]:
    panel = surface(placement, skin, **fields)
    if action:
        panel["on_tap"] = action
    caption = label(placement.inset(14, 7), text, scale=scale, color=color,
                    align=align, text_center_h=min(placement.standard.h, placement.compact.h) - 14,
                    **{k: v for k, v in fields.items() if k == "need_bind"})
    return [panel, caption]


def category_position(index: int) -> Placement:
    return place((38, 188 + 103 * index, 278, 93),
                 (29 + 213 * (index % 4), 175 + 86 * (index // 4), 203, 76))


def return_position() -> Placement:
    first = category_position(0)
    return Placement(
        replace(first.standard, y=first.standard.y - first.standard.h - 10),
        replace(first.compact, y=first.compact.y - first.compact.h - 10),
    )


def command_position(index: int) -> Placement:
    row, column = divmod(index, 2)
    return place((351 + 439 * column, 188 + 147 * row, 421, 131),
                 (42, 370 + 131 * index, 816, 114))
