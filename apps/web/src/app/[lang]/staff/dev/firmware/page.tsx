"use client";

import { useState } from "react";
import DevFrame, { DEVICE_TYPES, ErrorNote, ui, useAction, useDev, useWhen, type DevApi, type Device, type Release } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";
import { fmt } from "@/i18n/format";

export default function DevFirmwarePage() {
  const { dict } = useI18n();
  return <DevFrame title={dict.staff.dev.tabs.firmware}>{({ api }) => <Firmware api={api} />}</DevFrame>;
}

function Firmware({ api }: { api: DevApi }) {
  const { lang, dict } = useI18n();
  const t = dict.staff.dev;
  const when = useWhen();
  const releases = useDev<Release[]>(api, "firmware");
  const devices = useDev<Device[]>(api, "devices");
  const [error, setError] = useState("");
  const [confirming, setConfirming] = useState<Release | null>(null);

  const countOfType = (type: string) => (devices.data ?? []).filter((d) => d.device_type === type && d.enabled).length;

  return (
    <div className="space-y-6">
      <ErrorNote message={releases.error || error} />
      {confirming && (
        <ActivateDialog
          release={confirming}
          devices={countOfType(confirming.device_type)}
          api={api}
          onClose={() => setConfirming(null)}
          onDone={() => {
            setConfirming(null);
            releases.reload();
            devices.reload();
          }}
          onError={setError}
        />
      )}

      <section className={ui.card}>
        <h2 className={ui.cardTitle}>{t.firmwareTitle}</h2>
        {!releases.data ? (
          <p className="p-4 text-muted">{dict.staff.common.loading}</p>
        ) : (
          <div className="overflow-x-auto">
            <table className="w-full text-sm">
              <thead>
                <tr>
                  <th className={ui.th}>{t.type}</th>
                  <th className={ui.th}>{t.version}</th>
                  <th className={ui.th}>{t.size}</th>
                  <th className={ui.th}>{t.running}</th>
                  <th className={ui.th}>{t.uploaded}</th>
                  <th className={`${ui.th} relative`}><span className="sr-only">{t.activate}</span></th>
                </tr>
              </thead>
              <tbody>
                {releases.data.map((r) => (
                  <tr key={r.id} className="border-t border-line">
                    <td className={ui.td}>{r.device_type}</td>
                    <td className={ui.td}>
                      <span className="font-mono text-xs" title={r.sha256}>{r.version}</span>
                      {r.active && <span className="ml-2 rounded bg-available px-1.5 py-0.5 text-[10px] text-white">{t.active}</span>}
                    </td>
                    <td className={ui.td}>{r.size_bytes != null ? `${Math.round(r.size_bytes / 1024).toLocaleString(lang)} KB` : "—"}</td>
                    <td className={ui.td}>{r.devices_running}</td>
                    <td className={`${ui.td} text-xs text-muted`}>{when(r.created_at)}</td>
                    <td className={`${ui.td} text-right`}>
                      {!r.active && (
                        <button onClick={() => setConfirming(r)} aria-label={`${t.activate} ${r.device_type} ${r.version}`} className={ui.button}>
                          {t.activate}
                        </button>
                      )}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        )}
      </section>

      <Upload api={api} onDone={releases.reload} onError={setError} />
    </div>
  );
}

// Activating starts an OTA update on every controller of that type, so it takes typing
// the version (the backend checks it too).
function ActivateDialog({ release, devices, api, onClose, onDone, onError }: { release: Release; devices: number; api: DevApi; onClose: () => void; onDone: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const [typed, setTyped] = useState("");
  const { busy, run } = useAction(onError);

  async function submit(event: React.FormEvent) {
    event.preventDefault();
    if (await run(() => api(`firmware/${release.id}/activate`, { method: "POST", json: { confirm_version: typed.trim() } }))) onDone();
  }

  return (
    <form onSubmit={submit} role="dialog" aria-labelledby="activate-title" className="space-y-3 rounded-xl border-2 border-reserved bg-surface p-4">
      <h2 id="activate-title" className="font-semibold">{fmt(t.activateTitle, { type: release.device_type, version: release.version })}</h2>
      <p className="text-sm">
        {fmt(t.activateWarning, { type: release.device_type })} ({devices})
      </p>
      <label className="block space-y-1 text-sm">
        <span>{fmt(t.typeToConfirm, { version: release.version })}</span>
        <input value={typed} onChange={(e) => setTyped(e.target.value)} autoFocus autoComplete="off" className={`${ui.input} w-48 font-mono`} />
      </label>
      <div className="flex gap-2">
        <button type="submit" disabled={busy || typed.trim() !== release.version} className={ui.primary}>
          {busy ? t.activating : t.activate}
        </button>
        <button type="button" onClick={onClose} className={ui.button}>{t.cancel}</button>
      </div>
    </form>
  );
}

function Upload({ api, onDone, onError }: { api: DevApi; onDone: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const [type, setType] = useState<string>("door");
  const [version, setVersion] = useState("");
  const [file, setFile] = useState<File | null>(null);
  const [inputKey, setInputKey] = useState(0);
  const { busy, run } = useAction(onError);

  async function submit(event: React.FormEvent) {
    event.preventDefault();
    if (!file) return;
    const form = new FormData();
    form.set("device_type", type);
    form.set("version", version.trim());
    form.set("file", file);
    if (await run(() => api("firmware", { method: "POST", form }))) {
      setVersion("");
      setFile(null);
      setInputKey((k) => k + 1);
      onDone();
    }
  }

  return (
    <form onSubmit={submit} className={`${ui.card} space-y-3 p-4`}>
      <h2 className="font-medium">{t.uploadTitle}</h2>
      <div className="grid gap-3 sm:grid-cols-3">
        <label className="space-y-1 text-sm">
          <span>{t.type}</span>
          <select value={type} onChange={(e) => setType(e.target.value)} className={`${ui.input} w-full`}>
            {DEVICE_TYPES.map((x) => <option key={x} value={x}>{x}</option>)}
          </select>
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.version}</span>
          <input value={version} onChange={(e) => setVersion(e.target.value)} required placeholder="1.0.13" className={`${ui.input} w-full font-mono`} />
        </label>
        <label className="space-y-1 text-sm">
          <span>{t.file}</span>
          <input key={inputKey} type="file" accept=".bin,application/octet-stream" required onChange={(e) => setFile(e.target.files?.[0] ?? null)} className="block w-full text-sm" />
        </label>
      </div>
      <p className="text-xs text-muted">{t.uploadHint}</p>
      <button type="submit" disabled={busy || !file} className={ui.primary}>
        {busy ? dict.staff.common.uploading : dict.staff.common.upload}
      </button>
    </form>
  );
}
