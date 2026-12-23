"""PIN and lockout of the desk enroller

Revision ID: c1d8e4f7a260
Revises: b7e2c5d81f03
Create Date: 2026-12-23 20:00:00.000000

"""
from alembic import op
import sqlalchemy as sa

# revision identifiers, used by Alembic.
revision = 'c1d8e4f7a260'
down_revision = 'b7e2c5d81f03'
branch_labels = None
depends_on = None


def upgrade():
    op.create_table(
        "enroller_pins",
        sa.Column("device_id", sa.String(), sa.ForeignKey("devices.device_id", ondelete="CASCADE"), primary_key=True),
        sa.Column("pin_hash", sa.String(), nullable=False),
        sa.Column("failures", sa.Integer(), server_default="0", nullable=False),
        sa.Column("locked_until", sa.DateTime(timezone=True), nullable=True),
    )
    # Same database as the website (Supabase): keep it out of the public API.
    op.execute("""
        do $$ begin
          if exists (select 1 from pg_roles where rolname = 'anon') then
            revoke all on table enroller_pins from anon, authenticated;
          end if;
        end $$;
        alter table enroller_pins enable row level security;
    """)


def downgrade():
    op.drop_table("enroller_pins")
