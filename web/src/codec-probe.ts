// Codec check page: runs the WebCodecs probe in the page, then in a worker,
// and prints each result as it comes, as plain text that can be copied.
import { runProbe, type ProbeLine } from "./codec-probe-run.ts";

const out = document.getElementById("out")!;
const print = (text: string) => (out.textContent += `${text}\n`);
const line = (l: ProbeLine) => print(`${l.ok ? "OK  " : "FAIL"} ${l.name}: ${l.detail}`);

async function main(): Promise<void> {
  out.textContent = "";
  print(navigator.userAgent);
  print("");
  print("[page]");
  await runProbe(line);
  print("");
  print("[worker]");
  const worker = new Worker(new URL("codec-probe-worker.js", import.meta.url), { type: "module" });
  await new Promise<void>((resolve) => {
    worker.onerror = (e) => {
      print(`FAIL worker: ${e.message || "could not start"}`);
      resolve();
    };
    worker.onmessage = (e: MessageEvent<ProbeLine | null>) => {
      if (e.data) line(e.data);
      else resolve();
    };
  });
  worker.terminate();
  print("");
  print("done");
}

void main();
