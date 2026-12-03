# dice_game (주사위 배틀 / 3D Pixel Dice)

1–8 player pixel-art 3D Dice Battle game for ESP-Mosaico (480×480 RGB565 touchscreen + BMI270 IMU + speaker), built on Raylib Lite Engine (`0.1.1`).

## Features

1. **1–8 Player Setup**: Choose 1 to 8 players (`-` / `+` buttons or `A` / `D` keys) before starting.
2. **Real IMU Shake-to-Roll**: Shake ESP-Mosaico (`BMI270` accelerometer) to rattle the 3D dice in real time; when you stop shaking, the die rolls, bounces, and settles onto the winning face (`1–6`). Also supports holding the on-screen **`눌러서 흔들기 / HOLD TO SHAKE`** button or `Space` / `W` key in the simulator.
3. **Full Turn Memory & Winner Board**: Remembers every player's roll (`P1..P8`), highlights the leader live, and displays the crowned winner (or tie winners) with mini pixel dice cards on the final summary screen.
4. **Procedural Audio (14 WAV / embedded `.sound` cues)**:
   - Shake rattle (`shake_1..3`), tabletop roll (`roll_1..2`, `land`), UI blip (`select`), grand victory fanfare (`winner`)
   - **6 distinct result melodies** matched to each rolled number (`face_1` .. `face_6`)
5. **Chunky Pixel-Art 3D Cube**: Real-time 3D software-rasterized `56×56` (3× scaled) pixel-art cube with directional shading, 3D-projected pips (iconic red `1`), dark pixel outline, and bounce shadow.
6. **Korean / English Toggle (`한글 | EN`)**: Switch language anytime via the bottom-right **`한글 | EN`** pill or `F` key.

## Commands

```sh
# Host simulator (http://127.0.0.1:8460/)
PATH="$PWD/.venv/bin:$PATH" .venv/bin/python mosaico.py game sim --project projects/dice_game

# ESP32-S31 firmware build
PATH="/opt/homebrew/opt/python@3.12/libexec/bin:/opt/homebrew/bin:$PATH" \
  .venv/bin/python mosaico.py game build --project projects/dice_game --idf-path ~/esp/esp-idf-master

# Install to ESP-Mosaico via Vibe Mode / Iris
PATH="/opt/homebrew/opt/python@3.12/libexec/bin:/opt/homebrew/bin:$PATH" \
  .venv/bin/python mosaico.py iris system-update --project projects/dice_game
```
