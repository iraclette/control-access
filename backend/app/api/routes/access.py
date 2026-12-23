from fastapi import APIRouter, Depends
from sqlalchemy.orm import Session

from app.core.staff_auth import require_access
from app.db.session import get_db
from app.schemas.access import AccessFlatPatchIn, AccessTagPatchIn
from app.schemas.dev import DevFlat, DevFlatDetail, DevPendingScan, DevTag, FlatPatchIn, GeneratedPin, ScanAssignIn, TagPatchIn
from . import dev, dev_admin

# Access manager (website /staff/access): residents, PINs and cards, for accounts with role
# `access` (or `dev`). A short list on purpose: no buildings, controllers, firmware, change
# log, and nothing is deleted (a lost card is blocked, which can be undone). Each endpoint runs the developer console's own code, so
# the rules, the audit log and the sync version bump are the same.
router = APIRouter(prefix="/v2/access", tags=["access"])


@router.get("/flats", response_model=list[DevFlat])
def list_flats(user: str = Depends(require_access), db: Session = Depends(get_db)):
    return dev_admin.list_flats(building_id=None, user=user, db=db)


@router.get("/flats/{flat_id}", response_model=DevFlatDetail)
def get_flat(flat_id: int, user: str = Depends(require_access), db: Session = Depends(get_db)):
    return dev_admin.get_flat(flat_id, user=user, db=db)


@router.patch("/flats/{flat_id}", response_model=DevFlat)
def patch_flat(flat_id: int, payload: AccessFlatPatchIn, user: str = Depends(require_access), db: Session = Depends(get_db)):
    return dev_admin.patch_flat(flat_id, FlatPatchIn(**payload.model_dump(exclude_unset=True)), user=user, db=db)


@router.post("/flats/{flat_id}/pin/generate", response_model=GeneratedPin)
def generate_pin(flat_id: int, user: str = Depends(require_access), db: Session = Depends(get_db)):
    return dev_admin.generate_pin(flat_id, user=user, db=db)


@router.patch("/tags/{tag_id}", response_model=DevTag)
def patch_tag(tag_id: int, payload: AccessTagPatchIn, user: str = Depends(require_access), db: Session = Depends(get_db)):
    return dev_admin.patch_tag(tag_id, TagPatchIn(enabled=payload.enabled), user=user, db=db)


@router.get("/scans", response_model=list[DevPendingScan], dependencies=[Depends(require_access)])
def scans(db: Session = Depends(get_db)):
    return dev.scans(db=db)


@router.post("/scans/{scan_id}/assign", response_model=DevTag)
def assign_scan(scan_id: int, payload: ScanAssignIn, user: str = Depends(require_access), db: Session = Depends(get_db)):
    return dev_admin.assign_scan(scan_id, payload, user=user, db=db)
