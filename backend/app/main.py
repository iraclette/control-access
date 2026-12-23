import datetime as dt
import hashlib
import hmac
import secrets

import semantic_version

from fastapi import FastAPI, Request, Form, HTTPException, Header, APIRouter, UploadFile, File
from fastapi.responses import HTMLResponse, RedirectResponse
from fastapi.staticfiles import StaticFiles
from fastapi.templating import Jinja2Templates
from sqlalchemy import select, func
from starlette.middleware.sessions import SessionMiddleware

from app.core.config import settings
from app.core.security import hash_pin
from app.db.session import SessionLocal
from app.models import Flat, SyncState, Building, Device, FirmwareRelease, RfidTag, PendingScan
from app.api.routes.device import router as device_router
from app.api.routes import admin_router, buildings_router, devices_router, firmware_router, tags_router, scans_router, dev_router, dev_admin_router, access_router

app = FastAPI(title="Building Access API (v1)")
router = APIRouter()
app.include_router(device_router)
app.include_router(admin_router)
app.include_router(buildings_router)
app.include_router(devices_router)
app.include_router(firmware_router)
app.include_router(tags_router)
app.include_router(scans_router)
app.include_router(dev_router)
app.include_router(dev_admin_router)
app.include_router(access_router)
app.include_router(router)

# Static + templates
app.mount("/static", StaticFiles(directory="static"), name="static")
templates = Jinja2Templates(directory="templates")

# Session cookie for admin UI -- long-lived so you don't have to log in on every visit
app.add_middleware(SessionMiddleware, secret_key=settings.ADMIN_TOKEN, max_age=60 * 60 * 24 * 180)


# ---------- helpers ----------

def require_ui_login(request: Request):
    if request.session.get("is_admin") is not True:
        return RedirectResponse("/admin-ui/login", status_code=303)
    return None


def bump_version(db):
    """Bump sync version whenever access-relevant data changes."""
    st = db.get(SyncState, 1)
    if st is None:
        st = SyncState(id=1, version=0)
        db.add(st)
        db.flush()
    st.version += 1
    db.flush()

def generate_numeric_pin(length: int = 6) -> str:
    return "".join(secrets.choice("0123456789") for _ in range(length))

# ---------- misc ----------

@app.get("/health")
def health():
    return {"ok": True, "ts": dt.datetime.utcnow().isoformat()}


# ---------- admin auth (UI) ----------

@app.get("/admin-ui/login", response_class=HTMLResponse)
def login_page(request: Request):
    return templates.TemplateResponse("login.html", {"request": request, "error": None})


@app.post("/admin-ui/login")
def login_submit(request: Request, password: str = Form(...)):
    if password != settings.ADMIN_TOKEN:
        return templates.TemplateResponse("login.html", {"request": request, "error": "Wrong password"})
    request.session["is_admin"] = True
    return RedirectResponse("/admin-ui/flats", status_code=303)


@app.post("/admin-ui/logout")
def logout(request: Request):
    request.session.clear()
    return RedirectResponse("/admin-ui/login", status_code=303)


# ---------- flats list + add (UI) ----------

@app.get("/admin-ui/flats", response_class=HTMLResponse)
def ui_flats(request: Request, building_id: int | None = None):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        query = select(Flat).order_by(Flat.label.asc())
        if building_id is not None:
            query = query.where(Flat.building_id == building_id)
        flats = db.scalars(query).all()
        buildings = db.scalars(select(Building).order_by(Building.name.asc())).all()
        building_names = {b.id: b.name for b in buildings}

        tag_count_rows = db.execute(select(RfidTag.flat_id, func.count()).group_by(RfidTag.flat_id)).all()
        tag_counts = {flat_id: count for flat_id, count in tag_count_rows}

        return templates.TemplateResponse(
            "flats.html",
            {
                "request": request,
                "flats": flats,
                "buildings": buildings,
                "building_names": building_names,
                "tag_counts": tag_counts,
                "total_tags": sum(tag_counts.values()),
                "selected_building_id": building_id,
            },
        )
    finally:
        db.close()


@app.post("/admin-ui/flats/add")
def ui_flats_add(
    request: Request,
    label: str = Form(...),
    building_id: str = Form(""),
):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = Flat(
            label=label.strip(),
            building_id=int(building_id) if building_id else None,
            access_enabled=True,
        )
        db.add(flat)
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat.id}", status_code=303)
    finally:
        db.close()


# ---------- edit flat (UI) ----------

@app.get("/admin-ui/flats/{flat_id}", response_class=HTMLResponse)
def ui_flat_edit(request: Request, flat_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        buildings = db.scalars(select(Building).order_by(Building.name.asc())).all()
        tags = db.scalars(select(RfidTag).where(RfidTag.flat_id == flat_id).order_by(RfidTag.created_at.asc())).all()

        return templates.TemplateResponse(
            "flat_edit.html",
            {
                "request": request,
                "flat": flat,
                "buildings": buildings,
                "tags": tags,
                "has_pin": flat.pin_hash is not None,
                "generated_pin": None,
            },
        )
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/tags/add")
def ui_flat_tag_add(request: Request, flat_id: int, hash: str = Form(...), label: str = Form("")):
    redir = require_ui_login(request)
    if redir:
        return redir

    tag_hash = hash.strip()
    if len(tag_hash) != 64:
        return RedirectResponse(f"/admin-ui/flats/{flat_id}?err=taghash", status_code=303)

    db = SessionLocal()
    try:
        if not db.get(Flat, flat_id):
            raise HTTPException(status_code=404, detail="Flat not found")

        existing = db.scalar(select(RfidTag).where(RfidTag.hash == tag_hash))
        if existing:
            return RedirectResponse(f"/admin-ui/flats/{flat_id}?err=tagdup", status_code=303)

        db.add(RfidTag(flat_id=flat_id, hash=tag_hash, label=label.strip() or None, enabled=True))
        bump_version(db)
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/tags/{tag_id}/toggle")
def ui_flat_tag_toggle(request: Request, flat_id: int, tag_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        tag = db.get(RfidTag, tag_id)
        if not tag or tag.flat_id != flat_id:
            raise HTTPException(status_code=404, detail="Tag not found")

        tag.enabled = not tag.enabled
        bump_version(db)
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/tags/{tag_id}/delete")
def ui_flat_tag_delete(request: Request, flat_id: int, tag_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        tag = db.get(RfidTag, tag_id)
        if not tag or tag.flat_id != flat_id:
            raise HTTPException(status_code=404, detail="Tag not found")

        db.delete(tag)
        bump_version(db)
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/set-building")
def ui_flat_set_building(request: Request, flat_id: int, building_id: str = Form("")):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        flat.building_id = int(building_id) if building_id else None
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/set-label")
def ui_flat_set_label(request: Request, flat_id: int, label: str = Form(...)):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        flat.label = label.strip()
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/set-name")
def ui_flat_set_name(request: Request, flat_id: int, name: str = Form("")):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        flat.name = name.strip() or None
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/toggle-access")
def ui_flat_toggle_access(request: Request, flat_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        flat.access_enabled = not flat.access_enabled
        bump_version(db)
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/set-pin")
def ui_flat_set_pin(request: Request, flat_id: int, pin: str = Form(...)):
    redir = require_ui_login(request)
    if redir:
        return redir

    pin = pin.strip()
    if len(pin) < 4 or len(pin) > 12 or not pin.isdigit():
        return RedirectResponse(f"/admin-ui/flats/{flat_id}?err=badpin", status_code=303)

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        new_hash = hash_pin(pin)

        # Simple policy: no duplicate PINs
        other = db.scalar(select(Flat).where(Flat.pin_hash == new_hash, Flat.id != flat_id))
        if other:
            return RedirectResponse(f"/admin-ui/flats/{flat_id}?err=dup", status_code=303)

        flat.pin_hash = new_hash
        bump_version(db)
        db.commit()
        return RedirectResponse(f"/admin-ui/flats/{flat_id}", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/flats/{flat_id}/delete")
def ui_flat_delete(request: Request, flat_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            return RedirectResponse("/admin-ui/flats", status_code=303)

        db.delete(flat)
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/flats", status_code=303)
    finally:
        db.close()

@app.post("/admin-ui/flats/{flat_id}/generate-pin", response_class=HTMLResponse)
def ui_flat_generate_pin(request: Request, flat_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        flat = db.get(Flat, flat_id)
        if not flat:
            raise HTTPException(status_code=404, detail="Flat not found")

        # generate unique pin
        for _ in range(10):
            pin = generate_numeric_pin(6)
            pin_hash = hash_pin(pin)

            other = db.scalar(select(Flat).where(Flat.pin_hash == pin_hash, Flat.id != flat_id))
            if not other:
                break
        else:
            raise HTTPException(status_code=500, detail="Could not generate a unique PIN")

        flat.pin_hash = pin_hash
        bump_version(db)
        db.commit()

        # show the generated pin once
        return templates.TemplateResponse(
            "flat_edit.html",
            {
                "request": request,
                "flat": flat,
                "has_pin": True,
                "generated_pin": pin,
            },
        )
    finally:
        db.close()

# ---------- buildings (UI) ----------

@app.get("/admin-ui/buildings", response_class=HTMLResponse)
def ui_buildings(request: Request):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        buildings = db.scalars(select(Building).order_by(Building.name.asc())).all()
        rows = []
        for b in buildings:
            flat_count = len(db.scalars(select(Flat).where(Flat.building_id == b.id)).all())
            device_count = len(db.scalars(select(Device).where(Device.building_id == b.id)).all())
            rows.append({
                "id": b.id,
                "name": b.name,
                "flat_count": flat_count,
                "device_count": device_count,
                "elevator_pin_enabled": b.elevator_pin_enabled,
            })
        return templates.TemplateResponse("buildings.html", {"request": request, "buildings": rows})
    finally:
        db.close()


@app.post("/admin-ui/buildings/add")
def ui_buildings_add(request: Request, name: str = Form(...)):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        name = name.strip()
        existing = db.scalar(select(Building).where(Building.name == name))
        if existing:
            return RedirectResponse("/admin-ui/buildings?err=dup", status_code=303)

        db.add(Building(name=name))
        db.commit()
        return RedirectResponse("/admin-ui/buildings", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/buildings/{building_id}/toggle-elevator-pin")
def ui_building_toggle_elevator_pin(request: Request, building_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        building = db.get(Building, building_id)
        if not building:
            raise HTTPException(status_code=404, detail="Building not found")

        building.elevator_pin_enabled = not building.elevator_pin_enabled
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/buildings", status_code=303)
    finally:
        db.close()


# ---------- firmware (UI) ----------

@app.post("/admin-ui/force-refresh")
def ui_force_refresh(request: Request):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/firmware?refreshed=1", status_code=303)
    finally:
        db.close()


@app.get("/admin-ui/firmware", response_class=HTMLResponse)
def ui_firmware(request: Request):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        releases = db.scalars(select(FirmwareRelease).order_by(FirmwareRelease.created_at.desc())).all()
        active_by_type = {}
        for dt_ in ("door", "elevator"):
            active_by_type[dt_] = db.scalar(
                select(FirmwareRelease).where(FirmwareRelease.device_type == dt_, FirmwareRelease.active.is_(True))
            )
        devices = db.scalars(select(Device).order_by(Device.device_id.asc())).all()
        buildings = db.scalars(select(Building).order_by(Building.name.asc())).all()
        return templates.TemplateResponse(
            "firmware.html",
            {
                "request": request,
                "releases": releases,
                "active_by_type": active_by_type,
                "devices": devices,
                "buildings": buildings,
            },
        )
    finally:
        db.close()


@app.post("/admin-ui/firmware/upload")
async def ui_firmware_upload(
    request: Request,
    device_type: str = Form(...),
    version: str = Form(...),
    file: UploadFile = File(...),
):
    redir = require_ui_login(request)
    if redir:
        return redir

    if device_type not in ("door", "elevator"):
        return RedirectResponse("/admin-ui/firmware?err=bad+device_type", status_code=303)

    try:
        semantic_version.Version(version)
    except ValueError:
        return RedirectResponse("/admin-ui/firmware?err=bad+version", status_code=303)

    db = SessionLocal()
    try:
        existing = db.scalar(
            select(FirmwareRelease).where(
                FirmwareRelease.device_type == device_type, FirmwareRelease.version == version
            )
        )
        if existing:
            return RedirectResponse("/admin-ui/firmware?err=already+uploaded", status_code=303)

        content = await file.read()
        if not content:
            return RedirectResponse("/admin-ui/firmware?err=empty+file", status_code=303)

        sha256 = hashlib.sha256(content).hexdigest()
        filename = f"{device_type}-{version}.bin"

        db.add(FirmwareRelease(
            device_type=device_type, version=version, filename=filename,
            sha256=sha256, content=content, active=False,
        ))
        db.commit()
        return RedirectResponse("/admin-ui/firmware", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/firmware/{release_id}/activate")
def ui_firmware_activate(request: Request, release_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        release = db.get(FirmwareRelease, release_id)
        if not release:
            raise HTTPException(status_code=404, detail="Firmware release not found")

        db.query(FirmwareRelease).filter(
            FirmwareRelease.device_type == release.device_type,
            FirmwareRelease.id != release.id,
        ).update({"active": False})
        release.active = True
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/firmware", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/devices/{device_id}/set-type")
def ui_device_set_type(request: Request, device_id: str, device_type: str = Form("")):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        device = db.get(Device, device_id)
        if not device:
            raise HTTPException(status_code=404, detail="Device not found")

        device.device_type = device_type or None
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/firmware", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/devices/{device_id}/set-building")
def ui_device_set_building(request: Request, device_id: str, building_id: str = Form("")):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        device = db.get(Device, device_id)
        if not device:
            raise HTTPException(status_code=404, detail="Device not found")

        device.building_id = int(building_id) if building_id else None
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/firmware", status_code=303)
    finally:
        db.close()


# ---------- pending scans (UI) ----------

@app.get("/admin-ui/scans", response_class=HTMLResponse)
def ui_scans(request: Request):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        scans = db.scalars(select(PendingScan).order_by(PendingScan.last_seen_at.desc())).all()
        flats = db.scalars(select(Flat).order_by(Flat.label.asc())).all()

        existing_by_hash = {}
        hashes = [s.hash for s in scans]
        if hashes:
            rows = db.execute(
                select(RfidTag, Flat.label)
                .join(Flat, RfidTag.flat_id == Flat.id)
                .where(RfidTag.hash.in_(hashes))
            ).all()
            existing_by_hash = {tag.hash: {"tag": tag, "flat_label": flat_label} for tag, flat_label in rows}

        return templates.TemplateResponse(
            "scans.html",
            {"request": request, "scans": scans, "flats": flats, "existing_by_hash": existing_by_hash},
        )
    finally:
        db.close()


@app.post("/admin-ui/scans/{scan_id}/assign")
def ui_scan_assign(request: Request, scan_id: int, flat_label: str = Form(...), label: str = Form("")):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        scan = db.get(PendingScan, scan_id)
        if not scan:
            raise HTTPException(status_code=404, detail="Scan not found")

        flat = db.scalar(select(Flat).where(Flat.label == flat_label.strip()))
        if not flat:
            return RedirectResponse("/admin-ui/scans?err=flatnotfound", status_code=303)

        # Tapping an already-assigned tag and picking a different flat here is how
        # an admin moves it, instead of only ever being able to claim brand-new taps.
        existing = db.scalar(select(RfidTag).where(RfidTag.hash == scan.hash))
        if existing:
            existing.flat_id = flat.id
            if label.strip():
                existing.label = label.strip()
        else:
            db.add(RfidTag(flat_id=flat.id, hash=scan.hash, label=label.strip() or None, enabled=True))

        db.delete(scan)
        bump_version(db)
        db.commit()
        return RedirectResponse("/admin-ui/scans", status_code=303)
    finally:
        db.close()


@app.post("/admin-ui/scans/{scan_id}/discard")
def ui_scan_discard(request: Request, scan_id: int):
    redir = require_ui_login(request)
    if redir:
        return redir

    db = SessionLocal()
    try:
        scan = db.get(PendingScan, scan_id)
        if scan:
            db.delete(scan)
            db.commit()
        return RedirectResponse("/admin-ui/scans", status_code=303)
    finally:
        db.close()


# ---------- emulate ESP32 ----------

# On the app, not `router`: `router` is included near the top of this file, before this
# line runs, and FastAPI copies routes at include time -- so this endpoint 404'd and every
# device log (BOOT LOOP, SYNC PARSE FAILED, ...) was silently dropped.
@app.post("/device_logs")
async def device_log(
    request: Request,
    x_device_secret: str = Header(None)
):
    if not x_device_secret or not hmac.compare_digest(x_device_secret, settings.DEVICE_SECRET):
        raise HTTPException(status_code=403, detail="Forbidden")

    body = await request.json()
    msg = body.get("msg", "")

    print(f"[ESP LOG] {msg}", flush=True)

    return {"ok": True}