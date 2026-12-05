## Logging

The foundation writes `GonnaCatchYou.log` to `Documents\My Games\Skyrim\SKSE` and logs plugin startup plus SKSE game lifecycle messages. If the SKSE directory cannot be opened, the plugin still loads but no log file is written.

## Current behavior

The plugin verifies the Skyrim LE camera-state tables before installing a chained update hook. It performs active actor observation at most once per second.

Observation enumerates Skyrim LE high-process actor handles through `ProcessLists` (`0x012E32E8`; entries at `+0x28`, count at `+0x30`), resolving each handle with SKSE LE's reference lookup (`0x004A9180`). It tracks humanoids that are player teammates or are both in combat and hostile to the player. Hostility does not prove that the player is their current target; combat followers are therefore excluded from traversal. Ranged classification reads equipped weapon type only, never ammunition. Flee/death are logged and skipped.

The current movement experiment starts a stalled melee pursuer or non-combat follower with `JumpDirectionalStart` (or `JumpDown` for a drop), applies a character-controller velocity, and sends `JumpFall` and `JumpLand` during the sequence. FluidMotionNPC's start/fall/land humanoid pose clips are played from the LE per-frame camera update. A downward target-height difference triggers a forced descending arc; the landing point is placed near the target. The actor must remain within 300–1,000 world units, be stalled for at least 2.5 seconds, and share a cell with its target. Obstacle detection uses one ray when the target is at roughly the same height; a blocked or unavailable query starts the jump. The previous floor sampling and multi-ray trajectory checks are removed for this animation-focused test. Only two starts are allowed per two-second window. Airborne controllers, ranged weapon state, fleeing/dead actors, and followers in combat are still skipped. This requires in-game validation.

The FreeRun LE source patches the player's animation-graph interface and attaches its parkour graph channel to the player. The current NPC jump therefore uses Skyrim's humanoid graph events and FluidMotionNPC pose clips, not FreeRun's player-bound parkour graph channel.

The observer is capped at 1,024 active high-process handles and 48 tracked actors. Creatures are excluded and will be handled separately.

## In-game test

Use a separate save. First test with one melee enemy jumping a low obstacle or small ledge. Then test a follower outside combat. Try a drop of about 1.5–2m. Check whether the NPC plays the start, falling, and landing animation while moving. Send `Documents\My Games\Skyrim\SKSE\GonnaCatchYou.log` and describe what the NPC did if the sequence does not happen. The DLL build does not prove the animation or movement works in the game.
