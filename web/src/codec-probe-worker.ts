// Runs the WebCodecs probe inside a worker, where Shrinkr's jobs run. Each
// result is posted as soon as it is known; null means "finished".
import { runProbe } from "./codec-probe-run.ts";

void runProbe((line) => self.postMessage(line)).then(() => self.postMessage(null));
