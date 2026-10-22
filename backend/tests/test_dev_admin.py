"""Developer console: managing access (dev_admin.py). Each change is checked where it
matters, in what the ESP32s get from /device/{id}/sync, plus the audit log."""
import json

import pytest

from app.core.security import hash_pin
from app.db.session import SessionLocal
from app.models import RfidTag, SyncState
from tests.factories import DEVICE_SECRET, TAG_HASH, UNKNOWN_TAG_HASH, seed_building

DEVICE_HEADERS = {"X-Device-Secret": DEVICE_SECRET, "X-Firmware-Version": "1.0.12"}
NEW_TAG = "9" * 64
ESP32_IMAGE = b"\xe9" + b"\x00" * 2047


@pytest.fixture
def api(client, staff_user):
    seed_building()
    user_id, headers = staff_user("dev")

    class Api:
        uid = user_id

        def __getattr__(self, method):
            return lambda path, **kw: client.request(method.upper(), f"/v2/dev{path}", headers=headers, **kw)

    return Api()


def door_sync(client, device="DOOR1"):
    return client.get(f"/device/{device}/sync", headers=DEVICE_HEADERS)


def pins(client, device="DOOR1"):
    return {e["pin_hash"]: e["access_enabled"] for e in door_sync(client, device).json()["entries"]}


def tags(client, device="DOOR1"):
    return {t["hash"]: t["access_enabled"] for t in door_sync(client, device).json()["tags"]}


def version():
    db = SessionLocal()
    v = db.get(SyncState, 1).version
    db.close()
    return v


def actions(api):
    return [e["action"] for e in api.get("/audit").json()]


# ---------- flats ----------

def test_create_flat(api):
    r = api.post("/flats", json={"label": " 12 ", "building_id": 1})
    assert r.status_code == 200
    assert r.json() | {"id": 0} == {"id": 0, "label": "12", "name": None, "building_id": 1, "building_name": "Gori A",
                                    "access_enabled": True, "has_pin": False, "tags": 0}
    assert api.post("/flats", json={"label": "12"}).status_code == 409
    assert api.post("/flats", json={"label": "13", "building_id": 99}).status_code == 404
    assert api.post("/flats", json={"label": ""}).status_code == 422
    assert actions(api) == ["flat.create"]


def test_list_and_filter_flats(api):
    api.post("/flats", json={"label": "loose"})
    assert [f["label"] for f in api.get("/flats").json()] == ["1", "2", "loose"]
    assert [f["label"] for f in api.get("/flats?building_id=1").json()] == ["1", "2"]
    detail = api.get("/flats/1").json()
    assert detail["tags"] == 1 and detail["tag_list"][0]["hash_prefix"] == TAG_HASH[:8]


def test_disabling_a_flat_reaches_the_doors(client, api):
    v = version()
    assert pins(client)[hash_pin("123456")] is True
    assert api.patch("/flats/1", json={"access_enabled": False}).json()["access_enabled"] is False
    assert version() == v + 1
    assert pins(client)[hash_pin("123456")] is False
    assert tags(client)[TAG_HASH] is False


def test_renaming_does_not_wake_the_devices(api):
    v = version()
    r = api.patch("/flats/1", json={"name": "Beridze", "label": "1A"}).json()
    assert (r["name"], r["label"]) == ("Beridze", "1A")
    assert version() == v
    assert api.patch("/flats/1", json={"label": "2"}).status_code == 409


def test_moving_a_flat_to_no_building_removes_its_keys(client, api):
    api.patch("/flats/1", json={"building_id": None})
    assert hash_pin("123456") not in pins(client)
    assert api.get("/flats/1").json()["building_id"] is None


def test_set_pin(client, api):
    assert api.put("/flats/1/pin", json={"pin": "246810"}).status_code == 204
    assert pins(client).get(hash_pin("246810")) is True
    assert hash_pin("123456") not in pins(client)
    assert api.put("/flats/1/pin", json={"pin": "654321"}).status_code == 409  # flat 2's
    for bad in ["123", "1234567890123", "12a456", ""]:
        assert api.put("/flats/1/pin", json={"pin": bad}).status_code == 422


def test_generated_pin_is_shown_once_and_works(client, api):
    pin = api.post("/flats/1/pin/generate").json()["pin"]
    assert len(pin) == 6 and pin.isdigit()
    assert pins(client).get(hash_pin(pin)) is True
    # Never stored or logged in clear.
    assert pin not in json.dumps(api.get("/audit").json())
    assert pin not in json.dumps(api.get("/flats/1").json())


def test_delete_flat_with_its_tags(client, api):
    assert api.delete("/flats/1").status_code == 204
    assert api.get("/flats/1").status_code == 404
    assert TAG_HASH not in tags(client)
    db = SessionLocal()
    assert db.query(RfidTag).filter_by(flat_id=1).count() == 0
    db.close()


# ---------- tags ----------

def test_tags(client, api):
    r = api.post("/flats/1/tags", json={"hash": NEW_TAG.upper(), "label": "blue fob"})
    assert r.status_code == 200 and r.json()["hash_prefix"] == "99999999"
    assert tags(client)[NEW_TAG] is True
    assert api.post("/flats/2/tags", json={"hash": NEW_TAG}).status_code == 409
    assert api.post("/flats/1/tags", json={"hash": "abc"}).status_code == 422

    tag_id = r.json()["id"]
    assert api.patch(f"/tags/{tag_id}", json={"enabled": False}).json()["enabled"] is False
    assert tags(client)[NEW_TAG] is False
    assert api.delete(f"/tags/{tag_id}").status_code == 204
    assert NEW_TAG not in tags(client)
    assert actions(api) == ["tag.delete", "tag.update", "tag.create"]


# ---------- buildings ----------

def test_buildings(client, api):
    r = api.post("/buildings", json={"name": "Varketili"})
    assert r.json() == {"id": 2, "name": "Varketili", "elevator_pin_enabled": True, "flats": 0, "devices": 0}
    assert api.post("/buildings", json={"name": "Varketili"}).status_code == 409
    assert api.patch("/buildings/2", json={"name": "Gori A"}).status_code == 409


def test_elevator_pin_toggle(client, api):
    assert api.patch("/buildings/1", json={"elevator_pin_enabled": False}).json()["elevator_pin_enabled"] is False
    assert door_sync(client, "ELEV1").json()["entries"] == []
    assert len(pins(client)) == 2  # doors unaffected


# ---------- devices ----------

def test_register_device(client, api):
    r = api.post("/devices", json={"device_id": "a1b2c3d4e5f6", "device_type": "door", "building_id": 1, "unlock_ms": 4000})
    assert r.status_code == 200 and r.json()["device_id"] == "A1B2C3D4E5F6"
    assert "secret" not in r.text
    sync = door_sync(client, "A1B2C3D4E5F6")
    assert sync.status_code == 200 and sync.json()["device"] == {"unlock_ms": 4000}
    assert api.post("/devices", json={"device_id": "A1B2C3D4E5F6", "device_type": "door"}).status_code == 409
    assert api.post("/devices", json={"device_id": "nope", "device_type": "door"}).status_code == 422
    assert api.post("/devices", json={"device_id": "000000000001", "device_type": "toaster"}).status_code == 422


def test_patch_device(client, api):
    v = version()
    r = api.patch("/devices/DOOR1", json={"unlock_ms": 7000}).json()
    assert r["unlock_ms"] == 7000 and version() == v + 1
    assert door_sync(client).json()["device"] == {"unlock_ms": 7000}
    api.patch("/devices/DOOR1", json={"enabled": False})
    assert door_sync(client).status_code == 401
    api.patch("/devices/DOOR1", json={"enabled": True, "building_id": None})
    assert door_sync(client).json()["entries"] == []
    assert api.patch("/devices/DOOR1", json={"device_type": "toaster"}).status_code == 422
    assert api.patch("/devices/DOOR1", json={"unlock_ms": 5}).status_code == 422
    assert api.patch("/devices/NOPE", json={"enabled": False}).status_code == 404


# ---------- firmware ----------

def upload(api, version="1.0.13", content=ESP32_IMAGE, device_type="door"):
    return api.post("/firmware", data={"device_type": device_type, "version": version}, files={"file": ("fw.bin", content)})


def test_upload_never_starts_an_update(client, api):
    r = upload(api)
    assert r.status_code == 200
    assert r.json()["active"] is False and r.json()["size_bytes"] == 2048
    assert door_sync(client).json()["ota"] is None
    assert upload(api).status_code == 409
    assert upload(api, version="v2").status_code == 422
    assert upload(api, version="1.0.14", content=b"").status_code == 422
    assert upload(api, version="1.0.14", content=b"PK\x03\x04not firmware").status_code == 422
    assert upload(api, version="1.0.14", device_type="toaster").status_code == 422


def test_activation_needs_the_version_typed_and_offers_the_update(client, api):
    release = upload(api).json()
    assert api.post(f"/firmware/{release['id']}/activate", json={"confirm_version": "1.0.12"}).status_code == 422
    assert door_sync(client).json()["ota"] is None

    r = api.post(f"/firmware/{release['id']}/activate", json={"confirm_version": "1.0.13"})
    assert r.status_code == 200 and r.json()["active"] is True
    ota = door_sync(client).json()["ota"]
    assert ota["version"] == "1.0.13" and ota["url"].endswith("/device/firmware/door-1.0.13.bin")
    firmware = {(f["device_type"], f["version"]): f["active"] for f in api.get("/firmware").json()}
    assert firmware[("door", "1.0.12")] is False and firmware[("elevator", "1.0.12")] is True
    entry = api.get("/audit").json()[0]
    assert entry["action"] == "firmware.activate" and entry["detail"]["previous"] == "1.0.12"


# ---------- sync, scans, audit ----------

def test_force_refresh(api):
    v = version()
    assert api.post("/sync/refresh").json() == {"version": v + 1}


def test_assign_new_scan(client, api):
    scans = {s["already_assigned_to"]: s["id"] for s in api.get("/scans").json()}
    r = api.post(f"/scans/{scans[None]}/assign", json={"flat_id": 1, "label": "spare"})
    assert r.status_code == 200
    assert tags(client)[UNKNOWN_TAG_HASH] is True
    assert len(api.get("/scans").json()) == 1


def test_assigning_a_known_tag_moves_it(client, api):
    scans = {s["already_assigned_to"]: s["id"] for s in api.get("/scans").json()}
    api.post(f"/scans/{scans['1']}/assign", json={"flat_id": 2})
    assert tags(client)[TAG_HASH] is False  # flat 2 has access disabled
    assert api.get("/audit").json()[0]["detail"]["moved_from"] == 1


def test_discard_scan(api):
    scan_id = api.get("/scans").json()[0]["id"]
    assert api.delete(f"/scans/{scan_id}").status_code == 204
    assert api.delete(f"/scans/{scan_id}").status_code == 404


def test_audit_records_who_did_what(api):
    api.patch("/flats/1", json={"access_enabled": False})
    api.put("/flats/2/pin", json={"pin": "112233"})
    log = api.get("/audit").json()
    assert [e["action"] for e in log] == ["flat.set_pin", "flat.update"]
    assert all(e["user_id"] == api.uid for e in log)
    assert log[1]["target"] == "flat:1" and log[1]["detail"] == {"access_enabled": False}
    assert "112233" not in json.dumps(log) and hash_pin("112233") not in json.dumps(log)


def test_nothing_secret_in_any_answer(client, api):
    everything = json.dumps([
        api.get("/flats/1").json(), api.post("/flats/1/tags", json={"hash": NEW_TAG}).json(),
        api.post("/devices", json={"device_id": "A1B2C3D4E5F6", "device_type": "door"}).json(),
        upload(api).json(), api.get("/audit").json(),
    ])
    for secret in [DEVICE_SECRET, TAG_HASH, NEW_TAG, hash_pin("123456")]:
        assert secret not in everything
