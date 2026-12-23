"use client";

import { useState } from "react";
import { RefreshCw } from "lucide-react";
import DevFrame, {
  DEVICE_TYPES,
  ErrorNote,
  ui,
  useAction,
  useDev,
  type Building,
  type DevApi,
  type Device,
  type Overview,
} from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";
import { fmt } from "@/i18n/format";

export default function DevOverviewPage() {
  const { dict } = useI18n();
  return <DevFrame title={dict.staff.dev.tabs.overview}>{({ api }) => <DevOverview api={api} />}</DevFrame>;
}

function DevOverview({ api }: { api: DevApi }) {
  const { lang, dict } = useI18n();
  const t = dict.staff.dev;
  const overview = useDev<Overview>(api, "overview");
  const devices = useDev<Device[]>(api, "devices");
  const buildings = useDev<Building[]>(api, "buildings");
  const [error, setError] = useState("");
  const [notice, setNotice] = useState("");
  const { busy, run } = useAction(setError);
  const reloadAll = () => Promise.all([overview.reload(), devices.reload(), buildings.reload()]);

  async function forceRefresh() {
    setNotice("");
    await run(async () => {
      const { version } = await api<{ version: number }>("sync/refresh", { method: "POST" });
      setNotice(fmt(t.refreshed, { version }));
      await overview.reload();
    });
  }

  const o = overview.data;
  const loadError = overview.error || devices.error;
  return (
    <div className="space-y-6">
      <p className="text-sm text-muted">{t.intro}</p>
      <ErrorNote message={loadError || error} />
      {!o && !loadError && <p className="text-muted">{dict.staff.common.loading}</p>}

      {o && (
        <section aria-label={t.overview} className="grid gap-3 sm:grid-cols-2 lg:grid-cols-4">
          <Stat label={t.flats} value={o.flats} sub={`${o.flats_with_pin} ${t.flatsWithPin} · ${o.flats_disabled} ${t.flatsDisabled}`} />
          <Stat label={t.tags} value={o.tags} sub={`${o.tags_enabled} ${t.tagsEnabled}`} />
          <Stat
            label={t.devices}
            value={Object.values(o.devices).reduce((a, b) => a + b, 0)}
            sub={Object.entries(o.devices).map(([k, v]) => `${v} ${k}`).join(" · ") + (o.devices_disabled ? ` · ${o.devices_disabled} ${t.devicesDisabled}` : "")}
          />
          <Stat label={t.syncVersion} value={o.sync_version} sub={o.sync_updated_at ? fmt(t.changedAt, { date: new Date(o.sync_updated_at).toLocaleString(lang) }) : ""} />
        </section>
      )}

      <section className={`${ui.card} flex flex-wrap items-center justify-between gap-3 p-4`}>
        <div>
          <h2 className="font-medium">{t.forceRefresh}</h2>
          <p className="text-sm text-muted">{notice || t.forceRefreshHint}</p>
        </div>
        <button onClick={forceRefresh} disabled={busy} className={ui.button}>
          <RefreshCw className="h-4 w-4" aria-hidden="true" /> {t.forceRefresh}
        </button>
      </section>

      {devices.data && buildings.data && (
        <section className={ui.card}>
          <h2 className={ui.cardTitle}>{t.devicesTitle}</h2>
          <div className="overflow-x-auto">
            <table className="w-full text-sm">
              <thead>
                <tr>
                  <th className={ui.th}>{t.device}</th>
                  <th className={ui.th}>{t.type}</th>
                  <th className={ui.th}>{t.building}</th>
                  <th className={ui.th}>{t.firmware}</th>
                  <th className={ui.th}>{t.unlock}</th>
                  <th className={`${ui.th} relative`}><span className="sr-only">{t.edit}</span></th>
                </tr>
              </thead>
              <tbody>
                {devices.data.map((d) => (
                  <DeviceRow key={d.device_id} device={d} buildings={buildings.data!} api={api} onChanged={reloadAll} onError={setError} />
                ))}
              </tbody>
            </table>
          </div>
        </section>
      )}

      {buildings.data && <RegisterDevice api={api} buildings={buildings.data} onDone={reloadAll} onError={setError} />}

      <section className={`${ui.card} p-4 text-sm`}>
        <h2 className="mb-2 font-medium">{t.gapsTitle}</h2>
        <ul className="list-disc space-y-1 pl-5 text-muted">
          <li>{t.gapLastSeen}</li>
          <li>{t.gapAccessLog}</li>
        </ul>
      </section>
    </div>
  );
}

function DeviceRow({ device: d, buildings, api, onChanged, onError }: { device: Device; buildings: Building[]; api: DevApi; onChanged: () => void; onError: (m: string) => void }) {
  const { lang, dict } = useI18n();
  const t = dict.staff.dev;
  const [editing, setEditing] = useState(false);
  const [type, setType] = useState(d.device_type ?? "");
  const [building, setBuilding] = useState(d.building_id?.toString() ?? "");
  const [seconds, setSeconds] = useState((d.unlock_ms / 1000).toString());
  const { busy, run } = useAction(onError);

  async function patch(json: Record<string, unknown>) {
    if (await run(() => api(`devices/${encodeURIComponent(d.device_id)}`, { method: "PATCH", json }))) {
      setEditing(false);
      onChanged();
    }
  }

  async function toggleEnabled() {
    if (d.enabled && !confirm(fmt(t.disableDeviceConfirm, { device: d.device_id }))) return;
    await patch({ enabled: !d.enabled });
  }

  async function setPin() {
    const pin = prompt(fmt(t.enrollerPinPrompt, { device: d.device_id }))?.trim();
    if (!pin) return;
    if (!/^\d{4,12}$/.test(pin)) return onError(t.enrollerPinInvalid);
    onError("");
    if (await run(() => api(`devices/${encodeURIComponent(d.device_id)}/enroller-pin`, { method: "PUT", json: { pin } }))) alert(t.enrollerPinSaved);
  }

  if (editing) {
    return (
      <tr className="border-t border-line align-top">
        <td className={`${ui.td} font-mono text-xs`}>{d.device_id}</td>
        <td className={ui.td}>
          <select aria-label={t.type} value={type} onChange={(e) => setType(e.target.value)} className={ui.input}>
            <option value="">{t.none}</option>
            {DEVICE_TYPES.map((x) => <option key={x} value={x}>{x}</option>)}
          </select>
        </td>
        <td className={ui.td}>
          <select aria-label={t.building} value={building} onChange={(e) => setBuilding(e.target.value)} className={ui.input}>
            <option value="">{t.noBuilding}</option>
            {buildings.map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}
          </select>
        </td>
        <td className={ui.td}>{d.fw_current_version ?? "?"}</td>
        <td className={ui.td}>
          <input aria-label={t.unlockSeconds} type="number" min={0.1} max={120} step={0.1} value={seconds} onChange={(e) => setSeconds(e.target.value)} className={`${ui.input} w-24`} />
        </td>
        <td className={`${ui.td} whitespace-nowrap`}>
          <button
            disabled={busy}
            onClick={() => patch({ device_type: type || null, building_id: building ? Number(building) : null, unlock_ms: Math.round(Number(seconds) * 1000) })}
            className={ui.primary}
          >
            {t.save}
          </button>{" "}
          <button onClick={() => setEditing(false)} className={ui.button}>{t.cancel}</button>
        </td>
      </tr>
    );
  }

  return (
    <tr className="border-t border-line">
      <td className={`${ui.td} font-mono text-xs`}>
        {d.device_id}
        {!d.enabled && <span className="ml-2 rounded bg-red-600 px-1.5 py-0.5 font-sans text-[10px] text-white">{t.disabled}</span>}
      </td>
      <td className={ui.td}>{d.device_type ?? "—"}</td>
      <td className={ui.td}>{d.building_name ?? "—"}</td>
      <td className={ui.td}>
        <span className="font-mono text-xs">{d.fw_current_version ?? "?"}</span>{" "}
        <span className={`text-xs ${d.update_pending ? "text-reserved" : "text-muted"}`}>
          {d.update_pending ? fmt(t.updatePending, { version: d.fw_active_version ?? "" }) : d.fw_active_version ? t.upToDate : t.noRelease}
        </span>
      </td>
      <td className={ui.td}>{(d.unlock_ms / 1000).toLocaleString(lang)} s</td>
      <td className={`${ui.td} whitespace-nowrap text-right`}>
        {d.device_type === "enroller" && (
          <><button onClick={setPin} disabled={busy} aria-label={`${t.enrollerPin} ${d.device_id}`} className={ui.button}>{t.enrollerPin}</button>{" "}</>
        )}
        <button onClick={() => setEditing(true)} aria-label={`${t.edit} ${d.device_id}`} className={ui.button}>{t.edit}</button>{" "}
        <button onClick={toggleEnabled} disabled={busy} aria-label={`${d.enabled ? t.disable : t.enable} ${d.device_id}`} className={d.enabled ? ui.danger : ui.button}>
          {d.enabled ? t.disable : t.enable}
        </button>
      </td>
    </tr>
  );
}

function RegisterDevice({ api, buildings, onDone, onError }: { api: DevApi; buildings: Building[]; onDone: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const [id, setId] = useState("");
  const [type, setType] = useState<string>("door");
  const [building, setBuilding] = useState("");
  const [seconds, setSeconds] = useState("5");
  const { busy, run } = useAction(onError);

  async function submit(event: React.FormEvent) {
    event.preventDefault();
    const ok = await run(() =>
      api("devices", {
        method: "POST",
        json: { device_id: id.trim(), device_type: type, building_id: building ? Number(building) : null, unlock_ms: Math.round(Number(seconds) * 1000) },
      }),
    );
    if (ok) {
      setId("");
      onDone();
    }
  }

  return (
    <form onSubmit={submit} className={`${ui.card} space-y-3 p-4`}>
      <h2 className="font-medium">{t.registerDevice}</h2>
      <div className="grid gap-3 sm:grid-cols-4">
        <label className="space-y-1 text-sm">
          <span>{t.deviceId}</span>
          <input value={id} onChange={(e) => setId(e.target.value)} required pattern="[0-9A-Fa-f]{12}" className={`${ui.input} w-full font-mono`} />
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.type}</span>
          <select value={type} onChange={(e) => setType(e.target.value)} className={`${ui.input} w-full`}>
            {DEVICE_TYPES.map((x) => <option key={x} value={x}>{x}</option>)}
          </select>
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.building}</span>
          <select value={building} onChange={(e) => setBuilding(e.target.value)} className={`${ui.input} w-full`}>
            <option value="">{t.noBuilding}</option>
            {buildings.map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}
          </select>
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.unlockSeconds}</span>
          <input type="number" min={0.1} max={120} step={0.1} value={seconds} onChange={(e) => setSeconds(e.target.value)} className={`${ui.input} w-full`} />
        </label>
      </div>
      <p className="text-xs text-muted">{t.deviceIdHint}</p>
      <button type="submit" disabled={busy} className={ui.primary}>{t.register}</button>
    </form>
  );
}

function Stat({ label, value, sub }: { label: string; value: number; sub: string }) {
  return (
    <div className="rounded-xl border border-line bg-surface p-4">
      <p className="text-sm text-muted">{label}</p>
      <p className="text-2xl font-semibold">{value.toLocaleString()}</p>
      {sub && <p className="text-xs text-muted">{sub}</p>}
    </div>
  );
}
