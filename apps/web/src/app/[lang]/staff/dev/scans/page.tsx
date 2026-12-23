"use client";

import { useState } from "react";
import DevFrame, { ErrorNote, ui, useAction, useDev, useWhen, type DevApi, type Flat, type Scan } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";
import { fmt } from "@/i18n/format";

export default function DevScansPage() {
  const { dict } = useI18n();
  return <DevFrame title={dict.staff.dev.tabs.scans}>{({ api }) => <Scans api={api} />}</DevFrame>;
}

// Tags tapped on the enroller show up here until they're assigned to a flat or discarded.
function Scans({ api }: { api: DevApi }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const scans = useDev<Scan[]>(api, "scans");
  const flats = useDev<Flat[]>(api, "flats");
  const [error, setError] = useState("");

  return (
    <div className="space-y-6">
      <ErrorNote message={scans.error || error} />
      {!scans.data || !flats.data ? (
        <p className="text-muted">{dict.staff.common.loading}</p>
      ) : scans.data.length === 0 ? (
        <p className="text-muted">{t.noScans}</p>
      ) : (
        <ul className="space-y-3">
          {scans.data.map((s) => (
            <ScanRow key={s.id} scan={s} flats={flats.data!} api={api} onDone={scans.reload} onError={setError} />
          ))}
        </ul>
      )}
    </div>
  );
}

function ScanRow({ scan, flats, api, onDone, onError }: { scan: Scan; flats: Flat[]; api: DevApi; onDone: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const when = useWhen();
  const [flatId, setFlatId] = useState("");
  const [label, setLabel] = useState("");
  const { busy, run } = useAction(onError);

  async function assign(event: React.FormEvent) {
    event.preventDefault();
    if (await run(() => api(`scans/${scan.id}/assign`, { method: "POST", json: { flat_id: Number(flatId), label: label.trim() || null } }))) onDone();
  }

  async function discard() {
    if (await run(() => api(`scans/${scan.id}`, { method: "DELETE" }))) onDone();
  }

  return (
    <li className={`${ui.card} space-y-3 p-4`}>
      <div className="flex flex-wrap justify-between gap-2 text-sm">
        <span className="font-medium">{scan.already_assigned_to ? fmt(t.assignedTo, { flat: scan.already_assigned_to }) : t.newTag}</span>
        <span className="text-xs text-muted">
          {t.scanDevice} <span className="font-mono">{scan.device_id ?? "?"}</span> · {when(scan.last_seen_at)}
        </span>
      </div>
      {scan.already_assigned_to && <p className="text-xs text-muted">{t.moveHint}</p>}
      <form onSubmit={assign} className="flex flex-wrap items-end gap-3">
        <label className="space-y-1 text-sm">
          <span>{t.chooseFlat}</span>
          <select value={flatId} onChange={(e) => setFlatId(e.target.value)} required className={`${ui.input} block`}>
            <option value="" disabled>{t.chooseFlat}</option>
            {flats.map((f) => (
              <option key={f.id} value={f.id}>
                №{f.label}{f.name ? ` · ${f.name}` : ""}{f.building_name ? ` · ${f.building_name}` : ""}
              </option>
            ))}
          </select>
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.tagLabel}</span>
          <input value={label} onChange={(e) => setLabel(e.target.value)} maxLength={100} className={`${ui.input} block w-40`} />
        </label>
        <button type="submit" disabled={busy || !flatId} className={ui.primary}>{t.assign}</button>
        <button type="button" onClick={discard} disabled={busy} className={ui.button}>{t.discard}</button>
      </form>
    </li>
  );
}
