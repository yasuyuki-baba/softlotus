"""Integration tests: python3 test_audition.py /absolute/path/to/softlotus-audition."""

import io
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest
import wave

from render_samples import dry_input, straight_strum


RENDERER = Path(sys.argv.pop(1)).resolve()


class AuditionTests(unittest.TestCase):
    def render(self, preset=0, bpm=160, mix='preset', **overrides):
        with tempfile.TemporaryDirectory() as folder:
            dry, wet = Path(folder) / 'dry.wav', Path(folder) / 'wet.wav'
            args = [RENDERER, str(bpm), str(preset), str(mix), dry, wet]
            for name, value in overrides.items():
                flag = '--param' if name in ('decay', 'predelay', 'feedback') else '--fx'
                args.extend([flag, name, str(value)])
            subprocess.run(args, check=True, capture_output=True)
            return dry.read_bytes(), wet.read_bytes()

    def test_metadata(self):
        metadata = json.loads(subprocess.check_output([RENDERER, '--metadata']))
        self.assertEqual([spec['id'] for spec in metadata['parameters']], ['decay', 'predelay', 'feedback'])
        self.assertEqual([p['name'] for p in metadata['presets']],
                         ['Soft Lotus', 'Lotus Choir', 'Endless Bloom', 'Prism Drift',
                          'Velvet Haze', 'Crystal Rain'])
        specs = {spec['id']: spec for spec in metadata['fxParameters']}
        sounds = [dict(zip(specs, p['fxValues'])) for p in metadata['presets']]
        self.assertEqual([fx['shimmer'] for fx in sounds], [0, 68, 38, 95, 0, 0])
        self.assertEqual([fx['delaySync'] for fx in sounds], [1, 1, 0, 1, 0, 1])
        self.assertEqual([fx['delayRightNote'] for fx in sounds], [10, 10, 10, 10, 10, 6])
        levels = [(5, 0), (4, 0), (5, 0), (5, 0), (0, 2), (0, 0)]
        for preset, expected_levels, mix in zip(metadata['presets'], levels, [100, 100, 100, 45, 55, 45]):
            self.assertEqual(len(preset['values']), 3)
            fx = dict(zip((s['id'] for s in metadata['fxParameters']), preset['fxValues']))
            self.assertEqual(fx['symOn'], 1)
            self.assertEqual((fx['symLevel'], fx['reverbLevel']), expected_levels)
            self.assertEqual(fx['compInfiniteRatio'], 0)
            self.assertEqual(fx['outputMix'], mix)
            self.assertEqual(len(preset['fxValues']), len(metadata['fxParameters']))
        self.assertEqual(len(metadata['fxParameters']), 40)
        self.assertTrue(specs['delaySync']['toggle'])
        self.assertEqual(len({spec['group'] for spec in metadata['fxParameters']}), 6)

    def test_straight_strum(self):
        with tempfile.TemporaryDirectory() as temp:
            pcm = Path(temp) / "guitar.pcm"
            # Constant input makes the fades at each stroke boundary measurable.
            pcm.write_bytes(struct.pack("<hh", 1000, 1000) * (16 * 48000))
            straight_strum(pcm, 72)
            data = pcm.read_bytes()
            eighth = 20000
            self.assertEqual(len(data), 35 * eighth * 4)
            for i in range(35):
                left, right = struct.unpack_from("<hh", data, i * eighth * 4)
                self.assertEqual(left, right)
                self.assertEqual(left == 0, i == 32 or (i < 32 and i % 8 in (0, 2, 4, 5, 6, 7)))

    def test_dry_input_ignores_only_trailing_silence(self):
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "dry.wav"
            def reference(**kwargs):
                path.write_bytes(self.render(**kwargs)[0])
                return dry_input(path)
            self.assertEqual(reference(), reference(decay=7))
            self.assertNotEqual(reference(), reference(bpm=90))

    def test_output_mix_preserves_dry_and_default(self):
        dry, wet = self.render()
        self.assertEqual(dry, self.render(outputMix=0)[1])
        self.assertEqual(wet, self.render(outputMix=100)[1])
        self.assertNotEqual(dry, self.render(reverbMix=0)[1])

    def test_factory_mix(self):
        def warm(**overrides):
            return self.render(4, 76, **overrides)[1]

        self.assertEqual(warm(), warm(symOn=1, delayOn=0))
        self.assertEqual(warm(), warm(reverbMix=100, outputMix=55))
        self.assertNotEqual(warm(), warm(outputMix=100))
        hall = self.render(5, 76)[1]
        self.assertEqual(hall, self.render(5, 76, parallelMix=100, outputMix=45)[1])
        self.assertNotEqual(hall, self.render(5, 76, outputMix=100)[1])
        limited = warm(compThreshold=-40, compInfiniteRatio=1)
        self.assertEqual(limited, warm(compThreshold=-40, compInfiniteRatio=1, compRatio=1))
        self.assertNotEqual(limited, warm(compThreshold=-40, compInfiniteRatio=0))
        choir = self.render(1, 76)[1]
        self.assertNotEqual(choir, self.render(0, 76, shimmer=68)[1])
        self.assertNotEqual(choir, self.render(1, 76, shimmer=0)[1])

    def test_output_level(self):
        def energy(data):
            with wave.open(io.BytesIO(data)) as audio:
                pcm = audio.readframes(audio.getnframes())
            return sum(sample * sample for (sample,) in struct.iter_unpack('<h', pcm))

        dry, wet = self.render(bpm=76)
        self.assertTrue(0.5 <= energy(wet) / energy(dry) <= 2.0)

    def test_fx_controls(self):
        original = self.render(mix=100)[1]
        for name, value in dict(compOn=0, eqOn=0, delayOn=0, reverbOn=0, symOn=0,
                                delayLeftNote=6, delaySync=0, eqMid=0, symSpeed=3, reverbHigh=1).items():
            with self.subTest(control=name):
                self.assertNotEqual(original, self.render(mix=100, **{name: value})[1])

    def test_overrides_change_audio(self):
        dry, original = self.render(mix=100)
        _, changed = self.render(mix=100, decay=0.3, predelay=120, feedback=0)
        self.assertNotEqual(original, changed)
        with wave.open(io.BytesIO(changed)) as audio:
            self.assertEqual(audio.getnchannels(), 2)
            self.assertEqual(audio.getframerate(), 48000)
        self.assertEqual(dry, self.render(mix=100, decay=0.3)[0])

    def test_long_decay_render(self):
        data = self.render(bpm=120, decay=40)[1]
        with wave.open(io.BytesIO(data)) as audio:
            rate = audio.getframerate()
            self.assertEqual(audio.getnframes(), rate * (4 + 3 + 40))
            audio.setpos(rate * 30)
            self.assertTrue(any(audio.readframes(rate)))

    def test_decimal_overrides(self):
        self.assertEqual(self.render(decay='3.25', eqMid='-2.5'),
                         self.render(decay='325e-2', eqMid='-25e-1'))

    def test_invalid_overrides(self):
        for name, value in [('decay', 'nan'), ('decay', 'inf'), ('decay', 40.1), ('decay', 'bad'),
                            ('decay', ' 3'), ('decay', '+3'), ('feedback', '4.2x'), ('symSpeed', '1,2'),
                            ('eqMid', '2 '), ('symSpeed', '1e99'), ('eqMid', ''),
                            ('unknown', 1), ('compOn', 0.5), ('compInfiniteRatio', 0.5),
                            ('symSpeed', 'nan'), ('delayLeft', 1001), ('eqMid', 16)]:
            with self.subTest(control=name, value=value):
                with self.assertRaises(subprocess.CalledProcessError):
                    self.render(**{name: value})


if __name__ == '__main__':
    unittest.main()
