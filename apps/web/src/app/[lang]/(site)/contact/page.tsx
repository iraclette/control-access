import type { Metadata } from "next";
import LeadForm from "@/components/LeadForm";
import { getDictionary, getLocale } from "@/i18n/server";
import { SALES_PHONE, SALES_PHONE_HREF } from "@/lib/contact";
import { languageAlternates } from "@/lib/seo";

export async function generateMetadata(): Promise<Metadata> {
  const [dict, lang] = await Promise.all([getDictionary(), getLocale()]);
  return { title: dict.meta.contact, alternates: languageAlternates("/contact", lang) };
}

export default async function ContactPage() {
  const dict = await getDictionary();
  return (
    <div className="mx-auto grid max-w-6xl gap-10 px-4 py-10 md:grid-cols-2">
      <div>
        <h1 className="text-3xl font-semibold">{dict.contact.title}</h1>
        <p className="mt-3 text-muted">{dict.contact.text}</p>
        <div className="mt-8 rounded-xl border border-line bg-surface p-5">
          <p className="text-sm text-muted">{dict.contact.phoneLabel}</p>
          <a href={SALES_PHONE_HREF} className="mt-1 inline-block text-xl font-semibold tabular-nums hover:text-accent">
            {SALES_PHONE}
          </a>
        </div>
      </div>
      <div className="rounded-xl border border-line bg-surface p-6">
        <LeadForm />
      </div>
    </div>
  );
}
