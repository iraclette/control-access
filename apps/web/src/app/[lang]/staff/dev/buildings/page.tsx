"use client";

import { useState } from "react";
import DevFrame, { ErrorNote, ui, useAction, useDev, type Building, type DevApi } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";

export default function DevBuildingsPage() {
  const { dict } = useI18n();
  return <DevFrame title={dict.staff.dev.tabs.buildings}>{({ api }) => <Buildings api={api} />}</DevFrame>;
}

function Buildings({ api }: { api: DevApi }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const buildings = useDev<Building[]>(api, "buildings");
  const [error, setError] = useState("");
  const [name, setName] = useState("");
  const { busy, run } = useAction(setError);

  const act = async (action: () => Promise<unknown>) => {
    setError("");
    const ok = await run(action);
    if (ok) await buildings.reload();
    return ok;
  };

  async function add(event: React.FormEvent) {
    event.preventDefault();
    if (await act(() => api("buildings", { method: "POST", json: { name: name.trim() } }))) setName("");
  }

  return (
    <div className="space-y-6">
      <ErrorNote message={buildings.error || error} />
      <section className={ui.card}>
        {!buildings.data ? (
          <p className="p-4 text-muted">{dict.staff.common.loading}</p>
        ) : (
          <ul className="divide-y divide-line">
            {buildings.data.map((b) => (
              <li key={b.id} className="flex flex-wrap items-center justify-between gap-3 px-4 py-3">
                <div>
                  <p className="font-medium">{b.name}</p>
                  <p className="text-sm text-muted">
                    {b.flats} {t.flats.toLowerCase()} · {b.devices} {t.devices.toLowerCase()}
                  </p>
                </div>
                <label className="flex items-center gap-2 text-sm">
                  <input
                    type="checkbox"
                    checked={b.elevator_pin_enabled}
                    disabled={busy}
                    onChange={() => act(() => api(`buildings/${b.id}`, { method: "PATCH", json: { elevator_pin_enabled: !b.elevator_pin_enabled } }))}
                    className="h-4 w-4"
                  />
                  {t.elevatorPin}: {b.elevator_pin_enabled ? t.on : t.off}
                </label>
              </li>
            ))}
          </ul>
        )}
        <p className="border-t border-line px-4 py-2 text-xs text-muted">{t.elevatorPinHint}</p>
      </section>

      <form onSubmit={add} className={`${ui.card} flex flex-wrap items-end gap-3 p-4`}>
        <label className="min-w-0 flex-1 space-y-1 text-sm">
          <span>{t.buildingName}</span>
          <input value={name} onChange={(e) => setName(e.target.value)} required maxLength={100} className={`${ui.input} block w-full`} />
        </label>
        <button type="submit" disabled={busy} className={ui.primary}>{t.addBuilding}</button>
      </form>
    </div>
  );
}
