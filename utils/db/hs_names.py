"""Storage names for the four-schema import. Never infer the owner of a custom table."""
from __future__ import annotations

from pathlib import Path
import re

ROOT = Path(__file__).resolve().parents[2]


def registry():
    source = (ROOT / "common/database/db_roles.cpp").read_text(encoding="utf-8")
    block = re.search(r"\bkCompactNames\s*=\s*\{(.*?)\n\};", source, re.S)
    if not block:
        raise ValueError("Review the C++ physical table name registry")
    mapping = {}
    for line in block[1].strip().splitlines():
        match = re.fullmatch(r'\s*\{"([a-z0-9_]{1,64})", "([a-z0-9_]{1,64})"\},', line)
        if not match:
            raise ValueError("Expected a literal pair in kCompactNames")
        old, new = match.groups()
        if old in mapping or new in mapping.values() or new.startswith("character_"):
            raise ValueError(f"Invalid or duplicate mapping for {old}")
        mapping[old] = new
    if mapping.keys() & set(mapping.values()):
        raise ValueError("Chained table renames are unsupported")
    if mapping.get("character_data") != "characters" or mapping.get("spells_new") != "spells":
        raise ValueError("Incomplete physical name registry")
    return mapping


def renames(layout, existing_views=()):
    """All logical names stay reserved for old queries, including cross-role views."""
    mapping = registry()
    reserved = {t.lower() for t in (*layout, *existing_views)}
    changes = {}
    for t, role in layout.items():
        if t.lower() in mapping and t != t.lower():
            raise ValueError(f"Review mixed-case source {t}")
        if t not in mapping:
            continue
        if role != ("content" if t == "spells_new" else "character"):
            raise ValueError(f"Unexpected owner of {t}")
        name = mapping[t]
        # Only Character gets the entire old namespace. An old Character.spells,
        # for example, is distinct from the new Content.spells.
        if (role == "character" and name in reserved) or any(
                other.lower() == name and owner == role for other, owner in layout.items()):
            raise ValueError(f"Cannot rename {t} to occupied {role}.{name}")
        changes[t] = name
    return changes


def aliases(layout, changes):
    """Yield (view role, old name, base role, physical name), with no view chains."""
    for t, role in layout.items():
        physical = changes.get(t, t)
        if role != "character" or t in changes:
            yield "character", t, role, physical
        if role != "character" and t in changes:
            yield role, t, role, physical
