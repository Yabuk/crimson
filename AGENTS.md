# Crimson: notes for agents

A renderer as a Blood package (`package.blood` + `.blood` files). [README.md](README.md) explains it. Run `blood guide` for syntax and laws, `blood guide std` for the library.
Run `blood check` and `blood test . --release --timeout=300` after edits; four tests need a graphics card.

- **This repository is public.** Everything pushed to `main` is published. Nothing about projects of others that use it, in code, commits or pictures.
- It draws and solves what is drawn. It knows no rules of a game, and nothing here reads files a game owns.
- OpenGL calls or `platform/` changed: build and run on Linux and on Windows; the pictures match to within noise.
- Mesa's D3D12 driver under WSL: many small buffer updates in a frame hang it, and time stamps inside one batch are equal. Use the scatter upload and elapsed times.
- Performance: measure the old and the new in turn, at least three times each, on the same power source.
- What users notice goes into CHANGELOG.md under "Unreleased", in their words.

## Releases

`./release.sh dry X.Y.Z` runs every check and builds the assets without publishing; `./release.sh publish X.Y.Z` tags and creates the release. Patches (0.x.Y) go out once the checks
are green. A new minor version, and the first one, need the maintainer's word.
