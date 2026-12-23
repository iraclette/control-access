"use client";

import { useEffect, useState } from "react";
import Link from "next/link";
import { useParams } from "next/navigation";
import { ArrowLeft } from "lucide-react";
import AccessFrame, { Ask, Failed, big } from "@/components/staff/access/AccessFrame";
import { useAction, useDev, type DevApi, type FlatDetail, type Scan } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";
import { fmt, formatDate } from "@/i18n/format";

type Section = { flat: FlatDetail; api: DevApi; reload: () => Promise<void> };

export default function AccessFlatPage() {
  const { id } = useParams<{ id: string }>();
  return <AccessFrame>{(api) => <FlatKeys api={api} id={id} />}</AccessFrame>;
}

function FlatKeys({ api, id }: { api: DevApi; id: string }) {
  const { dict } = useI18n();
  const t = dict.staff.access;
  const { data: flat, error, reload } = useDev<FlatDetail>(api, `flats/${id}`);

  return (
    <>
      <Link href="/staff/access" className="inline-flex min-h-12 items-center gap-2 text-lg text-accent">
        <ArrowLeft className="h-5 w-5" aria-hidden="true" /> {t.back}
      </Link>
      <Failed show={!!error} />
      {!flat ? (
        !error && <p className="text-lg text-muted">{dict.staff.common.loading}</p>
      ) : (
        <>
          <div>
            <h1 className="text-3xl font-semibold">{fmt(t.flatTitle, { flat: flat.label })}</h1>
            {flat.building_name && <p className="text-lg text-muted">{flat.building_name}</p>}
          </div>
          <Resident flat={flat} api={api} reload={reload} />
          <Code flat={flat} api={api} reload={reload} />
          <Cards flat={flat} api={api} reload={reload} />
          <Access flat={flat} api={api} reload={reload} />
          <p className="text-muted">{t.delay}</p>
        </>
      )}
    </>
  );
}

// Runs a change, then loads the flat again; `failed` shows the one plain error message.
function useChange(reload: () => Promise<void>) {
  const [failed, setFailed] = useState(false);
  const { busy, run } = useAction(() => setFailed(true));
  const change = async (action: () => Promise<unknown>) => {
    setFailed(false);
    const ok = await run(action);
    if (ok) await reload();
    return ok;
  };
  return { busy, failed, change };
}

function Resident({ flat, api, reload }: Section) {
  const { dict } = useI18n();
  const [name, setName] = useState(flat.name ?? "");
  const [saved, setSaved] = useState(false);
  const { busy, failed, change } = useChange(reload);

  async function save(event: React.FormEvent) {
    event.preventDefault();
    setSaved(await change(() => api(`flats/${flat.id}`, { method: "PATCH", json: { name: name.trim() || null } })));
  }

  return (
    <form onSubmit={save} className={big.card}>
      <label className="block space-y-2">
        <span className={big.title}>{dict.staff.access.resident}</span>
        <input
          value={name}
          onChange={(e) => {
            setName(e.target.value);
            setSaved(false);
          }}
          maxLength={200}
          autoComplete="off"
          className={big.input}
        />
      </label>
      <Failed show={failed} />
      {saved && <p role="status" className="text-lg text-available">{dict.staff.common.saved}</p>}
      {name.trim() !== (flat.name ?? "") && <button type="submit" disabled={busy} className={big.primary}>{dict.staff.common.save}</button>}
    </form>
  );
}

function Code({ flat, api, reload }: Section) {
  const { dict } = useI18n();
  const t = dict.staff.access;
  const [asking, setAsking] = useState(false);
  const [code, setCode] = useState("");
  const { busy, failed, change } = useChange(reload);

  async function create() {
    setCode("");
    await change(async () => setCode((await api<{ pin: string }>(`flats/${flat.id}/pin/generate`, { method: "POST" })).pin));
    setAsking(false);
  }

  return (
    <section className={big.card}>
      <h2 className={big.title}>{t.code}</h2>
      {code ? (
        <div role="status" className="space-y-2 rounded-xl border-2 border-available p-4 text-center">
          <p className="text-lg">{t.codeIs}</p>
          <p className="font-mono text-5xl font-bold tracking-widest">{code}</p>
          <p className="text-lg">{t.codeOnce}</p>
        </div>
      ) : (
        <p className="text-lg">{flat.has_pin ? t.hasCode : t.noCode}</p>
      )}
      <Failed show={failed} />
      {asking ? (
        <Ask question={t.newCodeAsk} yes={t.newCodeYes} onYes={create} onNo={() => setAsking(false)} busy={busy} />
      ) : (
        <button type="button" onClick={() => (flat.has_pin ? setAsking(true) : create())} disabled={busy} className={big.button}>{t.newCode}</button>
      )}
    </section>
  );
}

function Cards({ flat, api, reload }: Section) {
  const { dict } = useI18n();
  const t = dict.staff.access;
  const [asking, setAsking] = useState<number | null>(null);
  const [adding, setAdding] = useState(false);
  const [added, setAdded] = useState(false);
  const { busy, failed, change } = useChange(reload);

  const setEnabled = async (id: number, enabled: boolean) => {
    await change(() => api(`tags/${id}`, { method: "PATCH", json: { enabled } }));
    setAsking(null);
  };

  return (
    <section className={big.card}>
      <h2 className={big.title}>{t.cards}</h2>
      {flat.tag_list.length === 0 && <p className="text-lg">{t.noCards}</p>}
      <ul className="space-y-3">
        {flat.tag_list.map((tag, i) => {
          const name = tag.label || fmt(t.card, { n: i + 1 });
          return (
            <li key={tag.id} className="space-y-3 rounded-xl border border-line p-4">
              <div className="flex items-center justify-between gap-3 text-lg">
                <span className="font-medium">{name}</span>
                {!tag.enabled && <span className="text-red-600">{t.blocked}</span>}
              </div>
              {asking === tag.id ? (
                <Ask question={t.blockAsk} yes={t.blockYes} onYes={() => setEnabled(tag.id, false)} onNo={() => setAsking(null)} busy={busy} />
              ) : tag.enabled ? (
                <button type="button" onClick={() => setAsking(tag.id)} disabled={busy} aria-label={`${name}: ${t.lost}`} className={big.button}>{t.lost}</button>
              ) : (
                <button type="button" onClick={() => setEnabled(tag.id, true)} disabled={busy} aria-label={`${name}: ${t.unblock}`} className={big.button}>{t.unblock}</button>
              )}
            </li>
          );
        })}
      </ul>
      <Failed show={failed} />
      {added && <p role="status" className="text-lg text-available">{t.added}</p>}
      {adding ? (
        <AddCard
          flat={flat}
          api={api}
          onClose={() => setAdding(false)}
          onAdded={async () => {
            setAdding(false);
            setAdded(true);
            await reload();
          }}
        />
      ) : (
        <button
          type="button"
          onClick={() => {
            setAdded(false);
            setAdding(true);
          }}
          className={big.primary}
        >
          {t.addCard}
        </button>
      )}
    </section>
  );
}

// Cards tapped on the reader show up as scans; checking every few seconds makes them appear
// without a refresh button. Newest first, with the time, in case older ones are waiting.
function AddCard({ flat, api, onClose, onAdded }: { flat: FlatDetail; api: DevApi; onClose: () => void; onAdded: () => Promise<void> }) {
  const { lang, dict } = useI18n();
  const t = dict.staff.access;
  const scans = useDev<Scan[]>(api, "scans");
  const { reload } = scans;
  const [failed, setFailed] = useState(false);
  const { busy, run } = useAction(() => setFailed(true));

  useEffect(() => {
    const timer = setInterval(reload, 3000);
    return () => clearInterval(timer);
  }, [reload]);

  async function give(scan: Scan) {
    setFailed(false);
    if (await run(() => api(`scans/${scan.id}/assign`, { method: "POST", json: { flat_id: flat.id } }))) await onAdded();
  }

  const latest = (scans.data ?? []).slice(0, 3);
  return (
    <div className="space-y-4 rounded-xl bg-surface-2 p-4">
      <p className="text-lg">{t.addCardHint}</p>
      <Failed show={failed || !!scans.error} />
      {latest.length === 0 && <p role="status" className="text-lg text-muted">{t.waiting}</p>}
      {latest.map((scan) => (
        <div key={scan.id} className="space-y-3 rounded-xl border-2 border-accent bg-surface p-4">
          <p className="text-lg font-medium">
            {fmt(t.found, { time: scan.last_seen_at ? formatDate(scan.last_seen_at, lang, { dateStyle: "short", timeStyle: "short" }) : "—" })}
          </p>
          {scan.already_assigned_to === flat.label ? (
            <p className="text-lg">{t.foundHere}</p>
          ) : (
            <>
              {scan.already_assigned_to && <p className="text-lg text-red-600">{fmt(t.foundOther, { flat: scan.already_assigned_to })}</p>}
              <button type="button" onClick={() => give(scan)} disabled={busy} className={big.primary}>{scan.already_assigned_to ? t.move : t.give}</button>
            </>
          )}
        </div>
      ))}
      <button type="button" onClick={onClose} className={big.button}>{t.close}</button>
    </div>
  );
}

function Access({ flat, api, reload }: Section) {
  const { dict } = useI18n();
  const t = dict.staff.access;
  const [asking, setAsking] = useState(false);
  const { busy, failed, change } = useChange(reload);

  const set = async (access_enabled: boolean) => {
    await change(() => api(`flats/${flat.id}`, { method: "PATCH", json: { access_enabled } }));
    setAsking(false);
  };

  return (
    <section className={big.card}>
      <div className="flex items-center justify-between gap-3">
        <h2 className={big.title}>{t.access}</h2>
        <span className={`text-lg font-medium ${flat.access_enabled ? "text-available" : "text-red-600"}`}>{flat.access_enabled ? t.on : t.off}</span>
      </div>
      <p className="text-lg">{flat.access_enabled ? t.accessOn : t.accessOff}</p>
      <Failed show={failed} />
      {asking ? (
        <Ask question={t.turnOffAsk} yes={t.turnOffYes} onYes={() => set(false)} onNo={() => setAsking(false)} busy={busy} />
      ) : flat.access_enabled ? (
        <button type="button" onClick={() => setAsking(true)} disabled={busy} className={big.danger}>{t.turnOff}</button>
      ) : (
        <button type="button" onClick={() => set(true)} disabled={busy} className={big.primary}>{t.turnOn}</button>
      )}
    </section>
  );
}
