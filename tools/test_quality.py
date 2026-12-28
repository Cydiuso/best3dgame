"""Small offline checks for the quality runner and graphics delegation."""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch
from io import StringIO

import asset_task
import dev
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

    def test_one_run_at_a_time(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)/'test.lock'
            with dev.Turn(path):
                second = dev.Turn(path)
                self.assertFalse(second.take())
            self.assertTrue(second.take())
            second.file.close()

    def test_faults(self):
        def fault(line):
            return bool(dev.FAULT.search(dev.HARMLESS.sub('', line)))
        for line in ('Unknown argument --x', '3 frames, 2 validation errors', 'Logic: "Draw" was aborted in the script', 'ERROR: x'):
            self.assertTrue(fault(line), line)
        for line in ('Rune "A": 0 nodes -> 11 rules, 0 errors', '300 frames, 0 validation errors, 2 ms'):
            self.assertFalse(fault(line), line)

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

    def test_scene_named(self):
        with tempfile.TemporaryDirectory() as tmp:
            for name in ('01 Cast Off', '02 The Bay', '03 The Lookout'):
                (Path(tmp)/'scenes'/name).mkdir(parents=True)
            self.assertEqual(dev.scene_named(Path(tmp), '03'), '03 The Lookout')
            self.assertEqual(dev.scene_named(Path(tmp), 'cast off'), '01 Cast Off')
            for wrong in ('Powder Cove', 'The'): # (none, and more than one)
                with self.assertRaises(SystemExit):
                    dev.scene_named(Path(tmp), wrong)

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
