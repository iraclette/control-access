# Access backend (`backend/`)

FastAPI + SQLAlchemy + Alembic. Serves the ESP32 controllers (`/device/*`), the website
consoles' APIs (`/v2/dev/*`, `/v2/access/*`) and the token API (`/admin/*`, used by the
firmware upload in CI). It has no pages of its own: people use the website's `/staff`.
Production: Render service `developer22-access` (its address is still
`control-access.onrender.com`, which is built into the controllers), database = the Supabase
project "Developer22".

## Run it locally (never against production)

Needs the local Supabase from the repo root (`supabase start`). The backend's tables live in
the same database as the website's `site` schema, like in production.

```sh
cd backend
python3 -m venv .venv && .venv/bin/pip install -r requirements.txt -r requirements-dev.txt

# Local settings as environment variables: they win over backend/.env (which, in the main
# checkout, holds the PRODUCTION values; never run migrations with that file).
export DATABASE_URL=postgresql://postgres:postgres@127.0.0.1:54322/postgres
export PIN_SALT=local ADMIN_TOKEN=local-admin-token DEVICE_SECRET=local-device-secret
export SUPABASE_URL=http://127.0.0.1:54321

.venv/bin/alembic upgrade head          # creates the access tables
.venv/bin/python -m scripts.seed_local  # fake data shaped like the real building
.venv/bin/uvicorn app.main:app --port 8000
```

`supabase db reset` drops these tables; re-run the two commands above afterwards. The website
reaches the backend through `ACCESS_API_URL` (see `apps/web/.env.example`).

## Tests

```sh
.venv/bin/python -m pytest -q
```

They create a throwaway database (`access_test`) on the local Postgres (or `TEST_DATABASE_URL`)
and refuse to run against anything that isn't localhost.

- `tests/test_device_contract.py` pins the ESP32 contract: the exact keys of
  `/device/{id}/sync` and `/device/{id}/version`, key scoping per building, the elevator PIN
  toggle, OTA offers, auth failures. **If one fails, the change would affect doors already
  installed: ship it on a new endpoint instead.**
- `tests/test_dev_api.py`: who can use `/v2/dev` (only a valid Supabase token whose user has
  role `dev` in `site.staff`; bad, expired, forged, unsigned and wrong-audience tokens are
  refused; HS256 and ES256 projects both work) and that no secret ever appears in its output.

CI: `.github/workflows/backend.yml` (pytest against a Postgres container) and the browser job
in `web.yml`, which starts the backend for the developer console tests.

## Developer API (`/v2/dev/*`)

For the website's developer console (`/staff/dev`). Reads: `overview`, `devices`, `firmware`,
`buildings`, `scans`, `flats`, `flats/{id}`, `audit` (`app/api/routes/dev.py`). Changes
(`app/api/routes/dev_admin.py`): everything the old admin panel did, with the same rules
(unique flat numbers and PINs, 4–12 digit PINs, releases uploaded inactive), plus:

- every change is written to `dev_audit_log` with the staff member's user id;
- anything that changes who can get in (access, PINs, tags, a flat's or controller's
  building, controller settings, firmware activation) bumps the sync version;
- activating firmware needs `confirm_version` equal to the release's version;
- uploads must be ESP32 images (first byte `0xE9`) of at most 4 MB.

It never returns the device secret, PIN or tag hashes (tags show an 8-digit prefix), or
firmware binaries. A generated PIN is returned once and never stored in clear. The old
admin panel (`/admin-ui`) is gone; the `/admin/*` API with `ADMIN_TOKEN` stays.

Auth: the website forwards the staff member's Supabase access token (via its `/api/dev/*`
relay). The backend verifies it against the project's public keys
(`SUPABASE_URL/auth/v1/.well-known/jwks.json`, ES256/RS256) or, for legacy projects, the
shared secret `SUPABASE_JWT_SECRET` (HS256), then checks `site.staff.role = 'dev'` in its own
database. Without either setting the endpoints answer 503, so deploying the code alone
changes nothing.

## Key management API (`/v2/access/*`)

For the access manager (`app/api/routes/access.py`, roles `access` and `dev`, same login as
above): list and read flats, a resident's name and access switch, generate a PIN, block or
unblock a card, assign a scanned card. It runs the developer API's own code, so the rules,
the change log and the sync version are the same. `tests/test_access_api.py` lists the
allowed endpoints and checks the role is refused on every `/v2/dev` one.

## Desk enroller (`/device/{id}/enroll/*`)

For the box in [enroller.md](enroller.md): `unlock`, `flat`, `card` (`app/api/routes/enroll.py`).
Each call needs the device secret **and** the operator's PIN, from a device of type
`enroller` with a building. Five wrong PINs lock it for 15 minutes (kept in the database, so
unplugging doesn't help). It can add a card to a flat of its building, or move one there
after a confirmation; blocked cards and other buildings' cards are refused. Changes are in
the change log under the device's ID. A developer sets the PIN at `/staff/dev` (stored
scrypt-hashed in `enroller_pins`, migration `c1d8e4f7a260`).

## Going live (later, needs your go-ahead)

1. Apply the Supabase migrations to Gori (`site` schema, the `public` lockdown that stops
   new Alembic tables from getting API grants by default, and the `access` role).
2. Run `alembic upgrade head` against Gori yourself (adds `dev_audit_log`). The Render start
   command only starts uvicorn, it doesn't migrate, and every console change fails until the
   table exists.
3. Set `SUPABASE_URL` (and `SUPABASE_JWT_SECRET` if Gori still uses HS256 keys) on the
   Render service, then deploy. `requirements.txt` gained PyJWT; nothing else changes for the
   ESP32 endpoints (pinned by the contract tests).
4. Set `ACCESS_API_URL` on the website's Render service.
5. Create the accounts: yours with role `dev`, the access manager's with role `access`
   (`apps/web/scripts/create-staff.mjs`).
