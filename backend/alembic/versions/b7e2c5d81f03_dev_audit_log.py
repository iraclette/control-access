"""audit log of changes made from the website's developer console

Revision ID: b7e2c5d81f03
Revises: a9d3f7c14b52
Create Date: 2026-10-23 10:00:00.000000

"""
from alembic import op
import sqlalchemy as sa
from sqlalchemy.dialects import postgresql

# revision identifiers, used by Alembic.
revision = 'b7e2c5d81f03'
down_revision = 'a9d3f7c14b52'
branch_labels = None
depends_on = None


def upgrade():
    op.create_table(
        "dev_audit_log",
        sa.Column("id", sa.Integer(), primary_key=True),
        sa.Column("created_at", sa.DateTime(timezone=True), server_default=sa.func.now(), nullable=False),
        sa.Column("user_id", sa.String(), nullable=False),
        sa.Column("action", sa.String(), nullable=False),
        sa.Column("target", sa.String(), nullable=True),
        sa.Column("detail", postgresql.JSONB(), nullable=True),
    )
    op.create_index("ix_dev_audit_log_created_at", "dev_audit_log", ["created_at"])
    # Same database as the website (Supabase): keep it out of the public API even if the
    # schema-wide lockdown migration hasn't been applied. No-op on plain Postgres.
    op.execute("""
        do $$ begin
          if exists (select 1 from pg_roles where rolname = 'anon') then
            revoke all on table dev_audit_log from anon, authenticated;
            revoke all on sequence dev_audit_log_id_seq from anon, authenticated;
          end if;
        end $$;
        alter table dev_audit_log enable row level security;
    """)


def downgrade():
    op.drop_index("ix_dev_audit_log_created_at", table_name="dev_audit_log")
    op.drop_table("dev_audit_log")
