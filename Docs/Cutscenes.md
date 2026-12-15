# Cutscenes and Dialogs

The headless server advances the scene's gameplay timeline without a MovieSystem. Each client plays the scene locally. For graph placement and the boundary between the two timelines, see the [campaign FlowGraph specification](specs/0001-campaign-flowgraph-placement.md).

## Server side

- `Coop:PlaySequence` (from `Animations:PlaySequence`) runs the timeline on the server: trigger events and Hide/UnHide events (including physics, e.g. the Island shipwreck) execute there.
- Cutscene `ParticleEffect` events also drive the graph on the server like triggers (e.g. electricity killing guards in AWAKENING).
- `BasicEntity` objects (elevators, doors) and non-player actors moved by cutscene position tracks also move on the server. Otherwise the server AI stays where the scene began and players' hits miss what they see (Ascension chase Scout, Reckoning Warrior).
- `NO_AI` in cutscenes is not applied on the server.
- Cutscene (cinematic) Hide/UnHide events are applied by the server through `CCoopSceneEvents`; a skipped cutscene fast-forwards to its final frame state. Living actors are never hidden by scene events (see [Generator](Generator.md), `Coop:Disable`).

## Client side

- The client locks its cutscene to the server clock (`UpdateSceneClock`); otherwise a lagging or backgrounded window desynchronizes audio from visuals.
- The client's cutscene lags behind the server's (it holds the first second). If the client's playing cutscene is scheduled to perform the same Hide/UnHide within a few seconds, the server's visibility message waits for that frame; otherwise scene characters appear unanimated (T-pose).
- In multiplayer, `CameraSource` leaves the viewport at world origin; the cutscene camera is transferred by `CCoopIntro::UpdateCamera`.
- Weapons attached to cutscene entities are client-local props with their original GUID; cutscene fire uses `Coop:SceneFire`.
- `CCoopSceneSounds` keeps stop events effective for sounds started by entity script events when a scene ends early, and releases them with the level.

**Rule for new client effects scheduled by the server clock:** run them on the client's local cutscene clock and keep the clock locked to the server (`UpdateSceneClock`), as above.

## Players during cutscenes

- A player standing inside a moving cutscene object is carried by the client itself (`UpdatePlatformRide`); engine physics does not track animated platforms, so the player would clip and fall through.
- `NO_PLAYER` cutscenes: the client resets input every frame (`UpdateSceneFreeze`) and the server holds the player where the cutscene put them (`UpdateSceneHold`). Without the hold, a player walking with a stuck key would trigger post-cutscene triggers during the scene (this broke the frozen ship in Island).

## Skipping

Cutscenes are skipped by team vote. A skip yields `Aborted`, then `Done`, exactly like the original skip key.

## Dialogs

`Dialog:PlayDialog` becomes `Coop:PlayDialog`. The server sends one `eFlow_Dialog` per dialog; each client plays the script from its own `dialogs.xml` as `CDialogSession` does: a line's `delay` follows that line, and the next line waits for the client's own voice to start (1 s timeout) and to end. Network jitter, voice loading and dubbed lengths therefore never delay later lines. The server times the node's outputs (`CurLine`, `Done`) from its own `dialogs.xml`, generated using its selected voice archive. **Never send dialog lines one by one.**

For `Coop:Dialog`, each client plays the relayed voice from the speaker and the server times `Done` from the local `Voice` entry in `dialogs.xml`. Older maps can still supply `Duration` on the node. A missing duration completes on the next update.

Some `.dlg` lines (e.g. Island's `Hawker_*`) have no sound files in the original game; they stay silent.
