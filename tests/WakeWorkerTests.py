"""Model-backed CPU tests. No microphone, NPU, commands, or hardware."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import numpy as np

root = Path(sys.argv.pop(1))
spec = importlib.util.spec_from_file_location('amina_worker', root / 'runtime/wake/amina_worker.py')
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)
model = root / 'assets/wake' / json.loads((root / 'assets/wake/manifest.json').read_text())['source_file']


class Tests(unittest.TestCase):
    def test_model_state_and_bounded_silence(self):
        engine = module.Engine(model)
        self.assertEqual(engine.output_scale, 1 / 256)  # Never /255.
        self.assertEqual(engine.output_zero, 0)
        for _ in range(400):
            self.assertFalse(engine.push(np.zeros(512, dtype=np.int16)))
        self.assertLessEqual(len(engine.frames), 2)
        self.assertLessEqual(len(engine.scores), 7)
        self.assertLessEqual(engine.pending.size, 160)

    def test_integrity_and_frozen_parameters(self):
        with tempfile.TemporaryDirectory() as directory:
            bad = Path(directory) / 'bad.tflite'
            bad.write_bytes(model.read_bytes()[:-1] + b'X')
            with self.assertRaisesRegex(ValueError, 'SHA256'):
                module.Engine(bad)
        with self.assertRaises(ValueError):
            module.Engine(model, 0.98)
        with self.assertRaises(ValueError):
            module.Engine(model, window=6)

    def test_wire_reset_eof_and_failure(self):
        data = b'A' + bytes(1024)
        result = subprocess.run([sys.executable, str(root / 'runtime/wake/amina_worker.py'), '--model', str(model)],
                                input=data + b'R' + data, capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b'RNRN')
        result = subprocess.run([sys.executable, str(root / 'runtime/wake/amina_worker.py'), '--model', str(model)],
                                input=b'A\0', capture_output=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(result.stdout, b'R')

    def test_retry_requires_a_falling_peak_and_both_replays(self):
        pcm = np.full(512, 1000, dtype=np.int16)
        for results in ([False], [True, False], [True, True]):
            engine = module.RetryEngine(model)
            # Control just the live scores. Keep the production history and gate.
            with patch.object(module.Engine, 'push', return_value=False) as live, \
                    patch.object(engine, '_check', side_effect=results) as replay:
                def frame(score):
                    engine.scores.extend([score] * 7)
                    return engine.push(pcm)
                self.assertFalse(frame(.97))
                self.assertFalse(frame(.2))  # No complete history yet.
                for _ in range(65):
                    self.assertFalse(frame(.94))
                for _ in range(3):
                    self.assertFalse(engine.push(np.zeros_like(pcm)))
                self.assertFalse(frame(.97))
                self.assertFalse(frame(.98))
                replay.assert_not_called()
                self.assertEqual(frame(.90), all(results))
                self.assertEqual([c.args[1] for c in replay.call_args_list], [80, 105][:len(results)])
                self.assertEqual(len(replay.call_args.args[0]), 65 * 512)
                self.assertFalse(frame(.96))
                self.assertFalse(frame(.90))  # Retry budget exhausted.
                live.return_value = True
                self.assertTrue(frame(1.0))  # Ordinary hits always win.
                self.assertEqual(len(engine.history), 65)

    def test_no_retry_for_continuous_sound_or_edge_silence(self):
        sound = np.full(512, -32768, dtype=np.int16)
        quiet = np.zeros_like(sound)
        for history in ([sound] * 65, [quiet] * 65, [quiet] * 40 + [sound] * 25,
                        [sound] * 56 + [quiet] * 9, [sound] * 50 + [quiet] + [sound] * 14):
            engine = module.RetryEngine(model)
            with patch.object(module.Engine, 'push', return_value=False), \
                    patch.object(engine, '_check') as replay:
                for block in history[:-1]:
                    engine.push(block)
                engine.near = True
                self.assertFalse(engine.push(history[-1]))
                replay.assert_not_called()

    def test_retry_requires_each_score_and_preserves_live_state(self):
        engine = module.RetryEngine(model)
        pcm = np.zeros(512, dtype=np.int16)
        for _ in range(65):
            self.assertFalse(engine.push(pcm))
        before = list(engine.scores)
        self.assertFalse(engine._check(np.concatenate(engine.history), 80))
        self.assertEqual(list(engine.scores), before)
        with self.assertRaises(ValueError):
            engine.push(pcm[:-1])

        for strict in (False, True):
            trial = module.Engine(engine.content)
            class Interpreter:
                def set_tensor(self, *_): pass
                def invoke(self): pass
                def get_tensor(self, *_): return np.array([[253]], dtype=np.uint8)
            trial.interpreter = Interpreter()
            trial.scores.extend([255 / 256] * 6)
            # The mean passes but one of the seven scores is below 0.99.
            self.assertEqual(trial.push(np.zeros(1024, dtype=np.int16), strict=strict), not strict)

    def test_retry_wire_reset(self):
        packet = b'A' + bytes(1024)
        result = subprocess.run([sys.executable, str(root / 'runtime/wake/amina_worker.py'),
                                 '--model', str(model), '--retry'], input=packet * 70 + b'R' + packet,
                                capture_output=True, timeout=10)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout, b'R' + b'N' * 70 + b'RN')

    def test_requires_full_window(self):
        engine = module.Engine(model)
        class Interpreter:
            count = 0
            def set_tensor(self, *_): pass
            def invoke(self): self.count += 1
            def get_tensor(self, *_): return np.array([[254]], dtype=np.uint8)
        fake = Interpreter()
        engine.interpreter = fake
        while fake.count < 7:
            detected = engine.push(np.zeros(160, dtype=np.int16))
            self.assertEqual(detected, fake.count == 7)

    def test_output_dequantization_and_window(self):
        # Real model metadata with deterministic inference output: 253/256 < .99,
        # 254/256 > .99. This catches the unsafe /255 threshold change.
        engine = module.Engine(model)
        class Interpreter:
            def set_tensor(self, *_): pass
            def invoke(self): pass
            def get_tensor(self, *_): return np.array([[253]], dtype=np.uint8)
        engine.interpreter = Interpreter()
        for _ in range(30):
            self.assertFalse(engine.push(np.zeros(512, dtype=np.int16)))
        engine.interpreter.get_tensor = lambda *_: np.array([[254]], dtype=np.uint8)
        self.assertTrue(any(engine.push(np.zeros(512, dtype=np.int16)) for _ in range(30)))
        # Metadata, including nonzero zero_point, actually controls dequantization.
        engine.output_zero = 254
        engine.scores.clear()
        for _ in range(30):
            self.assertFalse(engine.push(np.zeros(512, dtype=np.int16)))


unittest.main()
