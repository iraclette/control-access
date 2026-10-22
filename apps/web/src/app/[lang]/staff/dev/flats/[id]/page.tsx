"use client";

import { useState } from "react";
import Link from "next/link";
import { useParams, useRouter } from "next/navigation";
import { ArrowLeft } from "lucide-react";
import DevFrame, { ErrorNote, ui, useAction, useDev, useWhen, type Building, type DevApi, type FlatDetail } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";
import { fmt } from "@/i18n/format";

export default function DevFlatPage() {
  const { dict } = useI18n();
  const { id } = useParams<{ id: string }>();
  return <DevFrame title={dict.staff.dev.tabs.flats}>{({ api }) => <FlatEditor api={api} id={id} />}</DevFrame>;
}

function FlatEditor({ api, id }: { api: DevApi; id: string }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const router = useRouter();
  const flat = useDev<FlatDetail>(api, `flats/${id}`);
  const buildings = useDev<Building[]>(api, "buildings");
  const [error, setError] = useState("");
  const { busy, run } = useAction(setError);

  const f = flat.data;
  if (!f) {
    return (
      <div className="space-y-4">
        <BackLink />
        <ErrorNote message={flat.error} />
        {!flat.error && <p className="text-muted">{dict.staff.common.loading}</p>}
      </div>
    );
  }

  const act = async (action: () => Promise<unknown>) => {
    setError("");
    if (await run(action)) await flat.reload();
  };

  async function toggleAccess() {
    if (f!.access_enabled && !confirm(fmt(t.disableAccessConfirm, { flat: f!.label }))) return;
    await act(() => api(`flats/${f!.id}`, { method: "PATCH", json: { access_enabled: !f!.access_enabled } }));
  }

  async function remove() {
    if (!confirm(fmt(t.deleteFlatConfirm, { flat: f!.label }))) return;
    if (await run(() => api(`flats/${f!.id}`, { method: "DELETE" }))) router.push("/staff/dev/flats");
  }

  return (
    <div className="space-y-6">
      <BackLink />
      <div className="flex flex-wrap items-center gap-3">
        <h2 className="text-xl font-semibold">{fmt(t.flatTitle, { flat: f.label })}</h2>
        <span className={`rounded-full border px-2.5 py-0.5 text-xs ${f.access_enabled ? "border-available text-available" : "border-red-600 text-red-600"}`}>
          {f.access_enabled ? t.accessOn : t.accessOff}
        </span>
      </div>
      <ErrorNote message={error} />

      <Details flat={f} buildings={buildings.data ?? []} api={api} onSaved={flat.reload} onError={setError} />

      <section className={`${ui.card} flex flex-wrap items-center justify-between gap-3 p-4`}>
        <div>
          <h3 className="font-medium">{t.access}</h3>
          <p className="text-sm text-muted">{f.access_enabled ? t.accessOn : t.accessOff}</p>
        </div>
        <button onClick={toggleAccess} disabled={busy} className={f.access_enabled ? ui.danger : ui.primary}>
          {f.access_enabled ? t.turnOff : t.turnOn}
        </button>
      </section>

      <PinEditor flat={f} api={api} onSaved={flat.reload} onError={setError} />
      <Tags flat={f} api={api} onChanged={flat.reload} onError={setError} />

      <div className="border-t border-line pt-4">
        <button onClick={remove} disabled={busy} className={ui.danger}>{t.deleteFlat}</button>
      </div>
    </div>
  );
}

function BackLink() {
  const { dict } = useI18n();
  return (
    <Link href="/staff/dev/flats" className="inline-flex items-center gap-1 text-sm text-muted hover:text-fg">
      <ArrowLeft className="h-4 w-4" aria-hidden="true" /> {dict.staff.dev.allFlats}
    </Link>
  );
}

function Details({ flat, buildings, api, onSaved, onError }: { flat: FlatDetail; buildings: Building[]; api: DevApi; onSaved: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const [label, setLabel] = useState(flat.label);
  const [name, setName] = useState(flat.name ?? "");
  const [building, setBuilding] = useState(flat.building_id?.toString() ?? "");
  const [saved, setSaved] = useState(false);
  const { busy, run } = useAction(onError);

  async function save(event: React.FormEvent) {
    event.preventDefault();
    setSaved(false);
    const json = { label: label.trim(), name: name.trim() || null, building_id: building ? Number(building) : null };
    if (await run(() => api(`flats/${flat.id}`, { method: "PATCH", json }))) {
      setSaved(true);
      onSaved();
    }
  }

  return (
    <form onSubmit={save} className={`${ui.card} flex flex-wrap items-end gap-3 p-4`}>
      <label className="space-y-1 text-sm">
        <span>{t.flatNumber}</span>
        <input value={label} onChange={(e) => setLabel(e.target.value)} required maxLength={64} className={`${ui.input} block w-28`} />
      </label>
      <label className="min-w-0 flex-1 space-y-1 text-sm">
        <span>{t.resident}</span>
        <input value={name} onChange={(e) => setName(e.target.value)} maxLength={200} className={`${ui.input} block w-full`} />
      </label>
      <label className="space-y-1 text-sm">
        <span>{t.building}</span>
        <select value={building} onChange={(e) => setBuilding(e.target.value)} className={`${ui.input} block`}>
          <option value="">{t.noBuilding}</option>
          {buildings.map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}
        </select>
      </label>
      <button type="submit" disabled={busy} className={ui.primary}>{busy ? dict.staff.common.saving : t.save}</button>
      {saved && <span role="status" className="text-sm text-available">{dict.staff.common.saved}</span>}
    </form>
  );
}

function PinEditor({ flat, api, onSaved, onError }: { flat: FlatDetail; api: DevApi; onSaved: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const [pin, setPin] = useState("");
  const [generated, setGenerated] = useState("");
  const [notice, setNotice] = useState("");
  const { busy, run } = useAction(onError);

  const replaceOk = () => !flat.has_pin || confirm(t.replacePinConfirm);

  async function setManual(event: React.FormEvent) {
    event.preventDefault();
    if (!replaceOk()) return;
    setGenerated("");
    if (await run(() => api(`flats/${flat.id}/pin`, { method: "PUT", json: { pin } }))) {
      setPin("");
      setNotice(t.pinSaved);
      onSaved();
    }
  }

  async function generate() {
    if (!replaceOk()) return;
    setNotice("");
    await run(async () => {
      const res = await api<{ pin: string }>(`flats/${flat.id}/pin/generate`, { method: "POST" });
      setGenerated(res.pin);
      onSaved();
    });
  }

  return (
    <section className={`${ui.card} space-y-3 p-4`}>
      <div className="flex items-center justify-between gap-3">
        <h3 className="font-medium">{t.pin}</h3>
        <span className={`text-sm ${flat.has_pin ? "" : "text-muted"}`}>{flat.has_pin ? t.pinSet : t.noPin}</span>
      </div>
      {generated && (
        <div role="status" className="rounded-lg border border-available p-3">
          <p className="font-mono text-lg font-semibold">{fmt(t.newPin, { pin: generated })}</p>
          <p className="text-sm text-muted">{t.newPinHint}</p>
        </div>
      )}
      {notice && <p role="status" className="text-sm text-available">{notice}</p>}
      <form onSubmit={setManual} className="flex flex-wrap items-end gap-3">
        <label className="space-y-1 text-sm">
          <span>{t.setPin}</span>
          <input
            value={pin}
            onChange={(e) => setPin(e.target.value.replace(/\D/g, ""))}
            inputMode="numeric"
            autoComplete="off"
            required
            pattern="\d{4,12}"
            maxLength={12}
            className={`${ui.input} block w-40 font-mono`}
          />
        </label>
        <button type="submit" disabled={busy} className={ui.primary}>{t.setPin}</button>
        <button type="button" onClick={generate} disabled={busy} className={ui.button}>{t.generatePin}</button>
      </form>
      <p className="text-xs text-muted">{t.pinHint}</p>
    </section>
  );
}

function Tags({ flat, api, onChanged, onError }: { flat: FlatDetail; api: DevApi; onChanged: () => void; onError: (m: string) => void }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const when = useWhen();
  const [hash, setHash] = useState("");
  const [label, setLabel] = useState("");
  const { busy, run } = useAction(onError);

  const act = async (action: () => Promise<unknown>) => {
    if (await run(action)) onChanged();
  };

  async function add(event: React.FormEvent) {
    event.preventDefault();
    if (await run(() => api(`flats/${flat.id}/tags`, { method: "POST", json: { hash: hash.trim(), label: label.trim() || null } }))) {
      setHash("");
      setLabel("");
      onChanged();
    }
  }

  return (
    <section className={ui.card}>
      <h3 className={ui.cardTitle}>{t.tagsTitle}</h3>
      {flat.tag_list.length === 0 ? (
        <p className="px-4 py-3 text-sm text-muted">{t.noTags}</p>
      ) : (
        <ul className="divide-y divide-line text-sm">
          {flat.tag_list.map((tag) => (
            <li key={tag.id} className="flex flex-wrap items-center justify-between gap-2 px-4 py-2">
              <span>
                <span className="font-mono text-xs">{tag.hash_prefix}…</span> {tag.label && <span className="font-medium">{tag.label}</span>}{" "}
                <span className="text-xs text-muted">{when(tag.created_at)}</span>
                {!tag.enabled && <span className="ml-2 rounded bg-red-600 px-1.5 py-0.5 text-[10px] text-white">{t.disabled}</span>}
              </span>
              <span className="flex gap-2">
                <button
                  onClick={() => act(() => api(`tags/${tag.id}`, { method: "PATCH", json: { enabled: !tag.enabled } }))}
                  disabled={busy}
                  aria-label={`${tag.enabled ? t.disable : t.enable} ${tag.hash_prefix}`}
                  className={ui.button}
                >
                  {tag.enabled ? t.disable : t.enable}
                </button>
                <button
                  onClick={() => confirm(t.deleteTagConfirm) && act(() => api(`tags/${tag.id}`, { method: "DELETE" }))}
                  disabled={busy}
                  aria-label={`${dict.staff.common.delete} ${tag.hash_prefix}`}
                  className={ui.danger}
                >
                  {dict.staff.common.delete}
                </button>
              </span>
            </li>
          ))}
        </ul>
      )}
      <form onSubmit={add} className="space-y-2 border-t border-line p-4">
        <h4 className="text-sm font-medium">{t.addTag}</h4>
        <div className="flex flex-wrap items-end gap-3">
          <label className="min-w-0 flex-1 space-y-1 text-sm">
            <span>{t.tagHash}</span>
            <input value={hash} onChange={(e) => setHash(e.target.value)} required pattern="[0-9a-fA-F]{64}" autoComplete="off" className={`${ui.input} block w-full font-mono text-xs`} />
          </label>
          <label className="space-y-1 text-sm">
            <span>{t.tagLabel}</span>
            <input value={label} onChange={(e) => setLabel(e.target.value)} maxLength={100} className={`${ui.input} block w-40`} />
          </label>
          <button type="submit" disabled={busy} className={ui.button}>{t.addTag}</button>
        </div>
        <p className="text-xs text-muted">{t.tagHashHint}</p>
      </form>
    </section>
  );
}
