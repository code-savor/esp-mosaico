# ESP-Mosaico Apps

ESP-Mosaico (ESP32-S31, 480×480 R60 AMOLED)용 커스텀 앱 저장소입니다.

## 메인 앱

### 1. `dot_visualizer/` — 3-in-1 실시간 오디오 비주얼라이저
온보드 ES8311 마이크(`I2S0 RX`, 16 kHz)와 256포인트 Radix-2 FFT를 이용해 30 FPS로 반응하는 3종 풀스크린 비주얼라이저입니다.
- **3D Dot Equalizer (`3D DOT`)**: 12밴드 3D 아이소메트릭 보셀 큐브 + 하프톤 도트 음영 + 플로팅 피크 홀드 큐브 + 5종 컬러 테마(`VU METER` 높이 그라데이션 기본, `RAINBOW`, `CYBERPUNK`, `RETRO DOT`, `SUNSET`)
- **Vintage Analog VU Meter (`ANALOG VU`)**: 가우시안 텅스텐 백라이트 다이얼 + `-20 ~ +4 dB` 로그 스케일 + 2차 스프링-댐퍼 바늘 물리 + 3종 빈티지 램프(`WARM AMBER`, `HI-FI BLUE`, `STUDIO IVORY`)
- **Circular Halftone Dot Burst (`RADIAL DOT`)**: 40스포크 × 12링 원형 방사형 도트 비주얼라이저 + 4종 팔레트(`SPECTRUM`, `NEON CYBER`, `SOLAR FIRE`, `ICE AURORA`)
- **조작**: 좌우 슬라이드(뷰 전환) · 탭(테마/램프 변경) · 위/아래 스와이프(마이크 감도 조절) · 길게 누르기(`LIVE MIC` ↔ `DEMO BEAT`)

### 2. `party_games/` — 4-in-1 파티 게임팩
하나의 앱에 4가지 미니게임을 통합한 파티 게임팩입니다. (홈 화면 한/영 전환 지원)
- **카메라 가위바위보**: DVP 카메라 + AI 손동작 인식으로 CPU와 실시간 대결
- **콜라병 돌리기**: 3D 픽셀 콜라병을 터치로 돌려 멈춘 방향의 사람이 걸리는 게임
- **터치 가위바위보**: 터치 기반 빠른 1P vs CPU 운빨 게임
- **주사위 배틀**: 1~8명 멀티플레이 + IMU 흔들기 3D 픽셀 주사위 대결

### 3. `mo_agent/` — AI 음성·비전·웹 검색 어시스턴트 (Mo Agent)
온보드 ES8311 마이크/스피커, 좌측 마그네틱 DVP 카메라(`SC101IOT`/`OV3640`), Wi-Fi를 결합한 OpenAI 멀티모달 AI 에이전트입니다.
- **음성 파이프라인**: 16 kHz 녹음(길게 누르기 / 탭 토글 / 전면 AI 물리 버튼) → OpenAI STT(`gpt-4o-mini-transcribe` / `whisper-1`) → `/v1/responses`(`gpt-6-luna` 기본, reasoning effort 조절) → 24 kHz PCM 스트리밍 TTS
- **카메라 Vision**: 좌측 DVP 카메라 스냅샷 + 하드웨어 JPEG 인코딩 + 화면 88×88 실시간 썸네일 표시 (`SC101IOT` PCLK 보정 및 3-버퍼 재시도 적용)
- **실시간 웹 검색**: OpenAI `web_search` 툴 연동(한국어 모드 지역 `KR`, `[WEB]` 배지 표시, 설정 메뉴 ON/OFF)
- **스마트 멀티 Wi-Fi 로밍 & 모바일 QR 설정**: 기본/보조 Wi-Fi 자동 Failover 및 재스캔, 기기 내 1-tap SSID 전환, SoftAP + mDNS(`mo-agent.local/setup`) 모바일 포털로 API Key·Wi-Fi·모델 설정
- **캐릭터 UI & 설정**: 스무스 벡터 스마일리(시선 IMU 추적, 휘파람·꾸벅꾸벅 졸기·당황 땀방울 감정 표현, 촬영 시 카메라 눈), 원형 하단 도크(카메라/마이크/TTS), 인라인 볼륨 슬라이더 & 한/영 전환

> **참고**: `dice_game/`과 `rps_game/`은 위 `party_games/`로 통합하기 전에 제작한 초기 단일 프로토타입 폴더입니다.

## 빌드 및 실행 방법

`esp-mosaico-vibe` 워크스페이스의 `projects/` 아래에 원하는 프로젝트 폴더를 두고 `mosaico.py`로 시뮬레이션·빌드·설치합니다.

```bash
# 호스트 시뮬레이터 실행
python3 mosaico.py game sim --project projects/dot_visualizer

# ESP-Mosaico 펌웨어 빌드
python3 mosaico.py game build --project projects/dot_visualizer

# ESP-Mosaico 기기 설치
python3 mosaico.py iris system-update --project projects/dot_visualizer
```
