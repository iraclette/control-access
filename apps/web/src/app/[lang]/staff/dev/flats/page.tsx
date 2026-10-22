"use client";

import { useState } from "react";
import Link from "next/link";
import { useRouter } from "next/navigation";
import DevFrame, { ErrorNote, ui, useAction, useDev, type Building, type DevApi, type Flat } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";

export default function DevFlatsPage() {
  const { dict } = useI18n();
  return <DevFrame title={dict.staff.dev.tabs.flats}>{({ api }) => <Flats api={api} />}</DevFrame>;
}

function Flats({ api }: { api: DevApi }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const router = useRouter();
  const buildings = useDev<Building[]>(api, "buildings");
  const [buildingFilter, setBuildingFilter] = useState("");
  const flats = useDev<Flat[]>(api, buildingFilter ? `flats?building_id=${buildingFilter}` : "flats");
  const [query, setQuery] = useState("");
  const [error, setError] = useState("");
  const [label, setLabel] = useState("");
  const [newBuilding, setNewBuilding] = useState("");
  const { busy, run } = useAction(setError);

  async function add(event: React.FormEvent) {
    event.preventDefault();
    let created: Flat | null = null;
    const ok = await run(async () => {
      created = await api<Flat>("flats", { method: "POST", json: { label: label.trim(), building_id: newBuilding ? Number(newBuilding) : null } });
    });
    if (ok && created) router.push(`/staff/dev/flats/${(created as Flat).id}`);
  }

  const q = query.trim().toLowerCase();
  const shown = (flats.data ?? []).filter((f) => !q || f.label.toLowerCase().includes(q) || (f.name ?? "").toLowerCase().includes(q));

  return (
    <div className="space-y-6">
      <ErrorNote message={flats.error || error} />
      <div className="flex flex-wrap gap-3">
        <input type="search" value={query} onChange={(e) => setQuery(e.target.value)} placeholder={t.search} aria-label={t.search} className={`${ui.input} min-w-0 flex-1`} />
        <select value={buildingFilter} onChange={(e) => setBuildingFilter(e.target.value)} aria-label={t.building} className={ui.input}>
          <option value="">{t.allBuildings}</option>
          {(buildings.data ?? []).map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}
        </select>
      </div>

      <section className={ui.card}>
        {!flats.data ? (
          <p className="p-4 text-muted">{dict.staff.common.loading}</p>
        ) : (
          <div className="overflow-x-auto">
            <table className="w-full text-sm">
              <thead>
                <tr>
                  <th className={ui.th}>{t.flatNumber}</th>
                  <th className={ui.th}>{t.resident}</th>
                  <th className={ui.th}>{t.building}</th>
                  <th className={ui.th}>{t.pin}</th>
                  <th className={ui.th}>{t.tagCount}</th>
                  <th className={ui.th}>{t.access}</th>
                </tr>
              </thead>
              <tbody>
                {shown.map((f) => (
                  <tr key={f.id} className="border-t border-line hover:bg-surface-2">
                    <td className={ui.td}>
                      <Link href={`/staff/dev/flats/${f.id}`} className="font-medium text-accent underline-offset-2 hover:underline">№{f.label}</Link>
                    </td>
                    <td className={ui.td}>{f.name ?? "—"}</td>
                    <td className={ui.td}>{f.building_name ?? "—"}</td>
                    <td className={`${ui.td} ${f.has_pin ? "" : "text-muted"}`}>{f.has_pin ? t.pinSet : t.noPin}</td>
                    <td className={ui.td}>{f.tags}</td>
                    <td className={`${ui.td} ${f.access_enabled ? "" : "font-medium text-red-600"}`}>{f.access_enabled ? t.accessOn : t.accessOff}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        )}
      </section>

      <form onSubmit={add} className={`${ui.card} flex flex-wrap items-end gap-3 p-4`}>
        <h2 className="w-full font-medium">{t.addFlat}</h2>
        <label className="space-y-1 text-sm">
          <span>{t.flatNumber}</span>
          <input value={label} onChange={(e) => setLabel(e.target.value)} required maxLength={64} className={`${ui.input} block w-32`} />
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.building}</span>
          <select value={newBuilding} onChange={(e) => setNewBuilding(e.target.value)} className={`${ui.input} block`}>
            <option value="">{t.noBuilding}</option>
            {(buildings.data ?? []).map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}
          </select>
        </label>
        <button type="submit" disabled={busy} className={ui.primary}>{t.addFlat}</button>
      </form>
    </div>
  );
}
