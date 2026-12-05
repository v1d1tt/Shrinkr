// Small page helpers shared by the compress, verify, image and media panels.

// Chrome, Edge and Safari expose `chrome`; Firefox and Safari also expose
// `browser`. tabs.create needs no permission.
export type ExtensionApi = { runtime: { getURL(path: string): string }; tabs: { create(o: { url: string }): unknown } };

// Fill a <dl> with label/value lines. textContent only: file names and
// facts never become HTML.
export function fillFacts(dl: HTMLElement, facts: { label: string; value: string }[]): void {
  dl.replaceChildren(
    ...facts.flatMap(({ label, value }) => {
      const dt = document.createElement("dt");
      dt.textContent = label;
      const dd = document.createElement("dd");
      dd.textContent = value;
      return [dt, dd];
    }),
  );
}

// Accept a file from an <input type=file> or a drop on its label.
export function fileTarget(label: HTMLLabelElement, input: HTMLInputElement, onFile: (f: File) => void): void {
  filesTarget(label, input, (files) => onFile(files[0]));
}

// The same for one or more files (an <input type=file multiple>).
export function filesTarget(label: HTMLLabelElement, input: HTMLInputElement, onFiles: (files: File[]) => void): void {
  input.addEventListener("change", () => {
    const files = [...(input.files ?? [])];
    if (files.length > 0) onFiles(files);
  });
  label.addEventListener("dragover", (e) => {
    e.preventDefault();
    label.classList.add("over");
  });
  label.addEventListener("dragleave", () => label.classList.remove("over"));
  label.addEventListener("drop", (e) => {
    e.preventDefault();
    label.classList.remove("over");
    const files = [...(e.dataTransfer?.files ?? [])];
    if (files.length > 0) onFiles(files);
  });
}
