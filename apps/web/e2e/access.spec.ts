import { expect, test } from "@playwright/test";
import { ACCESS, DEV, STAFF, backendUp, signIn, tokenFor } from "./helpers";

test.describe("key management", () => {
  test("website staff don't get it", async ({ page }) => {
    await signIn(page, STAFF);
    await expect(page.getByRole("heading", { name: "Overview" })).toBeVisible();
    await expect(page.getByRole("link", { name: "Keys", exact: true })).toHaveCount(0);
    await page.goto("/en/staff/access");
    await expect(page.getByText("This page is for the person who manages keys.")).toBeVisible();
  });

  test("the access manager is sent to the keys from every other console page", async ({ page }) => {
    await signIn(page, ACCESS);
    await expect(page).toHaveURL(/\/staff\/access$/);
    await expect(page.getByRole("heading", { name: "Flats and keys" })).toBeVisible();
    for (const path of ["flats", "leads", "projects", "dev", "dev/firmware"]) {
      await page.goto(`/en/staff/${path}`);
      await expect(page).toHaveURL(/\/staff\/access$/);
    }
    await expect(page.getByRole("navigation")).toHaveCount(0);
  });

  test("the relay only forwards key management", async ({ request }) => {
    expect((await request.get("/api/access/flats")).status()).toBe(401);
    const headers = { Authorization: `Bearer ${await tokenFor(ACCESS)}` };
    expect((await request.get("/api/access/firmware", { headers })).status()).toBe(404);
    expect((await request.patch("/api/access/devices/A1B2C3D4E5F6", { headers })).status()).toBe(404);
    expect((await request.post("/api/access/flats", { headers })).status()).toBe(404);
    expect((await request.get("/api/access/..%2Fdev%2Fdevices", { headers })).status()).toBe(404);
  });

  test.describe("with the access backend running", () => {
    test.use({ viewport: { width: 390, height: 844 } });
    test.beforeEach(async () => {
      test.skip(!(await backendUp()), "access backend not running (CI starts it)");
    });

    test("the backend refuses an access manager on developer endpoints", async ({ request }) => {
      const headers = { Authorization: `Bearer ${await tokenFor(ACCESS)}` };
      expect((await request.get("/api/dev/devices", { headers })).status()).toBe(403);
    });

    test("a resident's name, code, cards and access, from a phone", async ({ page, request }) => {
      await signIn(page, ACCESS);
      await expect(page.getByText("Gori Residence I", { exact: true })).toBeVisible();
      await page.getByRole("searchbox").fill("007"); // the real flats are numbered 001, 002…
      await expect(page.getByRole("listitem").first()).toContainText(/№7.*Cards: \d/);
      await page.getByRole("listitem").first().getByRole("link").click();
      await expect(page.getByRole("heading", { name: "Flat №7", exact: true })).toBeVisible();

      const name = `Test ${Date.now()}`;
      await page.getByLabel("Resident's name").fill(name);
      await page.getByRole("button", { name: "Save" }).click();
      await expect(page.getByText("Saved")).toBeVisible();

      // Asks first; "No" changes nothing.
      await page.getByRole("button", { name: "Make a new code" }).click();
      await page.getByRole("button", { name: "No", exact: true }).click();
      await expect(page.getByText("New code", { exact: true })).toHaveCount(0);
      await page.getByRole("button", { name: "Make a new code" }).click();
      await page.getByRole("button", { name: "Yes, make it" }).click();
      await expect(page.getByText(/^\d{6}$/)).toBeVisible();

      await page.getByRole("button", { name: "Turn access off" }).click();
      await page.getByRole("button", { name: "Yes, turn off" }).click();
      await expect(page.getByText("Off", { exact: true })).toBeVisible();
      await page.getByRole("button", { name: "Turn access on" }).click();
      await expect(page.getByText("On", { exact: true })).toBeVisible();

      // A card tapped on the reader while the box is open appears by itself.
      const cards = page.locator("section", { hasText: "Cards" });
      const before = await cards.getByRole("listitem").count();
      await page.getByRole("button", { name: "Add a card" }).click();
      const buttons = page.getByRole("button", { name: "Give it to this flat" });
      const waiting = await buttons.count();
      const hash = Date.now().toString(16).padStart(64, "0");
      const scan = await request.post(`${process.env.ACCESS_API_URL}/device/C1B2C3D4E5F1/scan`, {
        headers: { "X-Device-Secret": "local-device-secret" },
        data: { hash },
      });
      expect(scan.ok(), await scan.text()).toBeTruthy();
      await expect(buttons).not.toHaveCount(waiting, { timeout: 8000 });
      await buttons.first().click();
      await expect(page.getByText("The card was added.")).toBeVisible();
      await expect(cards.getByRole("listitem")).toHaveCount(before + 1);

      await cards.getByRole("listitem").last().getByRole("button", { name: /Lost/ }).click();
      await page.getByRole("button", { name: "Yes, block it" }).click();
      await expect(cards.getByRole("listitem").last().getByText("Blocked")).toBeVisible();

      // No sideways scrolling on a phone; every change is in the developer's log.
      expect(await page.evaluate(() => document.documentElement.scrollWidth <= window.innerWidth)).toBe(true);
      const log = await (await request.get("/api/dev/audit", { headers: { Authorization: `Bearer ${await tokenFor(DEV)}` } })).json();
      expect(log[0]).toMatchObject({ action: "tag.update", email: ACCESS.email });
      expect(log[1]).toMatchObject({ action: "scan.assign", email: ACCESS.email });
    });
  });
});
