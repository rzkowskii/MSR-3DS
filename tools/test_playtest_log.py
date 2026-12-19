#!/usr/bin/env python3
"""Check playtest logs with restarts, missed frames and truncated output."""
from pathlib import Path
import sys
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parent))
import playtest_log as log

VIEW = ("[  200.3] ROAD VIEW session=2 attempt=1 frame=4 circuit=PACIFIC 01 variant=night "
        "rain=4 fog=0 camera=Behind tv=0 mirror=0 hidden=0 lift=1 cars=6 xyz=1.1,2.2,-3.2 "
        "eye=2.0,1.0,0.0 shadow_tris=2 tread_tris=6 beam_tris=8 smoke_tris=36 prev_gpu_ms=4.5 marker=0")
DRIVE = ("[  250.2] ROAD PACE session=2 attempt=1 first=8 last=12 intervals=4 vblanks=12 "
         "one=2 two=1 late=1 worst=8 at=11 gpu_max_ms=12.8")


def run(*lines, old=False):
    return log.summarise(['[ 0.0] MSR 3DS build msr3ds fixture HW=1',
                          f'CPU new3ds={0 if old else 1} speedup_requested=1',
                          *lines, 'SUMMARY reason=clean frames=100 hitches=1'])


SIM = ('SIMHITCH frame=12 clock=1023 begin=0.0 vehicle=64.0 sounds=60.6 camera=0.0 '
       'engine=0.0 opp=0.1 effects=0.0 rules=0.0 (vehicle includes sounds, camera, engine, opp)')
HITCH = ('FRAME HITCH frame=12 total=83.6 ms input=0.0 sim=64.3 draw=18.8 present=0.2 gpu_draw=16.7 '
         'prep=1.1 beginwait=11.3 commands=6.4 submit=0.2 queuesample=1 services=0.3')
LOAD = 'ARCHIVE LOAD session=2 lookups=9 index_reads=1 index_hits=8 run_reads=0 run_hits=0 data_reads=5 bytes=1700'


QUICK = """QUICK RACE hour=9 rain=0 fog=0 opps=2 demo=0
HANDLING setup session=2 circuit=PACIFIC 01 race=-1 path=vehicle_sim
PHASE run
OPPONENT SNAPSHOT session=2 attempt=1 race=-1 stage=1 stages=1 reason=finish gate_clock_ms=40024 player_finish_ms=40001 admitted=2 gates_mapped=1 rows=2
OPPONENTS places (car 0 = player)=1,3,2 player_finished=1
OPPONENTS result places=1,2,3 held_ms=15018 pair_contacts=0
KUDOS result race=-1 abandoned=0 finalized=1 scored=0 outcome=-1 event=0.0"""


class TestPlaytest(unittest.TestCase):
    def test_quick_race_finish(self):
        rows = QUICK.splitlines()
        data = run(VIEW, DRIVE, *rows)
        self.assertEqual(data['sessions'][2]['quick_finish'],
                         dict(session=2, attempt=1, finish_ms=40001, cars=3, place=1))
        self.assertFalse(data['warnings'])
        for i, line in enumerate(rows):
            with self.subTest(missing=line):
                s = run(VIEW, DRIVE, *rows[:i], *rows[i+1:])['sessions'][2]
                self.assertNotIn('quick_finish', s)

    def test_quick_race_requires_matching_results(self):
        for key, altered in [('demo=0', 'demo=1'), ('opps=2', 'opps=3'), ('session=2 attempt', 'session=3 attempt'),
                             ('attempt=1', 'attempt=0'), ('reason=finish', 'reason=timeout'),
                             ('40001', '-1'), ('40001', '40025'), ('40001', '0'), ('rows=2', 'rows=3'),
                             ('gates_mapped=1', 'gates_mapped=0'), ('1,3,2', '1,2,2'),
                             ('1,2,3', '2,1,3'), ('1,2,3', '1,2'), ('player_finished=1', 'player_finished=0'),
                             ('abandoned=0', 'abandoned=1'), ('finalized=1', 'finalized=0'),
                             ('KUDOS result race=-1', 'KUDOS result race=2')]:
            with self.subTest(field=key, value=altered):
                self.assertIn(key, QUICK)
                lines = QUICK.replace(key, altered).splitlines()
                s = run(VIEW, DRIVE, *lines)['sessions'][2]
                self.assertNotIn('quick_finish', s)

    def test_quick_race_evidence_stays_in_one_attempt(self):
        lines = QUICK.splitlines()
        for boundary in ('PHASE frontend', 'PHASE run', 'RACEORDER restart records=none',
                         'SESSION PERF session=2 outcome=run-ended frames=580',
                         'HANDLING setup session=3 circuit=PACIFIC 02 race=-1 path=vehicle_sim',
                         'OPPONENT SNAPSHOT session=2 attempt=2 race=-1 reason=timeout'):
            with self.subTest(boundary=boundary):
                report = run(VIEW, DRIVE, *lines[:-1], boundary, lines[-1])
                self.assertNotIn('quick_finish', report['sessions'][2])
        other = QUICK.replace('session=2', 'session=3').splitlines()
        report = run(VIEW, DRIVE, *lines[:5], *other)
        self.assertNotIn('quick_finish', report['sessions'][2])
        self.assertEqual(report['sessions'][3]['quick_finish']['place'], 1)

    def test_race_queue(self):
        queue = 'LOG race queue session=2 peak_bytes=16886 capacity_bytes=32768 dropped=0'
        self.assertNotIn('log_queue', run(VIEW, DRIVE)['sessions'][2])
        report = run(VIEW, DRIVE, queue)
        self.assertFalse(report['warnings'])
        self.assertEqual(report['sessions'][2]['log_queue'], dict(peak_bytes=16886, capacity_bytes=32768, dropped=0))
        lost = run(VIEW, DRIVE, queue.replace('dropped=0', 'dropped=12'))
        self.assertEqual(lost['warnings'], ['session 2 recorder dropped 12 lines'])
        for bad in (queue[:-1], queue.replace('16886', '32769'), queue.replace('32768', '0'),
                    queue.replace('dropped=0', 'dropped=-1'), queue.replace('16886', 'bad')):
            malformed = run(VIEW, DRIVE, bad)
            self.assertTrue(malformed['warnings'])
            self.assertNotIn('log_queue', malformed['sessions'][2])
        self.assertTrue(run(VIEW, DRIVE, queue, queue)['warnings'])

    def test_city_buffers(self):
        plan = ('RENDER CELLS session=2 views=4 whole_material_views=1 nodes=9 corners=72 '
                'back_corners=24 peak_corners=27')
        copied = 'RENDER INDEX session=2 main=60 copied=15 mirror=15 mirror_copied=6'
        legacy = run(VIEW, DRIVE, 'RENDER CELLS ready index_buffer=7000', plan)
        self.assertFalse(legacy['warnings'])
        self.assertNotIn('city_indices', legacy['sessions'][2])
        report = run(VIEW, DRIVE, plan + ' outside_corners=6', copied)
        self.assertFalse(report['warnings'])
        race = report['sessions'][2]
        self.assertEqual(race['city_cells']['peak_corners'], 27)
        self.assertEqual(race['city_indices']['main'], dict(indices=60, copied=15, reused=45, reuse_pct=75))
        self.assertEqual(race['city_indices']['mirror']['reuse_pct'], 60)
        off = run(VIEW, DRIVE, copied.replace('mirror=15 mirror_copied=6', 'mirror=0 mirror_copied=0'))
        self.assertNotIn('mirror', off['sessions'][2]['city_indices'])
        for bad in (copied[:-1], copied.replace('main=60', 'main=12'), copied.replace('copied=6', 'copied=4'),
                    plan.replace('peak_corners=27', 'peak_corners=9'), plan.replace('nodes=9', 'nodes=-1')):
            r = run(VIEW, DRIVE, bad)
            self.assertTrue(r['warnings'])
            self.assertEqual(r['sessions'][2]['intervals'], 4)
            self.assertNotIn('city_indices', r['sessions'][2])
            self.assertNotIn('city_cells', r['sessions'][2])

    def test_save_steps(self):
        a = 'PERF SAVESTEPS session=2 race=-1 prepare=0.1 sdmc-flush=744.3'
        b = 'PERF SAVESTEPS session=2 race=-1 sdmc-flush=1.2'
        total = ('PERF SAVETIMING session=2 race=-1 total_ms=746.4 calls=3 refill_ms=0.6 '
                 'slowest=sdmc-flush peak_ms=744.3 tail_ms=0.2')
        r = run(VIEW, DRIVE, a, b, total, a, b, total)
        self.assertFalse(r['warnings'])
        saves = r['sessions'][2]['saves']
        self.assertEqual(len(saves), 2)
        self.assertEqual(saves[0]['steps'][1:], [('sdmc-flush', 744.3), ('sdmc-flush', 1.2)])
        for bad in (total.replace('746.4', '900'), total.replace('744.3', 'NaN'),
                    total.replace('calls=3', 'calls=2'), total.replace('sdmc-flush', 'prepare')):
            self.assertTrue(run(VIEW, DRIVE, a, b, bad)['warnings'])
        self.assertTrue(run(VIEW, DRIVE, a)['warnings'])
        self.assertTrue(run(VIEW, DRIVE, b, total)['warnings'])
        self.assertTrue(run(VIEW, DRIVE, a.replace('744.3', '-1'), b, total)['warnings'])

    def test_audio_snapshots_do_not_double_count(self):
        gap = 'AUDIO gaps voice=0 count=2 reader_empty=2 early=1 delayed=0 peak_ms=34'
        r = run('AUDIO frontend open muted', gap, 'AUDIO settings where=race level=7',
                gap, gap.replace('count=2', 'count=3'), gap.replace('voice=0', 'voice=1'))
        self.assertEqual([(s['phase'], s['voice'], s['count']) for s in r['audio_gaps']],
                         [('menu', 0, 2), ('race', 0, 3), ('race', 1, 2)])
        self.assertFalse(r['warnings'])
        for line in [gap.replace('count=2', 'count=1'), gap[:-4], gap.replace('voice=0', 'voice=2')]:
            self.assertTrue(run(line)['warnings'])

    def test_grid_and_archive(self):
        motion = ('GRID MOTION session=2 ticks=200 hz=30.00 go=121 released=121 '
                  'peak_mps=18.12 slot=3 tick=182 failures=0')
        archive = ('ARCHIVE LOAD session=2 lookups=100 index_reads=90 index_hits=10 '
                   'run_reads=15 run_hits=5 data_reads=50 bytes=2147483649')
        r = run(archive, VIEW, DRIVE, motion)
        self.assertFalse(r['warnings'])
        stats = r['sessions'][2]
        self.assertEqual(stats['motion']['peak_mps'], 18.12)
        self.assertEqual(stats['archive']['bytes'], 2147483649)
        self.assertNotIn('vpak', stats['archive'])
        for v in (0, 2, 3):
            capture = run(archive + f' vpak={v} index_bytes=92240', VIEW, DRIVE)
            self.assertFalse(capture['warnings'])
            self.assertEqual(capture['sessions'][2]['archive']['vpak'], v)
            self.assertEqual(capture['sessions'][2]['archive']['index_bytes'], 92240)
        for broken in ('vpak=3', 'index_bytes=0', 'vpak=1 index_bytes=0', 'vpak=3 index_bytes=-1'):
            self.assertTrue(run(archive + ' ' + broken, VIEW, DRIVE)['warnings'])
        self.assertEqual(run(archive + ' demo=1', VIEW, motion)['warnings'], [])
        self.assertIn('session 2 has no driving intervals', run(archive + ' demo=0', VIEW, motion)['warnings'])
        for bad in (motion.replace('released=121', 'released=1'), motion.replace('18.12', '900.3'),
                    motion.replace('18.12', 'nan'), motion.replace('slot=3', 'slot=6'),
                    motion.replace('failures=0', 'failures=1'), motion.replace('tick=182', 'tick=201'),
                    archive.replace('index_hits=10', 'index_hits=-2')):
            self.assertTrue(run(VIEW, DRIVE, bad)['warnings'], bad)

    def test_missed_frames(self):
        result = run(VIEW, DRIVE, 'SESSION PERF session=2 outcome=run-ended frames=22 load_to_run_ms=6000.5')
        self.assertEqual(result['warnings'], [])
        stats = result['sessions'][2]
        self.assertEqual(stats['fps'], 19.94)
        self.assertEqual(stats['target_share_pct'], 50.0)
        self.assertEqual(stats['load_ms'], 6000.5)
        self.assertEqual(stats['preceding_view']['circuit'], 'PACIFIC 01')
        self.assertEqual(stats['preceding_view']['smoke_tris'], 36)
        self.assertEqual(stats['preceding_view']['xyz'], [1.1, 2.2, -3.2])
        self.assertEqual(stats['worst_vblanks'], 8)

    def test_mark_in_unfinished_race(self):
        mark = VIEW.replace('marker=0', 'marker=1')
        r = log.summarise([mark])
        self.assertEqual(r['sessions'][2]['markers'][0]['prev_gpu_ms'], 4.5)
        self.assertNotIn('fps', r['sessions'][2])
        for invalid in ('nan', '-0.5', 'inf'):
            self.assertTrue(run(mark.replace('4.5', invalid))['warnings'])
        self.assertNotIn('prev_gpu_ms', run(mark.replace('4.5', '-1'))['sessions'][2]['markers'][0])

    def test_mark_and_frame_history(self):
        touch = ('ROAD MARK session=2 attempt=1 frame=4 gap_ms=48.90 '
                 'history_100us=167,335,500 reason=manual (live)')
        mark = VIEW.replace('marker=0', 'marker=1')
        result = run(touch, mark, DRIVE)
        row = result['sessions'][2]
        self.assertEqual(result['warnings'], [])
        self.assertEqual(row['markers'][0]['input'],
                         dict(history_ms=[16.7, 33.5, 50.0], gap_ms=48.9, reason='manual (live)'))
        self.assertEqual(row['fps'], run(VIEW, DRIVE)['sessions'][2]['fps'])
        empty = run(touch.replace('167,335,500', '-'), mark, DRIVE)
        self.assertEqual(empty['sessions'][2]['markers'][0]['input']['history_ms'], [])
        for other in [VIEW, mark.replace('frame=4', 'frame=5'), mark.replace('attempt=1', 'attempt=2')]:
            mis = run(touch, other, DRIVE)
            self.assertNotIn('input', mis['sessions'][2]['views'][0])
            self.assertEqual(mis['sessions'][2]['unmatched_marks'][0]['frame'], 4)
            self.assertTrue(mis['warnings'])
        for invalid in ('1,2501', '0,-1', 'x', '1,' * 32 + '1'):
            bad = run(touch.replace('167,335,500', invalid), mark, DRIVE)
            self.assertTrue(bad['warnings'])
            self.assertNotIn('input', bad['sessions'][2]['markers'][0])
        self.assertTrue(run(touch.replace('48.90', 'nan'), mark, DRIVE)['warnings'])
        self.assertTrue(run(touch, touch, mark, DRIVE)['warnings'])

    def test_adjacent_perf_never_changes_drive_rate(self):
        perf = ('PERF frames=6 | sub ms avg/max (CPU command recording): city=1.26/1.27 dash=0.92/1.50 '
                '| 3D-scene per frame (excludes dashboard/citro2d): draws=91(max 97) tris=400(max 500) texbinds=65 '
                '| gpu drawing=3.12/12.80 proc=1.10/2.01 | vblanks/frame 1=6 2=0 3=0 4=0 5+=0 '
                '| linear_min_KiB window=1000 run=700')
        r = run(VIEW, DRIVE, perf)['sessions'][2]
        self.assertEqual(r['fps'], 19.94)
        self.assertEqual(r['worst_context']['min_linear_free_kib'], 1000)
        self.assertEqual(r['worst_context']['city_ms'], 1.26)
        self.assertEqual(r['worst_context']['max_triangles'], 500)
        for tail in ((perf[:-18],), (VIEW, perf), (perf.replace('frames=6', 'frames=3'),)):
            self.assertNotIn('worst_context', run(VIEW, DRIVE, *tail)['sessions'][2])

    def test_serial_render_cost_uses_stages_and_excludes_sdk_wait(self):
        perf = ('PERF frames=150 | sub ms avg/max (CPU command recording): clear+sky=0.05/0.08 '
                'city=1.04/1.28 cars=0.47/0.51 hl+win+opp=1.68/2.10 transp=1.19/1.46 dash=1.23/1.32 '
                'tail=0.00/0.00 | 3D-scene per frame (excludes dashboard/citro2d): draws=298(max 365) '
                'tris=10551(max 12662) texbinds=265 | gpu drawing=14.66/16.22 proc=18.66/20.77 '
                '| vblanks/frame 1=0 2=150 3=0 4=0 5+=0 | linear_min_KiB window=11500 run=11500')
        # The logged stages are rounded independently of the heartbeat.
        r = run(LOAD, VIEW, DRIVE, perf)['sessions'][2]
        self.assertEqual(r['worst_context']['commands_ms'], 5.66)
        self.assertEqual(r['worst_context']['render_sum_ms'], 20.32)
        self.assertEqual(r['heaviest_render_window']['line'], 6)
        self.assertEqual(r['fps'], 19.94)
        short = perf.replace('frames=150', 'frames=15')
        for lines in ((LOAD, short), (LOAD, perf.replace('tail=', 'missing=')), (perf, LOAD),
                      (LOAD, 'PHASE frontend', perf), (LOAD, perf.replace('14.66/', '0.00/'))):
            self.assertNotIn('heaviest_render_window', run(*lines)['sessions'][2])
        old = run(LOAD, perf, perf.replace('14.66/', '10.00/'))['sessions'][2]
        self.assertEqual(old['heaviest_render_window']['render_sum_ms'], 20.32)
        self.assertNotIn('fps', old)

    def test_original_and_restart(self):
        r = run(VIEW, DRIVE.replace('attempt=1', 'attempt=2'), old=True)['sessions'][2]
        self.assertNotIn('preceding_view', r)
        self.assertEqual(r['target_share_pct'], 25.0)
        r = run(DRIVE, DRIVE.replace('session=2', 'session=3'), old=True)
        self.assertEqual(set(r['sessions']), {2, 3})
        self.assertEqual(r['sessions'][3]['intervals'], 4)

    def test_camera_windows_and_boundaries(self):
        at = lambda n: VIEW.replace('frame=4', f'frame={n}')
        switched = at(12).replace('camera=Behind', 'camera=Bumper').replace('mirror=0', 'mirror=1')
        second = DRIVE.replace('first=8 last=12', 'first=12 last=16').replace('at=11', 'at=13')
        r = run(VIEW, DRIVE, switched, second, old=True)['sessions'][2]
        self.assertEqual([v['camera'] for v in r['by_view']], ['Behind', 'Bumper'])
        self.assertEqual([v['mirror'] for v in r['by_view']], [0, 1])
        self.assertEqual(r['by_view'][1]['target_share_pct'], 25.0)
        self.assertEqual(r['by_view'][0]['intervals'], 4)
        self.assertEqual(r['mixed_view_intervals'] + r['unsampled_intervals'], 0)
        same = run(VIEW, DRIVE, at(13).replace('marker=0', 'marker=1'), second)['sessions'][2]
        self.assertEqual(len(same['by_view']), 1)
        self.assertEqual(same['by_view'][0]['intervals'], 8)
        self.assertEqual(same['by_view'][0]['target_share_pct'], 50.0)
        for change in ('mirror=0', 'hidden=0', 'tv=0', 'fog=0', 'lift=1', 'rain=4', 'cars=6'):
            new = change[:-1] + ('1' if change.endswith('0') else '0')
            r = run(VIEW, at(10).replace(change, new), DRIVE)['sessions'][2]
            self.assertEqual(r['by_view'], [])
            self.assertEqual(r['mixed_view_intervals'], 4)
            self.assertEqual(r['fps'], 19.94)

    def test_sampled_window_requires_coverage_and_same_attempt(self):
        r = run(VIEW, DRIVE.replace('attempt=1', 'attempt=2'))['sessions'][2]
        self.assertEqual(r['unsampled_intervals'], 4)
        self.assertFalse(r['by_view'])
        w = DRIVE.replace('first=8 last=12', 'first=120 last=124').replace('at=11', 'at=123')
        self.assertEqual(run(VIEW, w)['sessions'][2]['by_view'][0]['intervals'], 4)
        for views in ((VIEW, VIEW), (VIEW.replace('frame=4', 'frame=3'),),
                      (VIEW.replace('frame=4', 'frame=121'),)):
            r = run(*views, w)['sessions'][2]
            self.assertFalse(r['by_view'])
            self.assertEqual(r['unsampled_intervals'], 4)
        w = w.replace('first=120 last=124', 'first=122 last=126')
        r = run(VIEW, VIEW.replace('frame=4', 'frame=125'), w)['sessions'][2]
        self.assertEqual(r['unsampled_intervals'], 4)
        unknown = log.summarise([VIEW, DRIVE])['sessions'][2]['by_view'][0]
        self.assertNotIn('target_share_pct', unknown)

    def test_requested_lock_separate_from_actual_intervals(self):
        suffix = (' lock1=3 lock2=1 missed=1 at_lock=1 at_gpu_ms=12.30 at_work_ms=19.00'
                  ' at_draws=220 at_tris=18420 at_binds=154')
        r = run(VIEW, DRIVE + suffix)['sessions'][2]
        self.assertEqual((r['lock1'], r['lock2'], r['missed']), (3, 1, 1))
        self.assertEqual(r['target_share_pct'], 50.0)
        self.assertEqual(r['by_view'][0]['missed'], 1)
        self.assertEqual(r['worst_submission'], dict(lock=1, gpu_ms=12.3, work_ms=19, draws=220,
                                                     tris=18420, binds=154))
        unpaced = (' lock1=0 lock2=0 missed=0 at_lock=0 at_gpu_ms=-1 at_work_ms=-1'
                   ' at_draws=3 at_tris=4 at_binds=2')
        r = run(VIEW, DRIVE + unpaced)['sessions'][2]
        self.assertNotIn('gpu_ms', r['worst_submission'])
        self.assertNotIn('work_ms', r['worst_submission'])
        for tail in (suffix[:-6], suffix.replace('lock1=3', 'lock1=4'), suffix.replace('at_lock=1', 'at_lock=0'),
                     suffix.replace('missed=1', 'missed=0'), suffix.replace('at_lock=1', 'at_lock=3'),
                     suffix.replace('12.30', 'nan'), suffix.replace('12.30', '13.00'),
                     unpaced.replace('at_work_ms=-1', 'at_work_ms=4')):
            result = run(VIEW, DRIVE + tail)
            self.assertTrue(result['warnings'], tail)
            self.assertNotIn('fps', result['sessions'][2])
        self.assertNotIn('missed', run(VIEW, DRIVE)['sessions'][2])

    def test_paired_render_work_is_weighted_by_samples_and_separate_from_misses(self):
        locks = (' lock1=3 lock2=1 missed=1 at_lock=1 at_gpu_ms=12.30 at_work_ms=19.00'
                 ' at_draws=220 at_tris=18420 at_binds=154')
        pair = ' at_cmd_ms=5.00 pair_n=4 pair_sum_ms=80.40 over1=2 over2=1'
        other = DRIVE.replace('first=8 last=12', 'first=12 last=16').replace('at=11', 'at=15')
        single = ' at_cmd_ms=2.00 pair_n=1 pair_sum_ms=14.30 over1=0 over2=0'
        r = run(VIEW, DRIVE + locks + pair, other + locks + single)['sessions'][2]
        for row in (r, r['by_view'][0]):
            self.assertEqual((row['pair_n'], row['mean_render_ms']), (5, 18.94))
            self.assertEqual((row['over1'], row['over2'], row['missed']), (2, 1, 2))
        self.assertEqual(r['worst_submission']['cmd_ms'], 5.0)
        r = run(VIEW, DRIVE + locks + pair, other + locks)['sessions'][2]
        self.assertNotIn('pair_n', r)  # partial instrumentation
        self.assertEqual(r['intervals'], 8)
        no_clock = ' at_cmd_ms=-1 pair_n=0 pair_sum_ms=0 over1=0 over2=0'
        r = run(VIEW, DRIVE + locks + no_clock)['sessions'][2]
        self.assertEqual(r['pair_n'], 0)
        self.assertNotIn('mean_render_ms', r)
        self.assertNotIn('cmd_ms', r['worst_submission'])
        for bad in (pair[:-8], pair.replace('=4 ', '=5 '), pair.replace('=2 ', '=0 '),
                    pair.replace('5.00', 'nan'), pair.replace('5.00', '-1'), pair.replace('80.40', 'inf'),
                    single.replace('14.30', '14.34'), single.replace('14.30', '14.25'),
                    no_clock.replace('pair_sum_ms=0', 'pair_sum_ms=1')):
            result = run(VIEW, DRIVE + locks + bad)
            self.assertTrue(result['warnings'], bad)
            self.assertNotIn('fps', result['sessions'][2])

    def test_hitch_detail(self):
        report = run(LOAD, VIEW, SIM, HITCH, DRIVE)
        self.assertFalse(report['warnings'])
        self.assertEqual(report['hitches_total'], 1)
        detail, = report['frame_hitches']
        self.assertEqual((detail['session'], detail['line'], detail['frame'], detail['driving_attempt']), (2, 6, 12, 1))
        self.assertEqual(detail['total_ms'], 83.6)
        self.assertEqual(detail['simulation']['sounds_ms'], 60.6)
        self.assertEqual(detail['previous_gpu_ms'], 16.7)
        noqueue = HITCH.replace('queuesample=1', 'queuesample=0')
        report = run('HANDLING setup session=2 circuit=PACIFIC 07', VIEW, SIM.replace('frame=12', 'frame=11'),
                     noqueue, DRIVE)
        detail, = report['frame_hitches']
        self.assertEqual(detail['session'], 2)
        self.assertNotIn('simulation', detail)
        self.assertNotIn('previous_gpu_ms', detail)
        early = run('HANDLING setup session=2 circuit=PACIFIC 07', HITCH,
                    'SESSION PERF session=2 outcome=run-ended frames=13')
        self.assertEqual(early['sessions'][2]['circuit'], 'PACIFIC 07')
        self.assertNotIn('driving_attempt', early['frame_hitches'][0])
        for frame in (7, 8, 13):
            detail, = run(LOAD, VIEW, HITCH.replace('frame=12', f'frame={frame}'), DRIVE)['frame_hitches']
            self.assertNotIn('driving_attempt', detail)
        detail, = run(LOAD, VIEW, HITCH, DRIVE.replace('first=8', 'first=7'))['frame_hitches']
        self.assertNotIn('driving_attempt', detail)

    def test_no_hitch_crossover(self):
        for boundary in ('SESSION PERF session=2 outcome=run-ended frames=13', 'PHASE frontend',
                         'PHASE load-manifest', LOAD.replace('session=2', 'session=4')):
            report = run(LOAD, VIEW, SIM, DRIVE, boundary, HITCH)
            detail, = report['frame_hitches']
            self.assertNotEqual(detail['session'], 2)
            self.assertNotIn('driving_attempt', detail)
            self.assertNotIn('simulation', detail)
        for broken in (HITCH[:-5], HITCH.replace('queuesample=1', 'queuesample=2'),
                       HITCH.replace('11.3', '14.3'), HITCH.replace('16.7', 'nan'),
                       HITCH.replace('total=83.6', 'total=30'), HITCH.replace('sim=64.3', 'sim=-1')):
            report = run(LOAD, VIEW, SIM, broken, DRIVE)
            self.assertTrue(report['warnings'])
            self.assertFalse(report['frame_hitches'])
        for broken in (SIM.replace('60.6', 'inf'), SIM.replace('64.0', '-1'), SIM[:51]):
            report = run(LOAD, VIEW, SIM, broken, HITCH, DRIVE)
            self.assertTrue(report['warnings'])
            self.assertNotIn('simulation', report['frame_hitches'][0])
        for line in ('LOG rotation failed', 'REPORT unavailable', 'STALL main loop did not advance'):
            self.assertTrue(run(VIEW, DRIVE, line)['warnings'])

    def test_appended_log(self):
        first = ['[     85.3] MSR 3DS build earlier', 'CPU new3ds=1', LOAD, VIEW, DRIVE, SIM]
        second = ['[   2398.2] MSR 3DS build later', 'LOG rotation failed', 'CPU new3ds=0',
                  LOAD, VIEW, HITCH, DRIVE, 'SUMMARY reason=clean frames=13 hitches=21']
        self.assertEqual(list(log.launches('msr.log', [])), ['msr.log'])
        self.assertEqual(list(log.launches('msr.log', ['  ', ''] + first)), ['msr.log'])
        self.assertEqual(list(log.launches('msr.log', first)), ['msr.log'])
        reports = log.launches('msr.log', iter(first + second))
        self.assertEqual(list(reports), ['msr.log at line 1', 'msr.log at line 7'])
        one, two = reports.values()
        self.assertEqual((one['model'], two['model']), ('new', 'original'))
        self.assertEqual((one['exit'], two['exit']), (None, 'clean'))
        self.assertEqual([r['sessions'][2]['intervals'] for r in (one, two)], [4, 4])
        self.assertIn('LOG rotation failed', two['warnings'])
        self.assertEqual(two['hitches_total'], 21)
        detail, = two['frame_hitches']
        self.assertEqual(detail['line'], 12)
        self.assertNotIn('simulation', detail)

    def test_corrupt_and_duplicate(self):
        for s in (DRIVE[:-4], DRIVE.replace('vblanks=12', 'vblanks=7'), DRIVE.replace('at=11', 'at=13'),
                  DRIVE.replace('one=2', 'one=3'), DRIVE.replace('worst=8', 'worst=4')):
            r = run(VIEW, s)
            self.assertTrue(r['warnings'])
            self.assertNotIn('fps', r['sessions'][2])
        r = run(VIEW, DRIVE, DRIVE)
        self.assertTrue(r['warnings'])
        self.assertEqual(r['sessions'][2]['intervals'], 4)

    def test_truncated(self):
        r = log.summarise([VIEW, DRIVE])
        self.assertNotIn('target_share_pct', r['sessions'][2])
        self.assertIn('no clean shutdown recorded', r['warnings'])
        self.assertRaises(ValueError, log.summarise, ['MSR 3DS build X', 'MSR 3DS build X'])


if __name__ == '__main__':
    unittest.main()
