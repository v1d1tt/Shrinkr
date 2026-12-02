// Background script, used only by builds without a popup (Safari: its popup
// cannot download, see flags.ts). The toolbar icon opens the page in a tab.
// action.onClicked fires only when the manifest has no default_popup.
type Api = {
  action: { onClicked: { addListener(fn: () => void): void } };
  runtime: { getURL(path: string): string };
  tabs: { create(o: { url: string }): unknown };
};
const api = ((globalThis as { browser?: Api }).browser ?? (globalThis as { chrome?: Api }).chrome)!;

api.action.onClicked.addListener(() => {
  void api.tabs.create({ url: api.runtime.getURL("popup.html?view=tab") });
});
