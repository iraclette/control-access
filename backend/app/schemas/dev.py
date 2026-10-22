import datetime as dt
from pydantic import BaseModel

# Read-only views for the developer console. Deliberately no secrets: no device secret,
# no PIN or tag hashes, no firmware binaries.


class Overview(BaseModel):
    buildings: int
    flats: int
    flats_with_pin: int
    flats_disabled: int
    tags: int
    tags_enabled: int
    devices: dict[str, int]   # by device_type ("door", "elevator", "enroller", "unassigned")
    devices_disabled: int
    pending_scans: int
    sync_version: int
    sync_updated_at: dt.datetime | None


class DevDevice(BaseModel):
    device_id: str
    device_type: str | None
    building_id: int | None
    building_name: str | None
    enabled: bool
    unlock_ms: int
    fw_current_version: str | None
    fw_active_version: str | None   # active release for its type
    update_pending: bool            # it will OTA on its next full sync


class DevFirmwareRelease(BaseModel):
    id: int
    device_type: str
    version: str
    sha256: str
    size_bytes: int | None
    active: bool
    created_at: dt.datetime | None
    devices_running: int


class DevBuilding(BaseModel):
    id: int
    name: str
    elevator_pin_enabled: bool
    flats: int
    devices: int


class DevPendingScan(BaseModel):
    id: int
    device_id: str | None
    already_assigned_to: str | None   # flat label if this tag is already registered
    last_seen_at: dt.datetime | None


# ---------- developer console: managing access (dev_admin.py) ----------
# Same rules as the old admin panel. Hashes and secrets still never leave the backend:
# tags are shown by a short prefix only, and a PIN is returned once, when generated.

from pydantic import Field  # noqa: E402

PIN_PATTERN = r"^\d{4,12}$"
HASH_PATTERN = r"^[0-9a-fA-F]{64}$"


class DevFlat(BaseModel):
    id: int
    label: str
    name: str | None
    building_id: int | None
    building_name: str | None
    access_enabled: bool
    has_pin: bool
    tags: int


class DevTag(BaseModel):
    id: int
    label: str | None
    enabled: bool
    hash_prefix: str   # first 8 hex digits, enough to tell tags apart
    created_at: dt.datetime | None


class DevFlatDetail(DevFlat):
    tag_list: list[DevTag]


class FlatCreateIn(BaseModel):
    label: str = Field(min_length=1, max_length=64)
    building_id: int | None = None


class FlatPatchIn(BaseModel):
    # Fields left out are unchanged; building_id may be set to null explicitly.
    label: str | None = Field(default=None, min_length=1, max_length=64)
    name: str | None = Field(default=None, max_length=200)
    building_id: int | None = None
    access_enabled: bool | None = None


class PinIn(BaseModel):
    pin: str = Field(pattern=PIN_PATTERN)


class GeneratedPin(BaseModel):
    pin: str   # shown once; only its hash is stored


class TagCreateIn(BaseModel):
    hash: str = Field(pattern=HASH_PATTERN)
    label: str | None = Field(default=None, max_length=100)


class TagPatchIn(BaseModel):
    label: str | None = Field(default=None, max_length=100)
    enabled: bool | None = None


class BuildingCreateIn(BaseModel):
    name: str = Field(min_length=1, max_length=100)


class BuildingPatchIn(BaseModel):
    name: str | None = Field(default=None, min_length=1, max_length=100)
    elevator_pin_enabled: bool | None = None


class DeviceCreateIn(BaseModel):
    device_id: str = Field(pattern=r"^[0-9A-Fa-f]{12}$")   # what the firmware prints as DEVICE_ID
    device_type: str
    building_id: int | None = None
    unlock_ms: int = Field(default=5000, ge=100, le=120000)


class DevicePatchIn(BaseModel):
    # device_type and building_id may be set to null explicitly.
    device_type: str | None = None
    building_id: int | None = None
    unlock_ms: int | None = Field(default=None, ge=100, le=120000)
    enabled: bool | None = None


class ActivateIn(BaseModel):
    # Typed by hand in the console: activating starts an OTA update on every device of
    # that type, so it must name the version being activated.
    confirm_version: str


class ScanAssignIn(BaseModel):
    flat_id: int
    label: str | None = Field(default=None, max_length=100)


class SyncVersion(BaseModel):
    version: int


class DevAuditEntry(BaseModel):
    id: int
    created_at: dt.datetime
    user_id: str
    email: str | None
    action: str
    target: str | None
    detail: dict | None
