"""Key management for access managers (access.py): what the `access` role can do, and
everything it can't."""
import pytest

from app.main import app
from tests.factories import UNKNOWN_TAG_HASH, seed_building
from tests.test_dev_admin import pins, tags, version


@pytest.fixture
def call(client, staff_user):
    seed_building()

    def as_role(role):
        _, headers = staff_user(role)
        return lambda method, path, **kw: client.request(method, path, headers=headers, **kw)

    return as_role


def test_who_can_use_it(client, call):
    assert client.get("/v2/access/flats").status_code == 401
    assert call(None)("GET", "/v2/access/flats").status_code == 403
    assert call("staff")("GET", "/v2/access/flats").status_code == 403
    assert call("access")("GET", "/v2/access/flats").status_code == 200
    assert call("dev")("GET", "/v2/access/flats").status_code == 200


def test_access_role_gets_nothing_from_the_developer_api(call):
    api = call("access")
    checked = 0
    for path, operations in app.openapi()["paths"].items():
        if not path.startswith("/v2/dev/"):
            continue
        url = path.replace("{device_id}", "DOOR1")
        for name in ("flat_id", "tag_id", "building_id", "release_id", "scan_id"):
            url = url.replace("{%s}" % name, "1")
        for method in operations:
            assert api(method.upper(), url).status_code == 403, f"{method} {path}"
            checked += 1
    assert checked > 20


def test_the_api_stays_small():
    """A new endpoint here is a new power for a non-technical account: add it on purpose."""
    found = {(m.upper(), p.removeprefix("/v2/access")) for p, ops in app.openapi()["paths"].items() if p.startswith("/v2/access") for m in ops}
    assert found == {
        ("GET", "/flats"), ("GET", "/flats/{flat_id}"), ("PATCH", "/flats/{flat_id}"),
        ("POST", "/flats/{flat_id}/pin/generate"), ("PATCH", "/tags/{tag_id}"),
        ("GET", "/scans"), ("POST", "/scans/{scan_id}/assign"),
    }


def test_resident_and_access_switch(client, call):
    api = call("access")
    before = version()
    assert api("PATCH", "/v2/access/flats/1", json={"name": " Nino "}).json()["name"] == "Nino"
    assert version() == before
    assert api("PATCH", "/v2/access/flats/1", json={"access_enabled": False}).json()["name"] == "Nino"
    assert version() == before + 1
    assert list(pins(client).values()) == [False, False]


def test_cannot_renumber_or_move_a_flat(call):
    api = call("access")
    assert api("PATCH", "/v2/access/flats/1", json={"label": "99"}).status_code == 422
    assert api("PATCH", "/v2/access/flats/1", json={"building_id": None}).status_code == 422
    assert api("DELETE", "/v2/access/flats/1").status_code == 405


def test_new_code_replaces_the_old_one(client, call):
    old = set(pins(client))
    pin = call("access")("POST", "/v2/access/flats/1/pin/generate").json()["pin"]
    assert len(pin) == 6 and pin.isdigit()
    assert len(set(pins(client)) - old) == 1


def test_block_card_and_give_a_new_one_with_audit(client, call):
    api = call("access")
    card = api("GET", "/v2/access/flats/1").json()["tag_list"][0]
    assert api("PATCH", f"/v2/access/tags/{card['id']}", json={"enabled": False}).json()["enabled"] is False
    assert api("PATCH", f"/v2/access/tags/{card['id']}", json={"label": "x", "enabled": True}).status_code == 422
    scan = next(s for s in api("GET", "/v2/access/scans").json() if s["already_assigned_to"] is None)
    assert api("POST", f"/v2/access/scans/{scan['id']}/assign", json={"flat_id": 1}).status_code == 200
    assert tags(client)[UNKNOWN_TAG_HASH] is True
    log = [e["action"] for e in call("dev")("GET", "/v2/dev/audit").json()]
    assert log == ["scan.assign", "tag.update"]
