"use client";

import { useState } from "react";
import Link from "next/link";
import { ChevronRight } from "lucide-react";
import AccessFrame, { Failed, big } from "@/components/staff/access/AccessFrame";
import { useDev, type DevApi, type Flat } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";
import { fmt } from "@/i18n/format";

export default function AccessPage() {
  return <AccessFrame>{(api) => <Flats api={api} />}</AccessFrame>;
}

function Flats({ api }: { api: DevApi }) {
  const { dict } = useI18n();
  const t = dict.staff.access;
  const flats = useDev<Flat[]>(api, "flats");
  const [query, setQuery] = useState("");

  const q = query.trim().toLowerCase();
  // Flats are numbered 001, 002…: "5" and "005" both mean flat 005.
  const number = (text: string) => text.toLowerCase().replace(/^0+(?=.)/, "");
  const buildings = [...new Set((flats.data ?? []).map((f) => f.building_name).filter(Boolean))];
  const found = (flats.data ?? [])
    .filter((f) => !q || f.label.toLowerCase().includes(number(q)) || (f.name ?? "").toLowerCase().includes(q))
    // Typing "2" puts flat 2 above 12 and 20; otherwise 1, 2, 3… 10.
    .sort((a, b) => Number(number(b.label) === number(q)) - Number(number(a.label) === number(q)) || a.label.localeCompare(b.label, undefined, { numeric: true }));

  return (
    <>
      <div>
        <h1 className="text-2xl font-semibold">{t.title}</h1>
        {buildings.length > 0 && <p className="text-lg text-muted">{buildings.join(", ")}</p>}
      </div>
      <input value={query} onChange={(e) => setQuery(e.target.value)} type="search" aria-label={t.search} placeholder={t.search} className={big.input} />
      <Failed show={!!flats.error} />
      {!flats.data ? (
        !flats.error && <p className="text-lg text-muted">{dict.staff.common.loading}</p>
      ) : found.length === 0 ? (
        <p className="text-lg text-muted">{t.nothing}</p>
      ) : (
        <ul className="divide-y divide-line overflow-hidden rounded-2xl border border-line bg-surface">
          {found.map((f) => (
            <li key={f.id}>
              <Link href={`/staff/access/${f.id}`} className="flex min-h-16 items-center gap-4 px-4 py-3 hover:bg-surface-2">
                <span className="min-w-14 text-xl font-semibold">№{f.label}</span>
                <span className="min-w-0 flex-1">
                  {f.name && <span className="block truncate text-lg">{f.name}</span>}
                  <span className="block text-muted">{fmt(t.cardCount, { n: f.tags })}</span>
                </span>
                {!f.access_enabled && <span className="shrink-0 text-red-600">{t.off}</span>}
                <ChevronRight className="h-6 w-6 shrink-0 text-muted" aria-hidden="true" />
              </Link>
            </li>
          ))}
        </ul>
      )}
    </>
  );
}
