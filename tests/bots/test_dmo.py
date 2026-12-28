"""Small synthetic fixtures for the demo profiler. No game files needed."""
from pathlib import Path
import struct
import tempfile
import unittest

import dmo


class DemoInputs(unittest.TestCase):
    def test_dictionary_reference(self):
        # A, B and reference 256 (AB), packed without byte alignment.
        chunk = struct.pack("<HH", 4, 259) + bytes((65, 66, 0, 1))
        self.assertEqual(dmo.unpack(chunk), b"ABAB")
        with self.assertRaises(ValueError):
            dmo.unpack(chunk[:-1])

    def test_interleaved_deltas_and_chunks(self):
        # Decode a second tick for two players. The delta is bytewise,
        # including across a 16-bit field's low byte wrapping back to zero.
        a = dmo.INPUT.pack(-8, 0, 255, -512, 0)
        b = dmo.INPUT.pack(7, -4, -1, 200, 1)
        c = dmo.INPUT.pack(0, 5, 256, -513, 4)
        delta = bytes((new - old) % 256 for new, old in zip(c, a))
        payload = a + b + delta + bytes(len(b))

        def raw(data):
            return struct.pack("<HHH", len(data) + 4, len(data), 0) + data

        data = bytes(96 + 2 * 40) + struct.pack("<HB", 4, 2) + raw(payload[:20]) + raw(payload[20:])
        self.assertEqual(list(dmo.blocks(data, 4, len(data), 2)), [(2, a + b + c + b)])
        for records, end in [(3, len(data)), (4, len(data) - 1), (5, len(data))]:
            with self.assertRaises(ValueError):
                list(dmo.blocks(data, records, end, 2))

    def test_kuro_fixed_point_and_end_marker(self):
        prefix = bytearray(320 + 2*18 + 2 + 20)
        struct.pack_into("<8sHH", prefix, 0, b"KURODMO\x1a", 2, 320)
        prefix[32] = 2
        struct.pack_into("<hB", prefix, len(prefix) - 8, 1, 1)
        # A firing player strafe-runs, another runs on one axis and jumps.
        pair = (dmo.KURO.pack(2240, -2240, 8 << 16, 0, 0, 0, 1 << 17) +
                dmo.KURO.pack(2240, 0, 0, 0, 0, 0, 1 << 19))
        end = b"\xff" * dmo.KURO.size
        data = prefix + pair * 2400
        mode, match = dmo.sw_demo(data + end + pair)
        self.assertEqual((mode, match.hz), ("sw tdm", 40))
        self.assertEqual(match.counts["inputs"], 4800)
        self.assertEqual(match.counts["fast"], 2400)
        self.assertEqual(match.counts["fire"], 2400)
        self.assertEqual(match.counts["moving_fire"], 2400)
        self.assertEqual(match.counts["jump"], 1)
        self.assertEqual(match.runs["jump_hold"], {2400: 1})
        self.assertEqual(match.runs["turn"], {11: 2400})
        for bad in (data, data[:-dmo.KURO.size] + end):
            with self.assertRaises(ValueError):
                dmo.sw_demo(bad)

    def test_classic_sw_input(self):
        prefix = bytearray(35 + 2*18 + 2 + 20)
        struct.pack_into("<16sB", prefix, 0, b"arena.map", 2)
        struct.pack_into("<hB", prefix, len(prefix) - 8, 1, 0)
        pair = dmo.SW_INPUT.pack(2240, 0, -8, 0, 3 << 4) + bytes(dmo.SW_INPUT.size)
        mode, match = dmo.sw_demo(prefix + pair * 2400 + b"\xff" * dmo.SW_INPUT.size)
        self.assertEqual((mode, match.hz), ("sw dm", 40))
        self.assertEqual(match.counts["inputs"], 2400)  # ignores the inactive player
        self.assertEqual(match.counts["smoke_bomb"], 1)
        self.assertEqual(match.runs["turn"], {11: 2400})

    def test_active_firing_samples(self):
        sample = dmo.Sample()
        sample.track([(0, 0, 0, 0, 0, 0, 0)] * 90 + [(0, 512, 0, 0, 0, 0, 0)] * 50 +
                     [(0, 0, 0, 4, 0, 0, 0)] * 10 + [(0, 512, 0, 4, 0, 0, 0)] * 30)
        self.assertEqual(sample.counts["inputs"], 180)
        self.assertEqual(sample.counts["moving_fire"], 30)
        self.assertEqual(sample.counts["fire"], 40)

    def test_live_and_recorded_inputs_use_same_units(self):
        recording = dmo.Sample()
        rows = bytearray()
        trace = ["Bot map mode=1 sectors=10 hz=30"]
        for i in range(60):
            fire = int(i % 12 < 4)
            key = 3 if i < 2 else 5 if i == 2 or i == 32 else 0
            item = 12 if i in (0, 1, 25) else 24 if i == 34 else -1
            buttons = 1 << item if item >= 0 else 0
            rows.extend(dmo.INPUT.pack(7, 0, 2560, 0, fire * 4 | (key << 8) | buttons))
            trace.append(f"Bot input slot=1 tick={i+1} angle=0 forward=1024 right=0 "
                         f"turn=14 shoot={fire} duck=0 jump=0 select={key-1} item={item}")
        recording.player(rows, 1, 0)
        recording.counts["games"] = 1
        with tempfile.TemporaryDirectory() as folder:
            log = Path(folder) / "host.log"
            log.write_text("\n".join(trace))
            mode, live = dmo.bot_log(log)
            self.assertEqual(mode, "tdm")
            self.assertEqual(live.counts, recording.counts)
            self.assertEqual(live.runs, recording.runs)
            self.assertEqual(live.counts["select"], 3)
            self.assertEqual(live.counts["steroids"], 2)
            self.assertEqual(live.counts["holoduke"], 1)
            self.assertEqual(live.runs["key"], {3: 1, 5: 2})
            self.assertEqual(live.runs["burst"], {4: 5})
            self.assertEqual(live.runs["gap"], {8: 5})
            self.assertEqual(live.runs["turn"], {14: 60})
            log.write_text("\n".join(trace[:2] + trace[3:]))
            with self.assertRaisesRegex(ValueError, "NNB_BOTLOG=2"):
                dmo.bot_log(log)


if __name__ == "__main__":
    unittest.main()
