# 너울 (neoul)

Windows용 기타 앰프·페달 프로그램입니다. 한 화면에서 페달 12개, 앰프 두 칸, 장면 8개, 튜너·메트로놈·루퍼를 씁니다.
*A guitar amp and pedal rig for Windows: twelve built-in pedals, two amp slots for NAM captures or VST3 plug-ins,
eight scenes, tuner, metronome and looper on one screen.*

## 받아서 쓰기

[Releases](../../releases)에서 `neoul-<버전>.zip`을 받아 압축을 풀고 `설치.cmd`를 두 번 누릅니다. 바탕화면의 '너울'로 엽니다.
처음 열면 화면 곳곳을 짚어 주는 사용법이 나오고, 설정 › 화면 › '사용법 보기'로 다시 볼 수 있습니다.

- 내장 페달: GATE, COMP, 드라이브 7종(STR, KST, DBD, CPD, KLT, JRY, KOT), 공간계 나래(모듈레이션) · 결(딜레이) · 사이(리버브)
- 앰프 A · B: NAM 캡처(.nam), VST3 플러그인, 캐비닛 IR(.wav). 파일을 블록에 끌어다 놓아도 됩니다
- 어느 페달 자리에나 NAM 캡처나 VST3 플러그인
- 장면 8개, 프리셋과 뱅크, 단축키, 튜너, 메트로놈, 탭 템포, 루퍼
- 기본 프리셋 Factory Default(내장 페달만)

앰프 소리를 내는 NAM 캡처나 VST3 플러그인은 들어 있지 않습니다. 따로 구해서 넣어 주세요.
바뀐 점은 `CHANGELOG.md`에 있습니다.

## 직접 만들기 (Build)

필요한 것: Windows 10/11, Visual Studio 2022(C++ 데스크톱 개발), CMake 3.22 이상, Git.

```
git clone --recursive https://github.com/theniamstrong/neoul.git
cd neoul
cmake -B build -G "Visual Studio 17 2022" -A x64 -DEG_PUBLIC_EDITION=ON
cmake --build build --config Release --target EGEngine
```

결과는 `build/EGEngine_artefacts/Release/neoul.exe`입니다. `EG_PUBLIC_EDITION=ON`은 배포판과 같은 화면(예전 화면 없음,
처음 열 때 사용법)을 만듭니다. 자동 점검은 `--target EGHostCheck`로 만들어 실행합니다.

## 라이선스

너울은 [GNU Affero General Public License v3](LICENSE.md)를 따르는 자유 소프트웨어입니다. 아무 보증 없이 제공하며,
누구나 소스 코드를 받아 고치고 같은 조건으로 나눌 수 있습니다. 함께 쓰는 다른 소프트웨어는
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)에 있습니다.

페달 이름(STR, KST 등)은 줄임말이며 어떤 제품의 복제도 아닌 이 프로그램의 독자적인 모델입니다.
