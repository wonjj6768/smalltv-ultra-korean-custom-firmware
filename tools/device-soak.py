#!/usr/bin/env python3
"""Read-only health sampling. Run manually after installing this firmware."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import time
from urllib.error import HTTPError, URLError
from urllib.request import urlopen

ROOT = Path(__file__).resolve().parents[1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('url', help='Device base URL, e.g. http://192.168.1.50')
    parser.add_argument('--days', type=float, default=8)
    parser.add_argument('--interval', type=float, default=60)
    args = parser.parse_args()
    if args.days <= 0 or args.interval < 1:
        parser.error('days must be positive and interval must be at least one second')
    output = ROOT / 'outputs/device-soak.jsonl'
    output.parent.mkdir(parents=True, exist_ok=True)
    print(f'Read-only samples -> {output}; Ctrl+C stops sampling.')
    started = time.monotonic()
    previous_uptime = None
    try:
        with output.open('a', encoding='utf-8') as log:
            while time.monotonic() - started < args.days * 86400:
                sample = {'sampled_at': datetime.now(timezone.utc).isoformat()}
                try:
                    with urlopen(args.url.rstrip('/') + '/api/v1/system/health', timeout=20) as response:
                        sample['health'] = json.load(response)
                    uptime = sample['health']['uptime_seconds']
                    if previous_uptime is not None and uptime < previous_uptime:
                        sample['reboot_detected'] = True
                        print('Device uptime decreased: reboot detected.', flush=True)
                    previous_uptime = uptime
                except (HTTPError, URLError, TimeoutError, OSError, ValueError, KeyError) as error:
                    sample['error'] = str(error)
                    print(f"Sample failed: {error}", flush=True)
                log.write(json.dumps(sample, ensure_ascii=False) + '\n')
                log.flush()
                time.sleep(args.interval)
    except KeyboardInterrupt:
        print('Sampling stopped.')


if __name__ == '__main__':
    main()
