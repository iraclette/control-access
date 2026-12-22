"use client";

import { useMemo, useState } from "react";
import Link from "next/link";
import { useRouter } from "next/navigation";
import { useI18n } from "@/i18n/client";
import { fmt, formatArea, formatUsd, pick } from "@/i18n/format";
import StatusBadge from "@/components/StatusBadge";
import type { BuildingView, FlatStatus, Hotspot } from "@/lib/site";

export type ExplorerFlat = {
  id: string;
  number: string;
  floor: number;
  rooms: number;
  area_m2: number;
  status: FlatStatus;
  rate: number | null;
  price: number | null;
};

type Props = {
  views: BuildingView[];
  hotspots: Hotspot[];
  flats: ExplorerFlat[];
  // Flat page: start with this flat selected and its view (or its floor plan) open.
  highlightFlatId?: string;
};

type Point = [number, number];
type FloorBand = {
  floor: number;
  points: Point[];
  status: FlatStatus;
  available: number;
  total: number;
};

// A building image with SVG shapes on top. Shapes are stored normalised (0..1), so the
// overlay uses a 0..1 viewBox stretched over the image: it stays aligned at any size.
//
// Two modes:
// - The building has floor plans: the facade shows one band per floor; picking a floor
//   opens that floor's plan, where each flat is a shape. Bands are derived from the
//   flats' facade regions (bounding box per floor), so staff only trace flats.
// - No floor plans: each flat is a shape on the facade directly.
//
// Every shape is a real link or button: Tab/Enter work, screen readers read its label,
// and on touch screens the first tap previews and the second opens.
// Centre of area, so the number of an L-shaped flat sits inside it, clear of the corner.
function centroid(points: [number, number][]): [number, number] {
  let area = 0;
  let x = 0;
  let y = 0;
  points.forEach(([x0, y0], i) => {
    const [x1, y1] = points[(i + 1) % points.length];
    const cross = x0 * y1 - x1 * y0;
    area += cross;
    x += (x0 + x1) * cross;
    y += (y0 + y1) * cross;
  });
  // A flat line has no area: fall back to its first point.
  return area === 0 ? points[0] : [x / (3 * area), y / (3 * area)];
}

export default function BuildingExplorer({
  views,
  hotspots,
  flats,
  highlightFlatId,
}: Props) {
  const { lang, dict } = useI18n();
  const router = useRouter();
  const flatById = useMemo(() => new Map(flats.map((f) => [f.id, f])), [flats]);

  const facades = views.filter((v) => v.kind !== "floor_plan");
  const plans = useMemo(() => {
    const m = new Map<number, BuildingView>();
    for (const v of views)
      if (v.kind === "floor_plan" && v.floor != null && !m.has(v.floor))
        m.set(v.floor, v);
    return m;
  }, [views]);
  const planFloors = [...plans.keys()].sort((a, b) => a - b);
  const floorMode = planFloors.length > 0;

  const highlighted = highlightFlatId
    ? flatById.get(highlightFlatId)
    : undefined;
  const [floor, setFloor] = useState<number | null>(
    floorMode && highlighted && plans.has(highlighted.floor)
      ? highlighted.floor
      : null,
  );
  const initialFacade =
    (highlightFlatId &&
      hotspots.find(
        (h) =>
          h.flat_id === highlightFlatId &&
          facades.some((v) => v.id === h.view_id),
      )?.view_id) ||
    facades[0]?.id ||
    views[0]?.id;
  const [facadeId, setFacadeId] = useState(initialFacade);
  const [activeId, setActiveId] = useState<string | null>(
    highlightFlatId ?? null,
  );
  const [hoverId, setHoverId] = useState<string | null>(null);
  const [activeFloor, setActiveFloor] = useState<number | null>(null);
  const [hoverFloor, setHoverFloor] = useState<number | null>(null);
  const [showAll, setShowAll] = useState(false);

  const facade = views.find((v) => v.id === facadeId);
  const view = floor != null ? plans.get(floor) : facade;

  const floorStats = useMemo(() => {
    const m = new Map<
      number,
      {
        available: number;
        reserved: number;
        total: number;
        minArea: number;
        maxArea: number;
        minPrice: number | null;
      }
    >();
    for (const f of flats) {
      const s = m.get(f.floor) ?? {
        available: 0,
        reserved: 0,
        total: 0,
        minArea: Infinity,
        maxArea: 0,
        minPrice: null,
      };
      s.total++;
      if (f.status === "available") s.available++;
      if (f.status === "reserved") s.reserved++;
      s.minArea = Math.min(s.minArea, f.area_m2);
      s.maxArea = Math.max(s.maxArea, f.area_m2);
      if (f.status !== "sold" && f.price != null)
        s.minPrice =
          s.minPrice == null ? f.price : Math.min(s.minPrice, f.price);
      m.set(f.floor, s);
    }
    return m;
  }, [flats]);

  if (!view) return null;

  const onPlan = floor != null;
  const flatShapes =
    floorMode && !onPlan
      ? []
      : hotspots.filter(
          (h) => h.view_id === view.id && flatById.has(h.flat_id),
        );
  const bands: FloorBand[] = floorMode && !onPlan ? floorBands(view.id) : [];
  const shownFlat = flatById.get(hoverId ?? activeId ?? "") ?? null;
  const shownFloor = floorMode && !onPlan ? (hoverFloor ?? activeFloor) : null;

  function floorBands(viewId: string): FloorBand[] {
    const byFloor = new Map<number, Point[]>();
    for (const h of hotspots) {
      const flat = h.view_id === viewId ? flatById.get(h.flat_id) : undefined;
      if (!flat || !plans.has(flat.floor)) continue;
      byFloor.set(flat.floor, [
        ...(byFloor.get(flat.floor) ?? []),
        ...h.points,
      ]);
    }
    return [...byFloor.entries()].map(([fl, pts]) => {
      const xs = pts.map((p) => p[0]);
      const ys = pts.map((p) => p[1]);
      const [x0, x1, y0, y1] = [
        Math.min(...xs),
        Math.max(...xs),
        Math.min(...ys),
        Math.max(...ys),
      ];
      const s = floorStats.get(fl);
      const status: FlatStatus =
        s && s.available > 0
          ? "available"
          : s && s.reserved > 0
            ? "reserved"
            : "sold";
      return {
        floor: fl,
        points: [
          [x0, y0],
          [x1, y0],
          [x1, y1],
          [x0, y1],
        ],
        status,
        available: s?.available ?? 0,
        total: s?.total ?? 0,
      };
    });
  }

  function flatLabel(flat: ExplorerFlat) {
    return fmt(dict.flat.hotspotLabel, {
      n: flat.number,
      floor: flat.floor,
      rooms: flat.rooms,
      area: formatArea(flat.area_m2, lang),
      status: dict.flat.status[flat.status],
    });
  }

  function floorLabel(fl: number) {
    const s = floorStats.get(fl);
    return fmt(dict.project.floorHotspotLabel, {
      floor: fl,
      n: s?.available ?? 0,
      total: s?.total ?? 0,
    });
  }

  function openFloor(fl: number) {
    setFloor(fl);
    setActiveFloor(fl);
    setHoverFloor(null);
    setActiveId(null);
    setHoverId(null);
  }

  function onFlatClick(event: React.MouseEvent, flatId: string) {
    // Touch has no hover: the first tap selects, a second tap on the same flat opens it.
    const isTouch = (event.nativeEvent as PointerEvent).pointerType === "touch";
    event.preventDefault();
    if (isTouch && activeId !== flatId) {
      setActiveId(flatId);
      return;
    }
    router.push(`/flats/${flatId}`);
  }

  function onFloorClick(event: React.MouseEvent, fl: number) {
    const isTouch = (event.nativeEvent as PointerEvent).pointerType === "touch";
    event.preventDefault();
    if (isTouch && activeFloor !== fl) {
      setActiveFloor(fl);
      return;
    }
    openFloor(fl);
  }

  const idx = floor != null ? planFloors.indexOf(floor) : -1;
  const below = idx > 0 ? planFloors[idx - 1] : null;
  const above =
    idx >= 0 && idx < planFloors.length - 1 ? planFloors[idx + 1] : null;
  const chip = "rounded-md px-3 py-1.5 text-sm";

  return (
    <div className="grid gap-4 lg:grid-cols-[1fr_18rem]">
      <div className="min-w-0">
        <div className="mb-3 flex flex-wrap items-center gap-2">
          {onPlan ? (
            <>
              <button
                type="button"
                onClick={() => setFloor(null)}
                className={`${chip} border border-line bg-surface hover:bg-surface-2`}
              >
                ← {dict.project.backToBuilding}
              </button>
              <div
                className="flex items-center gap-1 rounded-lg bg-surface-2 p-1"
                aria-label={dict.project.floorPicker}
              >
                <button
                  type="button"
                  disabled={below == null}
                  onClick={() => below != null && openFloor(below)}
                  aria-label={dict.project.floorBelow}
                  className={`${chip} text-muted hover:text-fg disabled:opacity-40`}
                >
                  ↓
                </button>
                <span className="px-2 text-sm font-medium">
                  {fmt(dict.project.floorN, { floor: floor! })}
                </span>
                <button
                  type="button"
                  disabled={above == null}
                  onClick={() => above != null && openFloor(above)}
                  aria-label={dict.project.floorAbove}
                  className={`${chip} text-muted hover:text-fg disabled:opacity-40`}
                >
                  ↑
                </button>
              </div>
            </>
          ) : (
            facades.length > 1 && (
              <div
                role="tablist"
                aria-label={dict.project.views}
                className="flex gap-1 rounded-lg bg-surface-2 p-1"
              >
                {facades.map((v) => (
                  <button
                    key={v.id}
                    role="tab"
                    type="button"
                    aria-selected={v.id === view.id}
                    onClick={() => setFacadeId(v.id)}
                    className={`${chip} ${v.id === view.id ? "bg-surface text-fg shadow-sm" : "text-muted hover:text-fg"}`}
                  >
                    {pick(v.label, lang) || v.kind}
                  </button>
                ))}
              </div>
            )
          )}
          <label className="ml-auto flex items-center gap-2 text-sm text-muted">
            <input
              type="checkbox"
              checked={showAll}
              onChange={(e) => setShowAll(e.target.checked)}
              className="accent-[var(--accent)]"
            />
            {dict.project.showAvailability}
          </label>
        </div>

        {/* Floor plans are very wide: on phones they keep a readable size and scroll sideways. */}
        <div
          className={onPlan ? "-mx-4 overflow-x-auto px-4 sm:mx-0 sm:px-0" : ""}
        >
          <div
            className={`relative overflow-hidden rounded-xl border border-line ${onPlan ? "min-w-[44rem] bg-white" : "bg-surface-2"} ${showAll ? "overlay-all" : ""}`}
            style={{
              aspectRatio: `${view.image_width} / ${view.image_height}`,
            }}
          >
            {/* eslint-disable-next-line @next/next/no-img-element -- plain img: the overlay must match its box exactly */}
            <img
              src={view.image_path}
              alt={
                onPlan ? fmt(dict.project.floorPlanAlt, { floor: floor! }) : ""
              }
              className="absolute inset-0 h-full w-full"
              draggable={false}
            />
            <svg
              viewBox="0 0 1 1"
              preserveAspectRatio="none"
              className="absolute inset-0 h-full w-full"
              onMouseLeave={() => {
                setHoverId(null);
                setHoverFloor(null);
              }}
            >
              <defs>
                <pattern
                  id="sold-hatch"
                  width="0.012"
                  height="0.012"
                  patternUnits="userSpaceOnUse"
                  patternTransform="rotate(45)"
                >
                  <rect
                    width="0.012"
                    height="0.012"
                    fill="color-mix(in srgb, var(--sold) 30%, transparent)"
                  />
                  <line
                    x1="0"
                    y1="0"
                    x2="0"
                    y2="0.012"
                    stroke="var(--sold)"
                    strokeWidth="0.004"
                  />
                </pattern>
              </defs>
              {bands.map((b) => (
                <a
                  key={b.floor}
                  href={`#floor-${b.floor}`}
                  role="button"
                  className="hotspot"
                  data-status={b.status}
                  data-active={b.floor === activeFloor}
                  aria-label={floorLabel(b.floor)}
                  onMouseEnter={() => setHoverFloor(b.floor)}
                  onFocus={() => setActiveFloor(b.floor)}
                  onClick={(e) => onFloorClick(e, b.floor)}
                >
                  <title>{floorLabel(b.floor)}</title>
                  <polygon
                    points={b.points.map(([x, y]) => `${x},${y}`).join(" ")}
                  />
                </a>
              ))}
              {flatShapes.map((h) => {
                const flat = flatById.get(h.flat_id)!;
                return (
                  <a
                    key={h.id}
                    href={`/flats/${flat.id}`}
                    className="hotspot"
                    data-status={flat.status}
                    data-active={flat.id === activeId}
                    aria-label={flatLabel(flat)}
                    onMouseEnter={() => setHoverId(flat.id)}
                    onFocus={() => setActiveId(flat.id)}
                    onClick={(e) => onFlatClick(e, flat.id)}
                  >
                    <title>{flatLabel(flat)}</title>
                    <polygon
                      points={h.points.map(([x, y]) => `${x},${y}`).join(" ")}
                    />
                  </a>
                );
              })}
            </svg>
            {onPlan &&
              flatShapes.map((h) => {
                const flat = flatById.get(h.flat_id)!;
                const [cx, cy] = centroid(h.points);
                return (
                  <span
                    key={`n-${h.id}`}
                    aria-hidden
                    data-status={flat.status}
                    className="plan-number pointer-events-none absolute -translate-x-1/2 -translate-y-1/2 rounded-full px-1.5 text-xs font-semibold tabular-nums"
                    style={{ left: `${cx * 100}%`, top: `${cy * 100}%` }}
                  >
                    {flat.number}
                  </span>
                );
              })}
          </div>
        </div>

        {floorMode && !onPlan && (
          <div
            className="mt-3 flex flex-wrap items-center gap-1.5"
            aria-label={dict.project.floorPicker}
          >
            <span className="mr-1 text-sm text-muted">
              {dict.project.floorPicker}:
            </span>
            {[...planFloors].reverse().map((fl) => (
              <button
                key={fl}
                type="button"
                onClick={() => openFloor(fl)}
                onMouseEnter={() => setHoverFloor(fl)}
                onMouseLeave={() => setHoverFloor(null)}
                aria-label={floorLabel(fl)}
                className="min-w-9 rounded-md border border-line bg-surface px-2.5 py-1 text-sm hover:border-brand hover:text-brand"
              >
                {fl}
              </button>
            ))}
          </div>
        )}
        <p className="mt-2 text-sm text-muted">
          {floorMode
            ? onPlan
              ? dict.project.floorPlanHint
              : dict.project.exploreFloorsHint
            : dict.project.exploreHint}
        </p>
      </div>

      <aside
        aria-live="polite"
        className="self-start rounded-xl border border-line bg-surface p-4 lg:sticky lg:top-20"
      >
        {shownFlat ? (
          <div className="space-y-3">
            <div className="flex items-start justify-between gap-2">
              <h3 className="text-lg font-semibold">
                {fmt(dict.flat.title, { n: shownFlat.number })}
              </h3>
              <StatusBadge status={shownFlat.status} />
            </div>
            <dl className="grid grid-cols-2 gap-x-3 gap-y-2 text-sm">
              <dt className="text-muted">{dict.flat.floor}</dt>
              <dd>{shownFlat.floor}</dd>
              <dt className="text-muted">{dict.flat.rooms}</dt>
              <dd>{shownFlat.rooms}</dd>
              <dt className="text-muted">{dict.flat.area}</dt>
              <dd>{formatArea(shownFlat.area_m2, lang)}</dd>
              {shownFlat.rate != null && shownFlat.status !== "sold" && (
                <>
                  <dt className="text-muted">{dict.flat.pricePerM2}</dt>
                  <dd>{formatUsd(shownFlat.rate, lang)}</dd>
                </>
              )}
            </dl>
            {shownFlat.price != null && shownFlat.status !== "sold" && (
              <p className="text-xl font-semibold text-brand">
                {fmt(dict.flat.approxTotal, {
                  price: formatUsd(shownFlat.price, lang),
                })}
              </p>
            )}
            <Link
              href={`/flats/${shownFlat.id}`}
              className="inline-flex w-full items-center justify-center rounded-lg bg-brand px-4 py-2 text-sm font-medium text-brand-fg hover:opacity-90"
            >
              {dict.flat.open}
            </Link>
          </div>
        ) : shownFloor != null ? (
          <FloorSummary
            floor={shownFloor}
            stats={floorStats.get(shownFloor)}
            onOpen={() => openFloor(shownFloor)}
          />
        ) : (
          <p className="text-sm text-muted">
            {floorMode
              ? onPlan
                ? dict.project.floorPlanHint
                : dict.project.exploreFloorsHint
              : dict.project.exploreHint}
          </p>
        )}
        <ul className="mt-4 flex flex-wrap gap-3 border-t border-line pt-3 text-xs text-muted">
          {(["available", "reserved", "sold"] as const).map((s) => (
            <li key={s} className="flex items-center gap-1.5">
              <span
                className={`inline-block h-3 w-3 rounded-sm ${s === "available" ? "bg-available" : s === "reserved" ? "bg-reserved" : "bg-sold"}`}
              />
              {dict.flat.status[s]}
            </li>
          ))}
        </ul>
      </aside>
    </div>
  );
}

function FloorSummary({
  floor,
  stats,
  onOpen,
}: {
  floor: number;
  stats?: {
    available: number;
    total: number;
    minArea: number;
    maxArea: number;
    minPrice: number | null;
  };
  onOpen: () => void;
}) {
  const { lang, dict } = useI18n();
  return (
    <div className="space-y-3">
      <h3 className="text-lg font-semibold">
        {fmt(dict.project.floorN, { floor })}
      </h3>
      {stats && (
        <dl className="grid grid-cols-2 gap-x-3 gap-y-2 text-sm">
          <dt className="text-muted">{dict.project.floorAvailable}</dt>
          <dd>
            {fmt(dict.project.floorAvailableValue, {
              n: stats.available,
              total: stats.total,
            })}
          </dd>
          <dt className="text-muted">{dict.flat.area}</dt>
          <dd>
            {stats.minArea === stats.maxArea
              ? formatArea(stats.minArea, lang)
              : `${formatArea(stats.minArea, lang)} – ${formatArea(stats.maxArea, lang)}`}
          </dd>
        </dl>
      )}
      {stats?.minPrice != null && (
        <p className="text-xl font-semibold text-brand">
          {fmt(dict.project.floorFrom, {
            price: formatUsd(stats.minPrice, lang),
          })}
        </p>
      )}
      <button
        type="button"
        onClick={onOpen}
        className="inline-flex w-full items-center justify-center rounded-lg bg-brand px-4 py-2 text-sm font-medium text-brand-fg hover:opacity-90"
      >
        {dict.project.openFloorPlan}
      </button>
    </div>
  );
}
