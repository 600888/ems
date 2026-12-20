"""Station-shared electrical drawings."""

from datetime import datetime

import sqlalchemy as sa
from sqlalchemy.orm import Mapped, mapped_column

from . import WebBase
from .identity import ascii_text, identifier, timestamp


class WiringDiagram(WebBase):
    __tablename__ = "wiring_diagram"

    id = None  # Use the station and public drawing ID as the primary key.
    station_device_id: Mapped[str] = mapped_column(identifier(), primary_key=True)
    drawing_id: Mapped[str] = mapped_column(ascii_text(36, fixed=True), primary_key=True)
    name: Mapped[str] = mapped_column(identifier(48))
    document: Mapped[dict] = mapped_column(sa.JSON)
    created_by: Mapped[str] = mapped_column(identifier())
    updated_by: Mapped[str] = mapped_column(identifier())
    created_at: Mapped[datetime] = mapped_column(timestamp())
    updated_at: Mapped[datetime] = mapped_column(timestamp())

    __table_args__ = (
        sa.UniqueConstraint("station_device_id", "name", name="uq_wiring_name"),
        sa.Index("ix_wiring_updated", "station_device_id", "updated_at", "drawing_id"),
        {"mysql_engine": "InnoDB", "mysql_charset": "utf8mb4"},
    )
