"""Small offline checks for the quality runner and graphics delegation."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from io import StringIO

import asset_task
import quality
import sync_agents


class QualityTest(unittest.TestCase):
    def test_measurement(self):
        log = ('GPU: Example\nSwapchain: 1280 x 720 (window)\n'
               '300 frames, 0 validation errors, 2.03 ms per frame (second half, longest 6.4 ms), GPU 1.25 ms')
        self.assertEqual(quality.timings(log, 300)['longest_ms'], 6.4)
        for invalid in ('', log.replace('300 frames', '20 frames'), log.replace('0 validation', '2 validation')):
            with self.assertRaises(ValueError):
                quality.timings(invalid, 300)

    def test_regression(self):
        old = dict(mode='offscreen', gpu='A', resolution='1280 x 720', workload=['test'], median_ms=5)
        quality.compare_perf(old, dict(old, median_ms=5.1), 15)
        for change in (dict(mode='visible'), dict(gpu='B'), dict(resolution='960 x 540'), dict(workload=[]), dict(median_ms=6)):
            with self.assertRaises(ValueError):
                quality.compare_perf(old, dict(old, **change), 15)

    def test_hidden_by_default(self):
        for visual in (False, True):
            self.assertEqual(quality.display_flags(visual, False), ['--hidden'])
        self.assertEqual(quality.display_flags(True, True), ['--hidden'])
        self.assertEqual(quality.display_flags(False, True), [])

    def test_roles(self):
        for path, data in sync_agents.definitions():
            self.assertEqual((quality.ROOT/path).read_text(encoding='utf-8'), data, str(path))

    def test_asset_handoff(self):
        with patch.object(sys, 'argv', ['asset_task.py']), patch.object(sys, 'stdin', StringIO('Draw the icon')), \
                patch('asset_task.shutil.which', return_value='codex'), patch('asset_task.subprocess.run') as run:
            asset_task.main()
            cmd = run.call_args.args[0]
            self.assertEqual(cmd[cmd.index('--model')+1], 'gpt-6.3-astra')
            self.assertEqual(cmd[cmd.index('--sandbox')+1], 'workspace-write')
            self.assertIn('--no-subagents', cmd)
            self.assertIn(b'Draw the icon', run.call_args.kwargs['input'])

    def test_capture(self):
        try:
            from PIL import Image
        except ImportError:
            self.skipTest('Pillow is required for visual runs only')
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp).resolve() # (Windows may give the short form NAME~1)
            path = root/'shot.bmp'
            image = Image.new('RGB', (1280,720))
            image.save(path)
            with self.assertRaises(ValueError):
                quality.capture(path, None, root, {})
            image.paste('white', (0,0,320,720))
            image.save(path)
            image.save(root/'reference.png')
            scene = dict(region=[0,0,100,100], reference='reference.png', max_error=15)
            self.assertEqual(quality.capture(path, None, root, scene)['region_error'], 0)
            image.paste('blue', (0,0,100,100))
            image.save(path)
            with self.assertRaises(ValueError):
                quality.capture(path, None, root, scene)


if __name__ == '__main__':
    unittest.main()
