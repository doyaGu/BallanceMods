# TASSupport

Tested with the 32-bit Ballance Player 0.3.9 and official BML+ 0.3.14. Install `TASSupport.bmodp` in `ModLoader/Mods` and put recordings in `ModLoader/TASRecords`. Disable other TAS, contact-order and camera-turn mods to avoid applying the same fixes twice.

## Playback settings

Set `Misc.Enable` to `1` in `ModLoader/Configs/TASSupport.cfg` with the game closed. Existing values override the defaults below. Recording and playback read the `Replay` options at startup and restore the original state when they stop.

| Option | Default | Effect |
| --- | --- | --- |
| `Replay.Enabled` | 1 | Turns the other `Replay` options on or off as a group. |
| `Replay.VirtualCK` | 1 | Reconstructs the activation order of level modules when another mod allocates extra CK objects before level loading. |
| `Replay.StableContacts` | 1 | Orders movable contacts by CK object ID. Check for `CK order 1` in the log. Unsupported physics builds produce a warning and keep their original order. |
| `Replay.ResetPlayerForces` | 1 | Clears input force references and detaches collision sound listeners when the player body is removed during a transformation or respawn. |
| `Replay.GuardPrecision` | 1 | Restores the Player's x87 precision on the game thread while preserving rounding and exception masks. |
| `Replay.LosslessTurns264` | 0 | Uses a 249 ms quarter turn and restores exact axes at handover. Only enable for 264 Hz recordings with movement keys remapped at the turn. |
| `Misc.PlayThroughSettlement` | 1 | Keeps the recorded clock and remaining inputs from LevelFinish to PreEndLevel. If the movie ends during settlement, the player receives neutral input at the last valid frame duration. |

Set `Misc.PlayThroughSettlement` to `0` to stop at LevelFinish. Simultaneous recording retains that cutoff. Unfinished movies stop at EOF. Older recordings may depend on a different contact order. The reader detects legacy eight-byte frames and version 1 containers automatically. `Misc.LegacyMode` controls game script compatibility separately.

### Module activation order

On a cold start with Player 0.3.9 and BML+ 0.3.14, the reference object count just before level loading is 44,017. At this count the option does nothing. For a higher count with no free IDs, TASSupport observes dependency copies during loading and uses projected IDs to order pending module scripts. It temporarily changes script priorities and leaves actual CK IDs intact. Check the log for `Virtual CK extra`, `projected` and `corrected`.

This targets changes in startup allocation. A lower count or a nonempty free list skips the fix. Mods that change gameplay or allocate objects during level loading can still affect playback. To compare the same recording with the original activation order, set `Replay.VirtualCK` to `0` and restart the Player.

## Build and test

Run from the repository root using Visual Studio 2022 with Win32 C++ support. Set `BML_SDK` and `VIRTOOLS_SDK_PATH` to the [BML+ SDK](https://github.com/doyaGu/BallanceModLoaderPlus/releases/tag/v0.3.14) and Virtools SDK 2.1 directories.

```powershell
git submodule update --init TASSupport/minhook TASSupport/miniz
cmake -S . -B build-tas -G "Visual Studio 17 2022" -A Win32 `
  "-DBML_DIR=$env:BML_SDK/lib/cmake/BML" "-DVIRTOOLS_SDK_PATH=$env:VIRTOOLS_SDK_PATH" `
  "-DCMAKE_POLICY_VERSION_MINIMUM=3.5" -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DTASSUPPORT_BUILD_TESTS=ON
cmake --build build-tas --config Release --target TASSupport TASRecordTests
ctest --test-dir build-tas/TASSupport -C Release --output-on-failure
```

For an in-game check, pause during a ball change, resume with a direction held and respawn. Compare the player's motion and final energy across repeated playbacks. For lossless turns, compare the same motion against a fixed-view recording through the handover and respawn.
