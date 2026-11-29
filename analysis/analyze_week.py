"""Analyze the Laundromation reliability run from the Node-RED CSV logs.

Usage (from the Project starter folder):
    python analysis/analyze_week.py
    python analysis/analyze_week.py --logs C:/Users/ritik/laundromation-logs --hours 72 \
        --labels analysis/family_log.csv --out analysis/week_report.txt

Reads telemetry-*.csv and events-*.csv written by nodered/flows.json, and reports:
  - every boot (reset reason, rows, missing seq numbers)
  - every gap > 2 publish periods, with its cause
  - received vs expected messages for the whole run, each day, and the N-hour window
    (default: the 72 hours starting at the first message)
  - RSSI and vibration distributions (to justify the RUNNING threshold)
  - vibration sessions, split into steady dryer cycles vs short/bursty activity
  - a check of the family's dryer-start notes against the measured cycles
Times are when the desktop received each message, shown in this computer's local time.
"""
import argparse, csv, glob, os, statistics, sys
from datetime import datetime, timedelta

PERIOD_S = 5.0            # firmware PERIOD_MS
THRESHOLD_G = 0.02        # firmware VIB_RUNNING_G
DONE_IDLE_S = 300         # "5 minutes of no vibration means DONE"
STEADY_ROWS = 24          # 2 min of consecutive RUNNING rows = a sustained run (dryer drum turning)
DRYER_MIN_STEADY_S = 600  # a session with >= 10 min of consecutive RUNNING is a dryer cycle


def local(t):
    return datetime.fromtimestamp(t).strftime('%a %m-%d %H:%M:%S')


def load(logdir):
    rows = []
    for f in sorted(glob.glob(os.path.join(logdir, 'telemetry-*.csv'))):
        with open(f, newline='') as fh:
            for r in csv.DictReader(fh):
                try:
                    rows.append({
                        't': int(r['rx_epoch_ms']) / 1000, 'seq': int(r['seq']), 'boot': int(r['boot']),
                        'reset': r['reset'], 'state': r['state'], 'uptime_s': r['uptime_s'],
                        'rms': float(r['vib_rms_g']) if r['vib_rms_g'] else None,
                        'peak': float(r['vib_peak_g']) if r['vib_peak_g'] else None,
                        'rssi': int(r['rssi']) if r['rssi'] else None,
                        'temp': float(r['temp_c']) if r['temp_c'] else None,
                    })
                except (KeyError, ValueError) as e:
                    print(f'skipping bad row in {os.path.basename(f)}: {e}')
    rows.sort(key=lambda r: r['t'])
    events = []
    for f in sorted(glob.glob(os.path.join(logdir, 'events-*.csv'))):
        with open(f, newline='') as fh:
            for r in csv.DictReader(fh):
                events.append((int(r['rx_epoch_ms']) / 1000, r['event'], r['detail']))
    events.sort()
    return rows, events


def coverage(rows, t0, t1):
    """Messages received in [t0, t1) vs expected, and outage time (gaps > 2 periods only)."""
    rs = [r for r in rows if t0 <= r['t'] < t1]
    expected = (t1 - t0) / PERIOD_S
    ts = [t0] + [r['t'] for r in rs] + [t1]
    outage = sum(b - a - PERIOD_S for a, b in zip(ts, ts[1:]) if b - a > 2 * PERIOD_S + 0.5)
    return len(rs), expected, outage


def sessions(rows):
    """Group RUNNING rows into sessions; IDLE shorter than DONE_IDLE_S stays in the same session."""
    out, cur = [], None
    for r in rows:
        if r['state'] != 'RUNNING':
            continue
        if cur and r['t'] - cur['rows'][-1]['t'] <= DONE_IDLE_S:
            cur['rows'].append(r)
        else:
            cur = {'rows': [r]}
            out.append(cur)
    for s in out:
        t0, t1 = s['rows'][0]['t'], s['rows'][-1]['t']
        span = [r for r in rows if t0 <= r['t'] <= t1]
        # longest streak of consecutive RUNNING rows, and when the first sustained run begins
        best = run = 0; best_start = steady_start = None; run_start = None
        for r in span:
            if r['state'] == 'RUNNING':
                if run == 0: run_start = r['t']
                run += 1
                if run == STEADY_ROWS and steady_start is None: steady_start = run_start
                if run > best: best, best_start = run, run_start
            else:
                run = 0
        rms = [r['rms'] for r in s['rows'] if r['rms'] is not None]
        peak = [r['peak'] for r in s['rows'] if r['peak'] is not None]
        s.update(start=t0, end=t1, n_running=len(s['rows']), n_span=len(span),
                 duty=len(s['rows']) / max(1, len(span)), longest_s=best * PERIOD_S,
                 steady_start=steady_start, median_rms=statistics.median(rms),
                 max_peak=max(peak) if peak else float('nan'))
        s['kind'] = 'dryer cycle' if s['longest_s'] >= DRYER_MIN_STEADY_S else (
            'blip' if s['n_running'] <= 3 else 'short/bursty')
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--logs', default=os.path.join(os.environ.get('USERPROFILE') or os.path.expanduser('~'),
                                                   'laundromation-logs'))
    ap.add_argument('--window-start', help='local time "YYYY-MM-DD HH:MM[:SS]"; default = first message')
    ap.add_argument('--hours', type=float, default=72)
    ap.add_argument('--labels', help='CSV with a "start_local" column (YYYY-MM-DD HH:MM) of noted dryer starts')
    ap.add_argument('--out', help='also write the report to this file')
    a = ap.parse_args()

    lines = []
    p = lambda s='': lines.append(s)
    rows, events = load(a.logs)
    if not rows:
        sys.exit(f'no telemetry rows found in {a.logs}')

    p(f'Laundromation reliability run  (logs: {a.logs})')
    p(f'{len(rows)} telemetry rows, {local(rows[0]["t"])} -> {local(rows[-1]["t"])}')
    keys = [(r['boot'], r['seq']) for r in rows]
    p(f'duplicate (boot, seq) rows: {len(keys) - len(set(keys))}')

    p('\n== Boots')
    by_boot = {}
    for r in rows:
        by_boot.setdefault(r['boot'], []).append(r)
    for b, g in by_boot.items():
        seqs = {r['seq'] for r in g}
        missing = max(seqs) - min(seqs) + 1 - len(seqs)
        p(f'boot {b}: reset {g[0]["reset"]:<14} {local(g[0]["t"])} -> {local(g[-1]["t"])}  '
          f'rows {len(g)}  seq {min(seqs)}-{max(seqs)}  missing {missing}  ran {int(g[-1]["uptime_s"]) / 3600:.1f} h')

    p('\n== Gaps > 10 s between received messages')
    for x, y in zip(rows, rows[1:]):
        dt = y['t'] - x['t']
        if dt > 2 * PERIOD_S + 0.5:
            cause = (f'reboot, reset {y["reset"]}' if y['boot'] != x['boot']
                     else f'same boot, lost seq {x["seq"] + 1}-{y["seq"] - 1}')
            p(f'{local(x["t"])}  {dt:7.1f} s  {cause}')

    p('\n== Events (online/offline, Node-RED restarts, stale warnings)')
    for t, ev, detail in events:
        p(f'{local(t)}  {ev:<14} {detail}')

    p('\n== Coverage (expected = elapsed / 5 s; outage = time inside gaps > 10 s)')
    def cov_line(label, t0, t1):
        n, exp, out = coverage(rows, t0, t1)
        p(f'{label:<22} {local(t0)} -> {local(t1)}  received {n} / ~{exp:.0f} ({100 * n / exp:.3f}%)  '
          f'outage {out:.0f} s  availability {100 * (1 - out / (t1 - t0)):.3f}%')
    w0 = (datetime.strptime(a.window_start, '%Y-%m-%d %H:%M:%S' if a.window_start.count(':') == 2
                            else '%Y-%m-%d %H:%M').timestamp() if a.window_start else rows[0]['t'])
    w1 = w0 + a.hours * 3600
    cov_line(f'{a.hours:g} h window', w0, w1)
    wb = sorted({r['boot'] for r in rows if w0 <= r['t'] < w1})
    p(f'{"":<22} boots in window: {wb}  (reboots inside window: {len(wb) - 1})')
    cov_line('whole run', rows[0]['t'], rows[-1]['t'])
    for day in sorted({datetime.fromtimestamp(r['t']).date() for r in rows}):
        d0 = datetime.combine(day, datetime.min.time())
        cov_line(str(day), max(d0.timestamp(), rows[0]['t']),
                 min((d0 + timedelta(days=1)).timestamp(), rows[-1]['t']))

    rs = [r['rssi'] for r in rows if r['rssi'] is not None]
    q = statistics.quantiles(rs, n=100)
    p(f'\n== Wi-Fi RSSI (dBm): min {min(rs)}  p1 {q[0]:.0f}  p5 {q[4]:.0f}  median {statistics.median(rs):.0f}  '
      f'max {max(rs)}   rows <= -75: {sum(x <= -75 for x in rs)}')
    temps = [r['temp'] for r in rows if r['temp'] is not None]
    if temps:
        p(f'== Temperature (C): min {min(temps)}  max {max(temps)}')

    v = sorted(r['rms'] for r in rows if r['rms'] is not None)
    p(f'\n== Vibration RMS (g), {len(v)} rows; firmware threshold {THRESHOLD_G} g')
    p('  ' + '  '.join(f'p{q_}={v[min(len(v) - 1, int(len(v) * q_ / 100))]:.4f}'
                       for q_ in (50, 90, 95, 98, 99, 99.9)))
    bins = [0, 0.005, 0.01, 0.015, 0.02, 0.025, 0.03, 0.035, 0.04, 0.045, 0.05, 0.06, 0.08, 0.1, float('inf')]
    for lo, hi in zip(bins, bins[1:]):
        n = sum(lo <= x < hi for x in v)
        p(f'  {lo:.3f}-{hi:<6.3f} {n:7d}  {"#" * min(60, max(1 if n else 0, round(60 * n / len(v) ** 0.5 / 20)))}')

    ss = sessions(rows)
    p(f'\n== Vibration sessions (RUNNING rows; IDLE < {DONE_IDLE_S // 60} min stays in the session)')
    p('  start               end                 min   duty  longest  steady start         median   max peak  kind')
    for s in ss:
        st = local(s['steady_start'])[4:] if s['steady_start'] else '-'
        p(f'  {local(s["start"])}  {local(s["end"])[4:]}  {(s["end"] - s["start"]) / 60:5.1f}  {s["duty"]:4.2f}  '
          f'{s["longest_s"] / 60:5.1f}m  {st:<19}  {s["median_rms"]:.4f}  {s["max_peak"]:.3f}     {s["kind"]}')
    dry = [s for s in ss if s['kind'] == 'dryer cycle']
    p(f'  {len(dry)} dryer cycles, {sum(s["kind"] == "short/bursty" for s in ss)} short/bursty sessions, '
      f'{sum(s["kind"] == "blip" for s in ss)} blips')

    if a.labels:
        p('\n== Family notes vs measured dryer cycles')
        with open(a.labels, newline='') as fh:
            for lab in csv.DictReader(fh):
                t = datetime.strptime(lab['start_local'], '%Y-%m-%d %H:%M').timestamp()
                cand = min(dry, key=lambda s: abs((s['steady_start'] or s['start']) - t), default=None)
                if not cand or abs((cand['steady_start'] or cand['start']) - t) > 3600:
                    p(f'  noted {lab["start_local"]}: NO measured dryer cycle within 1 h')
                    continue
                ss_t = cand['steady_start'] or cand['start']
                p(f'  noted {lab["start_local"]}: steady run from {local(ss_t)} ({(ss_t - t) / 60:+.1f} min), '
                  f'first RUNNING {local(cand["start"])} ({(cand["start"] - t) / 60:+.1f} min), '
                  f'ends {local(cand["end"])}, {(cand["end"] - ss_t) / 60:.0f} min')

    text = '\n'.join(lines)
    print(text)
    if a.out:
        with open(a.out, 'w', encoding='utf-8') as fh:
            fh.write(text + '\n')
        print(f'\nreport written to {a.out}')


if __name__ == '__main__':
    main()
