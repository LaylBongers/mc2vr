# Boot spawn queue (the black screen before the intros)

Per-address facts: plates on `SpawnQueue_PumpPass`, `SpawnQueue_Add`, `GameStateStack_QueueBootSpawns` in Ghidra.

- `GameState3_Update`'s entering phase pumps a spawn queue once per frame (`SpawnQueue_PumpPass`) until it is empty, then goes to running and the in-game shell starts rendering. The queue sits in the game-state stack object (`0x017bacc8`).
- Entries carry a **pass** number, which is an ordering priority. Each frame resolves the entries of the current pass. Once none of them is still waiting, the pass number goes down by one and the next pass's entries are issued. **One pass per frame, empty passes included.**
- Boot queues the `shell` at pass **−1000** and one asset at pass 0 (`GameStateStack_QueueBootSpawns`). Other callers use 0, −1 and 10. So boot spends ~1000 frames working through empty passes. Live: the first BeginScene is at carrier frame 1023 in every run, with or without an OpenXR runtime (2026-12-23).
- The stock game never notices. No Present happens during those frames, so nothing throttles them: the main loop spins at ~1400 Hz pre-render ([main_game_loop.md](main_game_loop.md)), and 1000 frames take well under a second.
- The carrier leaves frames that draw nothing unthrottled, as the stock game does ([pacing.md](../pacing.md#unpaced-cap)). Before that, they were held to the 120 Hz cap (~9 s) or to SteamVR's frame wait (~12 s or more). Live (2026-12-23, SteamVR): 0.84 s from the device-init Present to the first BeginScene.
