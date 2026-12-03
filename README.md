# ESP-Mosaico Apps

ESP-Mosaico (ESP32-S31, 480×480 R60 AMOLED)용 커스텀 앱 모음 저장소입니다.

## 프로젝트 목록

### 1. `dot_visualizer/` — 3-in-1 실시간 오디오 비주얼라이저
온보드 ES8311 마이크(`I2S0 RX`, 16 kHz)와 256포인트 Radix-2 FFT를 이용해 30 FPS로 반응하는 3종 풀스크린 비주얼라이저입니다.
- **3D Dot Equalizer (`3D DOT`)**: 12밴드 3D 아이소메트릭 보셀 큐브 + 하프톤 도트 음영 + 플로팅 피크 홀드 큐브 + 5종 컬러 테마(`VU METER` 높이 그라데이션 기본, `RAINBOW`, `CYBERPUNK`, `RETRO DOT`, `SUNSET`)
- **Vintage Analog VU Meter (`ANALOG VU`)**: 베이킹된 가우시안 텅스텐 백라이트 다이얼 + `-20 ~ +4 dB` 로그 스케일 + 2차 스프링-댐퍼 바늘 물리 + 3종 빈티지 램프(`WARM AMBER`, `HI-FI BLUE`, `STUDIO IVORY`)
- **Circular Halftone Dot Burst (`RADIAL DOT`)**: 40스포크 × 12링 원형 방사형 도트 비주얼라이저 + 4종 팔레트(`SPECTRUM`, `NEON CYBER`, `SOLAR FIRE`, `ICE AURORA`)
- **조작**: 좌우 슬라이드(뷰 전환) · 탭(테마/램프 변경) · 위/아래 스와이프(마이크 감도 조절) · 길게 누르기(`LIVE MIC` ↔ `DEMO BEAT`)

### 2. `party_games/` — 4-in-1 파티 게임팩
- **카메라 가위바위보**: DVP 카메라 + AI 손동작 인식으로 CPU와 실시간 대결
- **콜라병 돌리기**: 3D 픽셀 콜라병을 터치로 돌려 멈춘 방향의 사람이 걸리는 파티 게임
- **터치 가위바위보**: 터치 기반 빠른 1P vs CPU 운빨 게임
- **주사위 배틀**: 1~8명 멀티플레이 + IMU 흔들기 3D 픽셀 주사위 대결
- 홈 화면 한/영(KO/EN) 전환 지원

### 3. `dice_game/` — 3D 픽셀 주사위 배틀 (단독 앱)
IMU 흔들기 감지 및 3D 픽셀 주사위 렌더링 단독 버전입니다.

### 4. `rps_game/` — 터치 가위바위보 (단독 앱)
터치 기반 가위바위보 단독 버전입니다.

## 빌드 및 실행 방법

`esp-mosaico-vibe` 워크스페이스의 `projects/` 아래에 원하는 프로젝트 폴더를 복사한 뒤 `mosaico.py`로 시뮬레이션·빌드·설치합니다.

```bash
# 호스트 시뮬레이터 실행
python3 mosaico.py game sim --project projects/dot_visualizer

# ESP-Mosaico 펌웨어 빌드
python3 mosaico.py game build --project projects/dot_visualizer

# ESP-Mosaico 기기 설치
python3 mosaico.py iris system-update --project projects/dot_visualizer
```
