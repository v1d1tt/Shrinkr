# Extra: security audit fixes

A security audit of the repo found no high or medium problems and three low ones. This change fixes all three. There is no server, so most web checks (redirects, SSRF, SQL, CORS) do not apply. The audit looked at the extension's entry points instead.

## What was changed

1. **`connect-src 'self'` in the extension CSP** (`web/manifests/base.json`). The policy is now `script-src 'self' 'wasm-unsafe-eval'; object-src 'none'; connect-src 'self'`. The code never calls `fetch` itself, but Emscripten's loader does: it fetches `shrinkr.wasm` from the extension. That is a request to `'self'`, so it still works. Any other request (a bug, or a compromised dependency trying to send a file out) is now blocked by the browser. This backs the claim "files never leave your computer" with a rule the browser enforces, not only with our code.
2. **`npm audit` in CI** (`ci.yml`, `release.yml`), right after `npm ci`: `npm audit --omit=dev --audit-level=high`. It checks only runtime dependencies (there are none today, so it passes) and fails on a high or critical advisory. Dev tools are left out on purpose: they never ship in the extension.
3. **Dependabot** (`.github/dependabot.yml`): weekly pull requests for `npm` and `github-actions`.
4. **Actions pinned to a full commit SHA** in both workflows, with the tag in a comment (`uses: actions/checkout@<sha> # v7`). A tag can be moved to other code; a SHA cannot. Dependabot updates the SHA and the comment together.

## Why only `connect-src`

Manifest V3 limits `script-src`, `object-src` and `worker-src`, but other directives are free. We checked each use of the page:

- `<img>` and `<video>` previews use `blob:` URLs. That is `img-src` and `media-src`, which we do not set, so they stay open. No code calls `fetch` on a `blob:` URL (that would need `blob:` in `connect-src`).
- Workers load from the extension (`worker-src` is not changed).
- `createImageBitmap`, WebCodecs and `OffscreenCanvas` are not governed by `connect-src`.

So no other directive was needed. We confirmed it in a real Chromium: the Playwright tests load `dist/chrome` as an extension and run the gzip, image, media and codec-probe flows.

## How the SHAs were found

```bash
gh api repos/actions/checkout/git/ref/tags/v7          # object.type "commit": object.sha is the answer
gh api repos/<owner>/<repo>/git/tags/<sha>             # only if the type is "tag" (annotated): follow object.sha
gh api repos/<owner>/<repo>/commits/<tag> --jq .sha    # cross-check
```

## Interview questions

**Q: Why pin an action to a SHA when a tag like `v7` is easier to read?**
A: A tag is a pointer that the action's owner (or someone who takes over the account) can move. If it moves to malicious code, every workflow that uses the tag runs it, with our token. A commit SHA is a hash of the content, so it cannot change. The comment keeps it readable.

**Q: Why does `connect-src 'self'` matter for an app with no server?**
A: "No network calls" is true of our code today, but the CSP is what makes it true tomorrow too. If a dependency or a later change tried to send data out, the browser would refuse the request.

**Q: Why `--omit=dev` for the audit?**
A: Dev dependencies (esbuild, vitest, web-ext) build and test the extension but are not in it. An advisory in them cannot reach a user, and failing CI on it would only block unrelated work. Dependabot still proposes updates for them.
