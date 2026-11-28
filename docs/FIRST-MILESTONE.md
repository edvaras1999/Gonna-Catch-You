## Logging

The foundation writes `GonnaCatchYou.log` to `Documents\My Games\Skyrim\SKSE` and logs plugin startup plus SKSE game lifecycle messages. If the SKSE directory cannot be opened, the plugin still loads but no log file is written.

## Current behavior

The plugin verifies the Skyrim LE camera-state tables before installing a chained update hook. It performs active actor observation at most once per second.

Observation enumerates Skyrim LE high-process actor handles through `ProcessLists` (`0x012E32E8`; entries at `+0x28`, count at `+0x30`), resolving each handle with SKSE LE's reference lookup (`0x004A9180`). It tracks humanoids that are player teammates or are both in combat and hostile to the player. Hostility does not prove that the player is their current target; combat followers are therefore excluded from traversal. Ranged classification reads equipped weapon type only, never ammunition. Flee/death are logged and skipped.

The first movement experiment can give a single stalled melee pursuer or non-combat follower a vanilla `JumpUp` event and a bounded character-controller velocity. An actor must remain within 300–1,000 world units, be stalled for at least 2.5 seconds, be in the same cell as its target, and pass LE ray checks for the landing and full path. Any ray-confirmed landing plane with an upward normal is accepted; the fixed collision-layer allowlist was removed. Landing remains capped at 210 world units (about 3m) below the actor and 250 units above. When a low trajectory hits an obstacle, the planner tries up to four progressively higher arcs while respecting the rise cap. Only two starts are allowed per two-second window. Failed physics queries, steep landing surfaces, airborne controllers, ranged weapon state, fleeing/dead actors, and followers in combat are skipped. This is an initial experiment and still requires in-game validation.

The FreeRun LE source patches the player's animation-graph interface and attaches its parkour graph channel to the player. Sending its events to an NPC alone is therefore insufficient. This milestone still uses the game's `JumpUp` event; reusing FreeRun's parkour animation on NPCs needs actor-specific animation-graph integration and compatible behavior data.

The observer is capped at 1,024 active high-process handles and 48 tracked actors. Creatures are excluded and will be handled separately.

## In-game test

Use a separate save. First test with one melee enemy and a low obstacle or small ledge. Then test a follower outside combat. If stable, try a drop no higher than 3m. Do not start with groups or high drops. Check `Documents\My Games\Skyrim\SKSE\GonnaCatchYou.log` for `TRAV jump_start` and `TRAV skip` reasons, and send the log plus the exact obstacle/height if it fails. The DLL build does not prove the animation or movement works in the game.
