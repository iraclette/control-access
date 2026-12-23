"""The old admin panel is gone; what the controllers and CI use on the same app is not."""
import pytest

from app.core.config import settings
from app.main import app


@pytest.mark.parametrize("path", ["/admin-ui/login", "/admin-ui/flats", "/admin-ui/scans", "/static/style.css"])
def test_old_panel_is_gone(client, path):
    assert client.get(path, follow_redirects=False).status_code == 404


def test_no_admin_ui_route_is_left():
    assert [r.path for r in app.routes if r.path.startswith("/admin-ui")] == []


def test_controllers_can_still_send_logs(client):
    assert client.post("/device_logs", json={"msg": "BOOT"}).status_code == 403
    ok = client.post("/device_logs", json={"msg": "BOOT"}, headers={"X-Device-Secret": settings.DEVICE_SECRET})
    assert ok.status_code == 200


def test_ci_can_still_upload_firmware(client):
    form = {"data": {"device_type": "door", "version": "9.9.9"}, "files": {"file": ("f.bin", b"\xe9firmware")}}
    assert client.post("/admin/firmware/upload", **form).status_code in (401, 403)
    done = client.post("/admin/firmware/upload", headers={"X-Admin-Token": settings.ADMIN_TOKEN}, **form)
    assert done.status_code == 200
    assert done.json()["active"] is False
