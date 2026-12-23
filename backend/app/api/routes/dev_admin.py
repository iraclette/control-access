import hashlib
import secrets

import semantic_version
from fastapi import APIRouter, Depends, File, Form, HTTPException, Response, UploadFile
from sqlalchemy import func, select, text
from sqlalchemy.exc import ProgrammingError
from sqlalchemy.orm import Session

from app.core.config import settings
from app.core.security import hash_pin
from app.core.staff_auth import require_dev
from app.db.session import get_db
from app.models import Building, DevAuditLog, Device, EnrollerPin, FirmwareRelease, Flat, PendingScan, RfidTag
from app.schemas.dev import (
    ActivateIn,
    BuildingCreateIn,
    BuildingPatchIn,
    DevAuditEntry,
    DevBuilding,
    DevDevice,
    DevFirmwareRelease,
    DeviceCreateIn,
    DevicePatchIn,
    DevFlat,
    DevFlatDetail,
    DevTag,
    FlatCreateIn,
    FlatPatchIn,
    GeneratedPin,
    PinIn,
    ScanAssignIn,
    SyncVersion,
    TagCreateIn,
    TagPatchIn,
)
from app.schemas.enroll import SetEnrollerPinIn
from .admin import bump_version
from .devices import DEVICE_TYPES

# Developer console (website /staff/dev): everything the old admin panel (/admin-ui, removed) could do,
# for accounts with role `dev` instead of the shared ADMIN_TOKEN. Same rules as
# that panel, plus: every change is written to dev_audit_log, and anything that changes who can
# get in bumps the sync version so devices pick it up on their next check.
# The ESP32 endpoints (/device/*) are untouched.
router = APIRouter(prefix="/v2/dev", tags=["dev"])

MAX_FIRMWARE_BYTES = 4 * 1024 * 1024


def audit(db: Session, user_id: str, action: str, target: str | None = None, **detail) -> None:
    db.add(DevAuditLog(user_id=user_id, action=action, target=target, detail=detail or None))


def get_or_404(db: Session, model, key, what: str):
    row = db.get(model, key)
    if row is None:
        raise HTTPException(status_code=404, detail=f"{what} not found")
    return row


def check_building(db: Session, building_id: int | None) -> None:
    if building_id is not None:
        get_or_404(db, Building, building_id, "building")


def flat_out(db: Session, flat: Flat) -> DevFlat:
    building = db.get(Building, flat.building_id) if flat.building_id else None
    tags = db.scalar(select(func.count()).select_from(RfidTag).where(RfidTag.flat_id == flat.id)) or 0
    return DevFlat(
        id=flat.id, label=flat.label, name=flat.name, building_id=flat.building_id,
        building_name=building.name if building else None, access_enabled=flat.access_enabled,
        has_pin=flat.pin_hash is not None, tags=tags,
    )


def tag_out(tag: RfidTag) -> DevTag:
    return DevTag(id=tag.id, label=tag.label, enabled=tag.enabled, hash_prefix=tag.hash[:8], created_at=tag.created_at)


# ---------- flats ----------

@router.get("/flats", response_model=list[DevFlat])
def list_flats(building_id: int | None = None, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    query = select(Flat, Building.name).outerjoin(Building, Building.id == Flat.building_id).order_by(Flat.label)
    if building_id is not None:
        query = query.where(Flat.building_id == building_id)
    tag_counts = dict(db.execute(select(RfidTag.flat_id, func.count()).group_by(RfidTag.flat_id)).all())
    return [
        DevFlat(
            id=f.id, label=f.label, name=f.name, building_id=f.building_id, building_name=name,
            access_enabled=f.access_enabled, has_pin=f.pin_hash is not None, tags=tag_counts.get(f.id, 0),
        )
        for f, name in db.execute(query).all()
    ]


@router.post("/flats", response_model=DevFlat)
def create_flat(payload: FlatCreateIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    label = payload.label.strip()
    if not label:
        raise HTTPException(status_code=422, detail="label is empty")
    if db.scalar(select(Flat).where(Flat.label == label)):
        raise HTTPException(status_code=409, detail="a flat with this label already exists")
    check_building(db, payload.building_id)
    flat = Flat(label=label, building_id=payload.building_id, access_enabled=True)
    db.add(flat)
    db.flush()
    audit(db, user, "flat.create", f"flat:{flat.id}", label=label, building_id=payload.building_id)
    db.commit()
    return flat_out(db, flat)


@router.get("/flats/{flat_id}", response_model=DevFlatDetail)
def get_flat(flat_id: int, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    flat = get_or_404(db, Flat, flat_id, "flat")
    tags = db.scalars(select(RfidTag).where(RfidTag.flat_id == flat_id).order_by(RfidTag.created_at)).all()
    return DevFlatDetail(**flat_out(db, flat).model_dump(), tag_list=[tag_out(t) for t in tags])


@router.patch("/flats/{flat_id}", response_model=DevFlat)
def patch_flat(flat_id: int, payload: FlatPatchIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    flat = get_or_404(db, Flat, flat_id, "flat")
    fields = payload.model_fields_set
    changes = {}
    access_changed = False
    if "label" in fields and payload.label is not None:
        label = payload.label.strip()
        if db.scalar(select(Flat).where(Flat.label == label, Flat.id != flat_id)):
            raise HTTPException(status_code=409, detail="a flat with this label already exists")
        flat.label = changes["label"] = label
    if "name" in fields:
        flat.name = changes["name"] = (payload.name or "").strip() or None
    if "building_id" in fields and payload.building_id != flat.building_id:
        check_building(db, payload.building_id)
        flat.building_id = changes["building_id"] = payload.building_id
        access_changed = True  # its keys move to other doors
    if "access_enabled" in fields and payload.access_enabled is not None and payload.access_enabled != flat.access_enabled:
        flat.access_enabled = changes["access_enabled"] = payload.access_enabled
        access_changed = True
    if changes:
        if access_changed:
            bump_version(db)
        audit(db, user, "flat.update", f"flat:{flat_id}", **changes)
        db.commit()
    return flat_out(db, flat)


def _set_pin(db: Session, flat: Flat, pin: str) -> bool:
    new_hash = hash_pin(pin)
    if db.scalar(select(Flat).where(Flat.pin_hash == new_hash, Flat.id != flat.id)):
        return False
    flat.pin_hash = new_hash
    return True


@router.put("/flats/{flat_id}/pin", status_code=204)
def set_pin(flat_id: int, payload: PinIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    flat = get_or_404(db, Flat, flat_id, "flat")
    if not _set_pin(db, flat, payload.pin):
        raise HTTPException(status_code=409, detail="another flat already uses this PIN")
    bump_version(db)
    audit(db, user, "flat.set_pin", f"flat:{flat_id}")
    db.commit()
    return Response(status_code=204)


@router.post("/flats/{flat_id}/pin/generate", response_model=GeneratedPin)
def generate_pin(flat_id: int, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    flat = get_or_404(db, Flat, flat_id, "flat")
    for _ in range(20):
        pin = "".join(secrets.choice("0123456789") for _ in range(6))
        if _set_pin(db, flat, pin):
            break
    else:
        raise HTTPException(status_code=500, detail="could not generate a unique PIN")
    bump_version(db)
    audit(db, user, "flat.generate_pin", f"flat:{flat_id}")
    db.commit()
    return GeneratedPin(pin=pin)


@router.delete("/flats/{flat_id}", status_code=204)
def delete_flat(flat_id: int, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    flat = get_or_404(db, Flat, flat_id, "flat")
    tags = db.scalars(select(RfidTag).where(RfidTag.flat_id == flat_id)).all()
    for tag in tags:
        db.delete(tag)
    db.flush()  # tags first: no ORM relationship tells SQLAlchemy the order
    db.delete(flat)
    bump_version(db)
    audit(db, user, "flat.delete", f"flat:{flat_id}", label=flat.label, tags_removed=len(tags))
    db.commit()
    return Response(status_code=204)


# ---------- tags ----------

@router.post("/flats/{flat_id}/tags", response_model=DevTag)
def add_tag(flat_id: int, payload: TagCreateIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    get_or_404(db, Flat, flat_id, "flat")
    tag_hash = payload.hash.lower()
    if db.scalar(select(RfidTag).where(RfidTag.hash == tag_hash)):
        raise HTTPException(status_code=409, detail="this tag is already registered")
    tag = RfidTag(flat_id=flat_id, hash=tag_hash, label=(payload.label or "").strip() or None, enabled=True)
    db.add(tag)
    db.flush()
    bump_version(db)
    audit(db, user, "tag.create", f"tag:{tag.id}", flat_id=flat_id, label=tag.label)
    db.commit()
    return tag_out(tag)


@router.patch("/tags/{tag_id}", response_model=DevTag)
def patch_tag(tag_id: int, payload: TagPatchIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    tag = get_or_404(db, RfidTag, tag_id, "tag")
    changes = {}
    if "label" in payload.model_fields_set:
        tag.label = changes["label"] = (payload.label or "").strip() or None
    if payload.enabled is not None and payload.enabled != tag.enabled:
        tag.enabled = changes["enabled"] = payload.enabled
        bump_version(db)
    if changes:
        audit(db, user, "tag.update", f"tag:{tag_id}", **changes)
        db.commit()
    return tag_out(tag)


@router.delete("/tags/{tag_id}", status_code=204)
def delete_tag(tag_id: int, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    tag = get_or_404(db, RfidTag, tag_id, "tag")
    db.delete(tag)
    bump_version(db)
    audit(db, user, "tag.delete", f"tag:{tag_id}", flat_id=tag.flat_id, label=tag.label)
    db.commit()
    return Response(status_code=204)


# ---------- buildings ----------

def building_out(db: Session, b: Building) -> DevBuilding:
    flats = db.scalar(select(func.count()).select_from(Flat).where(Flat.building_id == b.id)) or 0
    devices = db.scalar(select(func.count()).select_from(Device).where(Device.building_id == b.id)) or 0
    return DevBuilding(id=b.id, name=b.name, elevator_pin_enabled=b.elevator_pin_enabled, flats=flats, devices=devices)


@router.post("/buildings", response_model=DevBuilding)
def create_building(payload: BuildingCreateIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    name = payload.name.strip()
    if db.scalar(select(Building).where(Building.name == name)):
        raise HTTPException(status_code=409, detail="a building with this name already exists")
    b = Building(name=name, elevator_pin_enabled=True)
    db.add(b)
    db.flush()
    audit(db, user, "building.create", f"building:{b.id}", name=name)
    db.commit()
    return building_out(db, b)


@router.patch("/buildings/{building_id}", response_model=DevBuilding)
def patch_building(building_id: int, payload: BuildingPatchIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    b = get_or_404(db, Building, building_id, "building")
    changes = {}
    if payload.name is not None and payload.name.strip() != b.name:
        name = payload.name.strip()
        if db.scalar(select(Building).where(Building.name == name, Building.id != building_id)):
            raise HTTPException(status_code=409, detail="a building with this name already exists")
        b.name = changes["name"] = name
    if payload.elevator_pin_enabled is not None and payload.elevator_pin_enabled != b.elevator_pin_enabled:
        b.elevator_pin_enabled = changes["elevator_pin_enabled"] = payload.elevator_pin_enabled
        bump_version(db)
    if changes:
        audit(db, user, "building.update", f"building:{building_id}", **changes)
        db.commit()
    return building_out(db, b)


# ---------- devices ----------

def device_out(db: Session, d: Device) -> DevDevice:
    building = db.get(Building, d.building_id) if d.building_id else None
    active = db.scalar(
        select(FirmwareRelease.version).where(FirmwareRelease.device_type == d.device_type, FirmwareRelease.active.is_(True))
    ) if d.device_type else None
    return DevDevice(
        device_id=d.device_id, device_type=d.device_type, building_id=d.building_id,
        building_name=building.name if building else None, enabled=d.enabled, unlock_ms=d.unlock_ms,
        fw_current_version=d.fw_current_version, fw_active_version=active,
        update_pending=bool(active and active != d.fw_current_version),
    )


def check_device_type(device_type: str | None) -> None:
    if device_type is not None and device_type not in DEVICE_TYPES:
        raise HTTPException(status_code=422, detail=f"device_type must be one of {sorted(DEVICE_TYPES)}")


@router.post("/devices", response_model=DevDevice)
def register_device(payload: DeviceCreateIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    device_id = payload.device_id.upper()
    check_device_type(payload.device_type)
    if db.get(Device, device_id):
        raise HTTPException(status_code=409, detail="device already registered")
    check_building(db, payload.building_id)
    # Same as the old admin: the firmware authenticates with the shared DEVICE_SECRET.
    d = Device(
        device_id=device_id, secret=settings.DEVICE_SECRET, unlock_ms=payload.unlock_ms,
        device_type=payload.device_type, building_id=payload.building_id, enabled=True,
    )
    db.add(d)
    bump_version(db)
    audit(db, user, "device.register", f"device:{device_id}", device_type=payload.device_type,
          building_id=payload.building_id, unlock_ms=payload.unlock_ms)
    db.commit()
    return device_out(db, d)


@router.patch("/devices/{device_id}", response_model=DevDevice)
def patch_device(device_id: str, payload: DevicePatchIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    d = get_or_404(db, Device, device_id, "device")
    fields = payload.model_fields_set
    changes = {}
    if "device_type" in fields and payload.device_type != d.device_type:
        check_device_type(payload.device_type)
        d.device_type = changes["device_type"] = payload.device_type
    if "building_id" in fields and payload.building_id != d.building_id:
        check_building(db, payload.building_id)
        d.building_id = changes["building_id"] = payload.building_id
    if payload.unlock_ms is not None and payload.unlock_ms != d.unlock_ms:
        d.unlock_ms = changes["unlock_ms"] = payload.unlock_ms
    if payload.enabled is not None and payload.enabled != d.enabled:
        d.enabled = changes["enabled"] = payload.enabled
    if changes:
        bump_version(db)
        audit(db, user, "device.update", f"device:{device_id}", **changes)
        db.commit()
    return device_out(db, d)


@router.put("/devices/{device_id}/enroller-pin", status_code=204)
def set_enroller_pin(device_id: str, payload: SetEnrollerPinIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    """The PIN typed on a desk enroller to unlock it. Setting it also ends a lockout."""
    from .enroll import hash_enroller_pin  # enroll.py imports this module

    d = get_or_404(db, Device, device_id, "device")
    if d.device_type != "enroller":
        raise HTTPException(status_code=422, detail="only an enroller has a PIN")
    row = db.get(EnrollerPin, device_id)
    if row is None:
        row = EnrollerPin(device_id=device_id, pin_hash="")
        db.add(row)
    row.pin_hash = hash_enroller_pin(payload.pin)
    row.failures = 0
    row.locked_until = None
    audit(db, user, "device.enroller_pin", f"device:{device_id}")
    db.commit()
    return Response(status_code=204)


# ---------- firmware ----------

def release_out(db: Session, r: FirmwareRelease) -> DevFirmwareRelease:
    running = db.scalar(
        select(func.count()).select_from(Device).where(Device.device_type == r.device_type, Device.fw_current_version == r.version)
    ) or 0
    return DevFirmwareRelease(
        id=r.id, device_type=r.device_type, version=r.version, sha256=r.sha256,
        size_bytes=len(r.content) if r.content is not None else None, active=r.active,
        created_at=r.created_at, devices_running=running,
    )


@router.post("/firmware", response_model=DevFirmwareRelease)
async def upload_firmware(
    device_type: str = Form(...),
    version: str = Form(...),
    file: UploadFile = File(...),
    user: str = Depends(require_dev),
    db: Session = Depends(get_db),
):
    check_device_type(device_type)
    version = version.strip()
    try:
        semantic_version.Version(version)
    except ValueError:
        raise HTTPException(status_code=422, detail="version must look like 1.0.13")
    if db.scalar(select(FirmwareRelease).where(FirmwareRelease.device_type == device_type, FirmwareRelease.version == version)):
        raise HTTPException(status_code=409, detail="this type and version is already uploaded")
    content = await file.read(MAX_FIRMWARE_BYTES + 1)
    if not content:
        raise HTTPException(status_code=422, detail="the file is empty")
    if len(content) > MAX_FIRMWARE_BYTES:
        raise HTTPException(status_code=413, detail="the file is too large for a firmware image")
    if content[0] != 0xE9:  # every ESP32 app image starts with this magic byte
        raise HTTPException(status_code=422, detail="this is not an ESP32 firmware image (.bin)")
    sha256 = hashlib.sha256(content).hexdigest()
    # Uploading never starts an update: releases are created inactive, like the old panel.
    r = FirmwareRelease(
        device_type=device_type, version=version, filename=f"{device_type}-{version}.bin",
        sha256=sha256, content=content, active=False,
    )
    db.add(r)
    db.flush()
    audit(db, user, "firmware.upload", f"firmware:{r.id}", device_type=device_type, version=version,
          sha256=sha256, size_bytes=len(content))
    db.commit()
    return release_out(db, r)


@router.post("/firmware/{release_id}/activate", response_model=DevFirmwareRelease)
def activate_firmware(release_id: int, payload: ActivateIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    r = get_or_404(db, FirmwareRelease, release_id, "release")
    if payload.confirm_version.strip() != r.version:
        raise HTTPException(status_code=422, detail="confirm_version doesn't match this release")
    previous = db.scalar(
        select(FirmwareRelease.version).where(FirmwareRelease.device_type == r.device_type, FirmwareRelease.active.is_(True))
    )
    db.query(FirmwareRelease).filter(FirmwareRelease.device_type == r.device_type, FirmwareRelease.id != r.id).update({"active": False})
    r.active = True
    bump_version(db)
    audit(db, user, "firmware.activate", f"firmware:{r.id}", device_type=r.device_type, version=r.version, previous=previous)
    db.commit()
    return release_out(db, r)


# ---------- sync, scans, audit ----------

@router.post("/sync/refresh", response_model=SyncVersion)
def force_refresh(user: str = Depends(require_dev), db: Session = Depends(get_db)):
    version = bump_version(db)
    audit(db, user, "sync.refresh", version=version)
    db.commit()
    return SyncVersion(version=version)


@router.post("/scans/{scan_id}/assign", response_model=DevTag)
def assign_scan(scan_id: int, payload: ScanAssignIn, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    scan = get_or_404(db, PendingScan, scan_id, "scan")
    get_or_404(db, Flat, payload.flat_id, "flat")
    label = (payload.label or "").strip() or None
    # An already registered tag moves to the chosen flat, like in the old panel.
    tag = db.scalar(select(RfidTag).where(RfidTag.hash == scan.hash))
    if tag:
        moved_from = tag.flat_id
        tag.flat_id = payload.flat_id
        if label:
            tag.label = label
    else:
        moved_from = None
        tag = RfidTag(flat_id=payload.flat_id, hash=scan.hash, label=label, enabled=True)
        db.add(tag)
    db.delete(scan)
    db.flush()
    bump_version(db)
    audit(db, user, "scan.assign", f"tag:{tag.id}", flat_id=payload.flat_id, moved_from=moved_from, label=label)
    db.commit()
    return tag_out(tag)


@router.delete("/scans/{scan_id}", status_code=204)
def discard_scan(scan_id: int, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    scan = get_or_404(db, PendingScan, scan_id, "scan")
    db.delete(scan)
    audit(db, user, "scan.discard", f"scan:{scan_id}")
    db.commit()
    return Response(status_code=204)


def _emails(db: Session, user_ids: set[str]) -> dict[str, str]:
    if not user_ids:
        return {}
    try:
        rows = db.execute(
            text("select id::text, email from auth.users where id::text = any(:ids)"), {"ids": list(user_ids)}
        ).all()
    except ProgrammingError:  # no Supabase auth schema (tests, plain Postgres)
        db.rollback()
        return {}
    return dict(rows)


@router.get("/audit", response_model=list[DevAuditEntry])
def audit_log(limit: int = 200, user: str = Depends(require_dev), db: Session = Depends(get_db)):
    rows = db.scalars(select(DevAuditLog).order_by(DevAuditLog.id.desc()).limit(min(max(limit, 1), 1000))).all()
    emails = _emails(db, {r.user_id for r in rows})
    return [
        DevAuditEntry(id=r.id, created_at=r.created_at, user_id=r.user_id, email=emails.get(r.user_id),
                      action=r.action, target=r.target, detail=r.detail)
        for r in rows
    ]
