# AETHER-1 v2.0 — M-VAVE FM-1 4-Track Ambient Synthesizer (Drone + 3× Rings + Clouds + LFO Matrix)

**AETHER-1 v2.0**은 **M-VAVE FM-1** 포켓 신시사이저를 **4트랙 폴리포닉 앰비언트 신스**로 바꿔주는 커스텀 펌웨어입니다 (`charlesvestal/fm1-base` MPL-2.0 기반, 듀얼코어 360 MHz DSP).

- **Track 1 (`TR1 DRONE`):** 4종 앰비언트 드론 (Harmonic Pad / 5th Organ / Soft FM / Warm Fold + 드리프트)
- **Tracks 2~4 (Mutable Instruments Rings 영감 · 각 트랙 4-Voice 폴리포니):**
  - **TR2 `STRING` (기본):** Karplus-Strong 분산(Dispersion) & 커브드 브리지 스트링 (4보이스 화음 가능)
  - **TR3 `MEMBRA` (기본):** 따뜻한 우드 마림바 / 멤브레인 / 싱잉볼 모달 공명기 (4보이스)
  - **TR4 `SYMPAT` (기본):** 2현 커플링 심퍼세틱 스트링(최대 8현 공명 화음, 4보이스)
- **Master Bus (`MASTER FX`):** 글로벌 모핑 SVF 필터 + 64 KB 스테레오 핑퐁 딜레이 + **Clouds** (128 KB 풀버퍼, 비동기 그래뉼러 / 루핑 딜레이 / 스트레치 + Dattorro 리버브 + `REC` FREEZE)
- **2슬롯 LFO 모듈레이션 매트릭스:** 원하는 트랙의 원하는 파라미터에 독립 LFO 2개를 자유롭게 라우팅

---

## 1. 패널 조작법 (단일 베이스 세팅 · 프리셋 없음)

### 상단 인코더 3개 (어느 화면에서나 즉시 동작)
- **`SELECT`**: 트랙/믹서 선택 (`TR1 DRONE` → `TR2 STRING` → `TR3 MEMBRA` → `TR4 SYMPAT` → `MASTER FX` → **`4-TRK MIX`**)
- **`ALGO`**: **14종 스케일 즉시 변경** (`MIN PENT`, `MAJ PENT`, `DORIAN`, `LYDIAN`, `AEOLIAN`, `PHRYGIAN`, `MIXOLYD`, `MAJOR`, `HIRAJOSH`, `IN-SEN`, `IWATO`, `PELOG`, `SUS4 5TH`, `WHOLE TN`)
- **`PRESET`**: **근음(Root Key `C ~ B`) 즉시 변경** (프리셋 제거 → 깔끔한 단일 베이스 세팅 + `SAVE`로 현재 상태 저장)

### 하단 4노브 (`K1 ~ K4`) — 버튼별 페이지
| 버튼 | 페이지 | K1 | K2 | K3 | K4 |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **`HOME`** | 트랙 채널 믹서 *(4-TRK MIX: ALL VOL/CLD/MUTE)* | VOL | PAN | DLY S | CLD S |
| **`EDIT`** | **Rings 코어 1/2** *(재클릭: 2/2 보이스 설정)* | STRUCT | BRIGHT | DAMP | POS |
| **`ENV`** | **Rings 보이스 설정** *(TR1: Drone Algo/Cut/Width/Hold)* | MODEL (`STR/MEM/SYM`) | POLY (`1/2/4V`) | EXCITE | DETUNE |
| **`FX`** | Clouds 1/4 → 2/4 → Filter/Dly 3/4 → Mode 4/4 | Pos/Tex/Cut/CldMd | Size/FB/Reso/CldQ | Pitch/Rev/DlyT/Morph | Dens/Mix/DlyFB/DlyMx |
| **`LFO`** | **1/2 기본 설정** → **재클릭: 2/2 모듈레이션 대상 지정!** | SLOT (`LFO 1/2`) | RATE / **TARGET TRK** | SHAPE / **DEST PARAM** | DEPTH |
| **`SEQ`** | 1/2 폴리리듬 → 재클릭: 2/2 스케일 & 실시간 음정 랜덤 | BPM / ROOT | PROB / SCALE | STEPS / P-RND% | SEED / RANGE (`WALK·1~3OCT`) |
| **`GLO`** | 시스템 & 진단 (`CPU% / DUAL 360MHz / XRUN`) | THEME | DRN H | DLY TN | BASE INIT (초기화) |

---

## 2. 로컬 테스트
```bash
./tests/run_tests.sh
```
