# CustomQampaigns

CustomQampaigns is a Quest port of the PC mod Custom Campaigns. It adds community-authored mission maps to the standalone Beat Saber campaign interface. This project builds a native ARM64 QMOD using QPM, BSML, SongCore, and Scotland2. It is **not** a C#/BSIPA plugin.

## Game version

The `bs-cordl` dependency is `4503.*` (Beat Saber 1.45.3 bindings). A matching modded game, core libraries, and compatible dependencies are required; different Beat Saber versions are **not** interchangeable.

## Features

- Reads campaign folders or `.zip` archives from `/sdcard/ModData/com.beatgames.beatsaber/Mods/CustomCampaigns`.
- Displays mission maps and objectives using the in-game campaign screens.
- Resolves installed custom levels and downloads missing maps using BeatSaver or campaign-provided URLs.
- Tracks mission progress and unlock state.

Mission alternatives and PC-only cosmetic unlockables are identified by the menu but are not implemented on Quest.

## Building

From the repository root, run the **Build QMOD** workflow in GitHub Actions (it also runs on every push to `main`). The workflow resolves QPM dependencies, builds the ARM64 native library, packages a QMOD, and uploads the result as an artifact. The artifact named `CustomQampaigns-(UNZIP-for-QMOD).qmod` is an artifact container: extract its inner `.qmod` before installing.

To publish a release, set the version in `qpm.json`, update `release-notes.md`, then run **Build QMOD** with **Publish a release** ticked (pushing a matching tag such as `v0.1.0` works too).

For local builds, restore the QPM dependencies and run `pwsh build.ps1`. The exact NDK/dependencies in `qpm.json` are required.

## Code review notes

- Entries in `mapPositions` and `unlockGate` must be JSON objects. Invalid entries fail gracefully instead of reaching RapidJSON assertions.
- A mission with a pinned song hash must download that exact BeatSaver revision rather than an unrelated newer revision.
- Download extraction never targets the entire SongCore custom-level directory because of an empty sanitized folder name.
- An `allUnlocked` custom campaign only overrides progress checks for missions that belong to that campaign.

These are source-level fixes. A successful build and on-headset gameplay test are still required; this copy was not compiled against the Quest SDK in the editing environment.

## Credits and licenses

See `LICENSE` and the dependency/license notices in the full repository. This cleanup does not change ownership or license terms of the original project.
