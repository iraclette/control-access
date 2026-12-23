"use client";

import { useMemo, type ReactNode } from "react";
import StaffShell, { type StaffContext } from "@/components/staff/StaffShell";
import { makeApi, type DevApi } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";

// Key management is used by someone who isn't technical, on a phone: one column, large
// buttons, one plain error message, and questions asked in the page (not browser popups).
export const big = {
  card: "rounded-2xl border border-line bg-surface p-5 space-y-4",
  title: "text-xl font-semibold",
  primary: "inline-flex min-h-14 w-full items-center justify-center rounded-xl bg-brand px-5 text-lg font-medium text-brand-fg disabled:opacity-50",
  button: "inline-flex min-h-14 w-full items-center justify-center rounded-xl border-2 border-line px-5 text-lg font-medium disabled:opacity-50",
  danger: "inline-flex min-h-14 w-full items-center justify-center rounded-xl border-2 border-red-600 px-5 text-lg font-medium text-red-600 disabled:opacity-50",
  input: "min-h-14 w-full rounded-xl border-2 border-line bg-surface px-4 text-lg focus:border-accent",
};

export default function AccessFrame({ children }: { children: (api: DevApi) => ReactNode }) {
  return <StaffShell>{(ctx) => <Frame ctx={ctx}>{children}</Frame>}</StaffShell>;
}

function Frame({ ctx, children }: { ctx: StaffContext; children: (api: DevApi) => ReactNode }) {
  const { dict } = useI18n();
  const token = ctx.session.access_token;
  const api = useMemo(() => makeApi(token, "/api/access"), [token]);
  if (ctx.role === "staff") return <p className="text-muted">{dict.staff.access.notYours}</p>;
  return <div className="mx-auto max-w-xl space-y-5">{children(api)}</div>;
}

// The technical reason stays out of the page; the change log and server logs have it.
export function Failed({ show }: { show: boolean }) {
  const { dict } = useI18n();
  if (!show) return null;
  return <p role="alert" className="rounded-xl border-2 border-red-600 p-4 text-lg text-red-600">{dict.staff.access.failed}</p>;
}

export function Ask({ question, yes, onYes, onNo, busy }: { question: string; yes: string; onYes: () => void; onNo: () => void; busy: boolean }) {
  const { dict } = useI18n();
  return (
    <div role="group" aria-label={question} className="space-y-3 rounded-xl bg-surface-2 p-4">
      <p className="text-lg">{question}</p>
      <div className="grid grid-cols-2 gap-3">
        <button type="button" onClick={onNo} disabled={busy} className={big.button}>{dict.staff.access.no}</button>
        <button type="button" onClick={onYes} disabled={busy} className={big.danger}>{yes}</button>
      </div>
    </div>
  );
}
