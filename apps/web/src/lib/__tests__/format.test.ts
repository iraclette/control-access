import { describe, expect, it } from "vitest";
import { fmt, formatArea, formatUsd, pick } from "@/i18n/format";
import en from "@/i18n/dictionaries/en";
import ka from "@/i18n/dictionaries/ka";
import ru from "@/i18n/dictionaries/ru";

describe("translatable text", () => {
  it("falls back to Georgian, then English", () => {
    expect(pick({ ka: "გორი", en: "Gori" }, "ru")).toBe("გორი");
    expect(pick({ en: "Gori" }, "ka")).toBe("Gori");
    expect(pick({ ka: "", en: "Gori" }, "ka")).toBe("Gori");
    expect(pick(null, "en")).toBe("");
  });

  it("fills placeholders", () => {
    expect(fmt("Flat {n}, floor {floor}", { n: 12, floor: 3 })).toBe("Flat 12, floor 3");
    expect(fmt("{missing}", {})).toBe("{missing}");
  });

  it("shows USD with a plain $ in every language", () => {
    expect(formatUsd(94300, "en")).toBe("$94,300");
    for (const lang of ["ka", "ru"] as const) {
      expect(formatUsd(94300, lang)).toContain("$");
      expect(formatUsd(94300, lang)).not.toContain("US");
    }
  });

  // Same output as Node's own "ka-GE", without needing Georgian data in the browser.
  it("writes Georgian numbers the Georgian way", () => {
    const nbsp = " ";
    expect(formatUsd(47664, "ka")).toBe(`47${nbsp}664${nbsp}$`);
    expect(formatUsd(9999, "ka")).toBe(`9999${nbsp}$`);
    expect(formatArea(85.6, "ka")).toBe(`85,6${nbsp}m²`);
    expect(formatArea(1285.6, "ka")).toBe(`1285,6${nbsp}m²`);
    expect(formatArea(12345.6, "ka")).toBe(`12${nbsp}345,6${nbsp}m²`);
    expect(formatArea(85.6, "en")).toBe(`85.6${nbsp}m²`);
  });
});

// Every dictionary has the same placeholders as English, so fmt() never prints "{n}".
describe("dictionaries", () => {
  const placeholders = (v: string) => (v.match(/\{\w+\}/g) ?? []).sort().join(",");
  const walk = (a: unknown, b: unknown, path: string, out: string[]) => {
    if (typeof a === "string") {
      if (typeof b !== "string") out.push(`${path} missing`);
      else if (placeholders(a) !== placeholders(b)) out.push(`${path}: ${placeholders(a)} vs ${placeholders(b)}`);
      return;
    }
    for (const key of Object.keys(a as object)) walk((a as never)[key], (b as never)?.[key], `${path}.${key}`, out);
  };

  it.each([["ka", ka], ["ru", ru]])("%s matches English placeholders", (_, dict) => {
    const problems: string[] = [];
    walk(en, dict, "", problems);
    expect(problems).toEqual([]);
  });
});
