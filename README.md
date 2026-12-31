# AETHER-1 — M-VAVE FM-1 4-Track Ambient Synthesizer

**AETHER-1**은 **M-VAVE FM-1** 포켓 신시사이저를 4트랙 앰비언트 머신으로 바꿔주는 커스텀 펌웨어입니다 (`charlesvestal/fm1-base` MPL-2.0 기반, 듀얼코어 360 MHz DSP).

- **Track 1 (`TR1 DRONE`):** 4종 앰비언트 드론 (Harmonic Pad / 5th Organ / Soft FM / Warm Fold + 2채널 드리프트 LFO)
- **Tracks 2~4 (`TR2 ELM-A`, `TR3 ELM-B`, `TR4 ELM-C`):** Mutable Instruments **Elements** 구조 기반 피지컬 모델링
  - 3종 Exciter: **Bow (활) / Blow (바람) / Strike (펠트 말렛 · 플럭 · 파티클)** + `APP_TOUCH` 건반 압력 표현
  - 3종 Resonator: **Modal (24모드 ZDF SVF) / String (Hermite 웨이브가이드) / Sympathetic (3현 공명)**
- **Master Bus (`MASTER FX`):** 글로벌 모핑 SVF 필터(LP↔BP↔HP) + 64 KB 스테레오 핑퐁 딜레이 + **Mutable Instruments Clouds** (128 KB 풀버퍼, 비동기 그래뉼러 / 루핑 딜레이 / 스트레치 + 4단 디퓨저 + 32 KB Dattorro 리버브 + **`REC` 전용 FREEZE**)

---

## 1. 패널 조작법 (FM-1 7인코더 · 14버튼 · 27건반)

### 상단 인코더 3개
- **`SELECT`**: 활성 트랙 선택 (`TR1 DRONE` / `TR2 ELM-A` / `TR3 ELM-B` / `TR4 ELM-C` / `MASTER FX`)
- **`ALGO`**: 선택 트랙의 모델 전환 (드론 4알고리즘 / Elements `MODAL · STRING · SYMPATH` / Clouds `GRANULAR · LOOP DLY · STRETCH`)
- **`PRESET`**: 6종 내장 앰비언트 씬 전환 (`MIST BOWLS`, `HOLLOW WIND`, `GLASS HALL`, `CELLO FOG`, `TAPE LOOPS`, `RAIN CHIMES`)

### 하단 4노브 (`K1 ~ K4`) — 버튼별 페이지
| 버튼 | 페이지 | K1 | K2 | K3 | K4 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **`HOME`** | 4트랙 믹서 *(재클릭: Pan/Send/Mute)* | TR1 Vol | TR2 Vol | TR3 Vol | TR4 Vol |
| **`EDIT`** | Elements Exciter *(재클릭: Timbre/Mallet)* | Bow | Blow | Strike | Contour |
| **`ENV`** | Elements Resonator *(TR1: Cut/Drift/W/Hold)* | Geometry | Brightness | Damping | Position |
| **`FX`** | Clouds 1/3 → 2/3 → Filter/Delay 3/3 | Pos / Tex / Cut | Size / FB / Reso | Pitch / Rev / DlyT | Dens / Mix / DlyFB |
| **`LFO`** | Drift & Quality | BPM | Drone Drift | Clouds Quality (`16ST/16MO/8ST/8MO`) | Filter Morph (`LP/BP/HP`) |
| **`SEQ`** | 4트랙 폴리리듬 시퀀서 *(16 흰 건반 스텝 입력)* | BPM | Prob % | Steps (4~16) | Randomize |
| **`GLO`** | 시스템 & 진단 (`CPU% / DUAL 360MHz / XRUN`) | Theme | Drone Hold | Delay Tone | Delay Mix |

### 전용 기능 버튼
- **`REC` 짧게 누르기:** **Clouds `FREEZE` 토글** (빨간 LED 점등)
- **`REC` 1.2초 길게 누르기:** BLE MIDI ON/OFF 토글
- **`PLAY`**: 4트랙 폴리리듬 앰비언트 시퀀서 재생/정지
- **`ARP`**: 제너레이티브 앰비언트 자동 음표 시딩 ON/OFF
- **`SAVE`**: 현재 4트랙 + Clouds + 시퀀서 전체 상태 Flash 저장
- **27건반 + `OCT- / OCT+`**: 선택 트랙 실시간 연주 (누르는 압력으로 Bow/Blow 세기 조절)
- **MIDI (USB / TRS / BLE):** Ch 1~4 → Track 1~4 직접 제어, Aftertouch → 압력, CC74 필터, CC91 리버브, CC93 Dry/Wet, CC64 Freeze

---

## 2. 로컬 Mac 테스트 (추가 설치 없음)
```bash
./tests/run_tests.sh
```
- 26개 순수 C99 DSP 단위 테스트 + SRAM 예산 검증 (`282.27 KB / 358 KB`)
- 공식 `fm1-base` Mac 호스트 시뮬레이터 22개 UI/오디오/Flash/MIDI 자동 검증 + 240×240 스크린샷 생성

---

## 3. 실기용 `.fwsc` 클라우드 빌드 & 안전한 FM-1 플래싱

### A. GitHub Actions에서 1클릭 `.fwsc` 빌드 (Mac에 Docker 설치 불필요)
1. GitHub에 새 저장소(예: `aether-fm1`)를 만들고 이 폴더를 푸시합니다:
   ```bash
   git remote add origin https://github.com/<본인아이디>/aether-fm1.git
   git push -u origin main
   ```
2. GitHub 저장소의 **Actions → `Build AETHER-1 Firmware (.fwsc + Web Emulator)`** 워크플로우가 자동 실행됩니다 (~2분 소요).
3. 완료 후 하단 **Artifacts → `AETHER-1-FM1-Firmware`**를 다운로드하면 아래 파일이 들어 있습니다:
   - `aether.fwsc` (듀얼코어 360 MHz + 자체 BLE MIDI + USB 24-bit 오디오 포함)
   - `aether-usb.fwsc` (BLE 제외, 최대 여유 RAM 버전)
   - `web-emulator/` (브라우저에서 바로 연주해 볼 수 있는 WASM 에뮬레이터)

### B. FM-1 실기 플래싱 안전 수칙 (필독!)
1. **반드시 순정 백업 먼저:** 플래싱 전에 [M-VAVE FM-1 공식 Workbench](https://open.m-vave.com/fm1-workbench)에서 기존 프로젝트·샘플을 백업해 두세요. (언제든 Workbench에서 순정 V15 펌웨어로 100% 복구 가능합니다.)
2. **USB-C 케이블 직접 연결:** 허브를 거치지 말고 Mac USB 포트에 안정적으로 연결하고 배터리 잔량이 50% 이상인지 확인하세요.
3. **플래싱:** Chrome/Edge 브라우저에서 `fm1-base` / 커뮤니티 WebOTA 업데이터(`FM-SWITCH for Mac` 또는 `open.m-vave.com` 호환 업데이터)를 열고 `aether.fwsc`를 선택해 업데이트합니다. 업데이트 중에는 절대 케이블을 뽑거나 전원을 끄지 마세요.
4. **첫 부팅 확인:** 화면에 `AETHER-1` 스플래시가 뜨고 `GLO` 버튼에서 `DUAL 360MHZ | XRUN 0`가 보이면 성공입니다!
