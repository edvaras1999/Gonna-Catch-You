# Gonna Catch You — Skyrim Legendary Edition

A native SKSE plugin for Skyrim Legendary Edition (runtime 1.9.32, SKSE 1.7.3). The goal is to let humanoid NPCs and creatures pursue the player through traversal that ordinary Skyrim pathing does not handle well.

## Project status

This repository is the clean local starting point. The previous prototype is treated as research material; it is not part of this build.

**Current milestone:** animated jumps and forced drops for stalled melee pursuers and followers outside combat. The plugin sends Skyrim's humanoid jump and landing graph events, applies the FluidMotionNPC jump-start/fall/land pose clips to the NPC skeleton, and drives the actor through the planned arc. A downward height difference triggers a descending jump. Hostile-in-combat status still does not prove the player is the actor's exact target, and followers in combat are skipped. Test the jump and drop on 1.5–2m obstacles and share `Documents\My Games\Skyrim\SKSE\GonnaCatchYou.log` afterward.

## Build and install

Run `tools\Build-LE.ps1` from PowerShell. Provide the extracted SKSE source root with `-SdkRoot`, or provide the official SKSE 1.7.3 source archive with `-SdkArchive`. Visual Studio 2022 Build Tools with the C++ workload is required.

The build writes an installable ZIP to `out\GonnaCatchYou-LE-install.zip`. It contains a `Data` folder at its root, ready for Mod Organizer 2. The package includes the three required jump-pose clips and their GPL-3.0 attribution and notices, alongside the compiled DLL and default INI.

Game requirements: Skyrim Legendary Edition 1.9.32 and SKSE 1.7.3.

Source code and build files: [Gonna Catch You on GitHub](https://github.com/edvaras1999/Gonna-Catch-You). The project and included jump-pose adaptation are licensed under GPL-3.0; the original FluidMotionNPC attribution is in `NOTICE-FluidMotionNPC.md`.

## References

See [docs/REFERENCES.md](docs/REFERENCES.md) for the source inventory, intended use, and license notes. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the planned module boundaries.
