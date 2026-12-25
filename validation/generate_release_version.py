#!/usr/bin/env python3
"""Generate ordinary release identity from a clean, pinned Git checkout."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import tempfile


def git(root, *args):
    return subprocess.check_output(['git', '-C', str(root), *args], text=True, timeout=15).strip()


def render(commit, number):
    if not re.fullmatch(r'[0-9a-f]{40}', commit):
        raise ValueError('full Git commit required')
    if not 1 <= number <= 65534:
        raise ValueError('invalid assembly build number')
    version = f'0.13.{number}'
    identity = f'{version}-{commit[:12]}'
    return f'''// Generated release identity; do not edit.
[assembly: System.Reflection.AssemblyVersion("{version}")]
[assembly: System.Reflection.AssemblyFileVersion("{version}")]
[assembly: System.Reflection.AssemblyInformationalVersion("{identity}")]
namespace TS3AudioBot.Environment
{{
    partial class BuildData
    {{
        partial void GetDataInternal()
        {{
            this.Version = "{identity}";
            this.Branch = "mssv-hybrid";
            this.CommitSha = "{commit}";
            this.BuildConfiguration = "Release";
        }}
    }}
}}
'''


def generate(root, output, expected_commit, configuration):
    root = root.resolve(strict=True)
    if configuration != 'Release':
        raise ValueError('Release configuration required')
    if not re.fullmatch(r'[0-9a-f]{40}', expected_commit):
        raise ValueError('full expected commit required')
    if git(root, 'rev-parse', 'HEAD') != expected_commit:
        raise ValueError('source commit mismatch')
    if git(root, 'status', '--porcelain', '--untracked-files=no', '--ignore-submodules=none'):
        raise ValueError('tracked checkout or submodule is dirty')
    baseline = git(root, 'show', 'HEAD:build_number.txt')
    if not re.fullmatch(r'[0-9]{1,5}', baseline):
        raise ValueError('invalid tracked build number')
    content = render(expected_commit, int(baseline) + 1)
    output = output.resolve()
    obj = (root / 'TS3AudioBot' / 'obj').resolve()
    if obj not in output.parents or output.name != 'Version.g.cs':
        raise ValueError('output must be Version.g.cs inside project obj')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.NamedTemporaryFile(mode='w', encoding='utf-8', newline='\n',
                                     dir=output.parent, delete=False) as handle:
        temp = Path(handle.name)
        try:
            handle.write(content)
            handle.flush()
            os.replace(temp, output)
        finally:
            temp.unlink(missing_ok=True)
    return content


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--root', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    generate(args.root, args.output, os.environ.get('MSSV_RELEASE_COMMIT', ''),
             os.environ.get('MSSV_RELEASE_CONFIGURATION', ''))
