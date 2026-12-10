# LeviMC catalog and release notes

This repository publishes the **Even-Better** catalog entry under
`github.com/kaaluxD/Even-Better`.

## Catalog metadata

- Keep `lip.toml` at the repository root.
- Target the Android ARM64 client with `side = "client"` and
  `platform = "android-arm64"`.
- The catalog display name is `Even-Better`; the installed mod name remains
  `EvenBetter` in `EvenBetter/manifest.json`.
- Keep the version in `lip.toml`, the manifest, and the GitHub release tag in
  sync when a new release is explicitly requested.

## Release package

The v1.4.1 package is published as `EvenBetter.mcmod` on the
[v1.4.1 release](https://github.com/kaaluxD/Even-Better/releases/tag/v1.4.1).
Release assets use that exact filename because it is part of the catalog
download URL. Do not rebuild or repackage a pre-verified package unless a new
build is requested.

Keep compiled `.so` files, `.mcmod` packages, and source `.zip` archives out of
the Git tree; attach installable packages to GitHub Releases instead.
