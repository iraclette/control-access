# Website (`apps/web`)

The public Developer22 website: projects, flats for sale, and interactive building views
where every flat is a clickable region on the facade. Next.js 16 + Tailwind 4 + Supabase,
same patterns as Shelby (unprefixed URLs, language in a cookie, `[lang]` routes).

## Run it locally

Needs Docker (for the local Supabase stack) and Node 20+.

```sh
# from the repo root: starts Postgres/Auth/Storage locally, applies supabase/migrations
# and loads supabase/seed.sql (demo data)
supabase start

cd apps/web
cp .env.example .env.local     # then fill the keys from `supabase status -o env`
npm install
npm run dev                    # http://localhost:3000
```

- Supabase Studio (browse/edit the local data): http://127.0.0.1:54323
- Reset the local database to migrations + seed: `supabase db reset`

## Demo data

`supabase/seed.sql` and the facade drawings in `apps/web/public/demo/` are generated
together by `apps/web/scripts/gen-demo.mjs`, so every polygon lines up with its drawing.
The project list is the company's real one (2 in Gori, Varketili, Gldanula); every flat
and price is fake. Gldanula uses the architect's real renders (`apps/web/public/projects/gldanula/`)
with flat regions traced on the real front facade (9 floors over shops). Its three flat
types (82.9 m², 50.5 m², 50.8 m², with 3D layouts shown on the flat page) are real; how they
sit on each floor is a guess until the floor plans arrive. The other projects use generated
drawings. Regenerate with `node scripts/gen-demo.mjs`, then
`supabase db reset`. `NEXT_PUBLIC_DEMO=1` shows a "demo data" banner and keeps the site
out of search engines.

## Data model (`site` schema)

`supabase/migrations/20261022000001_site_schema.sql`.

- `projects` → `buildings` → `flats`; `views` (images of a building) and `hotspots`
  (one polygon per flat per view).
- Hotspot points are `[x, y]` pairs normalised to 0..1 of the image, so a re-upload at
  another resolution keeps every polygon in place.
- Prices: the shown price is always `price_per_m2_usd × area_m2`. The rate comes from the
  flat if staff set one, otherwise from the project. Totals are never stored.
- Translatable text is jsonb `{"ka", "en", "ru"}`; missing languages fall back to Georgian,
  then English.

## Security model

- Everything lives in the `site` schema, separate from the access-control tables in
  `public` (which have RLS on and no grants for the API roles).
- Visitors (anon key) can only **read published** projects and what belongs to them.
- Staff write through RLS (`site.is_staff()`, backed by `site.staff`).
- `site.leads` has no grants for browsers at all: the contact form posts to
  `/api/leads`, which validates, rate-limits and inserts with the service role.

## Interactive building views

`src/components/BuildingExplorer.tsx`: the image with an SVG overlay
(`viewBox="0 0 1 1"`, `preserveAspectRatio="none"`) holding one `<a><polygon/></a>` per
flat. Each polygon is a real link with a screen-reader label; keyboard Tab/Enter work; on
touch screens the first tap previews the flat and the second opens it. Sold flats are
hatched so status isn't shown by colour alone.

## Tests and CI

Three layers, all runnable locally and in CI (`.github/workflows/web.yml`):

| What | Where | Run locally |
|---|---|---|
| Unit tests: prices, filters, flat numbering, slugs, formatting, dictionary placeholders | `apps/web/src/lib/__tests__/` (Vitest) | `npm test` |
| Database security: RLS and grants checked as anon / signed-in non-staff / staff | `supabase/tests/` (pgTAP) | `supabase test db` (repo root) |
| Browser tests: public pages, building view, contact form, staff console, region editor, creating projects and flats | `apps/web/e2e/` (Playwright) | `npx playwright test` |

- Browser tests need the local Supabase running (`supabase start`) and reuse a running
  `npm run dev` (or start one). They create their own test accounts with random passwords,
  change demo data and put it back, and refuse to run against anything but a local Supabase.
- CI runs on every pull request touching `apps/web/` or `supabase/`, and on pushes to
  `platform-v2`: lint, typecheck, unit tests, then a fresh local Supabase in the runner
  (migrations + seed), pgTAP, a production build and the browser tests. No secrets are
  used and nothing touches production. On failure the Playwright report is uploaded.
- The firmware workflow (`firmware-release.yml`) is separate and still only runs on `main`.

## Deploying

The site runs as its own Render web service, separate from the access-control backend
(a website deploy never restarts the service the doors and elevators talk to). Its data
lives in the `site` schema of the same Supabase project as access control ("Gori", to be
renamed Developer22), so residents, flats and access can be joined later.

### 1. Database (once, by hand, after review)

```sh
supabase login
supabase link --project-ref fgaolpnfmnlypiipmxmv      # Gori
supabase migration list --linked                      # what prod already has
supabase db push --linked --dry-run                   # should list only the two site migrations
supabase db push --linked
```

- `20261022000001_site_schema.sql`: the `site` schema, RLS, grants, the public `site` bucket.
- `20261022000002_lock_public_schema.sql`: stops Supabase's default privileges from granting
  anon/authenticated on future `public` tables (the backend connects as postgres, unaffected).
- Expose the `site` schema to the API: Dashboard → Project Settings → Data API → Exposed
  schemas → add `site`.
- Real Gldanula data (flats, renders, floor plans, regions; every flat available, no prices):
  `supabase db query --linked -f supabase/prod/gldanula.sql` (refuses to run twice).
  Regenerate with `node apps/web/scripts/gen-demo.mjs --prod`. `supabase/seed.sql` is demo
  data and must never be loaded in production.
- Staff accounts: `node --env-file=.env.production.local scripts/create-staff.mjs …` (see below).
- Auth → URL Configuration: Site URL = the site's address, redirect URL `<site>/**`.

### 2. Render web service

| Setting | Value |
|---|---|
| Repository / branch | `iraclette/control-access`, `platform-v2` (once the website PRs are merged) |
| Root directory | `apps/web` |
| Build command | `npm ci && npm run build` |
| Start command | `npm run start` (Next.js reads Render's `PORT`) |
| Build filters | include `apps/web/**` |
| Plan | Starter |

Environment variables (`NEXT_PUBLIC_*` are baked in at build time: redeploy after changing):

| Name | Value |
|---|---|
| `NODE_VERSION` | `22` |
| `NEXT_PUBLIC_SUPABASE_URL` | `https://fgaolpnfmnlypiipmxmv.supabase.co` |
| `NEXT_PUBLIC_SUPABASE_ANON_KEY` | Gori's publishable key |
| `SUPABASE_SECRET_KEY` | Gori's secret key (server only: contact form) |
| `NEXT_PUBLIC_SITE_URL` | the site's public address |
| `NEXT_PUBLIC_DEMO` | `0` |
| `ACCESS_API_URL` | the access backend's URL (developer console; needs the dev-console backend merged) |

Images that ship with the site (`/projects/...`) are served from `apps/web/public`;
staff uploads go to the `site` storage bucket.

## Floor plans

When a building has `floor_plan` views (each with its `floor`), the building view works
floor by floor: the facade shows one band per floor (the bounding box of that floor's flat
regions on the facade, so staff only trace flats), a floor opens its plan, and each flat on
the plan is a region with its number. Buildings without plans keep picking flats on the
facade. Staff upload a plan under Building images (type "Floor plan" + floor number) and
mark its flats in the region editor, which lists only that floor's flats.

Gldanula's plans (floors 2-10) are simple drawings made by
`node apps/web/scripts/draw-floor-plans.mjs` (walls, doors, a little furniture), not the
architect's sheets: their text and measurements aren't published. Each flat's outline comes from the party walls in the architect's
PDF, so the drawing and the clickable areas share the same data:
`apps/web/scripts/data/gldanula-floor-plans.json`, images `public/projects/gldanula/floor-*.webp`.

## Staff console (`/staff`)

Staff sign in with a Supabase Auth account that has a row in `site.staff`
(role `staff`, `access` for the person who hands out keys, or `dev` for the developer, who
gets everything). What `staff` sees:

- **Overview**: new requests, flats by status per project.
- **Flats & prices**: per flat, tap Available/Reserved/Sold, set an own price per m² (empty =
  project price), hide from the site, edit number/floor/rooms/area, delete. Changes save
  immediately. The project's price per m² is edited at the top. Adding flats:
  - **Add a flat**: one at a time.
  - **Add flats floor by floor**: describe one floor's layout (rooms + area per flat) and a
    floor range; numbering continues in order (1, 2, 3…) or goes by floor (101, 102… 201…).
    Duplicate numbers are refused, and a building grows if flats go above its recorded height.
- **Projects**: create a project (starts unpublished with one building; its web address is
  generated from the name, Georgian and Russian transliterated), names and texts in
  ka/en/ru, status, completion date, price, cover image, published switch, buildings
  (add/rename/floors/delete), construction updates, delete project (removes everything
  under it).
- **Building images**: upload a render or photo per building and view type (front, side,
  floor plan…); images are resized in the browser before upload.
- **Region editor** (`/staff/views/<id>`): pick a flat, click the corners of its window area,
  click the first point (or Enter) to close. Drag points or the whole shape to adjust.
  "Paste last shape" copies the last region onto the selected flat and moves it by the
  measured floor spacing, so stacked floors take a click each.
- **Requests**: contact-form leads with call/email buttons, status, internal note.

Create accounts with the service role key (prints a generated password once):

```sh
cd apps/web
node --env-file=.env.local scripts/create-staff.mjs someone@example.com staff "Their name"
```

The console only decides what to show; RLS is the real gate. Verified locally: staff can
edit flats, read leads and upload images; a signed-in non-staff account changes nothing,
sees no leads and can't upload; nobody (staff included) can change roles through the API.

## Key management (`/staff/access`)

For the access manager (role `access`; also open to `dev`), who isn't technical and mostly
uses a phone. It is the only thing that account sees: every other console page sends it back
here, and it has no rights on the website's data (`site.is_staff()` leaves the role out).

- Find a flat by number or resident.
- Resident's name; access on/off; make a new code (shown once).
- Cards: "Lost" blocks one (can be undone); "Add a card" waits for a card tapped on the
  reader and gives it to the flat.

There is no deleting, renumbering, typing a chosen code, buildings, controllers or firmware:
that stays in the developer console. Data goes through `src/app/api/access/[...path]/route.ts`
to the backend's `/v2/access` API; every change is in the developer's change log.

```sh
node --env-file=.env.local scripts/create-staff.mjs someone@example.com access "Their name"
```

## Developer console (`/staff/dev`)

Only listed for the `dev` role. Everything the old admin panel (`/admin-ui` on the backend)
can do, with personal accounts instead of the shared password, and a change log:

- **Overview**: counts, controllers (type, building, unlock time, enable/disable, firmware and
  whether it will update), registering a controller, forcing a full sync.
- **Flats and keys**: list with search and building filter, add; per flat: number, resident,
  building, access on/off, set or generate a PIN (a generated one is shown once), RFID tags
  (add by hash, disable, delete), delete the flat.
- **Buildings**: add, elevator PINs on/off.
- **Firmware**: releases, upload (never starts an update), activate (type the version to
  confirm: it updates every controller of that type).
- **New tags**: tags tapped on the enroller; assign to a flat (moves an already registered
  tag) or discard.
- **Change log**: who changed what, from `dev_audit_log`.

Pages are in `src/app/[lang]/staff/dev/`, shared pieces in `src/components/staff/dev/DevFrame.tsx`.
Data goes through the server-side relay `src/app/api/dev/[...path]/route.ts` (needs
`ACCESS_API_URL`), which only forwards the `/v2/dev` endpoints with their methods; the backend
checks the role itself. See `docs/backend.md`.
