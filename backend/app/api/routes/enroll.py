import datetime as dt
import hashlib
import hmac
import secrets

from fastapi import APIRouter, Depends, HTTPException, Request
from sqlalchemy import func, select
from sqlalchemy.exc import IntegrityError
from sqlalchemy.orm import Session

from app.db.session import get_db
from app.models import Device, EnrollerPin, Flat, PendingScan, RfidTag
from app.schemas.enroll import EnrollCard, EnrollCardIn, EnrollFlat, EnrollFlatIn, EnrollPinIn, EnrollUnlocked
from .admin import bump_version
from .dev_admin import audit
from .device import require_device

# The desk enroller (a box with a screen, a keypad and a card reader): type a flat, tap a
# card, and the card opens that flat's building. Every request carries the operator's PIN
# as well as the device secret, so the secret alone (it is in every controller) can't add
# cards. It can only add or move cards within the enroller's own building: no codes, no
# deleting, no unblocking. New endpoints only, /device/{id}/sync and /scan are unchanged.
router = APIRouter(prefix="/device/{device_id}/enroll", tags=["enroll"])

MAX_FAILURES = 5
LOCKOUT = dt.timedelta(minutes=15)


def _scrypt(pin: str, salt: bytes) -> bytes:
    return hashlib.scrypt(pin.encode(), salt=salt, n=2**14, r=8, p=1)


def hash_enroller_pin(pin: str) -> str:
    salt = secrets.token_bytes(16)
    return f"{salt.hex()}${_scrypt(pin, salt).hex()}"


def _matches(pin: str, stored: str) -> bool:
    salt, expected = (bytes.fromhex(part) for part in stored.split("$"))
    return hmac.compare_digest(_scrypt(pin, salt), expected)


def require_operator(db: Session, device_id: str, pin: str, request: Request) -> Device:
    dev = require_device(db, device_id, request)
    if dev.device_type != "enroller" or dev.building_id is None:
        raise HTTPException(status_code=403, detail="not an enroller with a building")

    # Locked row: guesses sent at the same time are counted one after the other.
    row = db.scalar(select(EnrollerPin).where(EnrollerPin.device_id == dev.device_id).with_for_update())
    if row is None:
        raise HTTPException(status_code=403, detail="no PIN set for this enroller")

    now = dt.datetime.now(dt.timezone.utc)
    if row.locked_until and row.locked_until > now:
        wait = int((row.locked_until - now).total_seconds()) + 1
        raise HTTPException(status_code=429, detail="locked", headers={"Retry-After": str(wait)})

    if not _matches(pin, row.pin_hash):
        row.failures += 1
        locked = row.failures >= MAX_FAILURES
        if locked:
            row.failures = 0
            row.locked_until = now + LOCKOUT
            audit(db, f"device:{dev.device_id}", "enroll.locked", f"device:{dev.device_id}")
        db.commit()
        if locked:
            raise HTTPException(status_code=429, detail="locked", headers={"Retry-After": str(int(LOCKOUT.total_seconds()))})
        # 403, not 401: 401 means the device itself isn't recognised.
        raise HTTPException(status_code=403, detail="wrong PIN")

    row.failures = 0
    row.locked_until = None
    db.commit()
    return dev


def find_flat(db: Session, building_id: int, typed: str) -> Flat:
    number = typed.lstrip("0") or "0"
    flat = db.scalar(select(Flat).where(Flat.building_id == building_id, Flat.label == typed))
    if flat is None:
        same = db.scalars(
            select(Flat).where(Flat.building_id == building_id, func.ltrim(Flat.label, "0") == number.lstrip("0"))
        ).all()
        flat = same[0] if len(same) == 1 else None
    if flat is None:
        raise HTTPException(status_code=404, detail="flat not found")
    return flat


def card_count(db: Session, flat: Flat) -> int:
    return db.scalar(select(func.count()).select_from(RfidTag).where(RfidTag.flat_id == flat.id)) or 0


@router.post("/unlock", response_model=EnrollUnlocked)
def unlock(device_id: str, payload: EnrollPinIn, request: Request, db: Session = Depends(get_db)):
    require_operator(db, device_id, payload.pin, request)
    return EnrollUnlocked()


@router.post("/flat", response_model=EnrollFlat)
def flat(device_id: str, payload: EnrollFlatIn, request: Request, db: Session = Depends(get_db)):
    dev = require_operator(db, device_id, payload.pin, request)
    found = find_flat(db, dev.building_id, payload.flat)
    return EnrollFlat(flat=found.label, cards=card_count(db, found))


@router.post("/card", response_model=EnrollCard)
def card(device_id: str, payload: EnrollCardIn, request: Request, db: Session = Depends(get_db)):
    dev = require_operator(db, device_id, payload.pin, request)
    target = find_flat(db, dev.building_id, payload.flat)
    tag_hash = payload.hash.lower()

    def answer(result: str, where: Flat | None) -> EnrollCard:
        return EnrollCard(result=result, flat=where.label if where else None, cards=card_count(db, target))

    tag = db.scalar(select(RfidTag).where(RfidTag.hash == tag_hash).with_for_update())
    if tag is None:
        tag = RfidTag(flat_id=target.id, hash=tag_hash, enabled=True)
        db.add(tag)
        try:
            db.flush()
        except IntegrityError:  # added from somewhere else a moment ago
            db.rollback()
            raise HTTPException(status_code=409, detail="try again")
        result, moved_from = "added", None
    else:
        current = db.get(Flat, tag.flat_id)
        if current.building_id != dev.building_id:
            return answer("other_building", None)
        if not tag.enabled:  # reported lost: only the console can unblock it
            return answer("blocked", current)
        if current.id == target.id:  # also what a repeated request gets
            return answer("already_here", target)
        if not payload.move:
            return answer("other_flat", current)
        result, moved_from = "moved", current.id
        tag.flat_id = target.id

    for scan in db.scalars(select(PendingScan).where(PendingScan.hash == tag_hash)).all():
        db.delete(scan)
    db.flush()
    bump_version(db)
    audit(db, f"device:{dev.device_id}", f"enroll.{result}", f"tag:{tag.id}", flat_id=target.id, moved_from=moved_from)
    db.commit()
    return answer(result, target)
