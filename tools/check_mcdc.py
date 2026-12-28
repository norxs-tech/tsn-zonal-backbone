#!/usr/bin/env python3
"""Measure MC/DC of the unit tests with GCC 14 and compare it with the coverage record.

    python3 tools/check_mcdc.py [build directory]

Builds the tests with -fcondition-coverage, runs them and reads the result of gcov. In a decision
with several conditions, each condition has to be shown to decide the outcome alone. A decision
with one condition has to have been true and false. An exception is a row of a table in
docs/coverage_record.md: | `file` | `decision` | reason |

GCC is used because Clang 18 does not record a decision in front of a conditional operator that
selects an object, as in `return (a && b) ? Status::Ok() : Status::Err(code);`.

Exit code 0: complete except for the listed decisions. 1: something is open that is not listed,
or a listed decision is complete. 2: the build or a test has failed.

SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
Copyright (c) 2026 norxs Technology LLC. All rights reserved.
"""
import json
import pathlib
import re
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
RECORD = ROOT / 'docs' / 'coverage_record.md'
OPTIONS = ['-DNORXS_BUILD_TESTS=ON']
SCOPE = r'(?:src|include)/'

FLAGS = '-O0 --coverage -fcondition-coverage'


def run(command, **options):
    """Runs a command. Prints its output and stops the program if it fails."""
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)
    if result.returncode != 0:
        print(result.stdout[-3000:], result.stderr[-3000:], sep='\n')
        sys.exit(2)
    return result.stdout


def measure(build):
    """Builds and runs the tests. Returns the decisions: (file, line, text, conditions, open ones)."""
    run(['cmake', '-S', ROOT, '-B', build, '-G', 'Ninja', '-DCMAKE_BUILD_TYPE=Debug', *OPTIONS,
         '-DCMAKE_CXX_COMPILER=g++-14', f'-DCMAKE_CXX_FLAGS={FLAGS}'])
    run(['cmake', '--build', build, '--clean-first'])
    for old in build.rglob('*.gcda'):
        old.unlink()
    run(['ctest', '--test-dir', build, '--output-on-failure'])

    found = {}
    for data in sorted(build.rglob('*.gcda')):
        report = json.loads(run(['gcov-14', '--json-format', '--conditions', '--stdout', data], cwd=build))
        for entry in report['files']:
            path = (pathlib.Path(report['current_working_directory']) / entry['file']).resolve()
            name = path.relative_to(ROOT).as_posix() if path.is_relative_to(ROOT) else ''
            if not re.match(SCOPE, name):
                continue
            for line in entry['lines']:
                for index, decision in enumerate(line.get('conditions', [])):
                    # A header belongs to several programs. One of them is enough.
                    key = (name, line['line_number'], index, decision['count'] // 2)
                    missing = ({('true', i) for i in decision['not_covered_true']}
                               | {('false', i) for i in decision['not_covered_false']})
                    found[key] = found.get(key, missing) & missing

    sources = {name: (ROOT / name).read_text(encoding='utf-8').splitlines() for name, *_ in found}
    return [(name, line, ' '.join(sources[name][line - 1].split()), count, len({i for _, i in missing}))
            for (name, line, _, count), missing in sorted(found.items())]


def listed():
    """The exceptions in the coverage record: file and source line."""
    text = RECORD.read_text(encoding='utf-8') if RECORD.exists() else ''
    return re.findall(r'^\| `([^`]+)` \| `([^`]+)` \|', text, re.MULTILINE)


def main():
    build = pathlib.Path(sys.argv[1] if len(sys.argv) > 1 else ROOT / 'build' / 'mcdc').resolve()
    decisions = measure(build)
    exceptions = listed()
    findings = 0

    print(f"{'file':40}{'several conditions':>20}{'one condition':>16}")
    totals = [0, 0, 0, 0]
    for name in sorted({file for file, *_ in decisions}):
        several = [(count, missing) for file, _, _, count, missing in decisions if file == name and count > 1]
        single = [missing for file, _, _, count, missing in decisions if file == name and count == 1]
        row = [sum(c - m for c, m in several), sum(c for c, _ in several), single.count(0), len(single)]
        totals = [a + b for a, b in zip(totals, row)]
        print(f"{name:40}{f'{row[0]}/{row[1]}':>20}{f'{row[2]}/{row[3]}':>16}")
    print(f"{'total':40}{f'{totals[0]}/{totals[1]}':>20}{f'{totals[2]}/{totals[3]}':>16}")

    for name, line, text, count, missing in decisions:
        if missing > 0:
            if (name, text) in exceptions:
                exceptions.remove((name, text))
            else:
                findings += 1
                print(f'open: {name}:{line}: {missing} of {count} condition(s): {text}')
    for name, text in exceptions:
        findings += 1
        print(f'listed in {RECORD.name}, but not open: {name}: {text}')
    print(f'{findings} finding(s)')
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
