import importlib.util
import json
from pathlib import Path
import unittest
from unittest.mock import patch, MagicMock

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('device_soak', ROOT / 'tools/device-soak.py')
soak = importlib.util.module_from_spec(spec)
spec.loader.exec_module(soak)


class SoakTests(unittest.TestCase):
    def test_boot_change_without_uptime_decrease(self):
        old = {'boot_id': 1, 'uptime_seconds': 5}
        new = {'boot_id': 2, 'uptime_seconds': 30}
        self.assertTrue(soak.analyze_health(new, old, 0, 0)['reboot_detected'])

    def test_uptime_fallback_and_stable_boot(self):
        self.assertTrue(soak.analyze_health({'uptime_seconds': 1}, {'uptime_seconds': 100}, 0, 0)['reboot_detected'])
        self.assertFalse(soak.analyze_health({'boot_id': 1, 'uptime_seconds': 101}, {'boot_id': 1, 'uptime_seconds': 100}, 0, 0)['reboot_detected'])

    def test_clock_offset_and_network_uncertainty(self):
        result = soak.analyze_health({'uptime_seconds': 10, 'unix_time': 1794351600, 'clock_valid': True}, None, 1794351598, 0.4)
        self.assertAlmostEqual(result['estimated_clock_offset_seconds'], 2.3)
        self.assertAlmostEqual(result['clock_offset_uncertainty_seconds'], 0.7)
        self.assertEqual(result['response_ms'], 400)

    def test_unsynced_and_older_firmware(self):
        result = soak.analyze_health({'uptime_seconds': 0, 'unix_time': 0, 'clock_valid': False}, None, 1794351600, 0.1)
        self.assertFalse(result['clock_valid'])
        self.assertNotIn('estimated_clock_offset_seconds', result)
        self.assertNotIn('clock_valid', soak.analyze_health({'uptime_seconds': 1}, None, 0, 0))

    def test_invalid_health(self):
        for health in (None, [], {}, {'uptime_seconds': True}, {'uptime_seconds': -1},
                       {'uptime_seconds': float('nan')}, {'uptime_seconds': '100'},
                       {'uptime_seconds': 1, 'unix_time': float('inf')}):
            with self.subTest(health=health), self.assertRaises(ValueError):
                soak.analyze_health(health, None, 0, 0)

    def test_collection_and_response_limit(self):
        response = MagicMock()
        response.__enter__.return_value = response
        response.read.return_value = json.dumps({'boot_id': 3, 'uptime_seconds': 200}).encode()
        with patch.object(soak, 'urlopen', return_value=response) as request:
            sample = soak.collect_sample('http://192.0.2.1/')
            self.assertEqual(sample['health']['boot_id'], 3)
            self.assertNotIn('error', sample)
            request.assert_called_once_with('http://192.0.2.1/api/v1/system/health', timeout=20)
        response.read.return_value = b'x' * 65537
        with patch.object(soak, 'urlopen', return_value=response):
            self.assertIn('64 KiB', soak.collect_sample('http://192.0.2.1')['error'])

    def test_lost_response_is_logged(self):
        with patch.object(soak, 'urlopen', side_effect=TimeoutError('timed out')):
            sample = soak.collect_sample('http://192.0.2.1')
            self.assertEqual(sample['error'], 'timed out')
            self.assertNotIn('health', sample)


if __name__ == '__main__':
    unittest.main()
