import { expect, test } from "@playwright/test";
import { DEV, STAFF, backendUp, signIn, tokenFor } from "./helpers";

test.describe("developer console", () => {
  test("regular staff don't get it", async ({ page }) => {
    await signIn(page, STAFF);
    await expect(page.getByRole("heading", { name: "Overview" })).toBeVisible();
    await expect(page.getByRole("link", { name: "Developer", exact: true })).toHaveCount(0);
    await page.goto("/en/staff/dev");
    await expect(page.getByText("Developer access only.")).toBeVisible();
  });

  test("the relay only forwards developer endpoints, with a token", async ({ request }) => {
    expect((await request.get("/api/dev/overview")).status()).toBe(401);
    const token = await tokenFor(DEV);
    const headers = { Authorization: `Bearer ${token}` };
    // Never the ESP32 or old-admin endpoints, and only the methods each endpoint takes.
    expect((await request.get("/api/dev/admin/flats", { headers })).status()).toBe(404);
    expect((await request.get("/api/dev/firmware/upload", { headers })).status()).toBe(404);
    expect((await request.get("/api/dev/..%2Fdevice%2FA1B2C3D4E5F6%2Fsync", { headers })).status()).toBe(404);
    expect((await request.put("/api/dev/overview", { headers })).status()).toBe(404);
    expect((await request.delete("/api/dev/devices/A1B2C3D4E5F6", { headers })).status()).toBe(404);
    expect((await request.post("/api/dev/flats/1/pin", { headers })).status()).toBe(404);
  });

  test.describe("with the access backend running", () => {
    test.beforeEach(async () => {
      test.skip(!(await backendUp()), "access backend not running (CI starts it)");
    });

    test("the backend refuses a staff token", async ({ request }) => {
      const res = await request.get("/api/dev/devices", { headers: { Authorization: `Bearer ${await tokenFor(STAFF)}` } });
      expect(res.status()).toBe(403);
    });

    test("the developer sees controllers, firmware and pending updates", async ({ page }) => {
      await signIn(page, DEV);
      await page.getByRole("link", { name: "Developer", exact: true }).click();
      await expect(page.getByText("Developer console", { exact: true })).toBeVisible();
      await expect(page.getByRole("heading", { name: "Overview", exact: true })).toBeVisible();

      // Seeded like the real building (backend/scripts/seed_local.py): 2 doors, 2 elevators, enroller.
      const rows = page.locator("section", { hasText: "Controllers" }).locator("tbody tr");
      await expect(rows.filter({ hasText: /A1B2C3D4E5F6|A1B2C3D4E5F7|B1B2C3D4E5F1|B1B2C3D4E5F2|C1B2C3D4E5F1/ })).toHaveCount(5);
      await expect(page.getByText("will update to 1.0.12")).toHaveCount(1);
      // 153 seeded flats (more if a test flat is left over from an interrupted run).
      await expect(page.getByRole("region", { name: "System" })).toContainText(/Flats1[5-9]\d/);

      await page.getByRole("link", { name: "Firmware", exact: true }).click();
      await expect(page.locator("section", { hasText: "Firmware releases" }).locator("tbody tr").filter({ hasText: "1.0.12" }).getByText("active")).toHaveCount(2);

      // Nothing secret reaches the page.
      const html = await page.content();
      expect(html).not.toContain("local-device-secret");
      expect(html).not.toMatch(/"(secret|pin_hash|hash|content)"/);
    });

    test("only the desk enroller has a PIN to set", async ({ page }) => {
      await signIn(page, DEV);
      await page.getByRole("link", { name: "Developer", exact: true }).click();
      const button = page.getByRole("button", { name: "Set PIN C1B2C3D4E5F1" }); // the seeded enroller
      await expect(button).toBeVisible();
      await expect(page.getByRole("button", { name: "Edit A1B2C3D4E5F6" })).toBeVisible();
      await expect(page.getByRole("button", { name: "Set PIN A1B2C3D4E5F6" })).toHaveCount(0); // a door
      const seen: string[] = [];
      let typed = "12";
      page.on("dialog", async (d) => {
        seen.push(d.message());
        await d.accept(d.type() === "prompt" ? typed : undefined);
      });
      await button.click();
      await expect(page.getByText("The PIN must be 4 to 12 digits.")).toBeVisible();
      typed = "4821";
      await button.click();
      await expect.poll(() => seen.at(-1)).toBe("PIN saved.");
    });

    test("managing a flat's keys, with every change in the change log", async ({ page }) => {
      page.on("dialog", (dialog) => dialog.accept());
      const label = `e2e-${Date.now().toString(36)}`;
      await signIn(page, DEV);
      await expect(page.getByRole("link", { name: "Developer", exact: true })).toBeVisible();
      await page.goto("/en/staff/dev/flats");
      const add = page.locator("form", { hasText: "Add a flat" });
      await add.getByLabel("Number").fill(label);
      await add.getByLabel("Building").selectOption({ label: "Gori Residence I" });
      await add.getByRole("button", { name: "Add a flat" }).click();
      await expect(page.getByRole("heading", { name: `Flat №${label}` })).toBeVisible();

      // A generated PIN is shown once.
      await page.getByRole("button", { name: "Generate a PIN" }).click();
      await expect(page.getByText(/^New PIN: \d{6}$/)).toBeVisible();
      await expect(page.getByText("PIN set", { exact: true })).toBeVisible();

      // A hand-typed PIN already used by another flat is refused.
      await page.getByLabel("Set PIN").fill("100037"); // flat 1's seeded PIN
      await page.getByRole("button", { name: "Set PIN" }).click();
      await expect(page.getByRole("alert").filter({ hasText: "another flat already uses this PIN" })).toBeVisible();

      await page.getByRole("button", { name: "Turn off" }).click();
      await expect(page.getByText("Access off").first()).toBeVisible();

      await page.getByLabel("Tag hash (64 characters)").fill("e2".repeat(16) + Date.now().toString(16).padStart(32, "0").slice(-32));
      await page.getByLabel("Label").fill("blue fob");
      await page.getByRole("button", { name: "Add a tag" }).click();
      await expect(page.getByText("blue fob")).toBeVisible();

      await page.getByRole("link", { name: "Change log" }).click();
      const latest = page.locator("tbody tr");
      await expect(latest.nth(0)).toContainText("Added a tag");
      await expect(latest.nth(1)).toContainText("Changed a flat");
      await expect(latest.nth(2)).toContainText("Generated a PIN");
      await expect(latest.nth(3)).toContainText("Added a flat");
      await expect(latest.nth(0)).toContainText(DEV.email);

      // Clean up: deleting takes its tags too.
      await page.goto("/en/staff/dev/flats");
      await page.getByRole("link", { name: `№${label}` }).click();
      await page.getByRole("button", { name: "Delete flat" }).click();
      await expect(page).toHaveURL(/\/staff\/dev\/flats$/);
      await expect(page.getByRole("link", { name: `№${label}` })).toHaveCount(0);
    });

    test("firmware activation needs the version typed", async ({ page }) => {
      const version = `9.${Date.now() % 100000}.0`;
      await signIn(page, DEV);
      await expect(page.getByRole("link", { name: "Developer", exact: true })).toBeVisible();
      await page.goto("/en/staff/dev/firmware");
      const upload = page.locator("form", { hasText: "Upload a release" });
      await upload.getByLabel("Type").selectOption("enroller");
      await upload.getByLabel("Version").fill(version);
      // Not an ESP32 image: refused.
      await upload.getByLabel("Firmware file (.bin)").setInputFiles({ name: "fw.bin", mimeType: "application/octet-stream", buffer: Buffer.from("hello") });
      await upload.getByRole("button", { name: "Upload" }).click();
      await expect(page.getByRole("alert").filter({ hasText: "not an ESP32 firmware image" })).toBeVisible();

      await upload.getByLabel("Firmware file (.bin)").setInputFiles({
        name: "fw.bin",
        mimeType: "application/octet-stream",
        buffer: Buffer.concat([Buffer.from([0xe9]), Buffer.alloc(4095)]),
      });
      await upload.getByRole("button", { name: "Upload" }).click();
      const row = page.locator("tbody tr", { hasText: version });
      await expect(row).toBeVisible();
      await expect(row.getByText("active")).toHaveCount(0);

      await page.getByRole("button", { name: `Activate enroller ${version}` }).click();
      const dialog = page.getByRole("dialog");
      await expect(dialog).toContainText("downloads and installs this firmware");
      const confirm = dialog.getByRole("button", { name: "Activate" });
      await expect(confirm).toBeDisabled();
      await dialog.getByLabel(`Type ${version} to confirm`).fill("9.0.0");
      await expect(confirm).toBeDisabled();
      await dialog.getByLabel(`Type ${version} to confirm`).fill(version);
      await confirm.click();
      await expect(row.getByText("active")).toBeVisible();
    });
  });
});
