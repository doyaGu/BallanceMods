# TASSupport replay settings

This version runs on the **official BML+ 0.3.14** and x86 Ballance Player 0.3.9. The loader, original physics DLL and game assets on disk stay unchanged. Use a single copy of TASSupport. Disable separate contact order, camera turn and replacement TAS plugins for the same replay.

## Build on Windows

Use Visual Studio 2022 with Win32 C++ support, CMake, Virtools SDK 2.1 and the [BML+ 0.3.14 SDK](https://github.com/doyaGu/BallanceModLoaderPlus/releases/tag/v0.3.14). Run from the BallanceMods repository root with the two SDK paths set in the environment.

```powershell
git submodule update --init TASSupport/minhook TASSupport/miniz
cmake -S . -B build-tas -G "Visual Studio 17 2022" -A Win32 `
  "-DBML_DIR=$env:BML_SDK/lib/cmake/BML" "-DVIRTOOLS_SDK_PATH=$env:VIRTOOLS_SDK_PATH" `
  "-DCMAKE_POLICY_VERSION_MINIMUM=3.5" -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DTASSUPPORT_BUILD_TESTS=ON
cmake --build build-tas --config Release --target TASSupport TASRecordTests
ctest --test-dir build-tas/TASSupport -C Release --output-on-failure
```

Copy `build-tas/TASSupport/Release/TASSupport.bmodp` into `ModLoader/Mods`. Back up any previous plugin and configuration before replacing them. Movies go in `ModLoader/TASRecords`. The reader identifies a legacy compressed eight-byte frame file or a version 1 container from its header. The existing LegacyMode setting controls the gameplay compatibility path independently of the file format.

## Playback

Enable TAS with `Misc.Enable` when you want to record or play a movie. Contact ordering, input cleanup, x87 precision protection and timing through settlement are **on by default**. A saved setting of `0` still disables the corresponding option. When upgrading, check `ModLoader/Configs/TASSupport.cfg` with the game closed, especially if you previously disabled `Replay.Enabled` or `Misc.PlayThroughSettlement`.

The following example enables TAS with normal rendering. For automatic playback set AutoLoadTAS to a movie basename without the suffix and AutoLoadLevel to a number from 1 to 13.

```text
Misc {
    B Enable 1
    B Record 0
    B LegacyMode 1
    B PlayThroughSettlement 1
    I SkipRenderUntil 0
    B ExitOnDead 0
    B ExitOnFinish 0
}
Replay {
    B Enabled 1
    B StableContacts 1
    B ResetPlayerForces 1
    B GuardPrecision 1
    B LosslessTurns264 0
}
```

- **PlayThroughSettlement** keeps the movie's timing and remaining inputs from LevelFinish through PreEndLevel. At EOF after LevelFinish, input goes neutral and the last positive recorded delta is reused. An unfinished movie still stops at EOF. Simultaneous recording retains the original cutoff. Set this to `0` for the previous cutoff at LevelFinish. The settlement log reports energy and lives before the level bonus.
- **Replay.Enabled** controls the four replay fixes. They are latched when recording or playback starts. No active TAS means no contact, precision or camera changes.
- **StableContacts** replaces the address comparison for pairs of movable objects with a CK object ID comparison. It checks the original x86 physics code before applying a temporary change inside the game process. If the engine differs or another mod already replaced the comparison, the plugin logs a warning and skips it. Check for `CK order 1` in the log.
- **ResetPlayerForces** clears the old player body's input force references at OnUnphysicalize. It also stops any active Hit Sounds listeners still targeting that body. Unpausing during a transformation can otherwise leave the new ball using listeners for the removed ball. The normal game script attaches fresh listeners to the new body.
- **GuardPrecision** checks the x87 precision field on the game thread during timing and input processing, before physics, and during OnProcess. It preserves the rounding mode and exception masks. The initial precision is restored at playback stop.
- **LosslessTurns264** defaults to off. For movies authored for it at 264 Hz, the quarter turn takes 249 ms. The orientation is reconstructed from the previous axes and reset on respawn. Equivalent fixed-view inputs must remap the movement keys at handover. Enabling this option alone cannot convert a movie. It is not a guarantee for arbitrary frame rates, turn timings or custom camera graphs.

The contact and x87 changes target the original 32-bit Windows game. Deterministic ordering selects one branch of older recordings. An old movie may rely on another order and still fail to finish. Compare the same Player, loader, TAS settings and input bytes when diagnosing a mismatch.

## Replay regression checks

1. On level 7, pause just as the wooden ball starts transforming. Resume while holding two directions. Let the paper ball fall and respawn. Check that the loader reports the detached listeners and cleared handles, the Player log has no Sound_Manager collision detection error, and closing the game succeeds. Repeat from cold starts. A normally timed transformation should need no cleanup.
2. Play the same 264 Hz input through the finish with rendering skipped and with rendering enabled. With PlayThroughSettlement enabled, compare the recorded score at PreEndLevel.
3. Compare a fixed-view movie with an equivalent movie containing turns, using the matching turn setting for each. Check position, velocity, angular velocity, energy, lives and the in-game clock through respawn. Compare camera axes separately.
4. For a negative control, turn Replay.Enabled off before launch. Check that no replay fixes are reported and that normal playback still starts and stops.
