"""Layer 2 firmware tests: the v2 controller code, built as a Linux program
(esp32/controller, `pio run -e host`), against this backend over real HTTP.

Each test starts the backend on a free local port (throwaway test database, see
conftest.py) and runs the controller as a subprocess that it types commands into. Skipped
when the program isn't built, unless REQUIRE_FIRMWARE_HOST=1 (CI sets it).
"""
import hashlib
import os
import socket
import subprocess
import threading
import time
from pathlib import Path

import pytest
import uvicorn
from sqlalchemy import update

from app.core.security import hash_pin
from app.db.session import SessionLocal
from app.main import app
from app.models import Building, Device, FirmwareRelease, Flat, RfidTag, SyncState

HOST_BIN = Path(os.environ.get(
    "FIRMWARE_HOST_BIN",
    Path(__file__).resolve().parents[2] / "esp32/controller/.pio/build/host/program",
))
if not HOST_BIN.exists():
    if os.environ.get("REQUIRE_FIRMWARE_HOST") == "1":
        raise RuntimeError(f"{HOST_BIN} is missing: run `pio run -e host` in esp32/controller")
    pytest.skip("firmware host program not built (pio run -e host)", allow_module_level=True)

DEVICE_ID = "HOSTDOOR"
SECRET = "test-device-secret"  # matches DEVICE_SECRET in conftest (used for firmware downloads)
PIN_SALT = "test-pin-salt"
TAG_SALT = "test-tag-salt"
TAG_CODE = 3735928559
CLOSED_PORT_URL = "http://127.0.0.1:9"  # nothing listens there: "internet down"


def tag_hash(code: int) -> str:
    return hashlib.sha256(f"{TAG_SALT}{code}".encode()).hexdigest()


@pytest.fixture(scope="module")
def backend_url():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    server = uvicorn.Server(uvicorn.Config(app, host="127.0.0.1", port=port, log_level="warning"))
    thread = threading.Thread(target=server.run, daemon=True)
    thread.start()
    deadline = time.time() + 10
    while not server.started:
        if time.time() > deadline:
            raise RuntimeError("backend did not start")
        time.sleep(0.05)
    yield f"http://127.0.0.1:{port}"
    server.should_exit = True
    thread.join(timeout=5)


@pytest.fixture
def building():
    """A building with two flats (one disabled), a tag, and the v2 test door."""
    db = SessionLocal()
    b = Building(name="Bench", elevator_pin_enabled=True)
    db.add(b)
    db.flush()
    f1 = Flat(label="1", building_id=b.id, pin_hash=hash_pin("123456"), access_enabled=True)
    f2 = Flat(label="2", building_id=b.id, pin_hash=hash_pin("654321"), access_enabled=False)
    db.add_all([f1, f2])
    db.flush()
    db.add(RfidTag(flat_id=f1.id, hash=tag_hash(TAG_CODE), enabled=True))
    db.add(Device(device_id=DEVICE_ID, secret=SECRET, unlock_ms=3000, device_type="door-v2", building_id=b.id, enabled=True))
    db.add(SyncState(id=1, version=7))
    db.commit()
    ids = {"building": b.id, "flat1": f1.id}
    db.close()
    return ids


class Device_:
    """One controller process. `send` types a command and returns its output lines."""

    def __init__(self, data_dir: Path, backend: str, *extra: str, fw: str = "2.0.0", secret: str = SECRET):
        self.proc = subprocess.Popen(
            [str(HOST_BIN), "--backend", backend, "--device-id", DEVICE_ID, "--secret", secret,
             "--fw", fw, "--pin-salt", PIN_SALT, "--tag-salt", TAG_SALT, "--data", str(data_dir), *extra],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, bufsize=1,
        )
        self.boot_lines = self._until_ok()

    def _until_ok(self) -> list[str]:
        lines = []
        while True:
            line = self.proc.stdout.readline()
            if not line:  # exited
                return lines
            line = line.rstrip("\n")
            if line == "OK":
                return lines
            lines.append(line)

    def send(self, command: str) -> list[str]:
        self.proc.stdin.write(command + "\n")
        self.proc.stdin.flush()
        return self._until_ok()

    def stop(self, command: str = "quit") -> int:
        if self.proc.poll() is None:
            try:
                self.proc.stdin.write(command + "\n")
                self.proc.stdin.flush()
            except BrokenPipeError:
                pass
        code = self.proc.wait(timeout=10)
        self.proc.stdout.close()
        try:
            self.proc.stdin.close()  # flushes: a "quit" sent just as the controller restarted is still in here
        except BrokenPipeError:
            pass
        return code


@pytest.fixture
def device(tmp_path, backend_url):
    started = []

    def start(*extra, backend=None, **kw):
        d = Device_(tmp_path / "flash", backend or backend_url, *extra, **kw)
        started.append(d)
        return d

    yield start
    for d in started:
        if d.proc.poll() is None:
            d.stop("crash")


def has(lines, text):
    return any(text in line for line in lines)


def test_boots_syncs_and_opens_for_valid_keys(building, device):
    d = device()
    assert has(d.boot_lines, "cache missing")
    assert has(d.boot_lines, "sync ok version=7 pins=1 tags=1")  # disabled flat not sent as usable

    out = d.send("pin 123456")
    assert has(out, "granted pin unlock=3000ms") and has(out, "relay on")
    assert has(d.send("advance 3"), "relay off")

    assert has(d.send("pin 654321"), "denied pin")  # flat with access disabled
    assert has(d.send("pin 000000"), "denied pin")
    out = d.send(f"tag {TAG_CODE}")
    assert has(out, "granted tag") and has(out, "relay on")
    d.send("advance 3")
    assert has(d.send("tag 12345"), "denied tag")


def test_backend_records_reported_firmware(building, device):
    device(fw="2.0.0")
    db = SessionLocal()
    assert db.get(Device, DEVICE_ID).fw_current_version == "2.0.0"
    db.close()


def test_revoked_flat_stops_working_within_a_minute(building, device):
    d = device()
    assert has(d.send("pin 123456"), "granted pin")
    d.send("advance 3")

    db = SessionLocal()  # what the admin UI does when staff disable a flat
    db.execute(update(Flat).where(Flat.id == building["flat1"]).values(access_enabled=False))
    db.execute(update(SyncState).where(SyncState.id == 1).values(version=8))
    db.commit()
    db.close()

    out = d.send("advance 60")
    assert has(out, "version changed 7 -> 8") and has(out, "sync ok version=8 pins=0")
    assert has(d.send("pin 123456"), "denied pin")
    assert has(d.send(f"tag {TAG_CODE}"), "denied tag")  # tags of a disabled flat go too


@pytest.mark.parametrize("how", ["quit", "crash"])
def test_reboot_with_internet_down_keeps_keys(building, device, how):
    """The v1 bug this fixes: power cut while offline = nobody gets in."""
    device().stop(how)
    d = device(backend=CLOSED_PORT_URL)
    assert has(d.boot_lines, "cache loaded version=7 pins=1 tags=1")
    assert has(d.boot_lines, "sync failed http=0")
    assert has(d.send("pin 123456"), "granted pin")
    d.send("advance 3")
    assert has(d.send(f"tag {TAG_CODE}"), "granted tag")


def test_damaged_cache_opens_for_nobody(building, device, tmp_path):
    device().stop()
    cache = tmp_path / "flash" / "creds.bin"
    data = bytearray(cache.read_bytes())
    data[40] ^= 0xFF
    cache.write_bytes(bytes(data))
    d = device(backend=CLOSED_PORT_URL)
    assert has(d.boot_lines, "cache corrupt")
    assert has(d.send("pin 123456"), "denied pin")


def test_rejected_secret_keeps_cached_keys(building, device):
    device().stop()
    d = device(secret="wrong-secret")
    assert has(d.boot_lines, "sync failed http=401")
    assert has(d.send("pin 123456"), "granted pin")


def test_keypad_lockout(building, device):
    d = device()
    for _ in range(4):
        assert has(d.send("pin 000000"), "denied pin")
    assert has(d.send("pin 000000"), "keypad locked 30s")
    assert not has(d.send("pin 123456"), "granted")
    d.send("advance 30")
    assert has(d.send("pin 123456"), "granted pin")


def test_backend_outage_then_recovery(building, device):
    d = device()
    out = d.send("net off")
    out += d.send("advance 120")
    assert not has(out, "sync") and not has(out, "version check")
    assert has(d.send("pin 123456"), "granted pin")
    d.send("advance 3")
    db = SessionLocal()
    db.execute(update(SyncState).where(SyncState.id == 1).values(version=9))
    db.commit()
    db.close()
    # Overdue, so it checks as soon as the network is back.
    assert has(d.send("net on"), "sync ok version=9")


def _release(content: bytes, version: str, *, device_type="door-v2", sha=None):
    db = SessionLocal()
    db.add(FirmwareRelease(
        device_type=device_type, version=version, filename=f"{device_type}-{version}.bin",
        sha256=sha or hashlib.sha256(content).hexdigest(), content=content, active=True,
    ))
    db.commit()
    db.close()


def test_firmware_update_downloads_and_verifies(building, device, tmp_path):
    image = os.urandom(50_000)
    _release(image, "2.0.1")
    d = device(fw="2.0.0")
    assert has(d.boot_lines, "ota offered 2.0.1")
    assert has(d.boot_lines, "ota installed bytes=50000")
    assert d.stop() == 3  # "restarted"
    assert (tmp_path / "flash" / "installed.bin").read_bytes() == image

    # The new version boots, syncs, and is no longer offered an update.
    d = device(fw="2.0.1")
    assert has(d.boot_lines, "sync ok") and not has(d.boot_lines, "ota offered")


def test_corrupted_firmware_is_refused_and_doors_keep_working(building, device, tmp_path):
    _release(b"\x00" * 1000, "2.0.1", sha="ab" * 32)
    d = device(fw="2.0.0")
    assert has(d.boot_lines, "ota sha256 mismatch") and has(d.boot_lines, "ota failed 2.0.1")
    assert not (tmp_path / "flash" / "installed.bin").exists()
    assert has(d.send("pin 123456"), "granted pin")
    # Not retried on every sync: next attempt after an hour.
    d.send("advance 3")
    assert not has(d.send("advance 600"), "ota offered")


def test_v1_release_is_never_offered_to_a_v2_device(building, device):
    _release(b"\x01" * 1000, "1.0.13", device_type="door")
    d = device(fw="2.0.0")
    assert has(d.boot_lines, "sync ok") and not has(d.boot_lines, "ota")


def test_events_survive_a_restart(building, device):
    d = device()
    d.send("pin 123456")
    d.send("pin 999999")
    d.stop()
    d = device(backend=CLOSED_PORT_URL)
    kinds = [line.split()[2] for line in d.send("events") if line.startswith("event ")]
    assert kinds[:5] == ["boot", "cache_missing", "sync_ok", "granted", "denied"]
    assert kinds[-1] == "sync_failed"
