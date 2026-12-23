"use client";

import { useCallback, useEffect, useMemo, useState, type ReactNode } from "react";
import Link from "next/link";
import { usePathname } from "next/navigation";
import StaffShell, { type StaffContext } from "@/components/staff/StaffShell";
import { stripLocale } from "@/i18n/config";
import { useI18n } from "@/i18n/client";
import { fmt, formatDate } from "@/i18n/format";

// Shapes returned by the access backend's /v2/dev API (backend/app/schemas/dev.py).
export type Overview = {
  buildings: number;
  flats: number;
  flats_with_pin: number;
  flats_disabled: number;
  tags: number;
  tags_enabled: number;
  devices: Record<string, number>;
  devices_disabled: number;
  pending_scans: number;
  sync_version: number;
  sync_updated_at: string | null;
};
export type Device = {
  device_id: string;
  device_type: string | null;
  building_id: number | null;
  building_name: string | null;
  enabled: boolean;
  unlock_ms: number;
  fw_current_version: string | null;
  fw_active_version: string | null;
  update_pending: boolean;
};
export type Release = { id: number; device_type: string; version: string; sha256: string; size_bytes: number | null; active: boolean; created_at: string | null; devices_running: number };
export type Building = { id: number; name: string; elevator_pin_enabled: boolean; flats: number; devices: number };
export type Scan = { id: number; device_id: string | null; already_assigned_to: string | null; last_seen_at: string | null };
export type Flat = { id: number; label: string; name: string | null; building_id: number | null; building_name: string | null; access_enabled: boolean; has_pin: boolean; tags: number };
export type Tag = { id: number; label: string | null; enabled: boolean; hash_prefix: string; created_at: string | null };
export type FlatDetail = Flat & { tag_list: Tag[] };
export type AuditEntry = { id: number; created_at: string; user_id: string; email: string | null; action: string; target: string | null; detail: Record<string, unknown> | null };

// Same list as the backend (app/api/routes/devices.py).
export const DEVICE_TYPES = ["door", "elevator", "enroller"] as const;

export type DevApi = <T = unknown>(path: string, init?: { method?: string; json?: unknown; form?: FormData }) => Promise<T>;

export function makeApi(token: string, base = "/api/dev"): DevApi {
  return async (path, init = {}) => {
    const headers: Record<string, string> = { Authorization: `Bearer ${token}` };
    let body: BodyInit | undefined;
    if (init.json !== undefined) {
      headers["content-type"] = "application/json";
      body = JSON.stringify(init.json);
    } else if (init.form) {
      body = init.form;
    }
    const res = await fetch(`${base}/${path}`, { method: init.method ?? "GET", headers, body, cache: "no-store" });
    if (!res.ok) {
      const data = (await res.json().catch(() => ({}))) as { detail?: unknown };
      // FastAPI validation errors come as a list of {msg}.
      const detail = Array.isArray(data.detail) ? data.detail.map((d: { msg?: string }) => d.msg).join("; ") : data.detail;
      throw new Error(typeof detail === "string" && detail ? detail : `HTTP ${res.status}`);
    }
    return (res.status === 204 ? undefined : await res.json()) as never;
  };
}

// Loads one endpoint; `reload` fetches it again after a change.
export function useDev<T>(api: DevApi, path: string | null) {
  const [data, setData] = useState<T | null>(null);
  const [error, setError] = useState("");
  const reload = useCallback(async () => {
    if (!path) return;
    try {
      setData(await api<T>(path));
      setError("");
    } catch (e) {
      setError(e instanceof Error ? e.message : String(e));
    }
  }, [api, path]);
  useEffect(() => {
    // eslint-disable-next-line react-hooks/set-state-in-effect -- loads from the backend on mount
    reload();
  }, [reload]);
  return { data, error, reload, setError };
}

// Runs an action, reporting failures through `onError`.
export function useAction(onError: (message: string) => void) {
  const [busy, setBusy] = useState(false);
  const run = useCallback(
    async (action: () => Promise<unknown>) => {
      setBusy(true);
      try {
        await action();
        return true;
      } catch (e) {
        onError(e instanceof Error ? e.message : String(e));
        return false;
      } finally {
        setBusy(false);
      }
    },
    [onError],
  );
  return { busy, run };
}

export function ErrorNote({ message }: { message: string }) {
  const { dict } = useI18n();
  if (!message) return null;
  return <p role="alert" className="rounded-xl border border-red-600 p-3 text-sm text-red-600">{fmt(dict.staff.dev.error, { detail: message })}</p>;
}

export function useWhen() {
  const { lang } = useI18n();
  return (iso: string | null) => (iso ? formatDate(iso, lang, { dateStyle: "medium", timeStyle: "short" }) : "—");
}

export const ui = {
  card: "rounded-xl border border-line bg-surface",
  cardTitle: "border-b border-line px-4 py-3 font-medium",
  th: "px-3 py-2 text-left font-normal text-muted",
  td: "px-3 py-2",
  input: "rounded-lg border border-line bg-surface px-3 py-2 text-base focus:border-accent",
  button: "inline-flex items-center gap-1.5 rounded-lg border border-line px-3 py-1.5 text-sm hover:border-accent disabled:opacity-50",
  primary: "inline-flex items-center gap-1.5 rounded-lg bg-brand px-3 py-1.5 text-sm font-medium text-brand-fg disabled:opacity-50",
  danger: "inline-flex items-center gap-1.5 rounded-lg border border-red-600 px-3 py-1.5 text-sm text-red-600 disabled:opacity-50",
};

type Ctx = StaffContext & { api: DevApi };

// Every developer console page: the staff login, the dev-role gate and the section tabs.
export default function DevFrame({ title, actions, children }: { title: string; actions?: ReactNode; children: (ctx: Ctx) => ReactNode }) {
  return <StaffShell>{(ctx) => <Frame ctx={ctx} title={title} actions={actions}>{children}</Frame>}</StaffShell>;
}

function Frame({ ctx, title, actions, children }: { ctx: StaffContext; title: string; actions?: ReactNode; children: (ctx: Ctx) => ReactNode }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const pathname = stripLocale(usePathname());
  const token = ctx.session.access_token;
  const api = useMemo(() => makeApi(token), [token]);

  if (ctx.role !== "dev") return <p className="text-muted">{t.devOnly}</p>;

  const tabs = [
    { href: "/staff/dev", label: t.tabs.overview },
    { href: "/staff/dev/flats", label: t.tabs.flats },
    { href: "/staff/dev/buildings", label: t.tabs.buildings },
    { href: "/staff/dev/firmware", label: t.tabs.firmware },
    { href: "/staff/dev/scans", label: t.tabs.scans },
    { href: "/staff/dev/audit", label: t.tabs.audit },
  ];
  const active = (href: string) => (href === "/staff/dev" ? pathname === href : pathname.startsWith(href));

  return (
    <div className="space-y-6">
      <div className="space-y-3">
        <div className="flex flex-wrap items-center justify-between gap-3">
          <div>
            <p className="text-sm text-muted">{t.title}</p>
            <h1 className="text-2xl font-semibold">{title}</h1>
          </div>
          {actions}
        </div>
        <nav aria-label={t.title} className="flex gap-1 overflow-x-auto rounded-lg bg-surface-2 p-1 text-sm">
          {tabs.map((tab) => (
            <Link
              key={tab.href}
              href={tab.href}
              aria-current={active(tab.href) ? "page" : undefined}
              className={`shrink-0 rounded-md px-3 py-1 ${active(tab.href) ? "bg-surface shadow-sm" : "text-muted hover:text-fg"}`}
            >
              {tab.label}
            </Link>
          ))}
        </nav>
      </div>
      {children({ ...ctx, api })}
    </div>
  );
}
