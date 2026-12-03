# app_game_runtime

Adapts `app_game` to the Raylib Lite Engine ABI v1 (`raylib_lite_game_module_v1_t`),
handling multi-ID pointer tracking, semantic keyboard actions, fixed-step view effects,
RGB565 vector rendering (`rps_view.c`), and diagnostic state JSON/hashing.

## Dependencies

- Public: `examples_common` (`raylib_lite_game_module.h`)
- Private: `app_game`, `raylib-lite-engine`

## Lifecycle & Input Contracts

- `app_game_runtime_module()` returns an immutable descriptor; never free it.
- Pointer input dynamically tracks the active `track_id` across changing browser/touch pointer IDs and releases cleanly when that track ends.
- Keyboard actions map `LEFT`/`RIGHT` (0/1) to focus movement, `CONFIRM` (2) to selection/advance, `PAUSE` (3) to pause toggle, and `RESET` (4) to reset/new match.
- `state_json` exports `phase`, `tick`, `round`, `player_score`, `cpu_score`, `draws`, `streak`, `best_streak`, `focused`, `player`, `cpu`, `outcome`, pointer state, and `state_hash`.
