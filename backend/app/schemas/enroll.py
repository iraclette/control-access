from typing import Literal

from pydantic import BaseModel, Field

from .dev import HASH_PATTERN, PIN_PATTERN


class EnrollPinIn(BaseModel):
    pin: str = Field(min_length=1, max_length=12)


class EnrollFlatIn(EnrollPinIn):
    flat: str = Field(pattern=r"^\d{1,6}$")   # as typed: "45" finds flat "045"


class EnrollCardIn(EnrollFlatIn):
    hash: str = Field(pattern=HASH_PATTERN)
    move: bool = False   # the operator agreed to take the card from its current flat


class EnrollUnlocked(BaseModel):
    ok: bool = True


class EnrollFlat(BaseModel):
    flat: str
    cards: int


class EnrollCard(BaseModel):
    # other_flat: nothing changed, `flat` is where the card is now; send again with move.
    # blocked / other_building: refused, nothing changed.
    result: Literal["added", "moved", "already_here", "other_flat", "blocked", "other_building"]
    flat: str | None
    cards: int


class SetEnrollerPinIn(BaseModel):
    pin: str = Field(pattern=PIN_PATTERN)
