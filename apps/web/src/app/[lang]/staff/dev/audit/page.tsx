"use client";

import DevFrame, { ErrorNote, ui, useDev, useWhen, type AuditEntry, type DevApi } from "@/components/staff/dev/DevFrame";
import { useI18n } from "@/i18n/client";

export default function DevAuditPage() {
  const { dict } = useI18n();
  return <DevFrame title={dict.staff.dev.tabs.audit}>{({ api }) => <Audit api={api} />}</DevFrame>;
}

function describe(detail: Record<string, unknown> | null) {
  if (!detail) return "";
  return Object.entries(detail)
    .filter(([, v]) => v !== null && v !== undefined)
    .map(([k, v]) => `${k}: ${typeof v === "string" && v.length > 16 ? `${v.slice(0, 12)}…` : String(v)}`)
    .join(", ");
}

function Audit({ api }: { api: DevApi }) {
  const { dict } = useI18n();
  const t = dict.staff.dev;
  const when = useWhen();
  const log = useDev<AuditEntry[]>(api, "audit");

  return (
    <div className="space-y-6">
      <ErrorNote message={log.error} />
      {!log.data ? (
        <p className="text-muted">{dict.staff.common.loading}</p>
      ) : log.data.length === 0 ? (
        <p className="text-muted">{t.noAudit}</p>
      ) : (
        <section className={ui.card}>
          <div className="overflow-x-auto">
            <table className="w-full text-sm">
              <thead>
                <tr>
                  <th className={ui.th}>{t.when}</th>
                  <th className={ui.th}>{t.who}</th>
                  <th className={ui.th}>{t.what}</th>
                </tr>
              </thead>
              <tbody>
                {log.data.map((e) => (
                  <tr key={e.id} className="border-t border-line align-top">
                    <td className={`${ui.td} whitespace-nowrap text-xs text-muted`}>{when(e.created_at)}</td>
                    <td className={`${ui.td} text-xs`}>{e.email ?? (e.user_id.startsWith("device:") ? e.user_id.slice(7) : e.user_id.slice(0, 8))}</td>
                    <td className={ui.td}>
                      <span className="font-medium">{t.actions[e.action] ?? e.action}</span>
                      {e.target && <span className="ml-2 font-mono text-xs text-muted">{e.target}</span>}
                      {e.detail && <p className="text-xs text-muted">{describe(e.detail)}</p>}
                    </td>
                  </tr>
                ))}
              </tbody>
            </table>
          </div>
        </section>
      )}
    </div>
  );
}
