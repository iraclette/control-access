// Generates the demo content: placeholder facade drawings (public/demo/*.svg) and
// supabase/seed.sql with matching projects, flats and hotspot polygons.
// The project list is the company's real one; every flat and price is fake. Projects with
// `renders` use the architect's real renders (public/projects/<dir>/) instead of drawings,
// with hotspots traced on the real facade; their flats are still placeholders.
//
//   node scripts/gen-demo.mjs        (then `supabase db reset` to load it)
//   node scripts/gen-demo.mjs --prod (writes supabase/prod/gldanula.sql: real data only)
//
// --prod keeps only the projects with real material (Gldanula) and drops everything made
// up: every flat starts "available" (staff set real statuses from the console), no price
// or completion date until the company gives them, no progress updates, no demo text.

import { mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { randomUUID } from "node:crypto";

const PROD = process.argv.includes("--prod");

const here = dirname(fileURLToPath(import.meta.url));
const webRoot = join(here, "..");
const demoDir = join(webRoot, "public", "demo");
const seedFile = PROD
  ? join(webRoot, "..", "..", "supabase", "prod", "gldanula.sql")
  : join(webRoot, "..", "..", "supabase", "seed.sql");

// Deterministic so regenerating doesn't reshuffle statuses between runs.
let seed = 22;
const rand = () => ((seed = (seed * 1103515245 + 12345) % 2147483648) / 2147483648);

let idCounter = 0;
const uuid = () => (PROD ? randomUUID() : `00000000-0000-4000-8000-${(++idCounter).toString(16).padStart(12, "0")}`);

const W = 1600;
const H = 1000;
const round = (n) => Math.round(n * 10000) / 10000;

const projects = [
  {
    slug: "gori-residence-1",
    name: { ka: "გორის რეზიდენცია I", en: "Gori Residence I", ru: "Резиденция Гори I" },
    city: { ka: "გორი", en: "Gori", ru: "Гори" },
    district: { ka: "ცენტრი", en: "Centre", ru: "Центр" },
    status: "completed",
    completion: "2025-06-30",
    rate: 720,
    floors: 10,
    sold: 0.86,
    reserved: 0.05,
    palette: { wall: "#d9d4cb", trim: "#b9b1a4", glass: "#6f8fa6" },
  },
  {
    slug: "gori-residence-2",
    name: { ka: "გორის რეზიდენცია II", en: "Gori Residence II", ru: "Резиденция Гори II" },
    city: { ka: "გორი", en: "Gori", ru: "Гори" },
    district: { ka: "ცენტრი", en: "Centre", ru: "Центр" },
    status: "under_construction",
    completion: "2027-09-30",
    rate: 680,
    floors: 12,
    sold: 0.32,
    reserved: 0.1,
    palette: { wall: "#e4e0d8", trim: "#0e4158", glass: "#7f9fb5" },
  },
  {
    slug: "varketili-residence",
    name: { ka: "ვარკეთილის რეზიდენცია", en: "Varketili Residence", ru: "Резиденция Варкетили" },
    city: { ka: "თბილისი", en: "Tbilisi", ru: "Тбилиси" },
    district: { ka: "ვარკეთილი", en: "Varketili", ru: "Варкетили" },
    status: "under_construction",
    completion: "2027-12-31",
    rate: 890,
    floors: 14,
    sold: 0.28,
    reserved: 0.08,
    palette: { wall: "#cfd6dc", trim: "#5d6f7d", glass: "#6b8ca3" },
  },
  {
    slug: "gldanula-residence",
    name: { ka: "გლდანულას რეზიდენცია", en: "Gldanula Residence", ru: "Резиденция Глданула" },
    city: { ka: "თბილისი", en: "Tbilisi", ru: "Тбилиси" },
    district: { ka: "გლდანულა", en: "Gldanula", ru: "Глданула" },
    status: "under_construction",
    completion: "2028-06-30",
    rate: 760,
    floors: 10, // shops on floor 1, flats on 2–10
    sold: 0.2,
    reserved: 0.07,
    palette: { wall: "#e6ddd0", trim: "#8a6f52", glass: "#7a97ad" },
    renders: gldanulaRenders(),
  },
];

// Four flats per floor: two face the front view, two the side view.
const layouts = [
  { suffix: 1, rooms: 3, area: 88, face: "front", slot: 0 },
  { suffix: 2, rooms: 2, area: 64, face: "front", slot: 1 },
  { suffix: 3, rooms: 1, area: 42, face: "side", slot: 0 },
  { suffix: 4, rooms: 4, area: 112, face: "side", slot: 1 },
];

// Gldanula: real renders (2600x1463, from "რენდერები გლდანი.pdf", Oct 2026) and real floor
// plans ("მეორე კორექტირება გეგმები.pdf", Archicad, Dec 2026, pages 3–11 = floors 2–10).
// Floor 1 is shops; floors 2–10 hold flats 1–144 on both sides of a central corridor.
// The front render is a straight elevation of the plan's SOUTH row (the row with a flat in
// the axis 1–2 bay and the 84.7 m² corner flat): its pilasters are the structural axes
// 1–11 (5.70, 6.60 ×7, 7.50, 2.00 m), one flat per bay. The back row has no render, so
// those flats get no region. Each side comes in two versions: on some floors the first
// three flats are merged into two bigger ones. Flats are numbered back row left→right,
// then front row right→left. Poster renders (Nov–Dec 2026) exist for some sizes only; the
// same-size posters (51.9 a/b/c, 51.7 a/b) are spread over the matching flats as a guess.
// The 82.9 and 50.5 m² posters were an older revision and no longer match any flat.
function gldanulaRenders() {
  const W = 2600;
  const H = 1463;
  // Openings between the front pilasters, one per axis bay (1–2 … 10–11).
  const bays = [[345, 505], [548, 708], [753, 905], [950, 1112], [1155, 1313], [1355, 1522], [1565, 1720], [1763, 1928], [1972, 2137], [2180, 2275]];
  const axis2 = (bays[0][1] + bays[1][0]) / 2;
  const axis3 = (bays[1][1] + bays[2][0]) / 2;
  const merged = axis2 + (3.81 / 6.6) * (axis3 - axis2); // wall between the merged 72.9 and 75.8 m² flats
  const firstFloorSlab = 1142; // slab under floor 2 (top of the shops)
  const floorH = 98;
  const plan = (name) => (name ? `/projects/gldanula/plan-${name}.webp` : null);
  const f = (area, poster, x0, x1) => ({ area, rooms: area >= 70 ? 3 : 2, plan: plan(poster), x0, x1 }); // Georgian room count
  const bay = (i, poster, area) => f(area, poster, bays[i][0], bays[i][1]);
  const back = {
    full: [f(52.1), f(51.8), f(51.1), f(51.9, "51-9-a"), f(51.9, "51-9-b"), f(51.9, "51-9-c"), f(52.3), f(50.2, "50-2")],
    merged: [f(77.1, "77-1"), f(78.2, "78"), f(51.9, "51-9-a"), f(51.9, "51-9-b"), f(51.9, "51-9-c"), f(52.3), f(50.2, "50-2")],
  };
  const tail = [bay(3, "51-7-a", 51.7), bay(4, "51-9-a", 51.9), bay(5, null, 52.3), bay(6, "51-7-b", 51.7), bay(7, "51-7-a", 51.7), f(84.7, "84-7", bays[8][0], bays[9][1])];
  const front = {
    full: [bay(0, null, 46.2), bay(1, "50-8", 50.8), bay(2, null, 51.2), ...tail],
    merged: [f(72.9, null, bays[0][0], merged - 3), f(75.8, null, merged + 3, bays[2][1]), ...tail],
  };
  const layout = { 2: ["merged", "merged"], 3: ["full", "full"], 4: ["full", "full"], 5: ["full", "full"], 6: ["full", "merged"], 7: ["merged", "full"], 8: ["merged", "merged"], 9: ["merged", "merged"], 10: ["full", "merged"] };
  // Floors 9–10 draw the merged front flats a touch differently.
  const areaFix = { 9: [72.7, 75.9], 10: [72.7, 75.9] };
  const floorPlan = [];
  let number = 1;
  for (let floor = 2; floor <= 10; floor++) {
    const [b, fr] = layout[floor];
    const flats = [];
    for (const l of back[b]) flats.push({ ...l, x0: undefined, x1: undefined, number: number++ });
    const row = front[fr].map((l) => ({ ...l }));
    if (fr === "merged" && areaFix[floor]) [row[0].area, row[1].area] = areaFix[floor];
    for (const l of row.reverse()) flats.push({ ...l, number: number++ });
    floorPlan.push({ floor, flats });
  }
  const region = (floor, flat) => {
    const y1 = firstFloorSlab - (floor - 2) * floorH - 4;
    const y0 = firstFloorSlab - (floor - 1) * floorH + 4;
    return [[flat.x0, y0], [flat.x1, y0], [flat.x1, y1], [flat.x0, y1]].map(([x, y]) => [round(x / W), round(y / H)]);
  };
  return {
    cover: "/projects/gldanula/corner-right.webp",
    views: [
      { kind: "front", label: { ka: "წინა ფასადი", en: "Front", ru: "Фасад" }, image: "/projects/gldanula/front.webp", width: W, height: H, hotspots: true },
      { kind: "side", label: { ka: "ხედი მარჯვნიდან", en: "From the right", ru: "Вид справа" }, image: "/projects/gldanula/corner-right.webp", width: W, height: H },
      { kind: "side", label: { ka: "ხედი მარცხნიდან", en: "From the left", ru: "Вид слева" }, image: "/projects/gldanula/corner-left.webp", width: W, height: H },
    ],
    floorPlan,
    region,
    floorPlans: gldanulaFloorPlans(),
  };
}

// One plan image per floor, cropped from the architect's PDF (pages 3–11) at 200 dpi, with
// each flat's outline found from its party walls (scripts/data/gldanula-floor-plans.json:
// floor -> [{ number, area, row, points }]). Rebuilt by the extraction script kept with
// the PDF; the image crop and the points share one frame.
function gldanulaFloorPlans() {
  const regions = JSON.parse(readFileSync(join(here, "data", "gldanula-floor-plans.json"), "utf8"));
  return Object.entries(regions).map(([floor, flats]) => ({
    floor: Number(floor),
    image: `/projects/gldanula/floor-${floor}.webp`,
    width: 2511,
    height: 794,
    flats: Object.fromEntries(flats.map((f) => [String(f.number), f.points])),
  }));
}

const svgHeader = (title) =>
  `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${W} ${H}" width="${W}" height="${H}" role="img" aria-label="${title}">
<defs>
  <linearGradient id="sky" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#cfe3f1"/><stop offset="1" stop-color="#eef4f8"/></linearGradient>
  <linearGradient id="glass" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#ffffff" stop-opacity=".35"/><stop offset="1" stop-color="#ffffff" stop-opacity="0"/></linearGradient>
</defs>
<rect width="${W}" height="${H}" fill="url(#sky)"/>
<rect y="${H - 90}" width="${W}" height="90" fill="#b9c2a5"/>
<rect y="${H - 90}" width="${W}" height="10" fill="#9aa585"/>
`;

const watermark = `<text x="${W - 24}" y="${H - 28}" text-anchor="end" font-family="sans-serif" font-size="22" fill="#000" fill-opacity=".35">DEMO RENDER · Developer22</text>\n`;

const poly = (pts, attrs) => `<polygon points="${pts.map(([x, y]) => `${x.toFixed(1)},${y.toFixed(1)}`).join(" ")}" ${attrs}/>`;

function trees(y) {
  let out = "";
  for (const x of [120, 220, 1380, 1490]) {
    out += `<rect x="${x - 5}" y="${y - 70}" width="10" height="70" fill="#6d5a45"/>`;
    out += `<circle cx="${x}" cy="${y - 95}" r="42" fill="#7d9a6a"/><circle cx="${x - 22}" cy="${y - 75}" r="28" fill="#6f8d5d"/>\n`;
  }
  return out;
}

// Front: a flat elevation. Returns the drawing and each flat's region polygon (pixels).
function frontView(p) {
  const left = 420;
  const right = 1180;
  const ground = H - 90;
  const lobby = 70;
  const fh = Math.min(62, (ground - lobby - 90) / p.floors);
  const top = ground - lobby - p.floors * fh;
  const regions = {};
  let svg = svgHeader(`${p.name.en} front`);
  svg += trees(ground);
  svg += `<rect x="${left - 14}" y="${top - 22}" width="${right - left + 28}" height="22" fill="${p.palette.trim}"/>`;
  svg += `<rect x="${left}" y="${top}" width="${right - left}" height="${ground - top}" fill="${p.palette.wall}"/>`;
  svg += `<rect x="${left}" y="${ground - lobby}" width="${right - left}" height="${lobby}" fill="${p.palette.trim}" fill-opacity=".55"/>`;
  svg += `<rect x="${(left + right) / 2 - 45}" y="${ground - 58}" width="90" height="58" fill="${p.palette.glass}"/>`;
  const half = (right - left) / 2;
  for (let f = 1; f <= p.floors; f++) {
    const y1 = ground - lobby - (f - 1) * fh;
    const y0 = y1 - fh;
    for (const slot of [0, 1]) {
      const x0 = left + slot * half;
      const x1 = x0 + half;
      const pad = 10;
      regions[`${f}:front:${slot}`] = [[x0 + pad, y0 + 4], [x1 - pad, y0 + 4], [x1 - pad, y1 - 4], [x0 + pad, y1 - 4]];
      const winW = (half - 2 * pad - 30) / 3;
      for (let i = 0; i < 3; i++) {
        const wx = x0 + pad + 10 + i * (winW + 5);
        svg += `<rect x="${wx.toFixed(1)}" y="${(y0 + 10).toFixed(1)}" width="${winW.toFixed(1)}" height="${(fh - 20).toFixed(1)}" fill="${p.palette.glass}"/>`;
        svg += `<rect x="${wx.toFixed(1)}" y="${(y0 + 10).toFixed(1)}" width="${winW.toFixed(1)}" height="${(fh - 20).toFixed(1)}" fill="url(#glass)"/>`;
      }
      svg += `<rect x="${(x0 + pad + 6).toFixed(1)}" y="${(y1 - 16).toFixed(1)}" width="${(half - 2 * pad - 12).toFixed(1)}" height="4" fill="${p.palette.trim}"/>`;
    }
    svg += `<rect x="${left}" y="${(y0 - 2).toFixed(1)}" width="${right - left}" height="3" fill="${p.palette.trim}" fill-opacity=".6"/>\n`;
  }
  if (p.status === "under_construction") svg += crane(right + 70, top - 40, ground);
  svg += watermark + "</svg>\n";
  return { svg, regions };
}

// Side: the same building in two-point-ish perspective, so polygons are real quads.
function sideView(p) {
  const nearX = 360;
  const farX = 1240;
  const ground = H - 90;
  const nearH = Math.min(760, 70 + p.floors * 62);
  const farH = nearH * 0.72;
  const nearTop = ground - nearH;
  const farTop = ground - 40 - farH;
  const farBottom = ground - 40;
  const lerp = (a, b, t) => a + (b - a) * t;
  const at = (u, v) => {
    // u: 0 near → 1 far along the wall, v: 0 bottom → 1 top
    const x = lerp(nearX, farX, u);
    const bottom = lerp(ground, farBottom, u);
    const top = lerp(nearTop, farTop, u);
    return [x, lerp(bottom, top, v)];
  };
  const lobbyV = 70 / nearH;
  const floorV = (1 - lobbyV) / p.floors;
  const regions = {};
  let svg = svgHeader(`${p.name.en} side`);
  svg += trees(ground);
  svg += poly([[nearX - 140, nearTop + 30], [nearX, nearTop], [nearX, ground], [nearX - 140, ground - 12]], `fill="${p.palette.trim}" fill-opacity=".7"`);
  svg += poly([at(0, 0), at(1, 0), at(1, 1), at(0, 1)], `fill="${p.palette.wall}"`);
  svg += poly([at(0, 0), at(1, 0), at(1, lobbyV), at(0, lobbyV)], `fill="${p.palette.trim}" fill-opacity=".55"`);
  for (let f = 1; f <= p.floors; f++) {
    const v0 = lobbyV + (f - 1) * floorV;
    const v1 = v0 + floorV;
    for (const slot of [0, 1]) {
      const u0 = slot * 0.5 + 0.02;
      const u1 = slot * 0.5 + 0.48;
      regions[`${f}:side:${slot}`] = [at(u0, v1 - 0.004), at(u1, v1 - 0.004), at(u1, v0 + 0.004), at(u0, v0 + 0.004)];
      for (let i = 0; i < 3; i++) {
        const a = u0 + 0.03 + i * 0.145;
        const b = a + 0.12;
        const quad = [at(a, v1 - floorV * 0.2), at(b, v1 - floorV * 0.2), at(b, v0 + floorV * 0.22), at(a, v0 + floorV * 0.22)];
        svg += poly(quad, `fill="${p.palette.glass}"`) + poly(quad, `fill="url(#glass)"`);
      }
    }
    svg += poly([at(0, v0), at(1, v0), at(1, v0 + 0.003), at(0, v0 + 0.003)], `fill="${p.palette.trim}" fill-opacity=".6"`) + "\n";
  }
  if (p.status === "under_construction") svg += crane(farX + 90, farTop - 60, ground);
  svg += watermark + "</svg>\n";
  return { svg, regions };
}

function crane(x, top, ground) {
  return `<g stroke="#e0a526" stroke-width="6" fill="none"><line x1="${x}" y1="${ground}" x2="${x}" y2="${top}"/><line x1="${x - 220}" y1="${top + 10}" x2="${x + 80}" y2="${top + 10}"/><line x1="${x}" y1="${top - 30}" x2="${x - 220}" y2="${top + 10}"/><line x1="${x - 150}" y1="${top + 10}" x2="${x - 150}" y2="${top + 120}" stroke-width="2"/></g>\n`;
}

const q = (s) => `'${String(s).replace(/'/g, "''")}'`;
const j = (o) => `${q(JSON.stringify(o))}::jsonb`;

const progressTemplates = [
  { months: -14, title: { ka: "მშენებლობა დაიწყო", en: "Construction started", ru: "Начало строительства" }, body: { ka: "დასრულდა საძირკვლის სამუშაოები.", en: "Foundation works are complete.", ru: "Работы по фундаменту завершены." } },
  { months: -7, title: { ka: "კარკასი — ნახევარი", en: "Frame halfway up", ru: "Каркас — половина" }, body: { ka: "აშენებულია სართულების ნახევარი.", en: "Half of the floors are built.", ru: "Построена половина этажей." } },
  { months: -1, title: { ka: "კარკასი დასრულდა", en: "Frame complete", ru: "Каркас завершён" }, body: { ka: "იწყება ფასადისა და შიდა სამუშაოები.", en: "Facade and interior works are starting.", ru: "Начинаются фасадные и внутренние работы." } },
];

const addMonths = (iso, m) => {
  const d = new Date("2026-10-01T00:00:00Z");
  d.setUTCMonth(d.getUTCMonth() + m);
  return d.toISOString().slice(0, 10);
};

const projectSummary = (p) => ({
  ka: `${p.floors}-სართულიანი საცხოვრებელი კორპუსი, ${p.district.ka}.`,
  en: `A ${p.floors}-storey residential building in ${p.district.en}.`,
  ru: `${p.floors}-этажный жилой дом, ${p.district.ru}.`,
});
const projectDescription = {
  ka: "სადემონსტრაციო ტექსტი. ბინები, ფასები და გამოსახულებები შემთხვევითია და ცვლის რეალურ მონაცემებს, სანამ ისინი დაემატება.",
  en: "Demo text. Flats, prices and images are placeholders until the real data is added.",
  ru: "Демонстрационный текст. Квартиры, цены и изображения временные, до добавления реальных данных.",
};

function pushProgress(p, pi, projectId) {
  if (p.status !== "under_construction") return;
  for (const t of progressTemplates) {
    sql.push(
      `insert into site.progress_updates (project_id, happened_on, title, body) values (${q(projectId)}, ${q(addMonths(null, t.months - pi))}, ${j(t.title)}, ${j(t.body)});`,
    );
  }
}

mkdirSync(demoDir, { recursive: true });
mkdirSync(dirname(seedFile), { recursive: true });
const sql = PROD
  ? [
      "-- Generated by `node apps/web/scripts/gen-demo.mjs --prod`. REAL data only: Gldanula's flats,",
      "-- renders, floor plans and regions from the architect's files. Every flat starts available;",
      "-- prices, completion date and statuses are set by staff in the console.",
      "-- Run ONCE against production after the site migrations; refuses to run twice.",
      "begin;",
      "do $$ begin if exists (select 1 from site.projects where slug = 'gldanula-residence') then raise exception 'gldanula-residence already exists'; end if; end $$;",
      "",
    ]
  : [
  "-- Generated by apps/web/scripts/gen-demo.mjs. Real project list, FAKE flats/prices (drawings fake except projects with real renders).",
  "-- Loaded by `supabase db reset` (local only). Never run against production.",
  "",
];

projects.forEach((p, pi) => {
  if (PROD && !p.renders) return;
  const projectId = uuid();
  const buildingId = uuid();
  if (p.renders) return renderedProject(p, pi, projectId, buildingId);
  const front = frontView(p);
  const side = sideView(p);
  writeFileSync(join(demoDir, `${p.slug}-front.svg`), front.svg);
  writeFileSync(join(demoDir, `${p.slug}-side.svg`), side.svg);

  sql.push(
    `insert into site.projects (id, slug, name, city, district, address, summary, description, status, completion_date, price_per_m2_usd, cover_image, sort_order, published) values (${q(projectId)}, ${q(p.slug)}, ${j(p.name)}, ${j(p.city)}, ${j(p.district)}, ${j({})}, ${j(projectSummary(p))}, ${j(projectDescription)}, ${q(p.status)}, ${q(p.completion)}, ${p.rate}, ${q(`/demo/${p.slug}-front.svg`)}, ${pi}, true);`,
    `insert into site.buildings (id, project_id, name, floors) values (${q(buildingId)}, ${q(projectId)}, ${j({ ka: "კორპუსი A", en: "Building A", ru: "Корпус A" })}, ${p.floors});`,
  );

  const frontViewId = uuid();
  const sideViewId = uuid();
  sql.push(
    `insert into site.views (id, building_id, kind, label, image_path, image_width, image_height, sort_order) values (${q(frontViewId)}, ${q(buildingId)}, 'front', ${j({ ka: "წინა ფასადი", en: "Front", ru: "Фасад" })}, ${q(`/demo/${p.slug}-front.svg`)}, ${W}, ${H}, 0);`,
    `insert into site.views (id, building_id, kind, label, image_path, image_width, image_height, sort_order) values (${q(sideViewId)}, ${q(buildingId)}, 'side', ${j({ ka: "გვერდითი ხედი", en: "Side", ru: "Сбоку" })}, ${q(`/demo/${p.slug}-side.svg`)}, ${W}, ${H}, 1);`,
  );

  for (let f = 1; f <= p.floors; f++) {
    for (const l of layouts) {
      const flatId = uuid();
      const r = rand();
      // Lower floors sell first, like they usually do.
      const bias = (f / p.floors) * 0.25;
      const status = r < p.sold - bias + 0.12 ? "sold" : r < p.sold - bias + 0.12 + p.reserved ? "reserved" : "available";
      const area = Math.round((l.area + (rand() - 0.5) * 6) * 10) / 10;
      const premium = f >= p.floors - 1 ? 40 : 0; // top floors a bit dearer
      const number = String((f - 1) * layouts.length + l.suffix);
      sql.push(
        `insert into site.flats (id, building_id, number, floor, rooms, area_m2, price_per_m2_usd, status) values (${q(flatId)}, ${q(buildingId)}, ${q(number)}, ${f}, ${l.rooms}, ${area}, ${premium ? p.rate + premium : "null"}, ${q(status)});`,
      );
      const region = (l.face === "front" ? front : side).regions[`${f}:${l.face}:${l.slot}`];
      const points = region.map(([x, y]) => [round(x / W), round(y / H)]);
      sql.push(
        `insert into site.hotspots (view_id, flat_id, points) values (${q(l.face === "front" ? frontViewId : sideViewId)}, ${q(flatId)}, ${j(points)});`,
      );
    }
  }

  pushProgress(p, pi, projectId);
  sql.push("");
});

// A project with real renders: views from the images; flats with a traced facade region get a hotspot.
function renderedProject(p, pi, projectId, buildingId) {
  const r = p.renders;
  const completion = PROD ? "null" : q(p.completion);
  const rate = PROD ? "null" : p.rate;
  sql.push(
    `insert into site.projects (id, slug, name, city, district, address, summary, description, status, completion_date, price_per_m2_usd, cover_image, sort_order, published) values (${q(projectId)}, ${q(p.slug)}, ${j(p.name)}, ${j(p.city)}, ${j(p.district)}, ${j({})}, ${j(projectSummary(p))}, ${j(PROD ? {} : projectDescription)}, ${q(p.status)}, ${completion}, ${rate}, ${q(r.cover)}, ${pi}, true);`,
    `insert into site.buildings (id, project_id, name, floors) values (${q(buildingId)}, ${q(projectId)}, ${j({ ka: "კორპუსი A", en: "Building A", ru: "Корпус A" })}, ${p.floors});`,
  );
  let hotspotView = null;
  r.views.forEach((v, i) => {
    const id = uuid();
    if (v.hotspots) hotspotView = id;
    sql.push(
      `insert into site.views (id, building_id, kind, label, image_path, image_width, image_height, sort_order) values (${q(id)}, ${q(buildingId)}, ${q(v.kind)}, ${j(v.label)}, ${q(v.image)}, ${v.width}, ${v.height}, ${i});`,
    );
  });
  // Floor plans: one view per floor; flats get their outline on it below.
  const planViews = new Map();
  (r.floorPlans ?? []).forEach((fp, i) => {
    const id = uuid();
    planViews.set(fp.floor, { id, flats: fp.flats });
    const label = { ka: `${fp.floor} სართული`, en: `Floor ${fp.floor}`, ru: `${fp.floor} этаж` };
    sql.push(
      `insert into site.views (id, building_id, kind, label, image_path, image_width, image_height, floor, sort_order) values (${q(id)}, ${q(buildingId)}, 'floor_plan', ${j(label)}, ${q(fp.image)}, ${fp.width}, ${fp.height}, ${fp.floor}, ${100 + i});`,
    );
  });
  // Real flat numbers, floors and sizes from the architect's plans.
  for (const { floor: f, flats } of r.floorPlan) {
    for (const l of flats) {
      const flatId = uuid();
      const x = rand();
      const bias = (f / p.floors) * 0.25;
      const status = PROD ? "available" : x < p.sold - bias + 0.12 ? "sold" : x < p.sold - bias + 0.12 + p.reserved ? "reserved" : "available";
      const premium = !PROD && f >= p.floors - 1 ? 40 : 0;
      sql.push(
        `insert into site.flats (id, building_id, number, floor, rooms, area_m2, price_per_m2_usd, status, plan_image) values (${q(flatId)}, ${q(buildingId)}, ${q(String(l.number))}, ${f}, ${l.rooms}, ${l.area}, ${premium ? p.rate + premium : "null"}, ${q(status)}, ${l.plan ? q(l.plan) : "null"});`,
      );
      if (l.x0 != null) sql.push(`insert into site.hotspots (view_id, flat_id, points) values (${q(hotspotView)}, ${q(flatId)}, ${j(r.region(f, l))});`);
      const plan = planViews.get(f)?.flats[String(l.number)];
      if (plan) sql.push(`insert into site.hotspots (view_id, flat_id, points) values (${q(planViews.get(f).id)}, ${q(flatId)}, ${j(plan)});`);
    }
  }
  if (!PROD) pushProgress(p, pi, projectId);
  sql.push("");
}

if (PROD) sql.push("commit;", "");
writeFileSync(seedFile, sql.join("\n"));
console.log(`wrote ${projects.filter((p) => !p.renders).length * 2} drawings to public/demo and ${seedFile}`);
