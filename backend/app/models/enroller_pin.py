import datetime as dt

from sqlalchemy import DateTime, ForeignKey, Integer, String
from sqlalchemy.orm import Mapped, mapped_column

from .base import Base


class EnrollerPin(Base):
    """The PIN that unlocks a desk enroller, and its wrong-guess lockout.

    A device without a row here can't use the enroll endpoints at all.
    """

    __tablename__ = "enroller_pins"

    device_id: Mapped[str] = mapped_column(ForeignKey("devices.device_id", ondelete="CASCADE"), primary_key=True)
    pin_hash: Mapped[str] = mapped_column(String, nullable=False)  # scrypt, "salt$hash" in hex
    failures: Mapped[int] = mapped_column(Integer, nullable=False, default=0, server_default="0")
    locked_until: Mapped[dt.datetime | None] = mapped_column(DateTime(timezone=True), nullable=True)
