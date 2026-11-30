import base64
import concurrent.futures
import math
import os
from pathlib import Path
import random
import socket
import struct
import subprocess
import sys
import tempfile
import time


LOOPBACK = "127.0.0.1"
CONTROL = (LOOPBACK, 47132)
SESSION = 78

# 32 x 32 JPEG, extended with a legal APP15 marker so HSM1 must split it.
JPEG = base64.b64decode("""
/9j/4AAQSkZJRgABAgAAAQABAAD//gAQTGF2YzYwLjMxLjEwMgD/2wBDAAgEBAQEBAUFBQUFBQYGBgYGBgYGBgYG
BgYHBwcICAgHBwcGBgcHCAgICAkJCQgICAgJCQoKCgwMCwsODg4RERT/xACEAAADAQAAAAAAAAAAAAAAAAAEBgUH
AQEBAQEAAAAAAAAAAAAAAAAGBAUCEAABAwIEBQMEAwEAAAAAAAADBAIBBRETEgAGQ4IhwhQ0FSKDsja0FgckIxEA
AgIABAMDDQEAAAAAAAAAAwEEAgARBgUTEiJzIRS0ggeys0MVN8EjNiQxNP/AABEIACAAIAMBIgACEQADEQD/2gAM
AwEAAhEDEQA/AMuM/cS2tKUVMnNARSofm8YYgBGFrymMdRlGIbb9XlI1t5ht7zEacKJvn+2aWsUJE9QwiETCWOd4
1Genclhj3tUwpcBybBtM/wDWC5M3xvm6ak0MycpN3UyReYpVeyKA0+HuEReFASDKghfHXEwbzDGXNMXkbXZZ0wJj
o42p7B4mVfF180LGfKhqR1SlY1LJrZsbxOuH6rL8sO+sb0haxkavmJztvEePU7cePLamqKKZUJrlozOiQRtVE+UI
6NjWZE1kt3e9MRLajyknuQu2/ErxZFqtZ3ZiR7RAZhJwymGNX+2axHXu4Nl34zSP5DtqsJoP/mPIWqAPb4ygRgHE
7IYJR4qcw3tmYh43PbeJi94nTNtPee/nmVBpa75SODGmU9OaNggw+ZIUqgEDExsTN3vc2LzEXvMaHrh4SRsSmJ8G
iVBEqqayUik2JFFZUF7FKCFhSsfEYYcryNM3FayIcUcZrSbtc0qW7yRKHBq65UqRKZCnJkZVYRrinWeKQbGROIPM
8cCbBHMm42Ta2kW4611FL2nxR5Mgt3lTrlSL1Y67k4yk8lisfAYv2k/FOvL7zl68RytnjSti3LZCmJfbzXGYsS3U
AxaAjyqguJ0asfjUoGrca11etWh8yVcLlZ/Iz/T/AF26Jp3F5O7Q1Z/Iz/T/AF26Jp3F5O7R8v8AiD2AfpjnX3zA
l9tM8olYXEfqWc32zqvT+Jy92pCP1LOb7Z1Xp/E5e7S3cP55tfWxBL/Gpvaj9oHH/9k=
""")
APP15 = b"\xff\xef" + struct.pack(">H", 1302) + bytes(1300)
JPEG = JPEG[:2] + APP15 + JPEG[2:]


def event(packet):
    if packet.startswith(b"KME1"):
        kind, session, value = struct.unpack_from("<BII", packet, 4)
        assert session == SESSION and value == 0, packet
        return kind
    return None


class Client:
    def __init__(self, gui, control=CONTROL):
        self.gui = gui
        self.control = control
        self.number = 0
        self.pending = []

    def read(self):
        packet, source = self.gui.recvfrom(2048)
        assert source == self.control, source
        return packet

    def command(self, command, ok=True, retry=False):
        if not retry:
            self.number += 1
        prefix = f"KMH1 {self.number} ".encode()
        self.gui.sendto(prefix + command.encode(), self.control)
        while True:
            packet = self.read()
            if packet.startswith(prefix):
                assert (packet == prefix + b"OK") if ok else packet.startswith(prefix + b"ERR\n"), packet
                return packet
            self.pending.append(packet)

    def next(self):
        return self.pending.pop(0) if self.pending else self.read()


def relay_audio(playback, capture, abort, drop=None, noisy_gap=False):
    source = None
    samples = 0
    peak = 0
    while True:
        packet, origin = playback.recvfrom(2048)
        kind = event(packet)
        if source is None:
            assert kind == 4, packet
            source = origin
        else:
            assert source == origin, (source, origin)
            if kind is not None:
                assert kind == (6 if abort else 5), packet
                minimum = 1000 if abort else 29000
                assert samples > 0 and minimum < peak < 31700, (samples, peak)
                if not abort:
                    if noisy_gap:
                        # The capture stream stays active between pictures, with
                        # background noise and a tone at the previous pilot frequency.
                        noise = random.Random(987)
                        tone = [round(2600 * math.sin(math.tau * n / 120)) for n in range(120)]
                        for n in range(700):
                            packet = struct.pack("<120h", *(value + noise.randint(-225, 225) for value in tone))
                            playback.sendto(packet, capture)
                            if n % 5 == 4:
                                time.sleep(.005)
                    else:
                        # Flush the receiver's 100 ms block at the end of the stream.
                        for _ in range(10):
                            playback.sendto(bytes(240), capture)
                return
            assert len(packet) == 240, len(packet)
            samples += 120
            peak = max(peak, max(abs(value) for value in struct.unpack("<120h", packet)))
            if not abort:
                if drop and drop[0] <= samples < drop[1]:
                    packet = bytes(len(packet))
                playback.sendto(packet, capture)


def check_picture(client, mode, jpeg, filename, missing=()):
    started = finished = began = ended = False
    chunks = {}
    picture_id = None
    early_block = False
    while not (finished and ended):
        packet = client.next()
        kind = event(packet)
        if kind is not None:
            assert kind in (4, 5), packet
            if kind == 4:
                assert not started
                started = True
            else:
                assert started and not finished
                finished = True
            continue
        magic, typ, modulation, flags, reserved, session, uid, total, offset = struct.unpack_from(
            "<4sBBBBIIII", packet
        )
        payload = packet[24:]
        assert (magic, modulation, reserved, session, total) == (
            b"HSM1", mode, 0, SESSION, len(jpeg)
        ), packet[:24]
        assert flags == (7 if typ == 3 and not missing else 2), packet[:24]
        if typ == 1:
            assert not began and uid and offset == 0 and payload == filename, packet
            began, picture_id = True, uid
        elif typ == 4:
            assert began and not ended and uid == picture_id
            cap = 164 if offset == 0 else 219
            assert offset not in chunks and len(payload) == min(cap, len(jpeg) - offset)
            assert payload == jpeg[offset:offset+len(payload)]
            chunks[offset] = payload
            early_block = early_block or not finished
        elif typ == 3:
            assert began and uid == picture_id and offset == total and not payload
            ended = True
        else:
            raise AssertionError(typ)
    expected = {0, *range(164, len(jpeg), 219)}
    assert early_block and set(chunks) == expected.difference(missing), (early_block, sorted(chunks))
    return picture_id


def exercise(host, jpeg_path, second_path):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as gui, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as playback, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as capture_reservation, \
         concurrent.futures.ThreadPoolExecutor(max_workers=1) as background:
        gui.bind((LOOPBACK, 47133))
        gui.settimeout(18)
        playback.bind((LOOPBACK, 0))
        playback.settimeout(2)
        capture_reservation.bind((LOOPBACK, 0))
        capture = capture_reservation.getsockname()

        with subprocess.Popen([host], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as modem:
            try:
                assert modem.stdout.readline() == "READY\n"
                client = Client(gui)
                tx_port = playback.getsockname()[1]
                enable = f"ENABLE {capture[1]} {tx_port} {SESSION} 8 BLOCKS"
                client.command("TX_START 8\n" + str(jpeg_path), ok=False)
                client.command(enable, ok=False)  # Occupied RX port.
                capture_reservation.close()
                reply = client.command(enable)
                assert event(client.next()) == 1
                assert client.command(enable, retry=True) == reply
                client.command("RX_MODE 0", ok=False)
                client.command("TX_START 8\n" + str(jpeg_path.with_name("missing.jpg")), ok=False)

                picture_ids = []
                # Drop enough samples inside APSK block 6 to lose the entire
                # frame. The next APSK round loses a different block and repairs
                # it from the cache. QPSK completes on its first round.
                for mode, lost in ((8, 6), (8, 3), (4, None)):
                    client.command(f"RX_MODE {mode}")
                    loss = None
                    if lost:
                        frame_samples = 4128
                        at = (21 + lost) * frame_samples + frame_samples // 3
                        loss = (at, at + 960)
                    audio = background.submit(relay_audio, playback, capture, False, loss, noisy_gap=mode == 4)
                    client.command(f"TX_START {mode}\n{jpeg_path}")
                    assert client.command(f"TX_START {mode}\n{jpeg_path}", retry=True).endswith(b" OK")
                    missing = (6 * 219 - 55,) if lost == 6 else ()
                    picture_ids.append(check_picture(client, mode, JPEG, b"Modem_Test.jpg", missing))
                    audio.result()

                # Receive a different picture in the same mode and session.
                audio = background.submit(relay_audio, playback, capture, False)
                client.command(f"TX_START 4\n{second_path}")
                picture_ids.append(check_picture(client, 4, second_path.read_bytes(), b"Second.jpg"))
                audio.result()
                assert picture_ids == list(range(picture_ids[0], picture_ids[0] + 4))

                audio = background.submit(relay_audio, playback, capture, True)
                client.command(f"TX_START 8\n{jpeg_path}")
                assert event(client.next()) == 4
                time.sleep(.025)
                client.command("TX_STOP")
                assert event(client.next()) == 6
                audio.result()
                client.command("DISABLE")
                with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as released:
                    released.bind(capture)
                client.command(f"ENABLE {capture[1]} 0 {SESSION} 4")
                assert event(client.next()) == 1
                client.command(f"TX_START 4\n{jpeg_path}", ok=False)
                client.command("DISABLE")
            finally:
                modem.stdin.write("\n")
                modem.stdin.flush()
                assert modem.wait(timeout=3) == 0


def exercise_dynamic(host):
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as gui, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as legacy_gui, \
         socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as legacy_control:
        legacy_gui.bind((LOOPBACK, 47133))
        legacy_control.bind(CONTROL)
        gui.bind((LOOPBACK, 0))
        gui.settimeout(3)
        gui_port = gui.getsockname()[1]
        with subprocess.Popen([host, str(gui_port)], stdin=subprocess.PIPE,
                              stdout=subprocess.PIPE, text=True) as modem:
            try:
                control = (LOOPBACK, int(modem.stdout.readline()))
                assert control[1] not in (0, CONTROL[1], 47133, gui_port)
                legacy_gui.sendto(b"KMH1 999 DISABLE", control)
                client = Client(gui, control)
                client.command(f"ENABLE {gui_port} 0 {SESSION} 8", ok=False)
                client.command(f"ENABLE {control[1]} 0 {SESSION} 8", ok=False)
                client.command("DISABLE")
            finally:
                modem.communicate("\n", timeout=3)
                assert modem.returncode == 0


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory, "Modem Test.jpg")
        path.write_bytes(JPEG)
        second_path = path.with_name("Second.jpg")
        second_path.write_bytes(JPEG[:2] + JPEG[2 + len(APP15):])
        host = os.path.abspath(sys.argv[1])
        exercise_dynamic(host)
        exercise(host, path, second_path)
