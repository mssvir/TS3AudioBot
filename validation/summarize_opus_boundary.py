"""Summarize an isolated Opus ABBA benchmark receipt, without claiming a speedup."""
import argparse
import json
import math
import re
import statistics
from pathlib import Path


WORKLOADS = {(1, 1920), (1, 137), (1, 15360), (2, 3840), (2, 137), (2, 30720)}
ORDER = ['managed', 'native', 'native', 'managed']


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def summarize(receipt):
    require(isinstance(receipt, dict) and receipt.get('state') == 'HYBRID_OPUS_BOUNDARY_BENCHMARK_PASS', 'invalid receipt state')
    require(receipt.get('production_deploy') is False and receipt.get('pids_max_delta') == 0, 'invalid isolation result')
    for key, length in [('source_commit', 40), ('native_image_sha256', 64)]:
        value = receipt.get(key)
        require(isinstance(value, str) and re.fullmatch('[a-f0-9]{%d}' % length, value), 'invalid ' + key)
    rows = receipt.get('samples')
    require(receipt.get('workloads') == 6 and isinstance(rows, list) and len(rows) == 24, 'expected six ABBA workloads')
    groups = {}
    for row in rows:
        require(isinstance(row, dict), 'invalid sample')
        for key in ('channels', 'chunk_bytes', 'frames', 'packet_bytes', 'managed_allocated_bytes'):
            require(type(row.get(key)) is int, 'invalid ' + key)
        key = (row['channels'], row['chunk_bytes'])
        require(key in WORKLOADS and row['frames'] == 128 and row['packet_bytes'] > 0 and row['managed_allocated_bytes'] >= 0, 'invalid workload')
        elapsed = row.get('elapsed_us')
        require(type(elapsed) in (int, float) and math.isfinite(elapsed) and elapsed > 0, 'invalid elapsed time')
        digest = row.get('digest')
        require(isinstance(digest, str) and re.fullmatch('[a-f0-9]{16}', digest), 'invalid digest')
        groups.setdefault(key, []).append(row)
    require(set(groups) == WORKLOADS, 'missing workload')
    results = []
    for key, group in sorted(groups.items()):
        require([row.get('backend') for row in group] == ORDER, 'incorrect ABBA order')
        require(len({(row['packet_bytes'], row['digest']) for row in group}) == 1, 'output mismatch')
        managed = [group[i] for i in (0, 3)]
        native = [group[i] for i in (1, 2)]
        m = [row['elapsed_us'] / row['frames'] for row in managed]
        n = [row['elapsed_us'] / row['frames'] for row in native]
        ratio = statistics.median(n) / statistics.median(m)
        results.append(dict(channels=key[0], chunk_bytes=key[1],
                            managed_us_per_frame=m, native_us_per_frame=n,
                            native_to_managed_median_ratio=ratio,
                            managed_allocated_bytes=[row['managed_allocated_bytes'] for row in managed],
                            native_managed_allocated_bytes=[row['managed_allocated_bytes'] for row in native],
                            packet_bytes=group[0]['packet_bytes'], digest=group[0]['digest']))
    return dict(source_commit=receipt['source_commit'], native_image_sha256=receipt['native_image_sha256'],
                results=results, scope='isolated harness, two samples per backend per workload',
                excludes=['native heap', 'setup costs', 'production adapter', 'whole-service CPU/RSS'],
                production_claim=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('receipt', type=Path, help='JSON receipt only, not a workflow log')
    args = parser.parse_args()
    try:
        require(args.receipt.is_file() and args.receipt.stat().st_size <= 1024 * 1024, 'invalid input file')
        print(json.dumps(summarize(json.loads(args.receipt.read_text(encoding='utf-8'))), indent=2, allow_nan=False))
    except (OSError, ValueError, OverflowError) as error:
        parser.exit(2, 'Invalid benchmark receipt: %s\n' % error)


if __name__ == '__main__':
    main()
