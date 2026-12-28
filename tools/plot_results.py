#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-norxs-RI-1.0
# SPDX-FileCopyrightText: (c) 2026 norxs Technology LLC <contact@norxs.com>
"""
@file       plot_results.py
@brief      Draws the figures of the README from the results of the tests.
@author     norxs-lab
@copyright  (c) 2026 norxs Technology LLC. All rights reserved.

  mkdir -p results
  (cd results && NORXS_RESULTS=1 ../build/norxs-tsn-tests)
  python3 tools/plot_results.py results          # writes docs/img
  python3 tools/plot_results.py --check results  # compares
  python3 tools/plot_results.py --run build/norxs-tsn-tests  # runs the tests and compares, used by ctest
"""

import argparse
import csv
import os
import re
import subprocess
import sys
import tempfile

WIDTH = 976
HEIGHT = 424
LEFT, RIGHT, TOP, BOTTOM = 84, 930, 112, 356
INK, GREY, BLUE, STEEL, RED, RULE = '#10151f', '#4a5568', '#0869c9', '#7f9db5', '#c8261c', '#dde2e9'
STYLE = """
.bg{fill:#fff;stroke:#dde2e9}
text{font-family:'IBM Plex Sans','Segoe UI',Roboto,Helvetica,Arial,sans-serif;fill:#4a5568;font-size:13px}
.title{font-size:16px;font-weight:600;fill:#10151f}
.name{font-weight:600;fill:#10151f}
"""


class Axis:
    """A linear scale from values to pixels."""

    def __init__(self, low, high, start, end):
        self.low, self.high, self.start, self.end = low, high, start, end

    def __call__(self, value):
        return self.start + (value - self.low) * (self.end - self.start) / (self.high - self.low)


def text(x, y, content, anchor='start', cls=''):
    return '<text x="%.1f" y="%.1f" text-anchor="%s"%s>%s</text>' % (
        x, y, anchor, ' class="%s"' % cls if cls else '', content)


def line(points, color, width=2.0, dash=''):
    path = ' '.join('%.1f,%.1f' % p for p in points)
    return '<polyline points="%s" fill="none" stroke="%s" stroke-width="%g" stroke-linejoin="round"%s/>' % (
        path, color, width, ' stroke-dasharray="%s"' % dash if dash else '')


def grid(x, y, x_ticks, y_ticks, x_label, y_label):
    """Horizontal grid lines, tick labels and the names of the axes."""
    out = []
    for value in y_ticks:
        out.append(line([(LEFT, y(value)), (RIGHT, y(value))], RULE if value != y.low else GREY, 1.0))
        out.append(text(LEFT - 10, y(value) + 4.5, '{:,}'.format(value), 'end'))
    for value in x_ticks:
        out.append(line([(x(value), BOTTOM), (x(value), BOTTOM + 5)], GREY, 1.0))
        out.append(text(x(value), BOTTOM + 21, '{:,}'.format(value), 'middle'))
    out.append(text(RIGHT, BOTTOM + 44, x_label, 'end'))
    out.append(text(LEFT - 56, TOP - 16, y_label))
    return out


def figure(title, description, body):
    return '\n'.join([
        '<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d" role="img" aria-labelledby="t d">'
        % (WIDTH, HEIGHT, WIDTH, HEIGHT),
        '<title id="t">%s</title>' % title,
        '<desc id="d">%s</desc>' % description,
        '<style>%s</style>' % STYLE,
        '<rect class="bg" x="0.5" y="0.5" width="%d" height="%d" rx="6"/>' % (WIDTH - 1, HEIGHT - 1),
        text(28, 36, title, cls='title')] + body + ['</svg>', ''])


def rows(directory, name):
    with open(os.path.join(directory, name), newline='', encoding='utf-8') as file:
        return [{key: float(value) for key, value in row.items()} for row in csv.DictReader(file)]


def same(drawn, stored):
    """Equal text, and numbers that differ by a quarter of a pixel at most."""
    number = re.compile(r'-?\d+\.\d+')
    a, b = number.findall(drawn), number.findall(stored)
    return (number.sub('#', drawn) == number.sub('#', stored)
            and all(abs(float(p) - float(q)) <= 0.25 for p, q in zip(a, b)))


def delay_bounds(directory):
    """Distribution of the largest simulated delay as a share of the calculated bound."""
    ratios = [100.0 * row['simulated_ns'] / row['bound_ns'] for row in rows(directory, 'delay_bounds.csv')]
    counts = [0] * 20
    for ratio in ratios:
        counts[min(int(ratio / 5.0), 19)] += 1
    x, y = Axis(0, 105, LEFT, RIGHT), Axis(0, 1000, BOTTOM, TOP)
    if max(counts) > y.high or max(ratios) > 100.0:
        raise ValueError('a bound is exceeded or the axis is too short')
    body = grid(x, y, range(0, 101, 10), range(0, 1001, 250),
                'largest simulated delay, in % of the bound', 'comparisons')
    for i, count in enumerate(counts):
        if count:
            body.append('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="%s"/>' % (
                x(5 * i) + 1, y(count), x(5) - x(0) - 2, y(0) - y(count), BLUE))
    body.append(line([(x(100), TOP - 14), (x(100), BOTTOM)], RED, 1.6, '5 4'))
    body.append(text(x(100) - 8, TOP - 6, 'calculated bound', 'end', 'name'))
    body.append(text(28, 57, '{:,} comparisons in random schedules with random traffic. No simulated frame is later than its bound.'
                     .format(len(ratios))))
    return figure('Calculated delay bounds against a simulated switch port',
                  'Histogram. No simulated delay is above its bound.', body)


def holdover(directory):
    """Deviation of the clock after the loss of its source, and the uncertainty that it states."""
    data = rows(directory, 'holdover.csv')
    x, y = Axis(0, 2250, LEFT, RIGHT), Axis(0, 12000, BOTTOM, TOP)
    body = grid(x, y, range(0, 2251, 250), range(0, 12001, 3000), 'time since the last measurement, in ms', 'ns')
    body.append(line([(LEFT, y(10000)), (RIGHT, y(10000))], RED, 1.6, '5 4'))
    body.append(text(LEFT + 10, y(10000) - 8, 'budget of the configuration, 10,000 ns', cls='name'))
    for key, color, name in (('uncertainty_ns', BLUE, 'stated uncertainty'),
                              ('largest_deviation_ns', STEEL, 'largest deviation of 200 runs')):
        points = [(x(row['time_ns'] / 1e6), y(row[key])) for row in data]
        body.append(line(points, color, 2.4))
        body.append(text(points[11][0], points[11][1] + (28 if key == 'uncertainty_ns' else -14), name,
                         'start' if key == 'uncertainty_ns' else 'middle', 'name'))
    body.append(text(28, 57, 'Closed loop with a simulated oscillator whose rate changes by up to 1,600 ppb before the source is lost.'))
    return figure('Clock without its time source',
                  'Two rising lines. The deviation stays below the stated uncertainty, which stays below the budget.', body)


FIGURES = {'delay-bounds.svg': delay_bounds, 'holdover.svg': holdover}


def produce(program, directory):
    """Let the two evaluations write their results."""
    names = ('DelayBoundsProperty.NoSimulatedFrameIsLaterThanItsBound:'
             'Ptp.TheUncertaintyCoversTheWorstLearntRate')
    subprocess.run([program, '--gtest_brief=1', '--gtest_filter=' + names], check=True,
                   cwd=directory, env=dict(os.environ, NORXS_RESULTS='1'))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('directory', nargs='?', help='directory with the CSV files')
    source.add_argument('--run', metavar='PROGRAM', help='test program that writes the CSV files; implies --check')
    parser.add_argument('--check', action='store_true', help='compare with docs/img, write nothing')
    arguments = parser.parse_args()
    if arguments.run:
        with tempfile.TemporaryDirectory() as directory:
            produce(os.path.abspath(arguments.run), directory)
            return compare_or_write(directory, True)
    return compare_or_write(arguments.directory, arguments.check)


def compare_or_write(directory, check):
    """Draw every figure; compare it with the file in docs/img, or write that file."""
    target = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'docs', 'img')
    failed = False
    for name, draw in FIGURES.items():
        path = os.path.join(target, name)
        drawn = draw(directory)
        if not check:
            with open(path, 'w', encoding='utf-8') as file:
                file.write(drawn)
            print('wrote docs/img/%s' % name)
            continue
        with open(path, encoding='utf-8') as file:
            equal = same(drawn, file.read())
        print('docs/img/%s %s' % (name, 'agrees' if equal else 'DIFFERS from the results'))
        failed = failed or not equal
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
