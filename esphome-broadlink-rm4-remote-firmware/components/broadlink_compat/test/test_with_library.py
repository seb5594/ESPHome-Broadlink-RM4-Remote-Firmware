"""Talks to the LAN server of broadlink_compat with the library of Home Assistant.

The Broadlink integration of Home Assistant controls a device through the
library broadlink-async. This test builds host_server.cpp (the same server the
firmware runs, with a pretend remote behind it) and goes through everything the
integration does with an RM4 Pro: finding it, the handshake, reading the
firmware version and the sensors, sending infrared and radio codes, learning
both, and getting a new session after the device forgot the old one.

    pip install broadlink-async==1.4.1
    python test_with_library.py
"""

import asyncio
import contextlib
import json
import pathlib
import queue
import subprocess
import sys
import tempfile
import threading
import unittest

import broadlink_async as blk
from broadlink_async import remote

HERE = pathlib.Path(__file__).resolve().parent
PORT = 40080
HOST = "127.0.0.1"
MAC = bytes.fromhex("ec0bae123456")
# What host_server.cpp plays back as the remote of the user.
REMOTE_INFRARED = [9000, 4500, 560, 560, 560, 1690, 560, 1690, 560, 560, 560]
REMOTE_RADIO = [350, 1050, 1050, 350, 350, 1050, 350, 10850]
# One unit of a Broadlink code is about 30.45 us, a timing may be off by that.
TOLERANCE_US = 31


class HostServer:
    """Builds and runs host_server.cpp, and collects what it was asked to send."""

    def __init__(self) -> None:
        self.binary = pathlib.Path(tempfile.mkdtemp()) / "host_server"
        subprocess.run(
            ["g++", "-std=c++20", "-Wall", "-Wextra", "-Werror",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
             f"-I{HERE.parent}", str(HERE / "host_server.cpp"), "-o", str(self.binary)],
            check=True,
        )
        self.process = subprocess.Popen(
            [str(self.binary), str(PORT)], stdout=subprocess.PIPE, text=True
        )
        self.lines: queue.Queue = queue.Queue()
        threading.Thread(target=self._read, daemon=True).start()
        assert "listening" in self.next_line()

    def _read(self) -> None:
        for line in self.process.stdout:
            self.lines.put(json.loads(line))

    def next_line(self) -> dict:
        return self.lines.get(timeout=5)

    def stop(self) -> None:
        self.process.kill()
        self.process.wait()


def assert_close(case: unittest.TestCase, actual: list, expected: list) -> None:
    case.assertEqual(len(actual), len(expected), f"{actual} vs {expected}")
    for got, wanted in zip(actual, expected):
        case.assertLessEqual(abs(abs(got) - abs(wanted)), TOLERANCE_US, f"{actual} vs {expected}")


class TestWithLibrary(unittest.IsolatedAsyncioTestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.server = HostServer()

    @classmethod
    def tearDownClass(cls) -> None:
        cls.server.stop()

    async def asyncSetUp(self) -> None:
        # The way the integration sets up a device it was told the address of.
        self.device = await blk.hello(HOST, port=PORT, timeout=3)
        await self.device.auth()

    async def asyncTearDown(self) -> None:
        await self.device.aclose()

    async def test_discovery(self) -> None:
        self.assertIsInstance(self.device, blk.rm4pro)
        self.assertEqual(self.device.type, "RM4PRO")
        self.assertEqual(self.device.devtype, 0x6026)
        self.assertEqual(self.device.mac, MAC)
        self.assertEqual(self.device.name, "Host test")
        self.assertFalse(self.device.is_locked)

    async def test_firmware_version(self) -> None:
        self.assertEqual(await self.device.get_fwversion(), 52079)

    async def test_sensors(self) -> None:
        sensors = await self.device.check_sensors()
        self.assertAlmostEqual(sensors["temperature"], -3.5)
        self.assertAlmostEqual(sensors["humidity"], 47.25)

    async def test_send_infrared(self) -> None:
        pulses = [9000, 4500, 560, 560, 560, 1690, 560, 40000]
        await self.device.send_data(remote.pulses_to_data(pulses, repeat=2))
        sent = self.server.next_line()
        self.assertEqual(sent["sent"], "ir")
        self.assertEqual(sent["repeat"], 2)
        assert_close(self, sent["timings"], pulses)
        self.assertGreater(sent["timings"][0], 0)
        self.assertLess(sent["timings"][1], 0)

    async def test_send_radio(self) -> None:
        frame = [300, -900, 900, -300, 300, -9000]
        await self.device.send_data(remote.pulses_to_rm4_rf(frame, 434.3, frames=2))
        sent = self.server.next_line()
        self.assertEqual(sent["sent"], "rf433")
        self.assertEqual(sent["carrier_khz"], 434300)
        assert_close(self, sent["timings"], frame * 2)

        await self.device.send_data(remote.pulses_to_data([400, 800, 800, 400], kind=remote.SignalKind.RF_315, repeat=4))
        sent = self.server.next_line()
        self.assertEqual(sent["sent"], "rf315")
        self.assertEqual(sent["repeat"], 4)

    async def test_long_code_is_sent_once(self) -> None:
        # The library repeats a request every second until the answer comes, which
        # is after the code is out. The repeats must not press the key again.
        frame = [300, -900, 900, -300, 300, -9000]
        await self.device.send_data(remote.pulses_to_rm4_rf(frame, 433.92, frames=130))
        self.assertEqual(self.server.next_line()["sent"], "rf433")
        with self.assertRaises(queue.Empty):
            self.server.lines.get(timeout=0.5)

    async def test_learn_infrared_like_the_integration(self) -> None:
        await self.device.enter_learning()
        with self.assertRaises(blk.exceptions.StorageError):
            await self.device.check_data()  # a new session forgets the last code
        code = None
        for _ in range(20):
            await asyncio.sleep(0.1)
            with contextlib.suppress(blk.exceptions.StorageError, blk.exceptions.ReadError):
                code = await self.device.check_data()
                break
        self.assertIsNotNone(code, "no infrared code learned")
        parsed = remote.parse_packet(code)
        self.assertEqual(parsed.kind, remote.SignalKind.IR)
        # The code ends with a pulse, so the usual pause of about 101.5 ms follows it.
        assert_close(self, list(parsed.pulses[:-1]), REMOTE_INFRARED)
        self.assertGreater(parsed.pulses[-1], 100000)

    async def test_learn_radio_like_the_integration(self) -> None:
        await self.device.sweep_frequency()
        found, frequency = False, 0.0
        for _ in range(20):
            await asyncio.sleep(0.1)
            found, frequency = await self.device.check_frequency()
            if found:
                break
        self.assertTrue(found)
        self.assertAlmostEqual(frequency, 433.92)

        await self.device.find_rf_packet(frequency)
        code = None
        for _ in range(20):
            await asyncio.sleep(0.1)
            with contextlib.suppress(blk.exceptions.StorageError, blk.exceptions.ReadError):
                code = await self.device.check_data()
                break
        self.assertIsNotNone(code, "no radio code learned")
        parsed = remote.parse_packet(code)
        self.assertEqual(parsed.kind, remote.SignalKind.RF_433)
        self.assertAlmostEqual(parsed.frequency_mhz, 433.92)
        self.assertEqual(len(parsed.pulses), len(REMOTE_RADIO) * 6)
        assert_close(self, list(parsed.pulses[: len(REMOTE_RADIO)]), REMOTE_RADIO)

        # Sent back, it goes out on the carrier it was learned on.
        await self.device.send_data(code)
        sent = self.server.next_line()
        self.assertEqual(sent["sent"], "rf433")
        self.assertEqual(sent["carrier_khz"], 433920)

    async def test_capture_windows_of_the_library(self) -> None:
        async with contextlib.aclosing(self.device.capture(window=5)) as window:
            signals = [signal async for signal in window]
        self.assertEqual(len(signals), 1)
        self.assertEqual(signals[0].kind, remote.SignalKind.IR)

        async with contextlib.aclosing(self.device.capture_rf(window=5, frequency=315.0)) as window:
            signals = [signal async for signal in window]
        self.assertEqual(len(signals), 1)
        self.assertEqual(signals[0].kind, remote.SignalKind.RF_315)
        self.assertAlmostEqual(signals[0].frequency_mhz, 315.0)

    async def test_cancel_learning(self) -> None:
        await self.device.enter_learning()
        await self.device.cancel_learning()
        await asyncio.sleep(0.5)  # the pretend remote would have answered by now
        with self.assertRaises(blk.exceptions.StorageError):
            await self.device.check_data()

    async def test_forgotten_session_is_renewed(self) -> None:
        self.device.id = 0x1234  # a session the device does not know, as after a restart
        self.assertEqual(await self.device.get_fwversion(), 52079)
        self.assertNotEqual(self.device.id, 0x1234)

    async def test_name_and_lock(self) -> None:
        await self.device.set_name("Renamed")
        again = await blk.hello(HOST, port=PORT, timeout=3)
        self.assertEqual(again.name, "Renamed")
        await self.device.set_name("Host test")
        await again.aclose()


if __name__ == "__main__":
    sys.exit(unittest.main())
