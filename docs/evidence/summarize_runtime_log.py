#!/usr/bin/env python3
"""Summarize saved overlay logs without treating a target ID as a boolean."""
import argparse
from collections import Counter, defaultdict
import hashlib
import json
import math
from pathlib import Path
import re
import statistics


def number(value):
    try:
        value = float(value)
        return value if math.isfinite(value) else None
    except (TypeError, ValueError):
        return None


def target_present(row):
    value = row.get('aim_target')
    if value is None:
        return False
    try:
        return int(value, 16 if value.lower().startswith('0x') else 10) != 0
    except ValueError:
        return False


def metrics(rows):
    result = {}
    for key in ('fps', 'sample_hz', 'sample_ms', 'sample_age_ms',
                'bones', 'boxes', 'enemies'):
        values = [v for row in rows if (v := number(row.get(key))) is not None]
        if values:
            result[key] = {'min': min(values), 'median': statistics.median(values),
                           'max': max(values)}
    return result


def trigger_condition(row):
    mode = row.get('aim_trigger')
    if mode == 'always':
        return True
    if mode == 'fire':
        return row['local_fire'] == '1' if 'local_fire' in row else None
    if mode == 'scope':
        return row['local_scope'] == '1' if 'local_scope' in row else None
    if mode == 'scope-or-fire':
        if row.get('local_fire') == '1' or row.get('local_scope') == '1':
            return True
        if 'local_fire' in row and 'local_scope' in row:
            return False
    return None


def activation_checks(row):
    checks = {'gun_weapon': row['local_weapon'] in ('1', '2')
              if 'local_weapon' in row else None,
              'trigger_condition': trigger_condition(row)}
    for name, key, expected in (
        ('configured_enabled', 'aim_enabled', '1'),
        ('menu_closed', 'aim_paused', '0'),
        ('gyro_ready', 'gyro_ready', '1'),
        ('valid_snapshot', 'valid', '1'),
        ('logged_trigger_eligible', 'aim_triggered', '1'),
        ('effective_enabled', 'aim_effective', '1'),
    ):
        checks[name] = row[key] == expected if key in row else None
    age = number(row.get('sample_age_ms'))
    checks['fresh_snapshot'] = 0 <= age <= 100 if age is not None else None
    return checks


def summarize(path):
    data = path.read_bytes()
    lines = data.decode('utf-8').splitlines()
    parsed = []
    for line_number, line in enumerate(lines, 1):
        fields = dict(re.findall(r'\b([A-Za-z_][A-Za-z0-9_]*)=([^\s]+)', line))
        if fields:
            parsed.append((line_number, line.split()[0].split('=')[0], fields))
    intervals = [row for _, kind, row in parsed if kind == 'fps']
    actions = [row for _, kind, row in parsed if kind == 'action_ms']
    target_counts = Counter()
    targets_by_kind = defaultdict(Counter)
    check_counts = defaultdict(Counter)
    missing_rows = Counter()
    violations = []
    observations = defaultdict(lambda: Counter(records=0, nonzero_target_records=0))
    for line_number, kind, row in parsed:
        if kind not in ('fps', 'action_ms'):
            continue
        mode = row.get('aim_trigger', 'unrecorded')
        state = ('weapon=' + row.get('local_weapon', 'unrecorded') +
                 ' fire=' + row.get('local_fire', 'unrecorded') +
                 ' scope=' + row.get('local_scope', 'unrecorded'))
        observations[(mode, state)]['records'] += 1
        if not target_present(row):
            continue
        observations[(mode, state)]['nonzero_target_records'] += 1
        target_counts[mode] += 1
        targets_by_kind[kind][mode] += 1
        checks = activation_checks(row)
        # action_ms rows lack snapshot/gyro/menu fields; interval rows lack
        # aim_effective. Keep those unknown instead of reporting false passes.
        expected = set(checks) - ({'effective_enabled'} if kind == 'fps' else set())
        failures = []
        for name in sorted(expected):
            passed = checks[name]
            check_counts[name]['not_recorded' if passed is None else
                               'passed' if passed else 'failed'] += 1
            if passed is False:
                failures.append(name)
        if any(checks[name] is None for name in expected):
            missing_rows[kind] += 1
        if failures:
            violations.append({'line_number': line_number, 'kind': kind,
                               'aim_trigger': mode, 'aim_target': row['aim_target'],
                               'failed_checks': failures})
    stale_violations = []
    for line_number, kind, row in parsed:
        if kind != 'fps':
            continue
        age = number(row.get('sample_age_ms'))
        if age is not None and age > 100 and any(
            (number(row.get(key)) or 0) > 0
            for key in ('bones', 'boxes', 'bars', 'labels', 'enemies')
        ):
            stale_violations.append(line_number)
    valid = [row for row in intervals if row.get('valid') == '1']
    return {
        'schema_version': 2,
        'source': path.name,
        'source_sha256': hashlib.sha256(data).hexdigest(),
        'records': len(lines),
        'per_second_records': len(intervals),
        'action_records': len(actions),
        'valid_interval_records': len(valid),
        'invalid_interval_records': sum(row.get('valid') == '0' for row in intervals),
        'metrics': metrics(intervals),
        'valid_interval_metrics': metrics(valid),
        'interval_records_by_part': dict(Counter(row.get('aim_part', 'unrecorded')
                                                 for row in intervals)),
        'interval_records_by_free_for_all': dict(Counter(row.get('free_for_all', 'unrecorded')
                                                         for row in intervals)),
        'target_records_by_trigger': dict(sorted(target_counts.items())),
        'target_records_by_kind': {kind: dict(sorted(counts.items()))
                                   for kind, counts in sorted(targets_by_kind.items())},
        'activation_checks': {name: dict(counts) for name, counts in sorted(check_counts.items())},
        'target_records_with_missing_checks': dict(missing_rows),
        'activation_invariant_violations': violations,
        'trigger_state_observations': [dict(aim_trigger=mode, state=state, **counts)
                                       for (mode, state), counts in sorted(observations.items())],
        'stale_drawing_or_count_violations': stale_violations,
        'configuration_changes': [row for _, kind, row in parsed if kind == 'draw_config'],
        'last_interval': intervals[-1] if intervals else None,
        'last_record': parsed[-1][2] if parsed else None,
        'limits': [
            'A nonzero aim_target is a target ID/address, not the literal value 1.',
            'Counts describe logged observations, not unique players or every render frame.',
            'Action-change records omit validity, age, gyro-ready and menu-state fields; missing checks remain unverified.',
            'No observed violation does not prove correctness for unlogged frames or all modes/models.',
            'FPS measures overlay presents, not game FPS; sample_hz measures successful reader samples.',
        ],
    }


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('log', type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    result = summarize(args.log)
    args.output.write_text(json.dumps(result, ensure_ascii=False, indent=2) + '\n', encoding='utf-8')
    print(json.dumps({key: result[key] for key in (
        'source', 'per_second_records', 'valid_interval_records',
        'target_records_by_trigger', 'activation_invariant_violations',
        'stale_drawing_or_count_violations')}, ensure_ascii=False))
