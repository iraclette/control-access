import datetime as dt

import pytest
from sqlalchemy import select

from app.db.session import SessionLocal
from app.models import Building, DevAuditLog, Device, EnrollerPin, Flat, PendingScan, RfidTag, SyncState

from .factories import DEVICE_SECRET, TAG_HASH, UNKNOWN_TAG_HASH, seed_building

PIN = "4821"
SECRET = {"X-Device-Secret": DEVICE_SECRET}


@pytest.fixture
def box(client, staff_user):
    """A desk enroller in the seeded building, with its PIN set from the console."""
    building = seed_building()["building_id"]
    db = SessionLocal()
    db.add(Device(device_id="BOX1", secret=DEVICE_SECRET, unlock_ms=1000, device_type="enroller", building_id=building, enabled=True))
    db.add(Flat(label="045", building_id=building))
    other = Building(name="Other")
    db.add(other)
    db.flush()
    far = Flat(label="046", building_id=other.id)
    db.add(far)
    db.flush()
    db.add(RfidTag(flat_id=far.id, hash="9" * 64, enabled=True))
    db.commit()
    db.close()
    _, dev = staff_user("dev")
    assert client.put("/v2/dev/devices/BOX1/enroller-pin", json={"pin": PIN}, headers=dev).status_code == 204

    def call(path, headers=SECRET, device="BOX1", **body):
        return client.post(f"/device/{device}/enroll/{path}", json={"pin": PIN, **body}, headers=headers)

    return call


def one(model, **where):
    with SessionLocal() as db:
        return db.scalar(select(model).filter_by(**where))


def version():
    return one(SyncState, id=1).version


def test_unlock_needs_the_secret_and_the_pin(box):
    assert box("unlock").status_code == 200
    assert box("unlock", headers={}).status_code == 401
    assert box("unlock", pin="0000").status_code == 403
    assert box("unlock", device="NOPE").status_code == 401


def test_other_devices_cannot_enroll(box):
    assert box("card", device="DOOR1", flat="1", hash="1" * 64).status_code == 403
    assert one(RfidTag, hash="1" * 64) is None


def test_no_pin_or_no_building_means_no_enrolling(box):
    with SessionLocal() as db:
        db.get(Device, "BOX1").building_id = None
        db.commit()
    assert box("unlock").status_code == 403
    with SessionLocal() as db:
        db.get(Device, "BOX1").building_id = db.scalar(select(Building.id).where(Building.name == "Gori A"))
        db.delete(db.get(EnrollerPin, "BOX1"))
        db.commit()
    assert box("unlock").status_code == 403


def test_five_wrong_pins_lock_it_even_for_the_right_one(box):
    codes = [box("unlock", pin="0000").status_code for _ in range(5)]
    assert codes == [403, 403, 403, 403, 429]
    refused = box("unlock")
    assert refused.status_code == 429
    assert 0 < int(refused.headers["Retry-After"]) <= 901
    assert one(DevAuditLog, action="enroll.locked") is not None
    with SessionLocal() as db:
        db.get(EnrollerPin, "BOX1").locked_until = dt.datetime.now(dt.timezone.utc) - dt.timedelta(seconds=1)
        db.commit()
    assert box("unlock").status_code == 200


def test_wrong_pins_count_on_every_endpoint_and_a_right_one_resets(box):
    for _ in range(4):
        assert box("card", pin="0000", flat="1", hash="1" * 64).status_code == 403
    assert box("unlock").status_code == 200
    assert box("flat", pin="0000", flat="1").status_code == 403
    assert one(RfidTag, hash="1" * 64) is None


def test_the_pin_is_not_stored_readable(box):
    assert PIN not in one(EnrollerPin, device_id="BOX1").pin_hash


def test_finding_a_flat_with_or_without_zeros(box):
    assert box("flat", flat="45").json() == {"flat": "045", "cards": 0}
    assert box("flat", flat="045").json()["flat"] == "045"
    assert box("flat", flat="1").json() == {"flat": "1", "cards": 1}
    assert box("flat", flat="46").status_code == 404   # exists, in another building
    assert box("flat", flat="0").status_code == 404


def test_new_card(box):
    before = version()
    done = box("card", flat="45", hash=UNKNOWN_TAG_HASH.upper())
    assert done.json() == {"result": "added", "flat": "045", "cards": 1}
    assert one(RfidTag, hash=UNKNOWN_TAG_HASH).enabled is True
    assert one(PendingScan, hash=UNKNOWN_TAG_HASH) is None
    assert version() == before + 1
    entry = one(DevAuditLog, action="enroll.added")
    assert entry.user_id == "device:BOX1"
    # The same request again (its answer got lost) changes nothing.
    assert box("card", flat="45", hash=UNKNOWN_TAG_HASH).json()["result"] == "already_here"
    assert version() == before + 1


def test_a_card_of_another_flat_moves_only_when_confirmed(box):
    before = version()
    asked = box("card", flat="45", hash=TAG_HASH)
    assert asked.json() == {"result": "other_flat", "flat": "1", "cards": 0}
    assert version() == before
    assert box("card", flat="45", hash=TAG_HASH, move=True).json() == {"result": "moved", "flat": "045", "cards": 1}
    assert version() == before + 1


def test_blocked_and_foreign_cards_are_refused(box):
    with SessionLocal() as db:
        db.scalar(select(RfidTag).where(RfidTag.hash == TAG_HASH)).enabled = False
        db.commit()
    before = version()
    assert box("card", flat="45", hash=TAG_HASH, move=True).json()["result"] == "blocked"
    foreign = box("card", flat="45", hash="9" * 64, move=True).json()
    assert foreign == {"result": "other_building", "flat": None, "cards": 0}
    assert version() == before
    assert one(RfidTag, hash=TAG_HASH).enabled is False


def test_only_developers_set_the_pin_and_only_on_enrollers(client, box, staff_user):
    url = "/v2/dev/devices/{}/enroller-pin"
    for role in ("access", "staff", None):
        assert client.put(url.format("BOX1"), json={"pin": "9999"}, headers=staff_user(role)[1]).status_code == 403
    _, dev = staff_user("dev")
    assert client.put(url.format("DOOR1"), json={"pin": "9999"}, headers=dev).status_code == 422
    assert client.put(url.format("BOX1"), json={"pin": "12"}, headers=dev).status_code == 422
    entry = one(DevAuditLog, action="device.enroller_pin")
    assert entry.detail is None
