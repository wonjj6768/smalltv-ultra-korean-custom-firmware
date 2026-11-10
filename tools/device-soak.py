#!/usr/bin/env python3
"""Read-only health sampling. Run manually after installing this firmware."""
import argparse
from datetime import datetime, timezone
import json
import math
from pathlib import Path
import time
from urllib.error import HTTPError, URLError
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[1]


def analyze_health(health, previous, sent_at, elapsed):
    if not isinstance(health, dict):
        raise ValueError('Health response is not an object')
    uptime = health.get('uptime_seconds')
    if isinstance(uptime, bool) or not isinstance(uptime, (int, float)) or not math.isfinite(uptime) or uptime < 0:
        raise ValueError('Health response has no valid uptime_seconds')
    result = {'response_ms': round(elapsed * 1000, 3)}
    if previous:
        old_boot, new_boot = previous.get('boot_id'), health.get('boot_id')
        result['reboot_detected'] = ((old_boot is not None and new_boot is not None and old_boot != new_boot)
                                     or uptime < previous['uptime_seconds'])
    device_time = health.get('unix_time')
    if device_time is not None:
        if isinstance(device_time, bool) or not isinstance(device_time, (int, float)) or not math.isfinite(device_time):
            raise ValueError('Invalid device unix_time')
        valid = health.get('clock_valid', device_time > 1600000000)
        result['clock_valid'] = bool(valid)
        if valid:
            # The firmware reports whole seconds. Account for quantization and
            # half the request duration; this is an estimate, not an NTP probe.
            result['estimated_clock_offset_seconds'] = round(device_time + 0.5 - (sent_at + elapsed / 2), 3)
            result['clock_offset_uncertainty_seconds'] = round(0.5 + elapsed / 2, 3)
    return result


def collect_sample(url, previous=None):
    sent_at, started = time.time(), time.monotonic()
    sample = {'sampled_at': datetime.fromtimestamp(sent_at, timezone.utc).isoformat()}
    try:
        with urlopen(url.rstrip('/') + '/api/v1/system/health', timeout=20) as response:
            payload = response.read(65537)
        if len(payload) > 65536:
            raise ValueError('Health response exceeds 64 KiB')
        health = json.loads(payload)
        sample.update(analyze_health(health, previous, sent_at, time.monotonic() - started))
        sample['health'] = health
    except (HTTPError, URLError, TimeoutError, OSError, ValueError, KeyError) as error:
        sample['error'] = str(error)
    return sample


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('url', help='Device base URL, e.g. http://192.168.1.50')
    parser.add_argument('--days', type=float, default=8)
    parser.add_argument('--interval', type=float, default=60)
    args = parser.parse_args()
    if not math.isfinite(args.days) or not math.isfinite(args.interval) or args.days <= 0 or args.interval < 1:
        parser.error('days must be positive and interval must be at least one second')
    output = ROOT / 'outputs/device-soak.jsonl'
    output.parent.mkdir(parents=True, exist_ok=True)
    print(f'Read-only samples -> {output}; Ctrl+C stops sampling.')
    started = time.monotonic()
    previous = None
    next_sample = started
    try:
        with output.open('a', encoding='utf-8') as log:
            while time.monotonic() - started < args.days * 86400:
                sample = collect_sample(args.url, previous)
                if 'health' in sample:
                    previous = sample['health']
                if sample.get('reboot_detected'):
                    print('Device boot changed or uptime decreased: reboot detected.', flush=True)
                if 'error' in sample:
                    print(f"Sample failed: {sample['error']}", flush=True)
                log.write(json.dumps(sample, ensure_ascii=False) + '\n')
                log.flush()
                next_sample += args.interval
                now = time.monotonic()
                if next_sample <= now:
                    next_sample += (int((now - next_sample) / args.interval) + 1) * args.interval
                time.sleep(max(0, min(next_sample, started + args.days * 86400) - now))
    except KeyboardInterrupt:
        print('Sampling stopped.')


if __name__ == '__main__':
    main()
