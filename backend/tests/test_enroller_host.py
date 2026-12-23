"""The desk enroller's own code (esp32/controller, `pio run -e enroller-host`) against this
backend over real HTTP: keys and cards typed in, screens read back. Skipped when it isn't
built, unless REQUIRE_FIRMWARE_HOST=1 (CI sets it).
"""
import os
import re
import subprocess
from pathlib import Path

import pytest
from sqlalchemy import select

from app.api.routes.enroll import hash_enroller_pin
from app.db.session import SessionLocal
from app.models import Building, Device, EnrollerPin, Flat, RfidTag

ESP = Path(__file__).resolve().parents[2] / "esp32/controller"
BIN = ESP / ".pio/build/enroller-host/program"
if not BIN.exists():
    if os.environ.get("REQUIRE_FIRMWARE_HOST") == "1":
        raise RuntimeError(f"{BIN} is missing: run `pio run -e enroller-host` in esp32/controller")
    pytest.skip("enroller host program not built (pio run -e enroller-host)", allow_module_level=True)

from .test_firmware_host import SECRET, TAG_SALT, backend_url, tag_hash  # noqa: E402,F401

# Screen names in the order of `enum class Screen` in flow.h.
SCREENS = re.findall(r"\b[A-Z]\w+", re.sub(r"//.*", "", re.search(
    r"enum class Screen \{(.*?)\};", (ESP / "lib/enroller_core/src/flow.h").read_text(), re.S)[1]))


@pytest.fixture
def box(backend_url):  # noqa: F811
    with SessionLocal() as db:
        b = Building(name="Bench")
        db.add(b)
        db.flush()
        flats = [Flat(label="045", building_id=b.id), Flat(label="012", building_id=b.id)]
        db.add_all(flats)
        db.add(Device(device_id="HOSTBOX", secret=SECRET, unlock_ms=1000, device_type="enroller", building_id=b.id, enabled=True))
        db.flush()
        db.add(EnrollerPin(device_id="HOSTBOX", pin_hash=hash_enroller_pin("4821")))
        db.add(RfidTag(flat_id=flats[1].id, hash=tag_hash(1002), enabled=True))
        db.commit()

    def run(*commands: str, secret: str = SECRET, url: str = backend_url) -> list[str]:
        """'keys 4821#' types each key; returns the screen after each command."""
        lines, ends = [], []
        for c in commands:
            what, arg = c.split()
            lines += [f"key {k}" for k in arg] if what == "keys" else [c]
            ends.append(len(lines) - 1)
        out = subprocess.run([str(BIN), url, "HOSTBOX", secret, TAG_SALT], input="\n".join(lines) + "\n",
                             capture_output=True, text=True, timeout=30, check=True).stdout.splitlines()
        shown = [f"{SCREENS[int(n)]} {rest}" for n, rest in (line.split(" ", 1) for line in out)]
        return [shown[i] for i in ends]

    return run


def flat_of(code: int) -> str | None:
    with SessionLocal() as db:
        return db.scalar(select(Flat.label).join(RfidTag, RfidTag.flat_id == Flat.id).where(RfidTag.hash == tag_hash(code)))


def test_adding_a_new_card(box):
    assert box("keys 4821#", "keys 45#", "card 1001", "wait 3000", "card 1001") == [
        "Flat - 0", "Tap 045 0", "Added 045 1", "Tap 045 1", "AlreadyHere 045 1"]
    assert flat_of(1001) == "045"


def test_moving_a_card(box):
    assert box("keys 4821#", "keys 045#", "card 1002", "keys *")[2:] == ["AskMove 045 0", "Tap 045 0"]
    assert flat_of(1002) == "012"
    assert box("keys 4821#", "keys 045#", "card 1002", "keys #")[3] == "Moved 045 1"
    assert flat_of(1002) == "045"


def test_wrong_pin_locks_the_box(box):
    assert box("card 1001", *["keys 1111#"] * 5, "keys 4821#") == ["Pin - 0", *["WrongPin - 0"] * 4, *["LockedOut - 0"] * 2]
    assert box("keys 4821#") == ["LockedOut - 0"]  # unplugging it doesn't help
    assert flat_of(1001) is None


def test_unknown_flat_bad_secret_and_no_server(box):
    assert box("keys 4821#", "keys 777#", "keys 45#") == ["Flat - 0", "NoSuchFlat - 0", "Tap 045 0"]
    assert box("keys 4821#", secret="wrong") == ["NotRegistered - 0"]
    assert box("keys 4821#", url="http://127.0.0.1:9") == ["NoConnection - 0"]
