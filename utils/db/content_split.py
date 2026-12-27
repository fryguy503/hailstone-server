#!/usr/bin/env python3
"""Emit MariaDB SQL for a stopped server. Pipe to a batch client WITHOUT --force."""
import argparse
import re
from pathlib import Path

import hs_names

ROOT = Path(__file__).resolve().parents[2]


def inventory():
    # Fail closed when the C++ inventory format changes. Only literal names are accepted.
    schema = (ROOT / 'common/database_schema.h').read_text(encoding='utf-8')
    tables = set()
    for method in ('GetContentTables', 'GetExtraContentTables', 'GetMercTables'):
        block = re.search(r'\b' + method + r'\(\)\s*\{\s*return\s*\{([^{}]+)\};\s*\}', schema)
        if not block:
            raise ValueError(f'review changed C++ inventory in {method}')
        names = literals(block.group(1))
        if len(names) != len(set(names)) or tables.intersection(names):
            raise ValueError(f'duplicate content table in {method}')
        tables.update(names)
    if not {'items', 'zone', 'hs_content_meta', 'hs_quest', 'merc_types', 'bot_starting_items'} <= tables:
        raise ValueError('incomplete content inventory')
    # The conversion starts with logical names. The native registry describes the v1 base tables.
    return hs_names.logical_names(tables)


def literals(block):
    block = re.sub(r'//[^\n]*', '', block)
    if not re.fullmatch(r'\s*"[a-z0-9_]+"(?:\s*,\s*"[a-z0-9_]+")*\s*,?\s*', block):
        raise ValueError('review changed C++ table list')
    return re.findall(r'"([a-z0-9_]+)"', block)


def name(value):
    if not re.fullmatch('[A-Za-z0-9_]{1,64}', value):
        raise ValueError('invalid SQL identifier')
    return value


def generate(mode, player, content, present):
    if mode not in ('apply', 'undo'):
        raise ValueError('expected apply or undo')
    p, c = name(player), name(content)
    if p.lower() == c.lower():
        raise ValueError('schemas must be distinct')
    tables = sorted(inventory() & set(present))
    if not {'items', 'zone', 'npc_types', 'hs_content_meta', 'hs_quest'} <= set(tables):
        raise ValueError('missing core content tables')
    source, dest = (c, p) if mode == 'undo' else (p, c)
    names = ','.join(f"'{t}'" for t in tables)
    def guard(condition, message):
        return f"IF {condition} THEN SIGNAL SQLSTATE '45000' SET MESSAGE_TEXT='{message}'; END IF;\n"
    sql = 'SET SESSION lock_wait_timeout=10;\nDELIMITER //\nBEGIN NOT ATOMIC\n'
    sql += guard(f"(SELECT COUNT(*) FROM information_schema.tables WHERE table_schema='{source}' AND table_name IN ({names}) AND engine='InnoDB' AND table_type='BASE TABLE') <> {len(tables)}", 'source drift or non-InnoDB tables')
    sql += guard(f"EXISTS(SELECT 1 FROM information_schema.triggers WHERE trigger_schema='{source}' AND event_object_table IN ({names}))", 'move blocked by triggers')
    if mode == 'apply':
        sql += guard(f"EXISTS(SELECT 1 FROM information_schema.tables WHERE table_schema='{c}')", 'content schema must be empty')
    else:
        sql += guard(f"EXISTS(SELECT 1 FROM information_schema.tables WHERE table_schema='{p}' AND table_name IN ({names}) AND table_type <> 'VIEW')", 'player table collision')
        sql += guard(f"EXISTS(SELECT 1 FROM information_schema.tables WHERE table_schema='{c}' AND table_name NOT IN ({names}))", 'additional content tables require review')
    sql += 'END//\nDELIMITER ;\n'
    if mode == 'undo':
        sql += 'DROP VIEW IF EXISTS ' + ','.join(f'`{p}`.`{t}`' for t in tables) + ';\n'
    sql += 'RENAME TABLE\n' + ',\n'.join(f'`{source}`.`{t}` TO `{dest}`.`{t}`' for t in tables) + ';\n'
    if mode == 'apply':
        for t in tables:
            sql += f'CREATE ALGORITHM=MERGE SQL SECURITY INVOKER VIEW `{p}`.`{t}` AS SELECT * FROM `{c}`.`{t}`;\n'
    return sql


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('mode', choices=['apply', 'undo'])
    parser.add_argument('player')
    parser.add_argument('content')
    parser.add_argument('manifest', type=Path, help='saved list of original player base tables, one name per line')
    args = parser.parse_args()
    print(generate(args.mode, args.player, args.content, args.manifest.read_text().splitlines()))
