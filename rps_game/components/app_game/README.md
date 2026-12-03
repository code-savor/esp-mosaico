# app_game

Pure C Rock-Paper-Scissors game model owning viewport layout, pointer hit-testing,
keyboard focus, match state machine (`CHOOSE -> SHOOT -> REVEAL -> MATCH_OVER`),
deterministic PRNG, and scoring/streak rules. It has no Raylib, RTOS, or ESP-IDF dependencies.

## Minimal Usage

```c
app_game_handle_t game = NULL;
const app_game_config_t config = {.width = 480, .height = 480, .seed = 0};
if (app_game_create(&config, &game) == APP_GAME_OK) {
    app_game_select_choice(game, APP_RPS_ROCK);
    app_game_update(game); /* 1 fixed tick (default 30 Hz) */
    app_game_snapshot_t snap = app_game_read(game);
    (void)snap;
    app_game_destroy(&game);
}
```

## Contracts

- **Ownership & Threading**: The creator owns the opaque `app_game_handle_t` and serializes all calls on one loop (no ISR or concurrent access).
- **Memory**: Only `app_game_create` and `app_game_destroy` allocate/free heap memory; all other calls are bounded in-memory operations.
- **Coordinates & Units**: Viewport dimensions and pointer coordinates are in pixels (clamped to `0..width-1`, `0..height-1`). Timers (`tick`, `phase_ticks`) are in fixed logic ticks (default 30 Hz).
- **Null Safety**: `app_game_create` rejects NULL arguments or zero dimensions; other functions safely treat a NULL handle as a no-op (`app_game_read(NULL)` returns zeroed snapshot).
