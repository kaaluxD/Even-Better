# LeviMC / LeviLauncher publishing notes

This repository publishes **Even Better** under the catalog ID
`github.com/kaaluxD/Even-Better`.

## Catalog entry

`lip.toml` must stay at the repository root. It targets the Android ARM64 client
and points to the `v{{version}}` GitHub Release asset. The icon is stored at
`EvenBetter/icon.png`.

## Version 1.4.1 package

- Keep the catalog version, `EvenBetter/manifest.json` version, and release tag
  synchronized (`1.4.1` / `v1.4.1`).
- Keep the manifest's on-device name as `EvenBetter`; it is intentionally distinct
  from the catalog display name, `Even-Better`.
- Attach the supplied prebuilt package to the `v1.4.1` release under the exact
  asset name `EvenBetter.mcmod`. The source archive calls it
  `EvenBetter-1.4.1.mcmod`; upload a byte-for-byte copy with the release asset
  filename `EvenBetter.mcmod` so the catalog URL resolves. Do not alter or
  repackage the package contents.
- Keep `side = "client"` and `platform = "android-arm64"` in `lip.toml`.

The source tree is in `EvenBetter/`. The `.mcmod` release asset is the installable
package; do not rebuild or repackage it for publication.
