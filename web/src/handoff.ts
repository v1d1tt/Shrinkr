// Hand a picked file from the popup to the tab it opens. Extension pages
// share one origin, so both see the same IndexedDB; a File is stored as a
// structured clone (no copy into an ArrayBuffer here). No permission is
// needed. The tab takes the entry once and deletes it.
import type { GzMode } from "./jobs.ts";

export interface Handoff {
  file: File;
  mode: GzMode;
}

const DB = "shrinkr";
const STORE = "handoff";
const KEY = "pending";

function open(): Promise<IDBDatabase> {
  return new Promise((resolve, reject) => {
    const req = indexedDB.open(DB, 1);
    req.onupgradeneeded = () => req.result.createObjectStore(STORE);
    req.onsuccess = () => resolve(req.result);
    req.onerror = () => reject(req.error);
  });
}

function run<T>(mode: IDBTransactionMode, fn: (store: IDBObjectStore) => IDBRequest<T>): Promise<T> {
  return open().then(
    (db) =>
      new Promise<T>((resolve, reject) => {
        const tx = db.transaction(STORE, mode);
        const req = fn(tx.objectStore(STORE));
        tx.oncomplete = () => {
          db.close();
          resolve(req.result);
        };
        tx.onerror = () => {
          db.close();
          reject(tx.error);
        };
      }),
  );
}

export async function saveHandoff(h: Handoff): Promise<void> {
  await run("readwrite", (s) => s.put(h, KEY));
}

// The waiting file, or undefined. Removes it, so it is used once.
export async function takeHandoff(): Promise<Handoff | undefined> {
  const h = await run<Handoff | undefined>("readonly", (s) => s.get(KEY));
  if (h) await run("readwrite", (s) => s.delete(KEY));
  return h;
}
