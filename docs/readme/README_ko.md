<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# Gangstar: Miami Vindication PC 버전

**Windows에서 마우스와 키보드로 마이애미를 누비세요.**

[![PC 버전](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | [Español](README_es.md) | [Français](README_fr.md) | [日本語](README_ja.md) | **[한국어](README_ko.md)** | [Português](README_pt.md) | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="메인 메뉴" width="49%"> <img src="../gmv-drive.png" alt="불꽃무늬 자동차와 수면에 비친 마이애미의 고층 빌딩" width="49%">

</div>

> [!NOTE]
> 이식 작업에 많은 도움이 된 [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) 프로젝트의 개발자 **[@Adriansyah101](https://github.com/Adriansyah101) 님께 감사드립니다**.

## ✨ 주요 기능

- **최대 4K 해상도와 30 또는 60 FPS**, 테두리 없는 전체 화면, 수직 동기화를 지원합니다. 백그라운드에서는 30 FPS, 최소화 상태에서는 10 FPS로 제한됩니다.
- 업스케일링과 프레임 생성에 각각 **FSR 3 또는 XeSS**를 선택할 수 있습니다. 프레임 생성 시 AMD Anti-Lag 2 또는 Intel XeLL을 지원합니다. GPU에 따라 FSR 3는 최대 2배, XeSS는 최대 6배까지 지원합니다.
- 텍스트와 HUD를 출력 해상도로 선명하게 표시합니다. **SMAA 1x Ultra** 또는 **4× MSAA**를 선택할 수 있으며, MSAA는 나뭇잎과 울타리에 알파 투 커버리지를 적용합니다. **최대 16배 이방성 필터링**도 지원합니다.
- **반사 효과**는 원작의 차량 환경 맵을 복원하고 차체와 물결에 실시간 화면 공간 반사를 더합니다.
- **낮과 밤 조명**으로 해와 달, 그 주변의 빛무리를 복원했습니다. 해 질 무렵에는 가로등과 건물의 창문에 불이 켜집니다. 사람과 차량의 동적 그림자, 거리와 높이에 따른 안개, SSAO, 블룸도 지원합니다.
- **가시거리와 NPC 밀도**를 각각 **최대 4배**로 높일 수 있습니다. 가시거리가 늘면 바다도 더 멀리 보입니다. 밀도를 높이면 통행 차량과 보행자, 주차된 차량이 늘어나며 차량과 보행자가 서서히 나타나고 사라집니다.
- **교통 AI**를 개선해 회전과 차간 거리 유지, 양보가 자연스러워졌습니다. 차가 막히면 후진으로 빠져나오며 저속에서 부드럽게 제동합니다.
- 대각선으로 이동하고 무기를 든 채 전력 질주할 수 있습니다. 카메라는 마우스 원시 입력을 사용하며 운전 중 마우스를 3초간 움직이지 않으면 차 뒤로 부드럽게 돌아옵니다. 미니맵에는 근처 총포상, 렌터카 업체, 정비소가 표시됩니다.
- **F6**으로 장면 깊이와 카메라 정보를, **F7**로 모션 벡터를 확인할 수 있습니다.

<a name="requirements"></a>

## 💻 시스템 요구 사항

- Windows 10 또는 11(x64), 셰이더 모델 6.0 및 4× MSAA를 지원하는 Direct3D 12, H.264 디코딩을 지원하는 Media Foundation이 필요합니다.
- 정식으로 구매한 **Mac용 Gangstar: Miami Vindication 1.0.0(i386)**이 필요합니다. 게임 파일은 포함되어 있지 않습니다.

## 📦 설치

**v1.1.0**에서는 XInput 컨트롤러를 연결한 상태에서 오프닝 영상이 끝나면 게임이 비정상적으로 종료될 수 있는 문제를 수정했습니다.

[GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) 파일을 내려받거나 [소스 코드로 빌드](#build)하세요.

1. 쓰기 권한이 있는 폴더에 ZIP 파일을 풉니다.
2. `GangstarMV.app` 폴더 전체를 `GangstarMV.exe`와 같은 위치에 놓습니다.
3. `GangstarMV.exe`를 실행합니다. 처음 실행할 때 PC에서 `GMV.AOT64.exe`를 생성합니다. `GangstarMV.app` 폴더는 그대로 두세요.

업데이트할 때는 새 폴더에 ZIP 파일을 풀고 이전 버전의 `UserData\saves` 폴더를 그 안에 복사하세요. 처음 실행할 때 런처가 `GMV.AOT64.exe`를 새로 생성합니다.

<details>
<summary>게임 파일 확인</summary>

압축을 푼 폴더에서 `.\GangstarMV.exe --inspect .\GangstarMV.app` 명령을 실행하면 게임을 시작하지 않고 파일을 확인할 수 있습니다.

다른 복사본을 선택하려면 `GangstarMV.exe --choose`를 실행하세요.

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 지원 언어

원작의 언어 파일을 사용합니다. Windows 표시 언어가 중국어이면 중국어를 우선 요청하고, 그 외에는 영어를 사용합니다. 새 **Graphics** 메뉴는 영어로 표시됩니다.

## 💾 저장 데이터 및 설정

게임 진행 상황은 체크포인트에서 저장됩니다. 업데이트 전에 `UserData\saves` 폴더를 백업하세요.

| 파일 | 내용 |
| --- | --- |
| `Gangstar2.sav` | 게임 진행 상황 |
| `Gangstar2.preferences` | 게임 내 환경 설정 |
| `display.bin` | 해상도와 전체 화면 모드 |
| `graphics.bin` | 프레임 제한, 수직 동기화 및 그래픽 설정 |

## 🎮 조작 방법

| 동작 | 조작 |
| --- | --- |
| 이동 또는 운전 | WASD |
| 전력 질주 | Shift |
| 차량 탑승 또는 하차 | F |
| 둘러보기 / 조준 / 발사 | 마우스 이동 / 오른쪽 버튼 / 왼쪽 버튼 |
| 마우스 커서 잠금 일시 해제 | Alt |
| 지도 열기 또는 뒤로 가기 | Esc |
| 확인 또는 다음 대사 | Enter / Space |
| 깊이와 카메라 정보 / 모션 벡터 확인 | F6 / F7 |

## 🖥️ 화면 및 그래픽

저장된 해상도가 없으면 화면의 세로 해상도가 1440픽셀 이상일 때 **2560 × 1440**으로, 그보다 낮을 때 **1280 × 720**으로 시작합니다. 1280 × 720, 1920 × 1080, 2560 × 1440, 3840 × 2160 중에서 선택할 수 있습니다.

| 메뉴 | 설정(기본값은 굵게 표시) |
| --- | --- |
| Video | **창 모드** · 30 / **60 FPS** · **수직 동기화 켜짐** |
| Graphics 1/4 | 업스케일링 및 프레임 생성 **꺼짐** · **Quality** / Balanced / Performance |
| Graphics 2/4 | **4× MSAA** · **16× AF** · 반사 및 그림자 **켜짐** |
| Graphics 3/4 | 밀도 및 가시거리 **2배** · 안개 및 낮과 밤 조명 **켜짐** |
| Graphics 4/4 | SSAO 및 블룸 **켜짐** |

**Options → Video**에서 변경한 설정은 **OK**로 적용합니다. **Options → Graphics**의 설정은 자동으로 저장됩니다. 업스케일링을 사용하면 기본 안티앨리어싱을 대체합니다. 프레임 생성을 켜면 표시 FPS가 렌더링 제한을 넘을 수 있습니다.

<a name="build"></a>

## 🛠️ 소스 코드로 빌드하기

저장소 루트에 `GangstarMV.app` 폴더 전체를 넣습니다.

MASM이 포함된 Visual Studio x64 C++20 빌드 도구, DXC가 포함된 Windows SDK, CMake 3.25 이상, Ninja, Rust(`x86_64-pc-windows-msvc`)를 설치하세요. 저장소 루트에서 PowerShell로 다음 명령을 실행합니다.

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>빌드 옵션 및 선택 사항인 SDK</summary>

- 다른 경로를 지정하려면 `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`을 사용하세요. `-Test`를 추가하면 테스트도 실행합니다.
- FSR 3 또는 XeSS를 사용하려면 빌드 전에 각 SDK를 `sdk\FidelityFX-SDK-2.4.0` 또는 `sdk\XeSS-SDK-3.0.2`에 넣습니다. `-SdkRoot`로 상위 폴더를 변경할 수 있습니다.
- 첫 빌드에서 Cargo가 잠금 파일에 지정된 의존성을 내려받습니다. `GMV.AOT64.exe`와 `translated.obj`에는 변환된 게임 코드가 포함되어 있으므로 로컬에만 보관하세요.
- [Windows용 ZIP 만들기](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 호환성

빌드 시 Mac 실행 파일을 로컬에서 x64 코드로 변환합니다. Windows에서는 Direct3D 12와 XAudio2로 그래픽과 사운드를 처리합니다. Gameloft Live와 More Games는 비활성화되어 있습니다. 캠페인 전체를 테스트하지는 않았습니다.

## ⚖️ 라이선스

[MIT](../../LICENSE) 라이선스는 이 프로젝트에서 직접 작성한 이식 코드에만 적용됩니다. 게임, 변환된 게임 코드, 아트워크, 아이콘, 스크린샷 및 글꼴에 대한 권리는 부여하지 않습니다. [타사 구성 요소](../../THIRD_PARTY_NOTICES.md)에는 각자의 라이선스가 적용됩니다.

Gameloft와 무관한 비공식 프로젝트입니다.
