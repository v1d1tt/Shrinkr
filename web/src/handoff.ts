// Hand a picked file from the popup to the tab it opens. Extension pages
// share one origin, so both see the same IndexedDB; a File is stored as a
// structured clone (no copy into an ArrayBuffer here). No permission is
// needed. The tab takes the entry once and deletes it. An entry that no
// tab takes (the tab never opened, or closed first) is deleted by the next
// page that loads, once it is older than HANDOFF_MAX_AGE_MS.
import type { ImageJob } from "./image-job.ts";
import type { GzMode } from "./jobs.ts";

export interface Handoff {
  files: File[];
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

// A tab opens within a second or two; one minute leaves room for a slow start.
export const HANDOFF_MAX_AGE_MS = 60_000;

export async function saveHandoff(h: Handoff, key = KEY): Promise<void> {
  await run("readwrite", (s) => s.put({ ...h, savedAt: Date.now() }, key));
}

// Delete every entry saved more than `maxAge` ms ago (or with no time).
export async function clearStaleHandoffs(maxAge = HANDOFF_MAX_AGE_MS): Promise<void> {
  const db = await open();
  await new Promise<void>((resolve, reject) => {
    const tx = db.transaction(STORE, "readwrite");
    const req = tx.objectStore(STORE).openCursor();
    req.onsuccess = () => {
      const cursor = req.result;
      if (!cursor) return;
      const savedAt = (cursor.value as { savedAt?: number }).savedAt;
      if (typeof savedAt !== "number" || Date.now() - savedAt > maxAge) cursor.delete();
      cursor.continue();
    };
    tx.oncomplete = () => {
      db.close();
      resolve();
    };
    tx.onerror = () => {
      db.close();
      reject(tx.error);
    };
  });
}

// The waiting file, or undefined. Removes it, so it is used once.
export async function takeHandoff(key = KEY): Promise<Handoff | undefined> {
  const h = await run<Handoff | undefined>("readonly", (s) => s.get(key));
  if (h) await run("readwrite", (s) => s.delete(key));
  return h;
}

// The media tab's video jobs use their own entry, with the target size.
export interface MediaHandoff {
  file: File;
  targetBytes: number;
}
const MEDIA_KEY = "media";

export async function saveMediaHandoff(h: MediaHandoff): Promise<void> {
  await run("readwrite", (s) => s.put({ ...h, savedAt: Date.now() }, MEDIA_KEY));
}

export async function takeMediaHandoff(): Promise<MediaHandoff | undefined> {
  const h = await run<MediaHandoff | undefined>("readonly", (s) => s.get(MEDIA_KEY));
  if (h) await run("readwrite", (s) => s.delete(MEDIA_KEY));
  return h;
}
// The same store for an image job (the image tab's own key).
export interface ImageHandoff {
  file: File;
  job: ImageJob;
}
export const saveImageHandoff = (h: ImageHandoff) => saveHandoff(h as unknown as Handoff, "image");
export const takeImageHandoff = () => takeHandoff("image") as Promise<ImageHandoff | undefined>;
