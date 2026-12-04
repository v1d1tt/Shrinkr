// A file handed from the popup to a tab waits in IndexedDB. If no tab ever
// takes it, it must not stay on the user's disk: any Shrinkr page that
// loads deletes hand-offs older than a minute.
import { expect, test } from "./fixtures.ts";

const keys = ["pending", "image", "media"];

test("an old hand-off that no tab took is deleted when a page loads", async ({ page, extensionId }) => {
  await page.goto(`chrome-extension://${extensionId}/popup.html`);
  // Store three left-over hand-offs, saved 2 minutes ago, and one fresh one.
  await page.evaluate(async (keys) => {
    const db = await new Promise<IDBDatabase>((ok, fail) => {
      const req = indexedDB.open("shrinkr", 1);
      req.onupgradeneeded = () => req.result.createObjectStore("handoff");
      req.onsuccess = () => ok(req.result);
      req.onerror = () => fail(req.error);
    });
    const tx = db.transaction("handoff", "readwrite");
    const file = new File(["private bytes"], "secret.txt");
    for (const k of keys) tx.objectStore("handoff").put({ file, mode: "fast", savedAt: Date.now() - 120_000 }, k);
    tx.objectStore("handoff").put({ file, mode: "fast", savedAt: Date.now() }, "fresh");
    await new Promise((ok) => (tx.oncomplete = ok));
    db.close();
  }, keys);

  await page.reload();
  await expect
    .poll(() =>
      page.evaluate(
        () =>
          new Promise<string[]>((ok) => {
            const req = indexedDB.open("shrinkr", 1);
            req.onsuccess = () => {
              const all = req.result.transaction("handoff").objectStore("handoff").getAllKeys();
              all.onsuccess = () => ok((all.result as string[]).sort());
            };
          }),
      ),
    )
    .toEqual(["fresh"]);
});
