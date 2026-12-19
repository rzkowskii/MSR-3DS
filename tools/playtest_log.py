#!/usr/bin/env python3
"""Summarise a local copy of the latest MSR playtest logs. No card access by default.

    python3 -IB tools/playtest_log.py /path/to/local/logs [--json]

ROAD PACE counts intervals between consecutive driving submissions. The rate
is derived from the 59.83 Hz top display. It is not a scan-out measurement.
Only complete windows with one sampled view are grouped by camera. Changes
within a window cannot be apportioned from its histogram. Paired command
and GPU times describe work submitted for one frame. Time above the budget
and missed display intervals are separate measurements. The whole-session
and finish-line checks remain in check_console_log.py.
"""
import argparse
from bisect import bisect_right
from itertools import groupby
import json
import math
from pathlib import Path
import re
import sys

NAMES = ('msr.log', 'msr.previous.log', *(f'msr.{i}.log' for i in range(2, 8)))
HZ = 59.83


def parse_fields(line):
    return dict(re.findall(r'(\w+)=([^ ]+(?: [^ =]+)*)(?= \w+=|$)', line))


def number(fields, key):
    n = int(fields[key])
    if n < 0:
        raise ValueError(key)
    return n


def drive_sample(fields):
    keys = 'session attempt first last intervals vblanks one two late worst at'.split()
    sample = {k: number(fields, k) for k in keys}
    gpu = float(fields['gpu_max_ms'])
    n = sample['intervals']
    lo, hi = sample['first'], sample['last']
    one, two, late = sample['one'], sample['two'], sample['late']
    worst = sample['worst']
    if (not 0 < n <= hi - lo or one + two + late != n or not lo <= sample['at'] < hi
            or not math.isfinite(gpu) or gpu < 0 or not sample['attempt'] or not sample['session']
            or not one + 2 * two + 3 * late <= sample['vblanks'] <= one + 2 * two + worst * late
            or (late and (worst < 3 or sample['vblanks'] < one + 2 * two + 3 * (late - 1) + worst))
            or (not late and worst != (2 if two else 1))):
        raise ValueError('inconsistent interval counts')
    sample['gpu_max_ms'] = gpu
    # Older playtest builds have no lock or draw counters. A partial set
    # indicates a torn line and cannot support attributing a slow frame.
    counts = ('lock1', 'lock2', 'missed', 'at_lock', 'at_draws', 'at_tris', 'at_binds')
    times = ('at_gpu_ms', 'at_work_ms')
    if any(key in fields for key in counts + times):
        sample.update((k, number(fields, k)) for k in counts)
        a, b, missed, lock = (sample[k] for k in counts[:4])
        if (a + b > n or lock > 2 or not (n - a - b, a, b)[lock]
                or not max(0, a - one, a + b - one - two) <= missed <= min(a + b, n - one, a + late)
                or (lock and worst > lock and not missed)):
            raise ValueError('inconsistent pacing locks')
        for k in times:
            value = float(fields[k])
            if not math.isfinite(value) or (value < 0 and value != -1):
                raise ValueError('invalid timing for slowest interval')
            if value >= 0:
                sample[k] = value
        if sample.get('at_gpu_ms', 0) > gpu or (not lock and 'at_work_ms' in sample):
            raise ValueError('inconsistent timing for slowest interval')
    paired = ('pair_n', 'over1', 'over2')
    if any(k in fields for k in (*paired, 'pair_sum_ms', 'at_cmd_ms')):
        samples, over1, over2 = (number(fields, k) for k in paired)
        total = float(fields['pair_sum_ms'])
        cmd = float(fields['at_cmd_ms'])
        period = 1000 / HZ
        if (not math.isfinite(cmd) or (cmd < 0 and cmd != -1)
                or (cmd >= 0 and not sample['at_lock']) or not math.isfinite(total) or total < 0
                or not 0 <= over2 <= over1 <= samples <= sample['lock1'] + sample['lock2']
                or (not samples and total) or total + .02 < (over1 + over2) * period
                or (not over2 and total > (samples + over1) * period + .02)):
            raise ValueError('inconsistent render work')
        # Both components and the window total are rounded separately.
        if cmd >= 0 and 'at_gpu_ms' in sample:
            cost = cmd + sample['at_gpu_ms']
            if (not samples or cost > total + .02 or (samples == 1 and abs(total - cost) > .02)
                    or (not over1 and cost > period + .02) or (not over2 and cost > 2 * period + .02)):
                raise ValueError('inconsistent render work for slowest interval')
        elif samples == n:
            raise ValueError('missing paired time for slowest interval')
        if cmd >= 0:
            sample['at_cmd_ms'] = cmd
        sample.update(pair_n=samples, pair_sum_ms=total, over1=over1, over2=over2)
    return sample


def view_sample(fields):
    names = 'session attempt frame rain fog tv mirror hidden lift cars shadow_tris tread_tris beam_tris smoke_tris marker'
    view = {k: number(fields, k) for k in names.split()}
    if view['marker'] > 1 or view['mirror'] > 1 or view['lift'] > 2 or view['hidden'] > 1:
        raise ValueError('invalid camera or marker flags')
    if 'prev_gpu_ms' in fields:
        gpu = float(fields['prev_gpu_ms'])
        if not math.isfinite(gpu) or (gpu < 0 and gpu != -1):
            raise ValueError('invalid previous GPU time')
        if gpu >= 0:
            view['prev_gpu_ms'] = gpu
    for k in ('camera', 'circuit', 'variant'):
        view[k] = fields[k]
    for k in ('xyz', 'eye'):
        values = [float(x) for x in fields[k].split(',')]
        if len(values) != 3 or not all(map(math.isfinite, values)):
            raise ValueError(k)
        view[k] = values
    return view


def mark_sample(fields):
    gap = float(fields['gap_ms'])
    raw = fields['history_100us']
    history = [] if raw == '-' else [int(value) for value in raw.split(',')]
    if (not math.isfinite(gap) or gap < 0 or len(history) > 32 or
            any(n < 0 or n > 2500 for n in history)):
        raise ValueError('invalid frame history')
    return dict(gap_ms=gap, history_ms=[n / 10 for n in history], reason=fields['reason'])


COMMAND_STAGES = ('clear+sky', 'city', 'cars', 'hl+win+opp', 'transp', 'dash', 'tail')


def render_sample(line):
    """The adjacent PERF window can include menus or transitions. Keep it separate."""
    counts = re.search(r'^PERF frames=(\d+) .*? draws=(\d+)\(max (\d+)\) tris=(\d+)\(max (\d+)\) texbinds=(\d+)', line)
    gpu = re.search(r'\| gpu drawing=([\d.]+)/([\d.]+) proc=([\d.]+)/([\d.]+)', line)
    free = re.search(r'linear_min_KiB window=(\d+) run=(\d+)', line)
    if not (counts and gpu and free):
        return None
    out = dict(zip(('frames', 'draws', 'max_draws', 'triangles', 'max_triangles', 'binds'), map(int, counts.groups())))
    try:
        out.update(zip(('gpu_ms', 'max_gpu_ms', 'proc_ms', 'max_proc_ms'), map(float, gpu.groups())))
        for stage, avg in re.findall(r' (clear\+sky|city|cars|hl\+win\+opp|transp|dash|tail)=([\d.]+)/', line):
            out[stage + '_ms'] = float(avg)
        if any(not math.isfinite(v) for v in out.values()):
            return None
    except (OverflowError, ValueError):
        return None
    # On the single GX queue, drawing and recording the next commands
    # cannot overlap (qa/integration/tracks/X4.md). SDK proc may include
    # the pacing wait. Sum only the CPU stage means timed outside that wait.
    # These independent means describe the window, never a single frame.
    if out['gpu_ms'] > 0 and all(k + '_ms' in out for k in COMMAND_STAGES):
        commands = sum(out[k + '_ms'] for k in COMMAND_STAGES)
        combined = commands + out['gpu_ms']
        if math.isfinite(combined):
            out['commands_ms'] = round(commands, 2)
            out['render_sum_ms'] = round(combined, 2)
    out['min_linear_free_kib'] = int(free.group(1))
    return out


def frame_hitch(line, simulation):
    # diag.c reports draw = prep + beginwait + commands, and present
    # includes submit. GPU timing belongs to the previous submission.
    fields = dict(part.split('=', 1) for part in line.split()[2:] if '=' in part)
    sample = dict(frame=number(fields, 'frame'))
    for key in 'total input sim draw present prep beginwait commands submit services gpu_draw'.split():
        ms = float(fields[key])
        if not math.isfinite(ms) or ms < 0:
            raise ValueError(key)
        sample[key + '_ms'] = ms
    queue = number(fields, 'queuesample')
    if (queue > 1 or abs(sum(sample[k + '_ms'] for k in ('prep', 'beginwait', 'commands'))
                        - sample['draw_ms']) > 0.201 or sample['submit_ms'] > sample['present_ms']
            or any(sample[k + '_ms'] > sample['total_ms'] for k in ('input', 'sim', 'draw', 'present', 'services'))):
        raise ValueError('inconsistent frame times')
    gpu = sample.pop('gpu_draw_ms')
    if queue:
        sample['previous_gpu_ms'] = gpu
    if simulation and simulation['frame'] == sample['frame']:
        sample['simulation'] = simulation
    return sample


def sim_hitch(line):
    # race_report.c times the vehicle including sounds, camera, engine and
    # opponents. These values overlap and must not be added to the total.
    fields = parse_fields(line.partition(' (')[0])
    sample = dict(frame=number(fields, 'frame'), clock=int(fields['clock']))
    for key in 'begin vehicle sounds camera engine opp effects rules'.split():
        value = float(fields[key])
        if not math.isfinite(value) or value < 0:
            raise ValueError(key)
        sample[key + '_ms'] = value
    return sample


def motion_sample(fields):
    sample = {k: number(fields, k) for k in ('ticks', 'go', 'released', 'slot', 'tick', 'failures')}
    hz, peak = float(fields['hz']), float(fields['peak_mps'])
    if (not 20 <= hz <= 120 or not math.isfinite(peak) or peak < 0 or sample['slot'] >= 6
            or max(sample['go'], sample['released'], sample['tick']) > sample['ticks']):
        raise ValueError('grid motion')
    return dict(sample, hz=hz, peak_mps=peak)


def save_sample(fields, steps):
    out = dict(calls=number(fields, 'calls'), race=int(fields['race']), slowest=fields['slowest'])
    for key in ('total_ms', 'peak_ms', 'tail_ms', 'refill_ms'):
        value = float(fields[key])
        if not math.isfinite(value) or value < 0:
            raise ValueError('invalid save time')
        out[key] = value
    if not out['calls'] or max(out[k] for k in ('peak_ms', 'tail_ms', 'refill_ms')) > out['total_ms']:
        raise ValueError('invalid save totals')
    # Preserve repeated operations in order, including a second transaction if one occurs.
    if len(steps) != out['calls'] or (out['slowest'], out['peak_ms']) not in steps or max(t for _, t in steps) != out['peak_ms']:
        raise ValueError('missing or inconsistent save steps')
    cost = sum(t for _, t in steps) + out['refill_ms'] + out['tail_ms']
    if abs(cost - out['total_ms']) > 0.05 * (len(steps) + 3) + 1e-6:
        raise ValueError('save step times do not add up')
    return dict(out, steps=steps)


def rate_summary(windows, model):
    counts = {k: sum(w[k] for w in windows) for k in ('intervals', 'vblanks', 'one', 'two', 'late')}
    counts.update(fps=round(HZ * counts['intervals'] / counts['vblanks'], 2),
                  peak_gpu_ms=max(w['gpu_max_ms'] for w in windows))
    if all('missed' in w for w in windows):
        for k in ('lock1', 'lock2', 'missed'):
            counts[k] = sum(w[k] for w in windows)
    if all('pair_n' in w for w in windows):
        for k in ('pair_n', 'over1', 'over2'):
            counts[k] = sum(w[k] for w in windows)
        if counts['pair_n']:
            counts['mean_render_ms'] = round(sum(w['pair_sum_ms'] for w in windows) / counts['pair_n'], 2)
    if model:
        key = 'one' if model == 'new' else 'two'
        counts['target_share_pct'] = round(100 * counts[key] / counts['intervals'], 2)
    return counts


def view_breakdown(session, model):
    """Intervals from first to last use the submissions [first, last).
    The game emits a view on camera changes and at least every 120 road frames.
    Keep a gap, an ambiguous sample or a switch out of the per-view numbers.
    """
    fields = ('circuit', 'variant', 'rain', 'fog', 'cars', 'camera', 'tv', 'mirror', 'hidden', 'lift')
    attempts = {}
    ambiguous = set()
    for view in session['views']:
        attempt = view['attempt']
        frames, keys = attempts.setdefault(attempt, ([], []))
        if frames and view['frame'] <= frames[-1]:
            ambiguous.add(attempt)
        frames.append(view['frame'])
        keys.append(tuple(view[k] for k in fields))

    groups = {}
    mixed = missing = 0
    for w in session['windows']:
        attempt, start, stop, n = (w[k] for k in ('attempt', 'first', 'last', 'intervals'))
        if attempt not in attempts or attempt in ambiguous or stop - start != n:
            missing += n
            continue
        frames, keys = attempts[attempt]
        first = bisect_right(frames, start) - 1
        end = bisect_right(frames, stop - 1)
        if (first < 0 or stop - frames[end - 1] > 120 or
                any(frames[i] - frames[i - 1] > 120 for i in range(first + 1, end))):
            missing += n
        elif any(keys[i] != keys[first] for i in range(first + 1, end)):
            mixed += n
        else:
            groups.setdefault(keys[first], []).append(w)
    session['mixed_view_intervals'] = mixed
    session['unsampled_intervals'] = missing
    session['by_view'] = [dict(zip(fields, key), **rate_summary(rows, model)) for key, rows in groups.items()]


class QuickRaceFinish:
    """Recognise an unscored Quick Race only from the same live race and its results."""

    def __init__(self):
        self.reset()

    def reset(self):
        self.rivals = self.session = 0
        self.running = False
        self.crossing = self.place = self.result = None

    def feed(self, line):
        if line.startswith(('PHASE load-manifest', 'PHASE frontend', 'FRONTEND launch ', 'SESSION PERF ',
                            'MSR 3DS build ', 'SUMMARY ', 'QUICK RACE hour=')):
            self.reset()
            m = re.fullmatch(r'QUICK RACE hour=\d+ rain=\d+ fog=\d+ opps=([1-5]) demo=0', line)
            if m:
                self.rivals = int(m[1])
        if not self.rivals:
            return
        if line.startswith('HANDLING setup '):
            m = re.match(r'HANDLING setup session=([1-9]\d{0,9}) circuit=.+? race=-1 ', line)
            self.session = int(m[1]) if m else 0
            self.running = False
        if line.startswith(('PHASE ', 'HANDLING setup ', 'RACEORDER restart ', 'EVENT RESULT ')):
            self.crossing = self.place = self.result = None
            if not line.startswith('RACEORDER restart '):
                self.running = line == 'PHASE run' and bool(self.session)
        if not self.running:
            return
        if line.startswith('OPPONENT SNAPSHOT '):
            self.crossing = self.place = self.result = None
            m = re.fullmatch(r'OPPONENT SNAPSHOT session=(\d{1,10}) attempt=([1-9]\d{0,9}) race=-1 stage=1 stages=1 '
                             r'reason=finish gate_clock_ms=(\d{1,10}) player_finish_ms=(\d{1,10}) '
                             r'admitted=([1-5]) gates_mapped=1 rows=([1-5])', line)
            if (m and int(m[1]) == self.session and int(m[5]) == int(m[6]) == self.rivals
                    and 0 < int(m[4]) <= int(m[3]) <= 2**31 - 1):
                self.crossing = dict(session=self.session, attempt=int(m[2]), finish_ms=int(m[4]), cars=self.rivals + 1)
        elif self.crossing and line.startswith('OPPONENTS places '):
            m = re.fullmatch(r'OPPONENTS places \(car 0 = player\)=([1-6](?:,[1-6]){1,5}) player_finished=1', line)
            self.place = self.player_place(m)
            self.result = None
        elif self.crossing and line.startswith('OPPONENTS result '):
            # Other cars can swap places during the results hold.
            m = re.fullmatch(r'OPPONENTS result places=([1-6](?:,[1-6]){1,5}) held_ms=\d+ pair_contacts=\d+', line)
            self.result = self.player_place(m) if self.place else None
        elif line.startswith('KUDOS result '):
            self.running = False
            if (self.crossing and self.place and self.place == self.result
                    and re.match(r'KUDOS result race=-1 abandoned=0 finalized=1 scored=0 outcome=-1(?: |$)', line)):
                return dict(self.crossing, place=self.place)

    def player_place(self, match):
        if match:
            slots = [int(s) for s in match[1].split(',')]
            if sorted(slots) == list(range(1, self.rivals + 2)):
                return slots[0]


def summarise(lines, *, first_line=1):
    report = dict(build=None, model=None, exit=None, sessions={}, warnings=[])
    models = set()
    audio_phase, audio = 'unknown', {}
    save_steps = {}
    circuit_names, heavy = {}, {}
    touches = {}
    report['audio_gaps'] = []
    def session(n):
        return report['sessions'].setdefault(n, dict(views=[], windows=[]))
    pending = None
    active = simulation = None
    quick = QuickRaceFinish()
    report['frame_hitches'] = []
    for lineno, raw in enumerate(lines, first_line):
        line = re.sub(r'^\s*\[\s*[\d.]+\]\s+', '', raw.strip())
        finish = quick.feed(line)
        if finish:
            session(finish['session'])['quick_finish'] = finish
        if line.startswith('PERF frames='):
            context = render_sample(line)
            if context and pending is not None and pending['intervals'] <= context['frames']:
                pending['adjacent_perf'] = context
            # Exclude short startup or exit fragments from the sustained
            # comparison. Never use these windows to infer driving intervals.
            if (active and context and context['frames'] >= 30 and 'render_sum_ms' in context
                    and (pending is None or pending['session'] == active)
                    and (active not in heavy or context['render_sum_ms'] > heavy[active]['render_sum_ms'])):
                heavy[active] = dict(context, line=lineno)
        pending = None
        if line.startswith(('PHASE load-manifest', 'PHASE frontend', 'SESSION PERF ', 'SUMMARY reason=')):
            active = simulation = None
        if line.startswith(('HANDLING setup ', 'ARCHIVE LOAD ')):
            active = simulation = None
            setup = parse_fields(line)
            sid = setup.get('session', '')
            if re.fullmatch(r'[1-9][0-9]{0,9}', sid):
                active = int(sid)
                if 'circuit' in setup:
                    circuit_names[active] = setup['circuit']
        if line.startswith(('SIMHITCH ', 'FRAME HITCH ')):
            try:
                if line.startswith('SIMHITCH '):
                    simulation = None
                    simulation = sim_hitch(line)
                else:
                    detail = frame_hitch(line, simulation if active else None)
                    report['frame_hitches'].append(dict(detail, line=lineno, session=active))
            except (ValueError, KeyError) as exc:
                report['warnings'].append(f'line {lineno} invalid hitch sample ({exc})')
            if line.startswith('FRAME HITCH '):
                simulation = None
        elif line.startswith('MSR 3DS build '):
            if report['build']:
                raise ValueError('multiple launches in one file, inspect the original log')
            report['build'] = line[len('MSR 3DS build '):]
        elif line.startswith('CPU new3ds='):
            value = parse_fields(line).get('new3ds')
            if value in ('0', '1'):
                models.add('new' if value == '1' else 'original')
        elif line.startswith(('PERF SAVESTEPS ', 'PERF SAVETIMING ')):
            try:
                fields = dict(x.split('=', 1) for x in line.split()[2:])
                sid = number(fields, 'session')
                key = (sid, int(fields['race']))
                if line.startswith('PERF SAVESTEPS '):
                    for item in line.split()[4:]:
                        label, value = item.split('=')
                        ms = float(value)
                        if not re.fullmatch('[a-z-]+', label) or not math.isfinite(ms) or ms < 0:
                            raise ValueError('invalid save step')
                        save_steps.setdefault(key, []).append((label, ms))
                else:
                    sample = save_sample(fields, save_steps.pop(key, []))
                    session(sid).setdefault('saves', []).append(sample)
            except (ValueError, KeyError) as exc:
                report['warnings'].append(f'line {lineno} invalid save sample ({exc})')
        elif line.startswith(('AUDIO frontend open ', 'AUDIO settings where=race ')):
            audio_phase = 'race' if 'where=race ' in line else 'menu'
            audio = {}
        elif line.startswith('AUDIO gaps '):
            try:
                fields = parse_fields(line)
                gap = {k: number(fields, k) for k in ('voice', 'count', 'reader_empty', 'early', 'delayed', 'peak_ms')}
                if (gap['voice'] > 1 or not gap['count'] or
                        max(gap[k] for k in ('reader_empty', 'early', 'delayed')) > gap['count']):
                    raise ValueError('invalid audio gap counts')
                # A lifecycle flush and the final summary can log the same counters.
                if gap['voice'] not in audio:
                    audio[gap['voice']] = {'phase': audio_phase}
                    report['audio_gaps'].append(audio[gap['voice']])
                audio[gap['voice']].update(gap, line=lineno)
            except (KeyError, ValueError) as exc:
                report['warnings'].append(f'line {lineno} invalid audio sample ({exc})')
        elif line.startswith(('ROAD VIEW ', 'ROAD MARK ', 'ROAD PACE ', 'SESSION PERF ', 'ARCHIVE LOAD ', 'GRID MOTION ',
                              'RENDER CELLS session=', 'RENDER INDEX session=', 'LOG race queue ')):
            try:
                fields = parse_fields(line)
                sid = number(fields, 'session')
                if line.startswith('ROAD MARK '):
                    key = (sid, number(fields, 'attempt'), number(fields, 'frame'))
                    if key in touches:
                        raise ValueError('duplicate mark')
                    touches[key] = mark_sample(fields)
                elif line.startswith('ROAD VIEW '):
                    view = view_sample(fields)
                    key = (sid, view['attempt'], view['frame'])
                    if view['marker'] and key in touches:
                        view['input'] = touches.pop(key)
                    session(sid)['views'].append(view)
                elif line.startswith('ROAD PACE '):
                    w = drive_sample(fields)
                    windows = session(sid)['windows']
                    if windows and w['first'] < windows[-1]['last']:
                        raise ValueError('overlapping intervals')
                    windows.append(w)
                    pending = w
                elif line.startswith('ARCHIVE LOAD '):
                    keys = ('lookups', 'index_reads', 'index_hits', 'run_reads', 'run_hits', 'data_reads', 'bytes')
                    if 'vpak' in fields or 'index_bytes' in fields:
                        keys += ('vpak', 'index_bytes')
                        if number(fields, 'vpak') not in (0, 2, 3):
                            raise ValueError('vpak')
                    session(sid)['archive'] = {key: number(fields, key) for key in keys}
                    session(sid)['demo'] = fields.get('demo') == '1'
                elif line.startswith('RENDER CELLS '):
                    # Plans can include skipped frames. Don't use this as a submission count.
                    keys = ('views', 'whole_material_views', 'nodes', 'corners', 'back_corners', 'peak_corners')
                    if 'outside_corners' in fields:
                        keys += ('outside_corners',)
                    cells = {key: number(fields, key) for key in keys}
                    if (any(v >= 2 ** 64 or (k.endswith('corners') and v % 3) for k, v in cells.items())
                            or not cells['peak_corners'] <= cells['corners'] <= cells['peak_corners'] * cells['views']):
                        raise ValueError('city plan counts')
                    session(sid)['city_cells'] = cells
                elif line.startswith('RENDER INDEX '):
                    cache = {}
                    for view, key in (('main', 'copied'), ('mirror', 'mirror_copied')):
                        total, copied = number(fields, view), number(fields, key)
                        if copied > total or total >= 2 ** 64 or total % 3 or copied % 3:
                            raise ValueError(f'{view} index counts')
                        if total:
                            cache[view] = dict(indices=total, copied=copied, reused=total - copied,
                                               reuse_pct=round(100 * (total - copied) / total, 2))
                    if not cache:
                        raise ValueError('empty index counts')
                    session(sid)['city_indices'] = cache
                elif line.startswith('LOG race queue '):
                    q = {k: number(fields, k) for k in ('peak_bytes', 'capacity_bytes', 'dropped')}
                    if (not 0 < q['capacity_bytes'] <= 2**32 - 1 or q['peak_bytes'] > q['capacity_bytes']
                            or q['dropped'] >= 2**32 or 'log_queue' in session(sid)):
                        raise ValueError('invalid or repeated race log statistics')
                    session(sid)['log_queue'] = q
                    if q['dropped']:
                        report['warnings'].append(f"session {sid} recorder dropped {q['dropped']} lines")
                elif line.startswith('GRID MOTION '):
                    m = motion_sample(fields)
                    session(sid)['motion'] = m
                    if m['released'] and (not m['go'] or m['released'] < m['go']):
                        report['warnings'].append(f'session {sid} grid released before GO')
                    if m['peak_mps'] >= 100 or m['failures']:
                        report['warnings'].append(f"session {sid} check grid motion at tick {m['tick']}, slot {m['slot']}")
                else:
                    r = session(sid)
                    r['outcome'] = fields['outcome']
                    r['submitted'] = number(fields, 'frames')
                    if 'load_to_run_ms' in fields:
                        ms = float(fields['load_to_run_ms'])
                        if math.isfinite(ms) and ms >= 0:
                            r['load_ms'] = ms
            except (KeyError, ValueError) as exc:
                report['warnings'].append(f'line {lineno} incomplete or invalid sample ({exc})')
        elif line.startswith('SUMMARY reason='):
            fields = parse_fields(line)
            report['exit'] = fields.get('reason')
            if 'hitches' in fields:
                try:
                    report['hitches_total'] = number(fields, 'hitches')
                except ValueError:
                    report['warnings'].append(f'line {lineno} invalid hitch total')
        elif line.startswith(('LOG race output incomplete', 'PREVIOUS RUN ENDED UNCLEANLY',
                              'INIT ERROR', 'FATAL:', 'CRASH ', 'WATCHDOG stall', 'STALL main loop',
                              'LOG rotation failed', 'REPORT unavailable')):
            report['warnings'].append(line[:160])
    for (sid, attempt, frame), mark in touches.items():
        report['warnings'].append(f'session {sid} attempt {attempt} frame {frame} mark has no matching view')
        session(sid).setdefault('unmatched_marks', []).append(dict(mark, attempt=attempt, frame=frame))
    for sid, race in save_steps:
        report['warnings'].append(f'session {sid} race {race} incomplete save timing')
    if len(models) == 1:
        report['model'] = models.pop()
    else:
        report['warnings'].append('unknown or conflicting hardware model')
    if report['exit'] != 'clean':
        report['warnings'].append('no clean shutdown recorded')
    for sid, r in report['sessions'].items():
        if sid in heavy:
            r['heaviest_render_window'] = heavy[sid]
        r['markers'] = [v for v in r['views'] if v['marker']]
        windows = r['windows']
        if not r['views'] and sid in circuit_names:
            r['circuit'] = circuit_names[sid]
        if not windows:
            if not r.get('demo'):
                report['warnings'].append(f'session {sid} has no driving intervals')
            continue
        if 'submitted' in r and windows[-1]['last'] >= r['submitted']:
            report['warnings'].append(f'session {sid} exceeds logged frame count')
        r.update(rate_summary(windows, report['model']))
        view_breakdown(r, report['model'])
        worst = max(windows, key=lambda w: (w['worst'], w['gpu_max_ms']))
        r.update(worst_vblanks=worst['worst'], worst_frame=worst['at'])
        if 'at_lock' in worst:
            r['worst_submission'] = {k[3:]: v for k, v in worst.items() if k.startswith('at_')}
        if 'adjacent_perf' in worst:
            r['worst_context'] = worst['adjacent_perf']
        prior = [v for v in r['views'] if v['attempt'] == worst['attempt'] and v['frame'] <= worst['at']]
        if prior:
            r['preceding_view'] = prior[-1]
        if not r['views']:
            report['warnings'].append(f'session {sid} has no recorded road view')
    # A hitch logged for frame N spans the work since frame N-1. Label
    # driving only when uninterrupted ROAD PACE evidence covers that pair.
    for h in report['frame_hitches']:
        for w in report['sessions'].get(h['session'], {}).get('windows', ()):
            if w['first'] < h['frame'] <= w['last'] and w['last'] - w['first'] == w['intervals']:
                h['driving_attempt'] = w['attempt']
                break
    return report


def show_render_work(summary):
    if summary.get('pair_n'):
        print(f"      GPU plus commands  {summary['mean_render_ms']:.2f} ms mean across {summary['pair_n']} pairs"
              f"  {summary['over1']} over one vblank  {summary['over2']} over two")


def describe(name, report):
    print(name, report['build'] or 'unknown build', report['model'] or 'unknown model', report['exit'] or 'incomplete')
    stalls = report['frame_hitches']
    if stalls or report.get('hitches_total'):
        print(f"  Frames over 50 ms  {report.get('hitches_total', '?')} total  {len(stalls)} detailed")
    for h in stalls:
        where = f"session {h['session']}" if h['session'] else "unknown session"
        if 'driving_attempt' in h:
            where += f"  driving attempt {h['driving_attempt']}"
        details = ''
        if 'simulation' in h:
            details += f" (sounds {h['simulation']['sounds_ms']:.1f})"
        gpu = f"  prior GPU {h['previous_gpu_ms']:.1f}" if 'previous_gpu_ms' in h else ''
        print(f"    {where}  frame {h['frame']}  {h['total_ms']:.1f} ms  input {h['input_ms']:.1f}  "
              f"sim {h['sim_ms']:.1f}{details}  wait {h['beginwait_ms']:.1f}  "
              f"commands {h['commands_ms']:.1f}  services {h['services_ms']:.1f}{gpu}")
    for gap in report['audio_gaps']:
        print(f"  Audio {gap['phase']} at line {gap['line']}  voice {gap['voice']}  {gap['count']} underruns  "
              f"reader empty {gap['reader_empty']}  first queue {gap['early']}  "
              f"update >=100 ms {gap['delayed']}  longest update {gap['peak_ms']} ms")
    for sid, r in report['sessions'].items():
        v = r.get('preceding_view') or next(iter(r['views']), None)
        label = f"{v['circuit']} {v['variant']} rain {v['rain']} cars {v['cars']}" if v else r.get('circuit', 'unknown circuit')
        if r.get('demo'):
            label = 'Watch Demo  ' + label
        print(f"  Session {sid}  {label}  {r.get('outcome', 'unfinished')}")
        if 'quick_finish' in r:
            finish = r['quick_finish']
            print(f"    Quick Race finished  place {finish['place']} of {finish['cars']}  "
                  f"{finish['finish_ms'] / 1000:.3f} s  attempt {finish['attempt']}")
        if 'log_queue' in r:
            q = r['log_queue']
            print(f"    Recorder peak {q['peak_bytes']} of {q['capacity_bytes']} bytes  {q['dropped']} lines dropped")
        if 'archive' in r:
            a = r['archive']
            source = 'Archive' if 'vpak' not in a else (f"VPAK{a['vpak']}" if a['vpak'] else 'Loose pack')
            volume = f" ({a['index_bytes'] / 1024:.1f} KiB)" if 'index_bytes' in a else ''
            print(f"    {source} load  {a['bytes'] / 1048576:.1f} MiB in {a['data_reads']} data reads  "
                  f"index reads {a['index_reads']}{volume}  index hits {a['index_hits']}  "
                  f"run list reads {a['run_reads']}  run list hits {a['run_hits']}")
        if 'city_cells' in r:
            cells = r['city_cells']
            print(f"    City  {cells['views']} plans  peak {cells['peak_corners'] // 3} opaque triangles  "
                  f"whole-material fallbacks {cells['whole_material_views']}")
        for view, counts in r.get('city_indices', {}).items():
            print(f"    City {view}  reused {counts['reuse_pct']:.2f}% of gathered indices  "
                  f"copied {2 * counts['copied'] / 1048576:.2f} MiB")
        if 'motion' in r:
            m = r['motion']
            print(f"    Grid  GO tick {m['go']}  first release {m['released']}  "
                  f"peak {m['peak_mps']:.2f} m/s at tick {m['tick']} in slot {m['slot']}  failures {m['failures']}")
        for save in r.get('saves', []):
            print(f"    Save  {save['total_ms']:.1f} ms  slowest step {save['slowest']} {save['peak_ms']:.1f} ms  "
                  f"audio refills {save['calls']} in {save['refill_ms']:.1f} ms")
        for mark in r['markers']:
            print(f"    Mark at frame {mark['frame']}  attempt {mark['attempt']}  {mark['camera']}  "
                  f"mirror {mark['mirror']}  lift {mark['lift']}  position {mark['xyz']}  "
                  f"shadow {mark['shadow_tris']}  tread {mark['tread_tris']}  beam {mark['beam_tris']}  "
                  f"smoke {mark['smoke_tris']} triangles")
            if 'input' in mark:
                sample = mark['input']
                history = sample['history_ms']
                peak = f"{max(history):.1f} ms" if history else "unavailable"
                print(f"      {sample['reason']}  gap {sample['gap_ms']:.2f} ms  "
                      f"peak over preceding {len(history)} samples {peak}")
        if 'heaviest_render_window' in r:
            c = r['heaviest_render_window']
            peak = max(COMMAND_STAGES, key=lambda k: c[k + '_ms'])
            print(f"    Highest render mean across windows of 30+ frames (includes transitions)  "
                  f"line {c['line']}  {c['frames']} frames")
            print(f"      GPU {c['gpu_ms']:.2f} + commands {c['commands_ms']:.2f} = {c['render_sum_ms']:.2f} ms"
                  f"  largest command stage {peak} {c[peak + '_ms']:.2f} ms")
        if 'fps' not in r:
            continue
        print(f"    {r['fps']:.2f} FPS estimated  {r['intervals']} intervals  "
              f"{r.get('target_share_pct', '?')}% on target  {r['late']} over two vblanks")
        print(f"    Worst {r['worst_vblanks']} vblanks at frame {r['worst_frame']}  "
              f"peak GPU {r['peak_gpu_ms']:.2f} ms  load {r.get('load_ms', '?')} ms")
        show_render_work(r)
        for group in r['by_view']:
            print(f"    {group['camera']}  mirror {group['mirror']}  TV {group['tv']}  lift {group['lift']}  "
                  f"{group['fps']:.2f} FPS estimated  {group['intervals']} intervals  "
                  f"{group.get('target_share_pct', '?')}% on target  GPU peak {group['peak_gpu_ms']:.2f} ms")
            show_render_work(group)
        if r['mixed_view_intervals'] or r['unsampled_intervals']:
            print(f"    Session totals include {r['mixed_view_intervals']} intervals across view changes "
                  f"and {r['unsampled_intervals']} without continuous view samples")
        if 'missed' in r:
            print(f"    Requested intervals  one vblank {r['lock1']}  two {r['lock2']}  "
                  f"unpaced {r['intervals'] - r['lock1'] - r['lock2']}  missed lock {r['missed']}")
        if 'worst_submission' in r:
            submission = r['worst_submission']
            timing = ''.join(f"  {label} {submission[k]:.2f} ms" for k, label in
                             (('gpu_ms', 'GPU'), ('cmd_ms', 'commands'), ('work_ms', 'pacing cost')) if k in submission)
            print(f"    Frame {r['worst_frame']}  lock {submission['lock']}  {submission['draws']} draws  "
                  f"{submission['tris']} triangles  {submission['binds']} binds{timing}")
        if 'worst_context' in r:
            c = r['worst_context']
            print(f"    Nearby {c['frames']}-frame averages  GPU {c['gpu_ms']:.2f} ms  "
                  f"{c['draws']} draws  {c['triangles']} triangles  {c['binds']} binds  "
                  f"minimum free linear {c['min_linear_free_kib']} KiB")
            if 'commands_ms' in c:
                print(f"      Commands {c['commands_ms']:.2f} ms  GPU plus commands {c['render_sum_ms']:.2f} ms")
        if 'preceding_view' in r:
            print(f"    Last sample before that interval at frame {v['frame']}  {v['camera']}  "
                  f"mirror {v['mirror']}  lift {v['lift']}  shadow {v['shadow_tris']}  "
                  f"tread {v['tread_tris']}  beam {v['beam_tris']}  smoke {v['smoke_tris']} triangles")
    for warning in report['warnings']:
        print('  Warning', warning)


def launches(name, stream):
    """When boot-time rotation fails the game appends to the old log.
    Split at boot headers without treating a second launch as a new race.
    Keep physical line numbers for finding the original samples.
    """
    def records():
        start = None
        for i, line in enumerate(stream, 1):
            if start is None and not line.strip():
                continue
            if start is None or re.match(r'^\s*(?:\[\s*[\d.]+\]\s+)?MSR 3DS build ', line):
                start = i
            yield start, line

    runs = []
    for first, group in groupby(records(), key=lambda item: item[0]):
        report = summarise((line for _, line in group), first_line=first)
        runs.append((first, report))
    if len(runs) <= 1:
        return {name: runs[0][1] if runs else summarise(())}
    return {f'{name} at line {line}': report for line, report in runs}


def main():
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('path', type=Path, help='local log file or folder with the eight rotating logs')
    parser.add_argument('--json', action='store_true')
    args = parser.parse_args()
    paths = [args.path / n for n in NAMES] if args.path.is_dir() else [args.path]
    out = {}
    for p in paths:
        if p.is_symlink() or not p.is_file():
            continue
        try:
            with p.open(encoding='utf8', errors='replace') as f:
                out.update(launches(p.name, f))
        except (ValueError, OSError) as exc:
            print(p.name, exc, file=sys.stderr)
            return 2
    if not out:
        parser.error('No MSR logs found')
    if args.json:
        print(json.dumps(out, indent=2, allow_nan=False))
    else:
        for name, report in out.items():
            describe(name, report)
    return 0 if any(s['windows'] for r in out.values() for s in r['sessions'].values()) else 1


if __name__ == '__main__':
    sys.exit(main())
