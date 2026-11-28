# Gonna Catch You — Skyrim Legendary Edition

A native SKSE plugin for Skyrim Legendary Edition (runtime 1.9.32, SKSE 1.7.3). The goal is to let humanoid NPCs and creatures pursue the player through traversal that ordinary Skyrim pathing does not handle well.

## Project status

This repository is the clean local starting point. The previous prototype is treated as research material; it is not part of this build.

**Current milestone:** a conservative LE jump experiment is wired for stalled melee pursuers and followers outside combat. Physics queries must verify a clear arc and walkable landing; the maximum drop is about 3m. Hostile-in-combat status does not prove the player is the actor's exact target, and followers in combat are skipped. Follow the test steps in [docs/FIRST-MILESTONE.md](docs/FIRST-MILESTONE.md) and share `Documents\My Games\Skyrim\SKSE\GonnaCatchYou.log` afterward.

The first movement experiment is a bounded jump for stalled melee pursuers and non-combat followers. Every landing and arc must pass Skyrim LE physics checks, and drops are capped at about 3m. This experiment needs in-game validation before expanding to other humanoid actions. Creature flight, wall crawling, and burrowing remain separate later modules.

## Build and install

Run `tools\Build-LE.ps1` from PowerShell. Provide the extracted SKSE source root with `-SdkRoot`, or provide the official SKSE 1.7.3 source archive with `-SdkArchive`. Visual Studio 2022 Build Tools with the C++ workload is required.

The build writes an installable ZIP to `out\GonnaCatchYou-LE-install.zip`. It contains a `Data` folder at its root, ready for Mod Organizer 2. The packaging script expects the compiled DLL at `build\Release\GonnaCatchYou.dll` and includes the default INI and readme.

Game requirements: Skyrim Legendary Edition 1.9.32 and SKSE 1.7.3.

## References

See [docs/REFERENCES.md](docs/REFERENCES.md) for the source inventory, intended use, and license notes. See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the planned module boundaries.
