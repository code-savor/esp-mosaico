# Mosaico Party Games

A 4-in-1 retro **3D Pixel-Art Party Game Collection** built for **ESP-Mosaico (ESP32-S31)** with Camera AI hand-gesture recognition, touch flick physics, IMU shake detection, hardware haptics, and arcade SFX.

---

## Included Games (4-in-1)

1. **Camera AI Rock-Paper-Scissors (`카메라 가위바위보` / `CAMERA RPS`)**
   - Uses the onboard camera and on-device ESP-DL AI models (`hand_detect` + `hand_gesture_recognition`) to recognize your real Rock / Paper / Scissors hand pose in real time.
   - Play a tense 3-2-1 countdown First-to-3 match against a live animated 3D pixel-art CPU hand with frozen capture snapshots.
2. **3D Pixel Cola Bottle Spin (`콜라병 돌리기` / `SPIN BOTTLE`)**
   - True 3D pixel-art glass Cola bottle rendered with real-time Z-buffer shading, specular glass gleam, and fizzy sparks.
   - **Flick/swipe** around the tabletop in either clockwise or counter-clockwise direction (or tap the bottle / Spin button) — watch it decelerate with rhythmic 45° tick haptics until it points to the chosen person (1–12 o'clock spotlight).
3. **Touch Rock-Paper-Scissors (`터치 가위바위보` / `TOUCH RPS`)**
   - Classic quick-play First-to-3 Rock-Paper-Scissors duel with crisp arcade visuals and haptic feedback.
4. **3D Pixel Dice Battle (`주사위 배틀` / `DICE BATTLE`)**
   - Support for **1–8 players**! Shake your ESP-Mosaico (BMI270 IMU) to rattle and roll a real-time 3D pixel-art die with wall bounces, sparks, and automatic multi-player winner ranking.

## Highlights
- **Unified Arcade Pixel-3D Design**: Consistent dark-indigo/cyan/gold theme designed for the 480×480 R60 rounded OLED display.
- **Bilingual In-App UI (KO / EN)**: Switch between Korean (`한글`) and English (`EN`) cleanly from the Home screen.
- **Tactile Feedback**: Synchronized audio SFX and hardware haptic motor pulses across all four games.

---

## 한국어 요약
**ESP-Mosaico**용 4종 3D 픽셀아트 파티 게임 모음입니다.
- **카메라 가위바위보**: 온디바이스 AI 손인식으로 3·2·1 타이밍에 맞춰 실제 손동작으로 대결
- **콜라병 돌리기**: 3D 픽셀 유리 콜라병을 터치·스와이프로 돌려 멈춘 방향(1~12시)의 사람이 걸리는 게임
- **터치 가위바위보**: 빠르고 직관적인 3판 선승 가위바위보
- **주사위 배틀**: 1~8명 지원, 기기를 흔들어 3D 주사위를 굴리는 멀티플레이어 배틀

## 中文简介
专为 **ESP-Mosaico** 打造的 4 合 1 像素 3D 派对游戏合集：
- **AI 相机猜拳**：端侧 AI 实时识别剪刀/石头/布手势，与 3D 像素机械手进行三局两胜对决
- **3D 像素转可乐瓶**：滑动或轻触旋转 3D 玻璃可乐瓶，停下时高光指示 1–12 点钟方向的中选者
- **触控猜拳**：轻松爽快的经典三局两胜猜拳对战
- **摇一摇 3D 骰子**：支持 1–8 人轮流摇晃机身投掷 3D 像素骰子比拼高分
