<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# 孤膽車神：雄霸邁阿密 PC 版

**在 Windows 上用鍵盤和滑鼠重返邁阿密。**

[![PC 版本](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | [Español](README_es.md) | [Français](README_fr.md) | [日本語](README_ja.md) | [한국어](README_ko.md) | [Português](README_pt.md) | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | **[繁體中文](README_zh-Hant.md)**

<img src="../gmv-menu.png" alt="遊戲主選單" width="49%"> <img src="../gmv-drive.png" alt="火焰彩繪跑車行駛在海灣旁，對岸的高樓倒映在水面上" width="49%">

</div>

> [!NOTE]
> **特別感謝** [@Adriansyah101](https://github.com/Adriansyah101)。這次移植參考了作者的 [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) 專案。

## ✨ 主要特色

- 最高支援 **4K 解析度**，可選 **30 或 60 FPS**、無邊框全螢幕與垂直同步。切到背景時上限降至 30 FPS，最小化時降至 10 FPS。
- 超解析度與影格生成可分別選用 **FSR 3 或 XeSS**，也能混搭。影格生成支援 AMD Anti-Lag 2 或 Intel XeLL 低延遲技術，倍率依顯示卡而定，FSR 3 最高 2×，XeSS 最高 6×。
- 文字與 HUD 皆以輸出解析度繪製。可選 **SMAA 1x Ultra** 或 **4× MSAA**，後者會自動啟用 A2C，讓樹葉和圍欄的邊緣更平滑。非等向性過濾最高支援 **16×**。
- **增強反射**還原原版車身的環境貼圖，並為車漆和泛起漣漪的海面加入即時螢幕空間反射。
- **日夜光照**還原太陽、月亮與光暈，入夜後路燈和建築物的窗戶逐漸亮起。還可開啟人物與車輛的動態陰影、距離霧與高度霧、環境光遮蔽（SSAO）和泛光（Bloom）。
- **視距與 NPC 密度**可分別調至 **4×**。提高視距會讓海面延伸得更遠。提高密度會增加車流、行人和路邊停放的車輛，車輛與行人會淡入淡出。
- **交通 AI** 改善了轉彎、跟車和路口禮讓的行為。遇到堵塞時，車輛會嘗試倒車脫困，低速煞停也更平穩。
- 支援斜向移動、持槍奔跑及滑鼠原始輸入。開車時，停止移動滑鼠 3 秒後視角會平順地回到車後。小地圖會標示附近的武器店、租車站與修車廠。
- 按 **F6** 查看場景深度和攝影機參數，按 **F7** 查看運動向量。

<a name="requirements"></a>

## 💻 系統需求

- Windows 10 或 11（x64），顯示卡須支援 Direct3D 12、Shader Model 6.0 與 4× MSAA，系統需具備 Media Foundation 與 H.264 解碼器。
- 請自行準備合法取得的 **Gangstar: Miami Vindication 1.0.0 Mac 版（i386）**。本專案不含原版遊戲檔案。

## 📦 安裝

**v1.1.0** 修正了連接 XInput 控制器後遊戲可能在片頭結束時閃退的問題。

下載 [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip)，或[從原始碼建置](#build)。

1. 將 ZIP 解壓縮到有寫入權限的資料夾。
2. 將完整的 `GangstarMV.app` 資料夾放在 `GangstarMV.exe` 旁邊。
3. 執行 `GangstarMV.exe`。首次啟動時會在本機產生 `GMV.AOT64.exe`。之後每次啟動仍需保留原版遊戲。

升級時請將 ZIP 解壓縮到新資料夾，將舊版的 `UserData\saves` 複製到新資料夾下的相同路徑。請勿複製舊版的 `GMV.AOT64.exe`。

<details>
<summary>驗證遊戲檔案</summary>

在解壓縮後的資料夾執行 `.\GangstarMV.exe --inspect .\GangstarMV.app`，即可在不啟動遊戲的情況下驗證原版檔案。

若要重新選擇原版遊戲的路徑，請執行 `GangstarMV.exe --choose`。

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 遊戲語言

遊戲沿用原版語言檔。Windows 顯示語言為中文時，啟動程式會優先選用中文，其他情況下則預設使用英文。新增的 **Graphics** 面板使用英文。

## 💾 存檔與設定

更新前請備份 `UserData\saves`。遊戲會在存檔點儲存進度。

| 檔案 | 內容 |
| --- | --- |
| `Gangstar2.sav` | 遊戲進度 |
| `Gangstar2.preferences` | 遊戲內偏好設定 |
| `display.bin` | 解析度與全螢幕狀態 |
| `graphics.bin` | 影格率上限、垂直同步與畫質設定 |

## 🎮 操作方式

| 操作 | 按鍵 |
| --- | --- |
| 移動或駕駛 | WASD |
| 奔跑 | Shift |
| 上下車 | F |
| 轉動視角 / 瞄準 / 射擊 | 移動滑鼠 / 右鍵 / 左鍵 |
| 暫時釋放滑鼠游標 | Alt |
| 開啟地圖或返回 | Esc |
| 確認或繼續對話 | Enter / Space |
| 檢視深度與攝影機參數 / 運動向量 | F6 / F7 |

## 🖥️ 顯示與圖形

尚未儲存解析度時，螢幕垂直解析度達 1440 像素就預設使用 **2560 × 1440**，低於 1440 則使用 **1280 × 720**。可選解析度為 1280 × 720、1920 × 1080、2560 × 1440 和 3840 × 2160。

| 選單 | 設定（粗體為預設值） |
| --- | --- |
| Video | **視窗模式** · 30 / **60 FPS** · **垂直同步開啟** |
| Graphics 1/4 | 超解析度與影格生成**關閉** · **品質** / 平衡 / 效能 |
| Graphics 2/4 | **4× MSAA** · **16× 非等向性過濾** · 反射與陰影**開啟** |
| Graphics 3/4 | 密度與視距 **2×** · 霧效與日夜光照**開啟** |
| Graphics 4/4 | 環境光遮蔽與泛光**開啟** |

在 **Options → Video** 中按「確定」套用變更。**Options → Graphics** 會自動儲存設定。開啟超解析度後，所選演算法會接手反鋸齒處理。啟用影格生成後，顯示影格率可高於渲染上限。

<a name="build"></a>

## 🛠️ 從原始碼建置

將完整的 `GangstarMV.app` 資料夾放在專案根目錄。

需要 Visual Studio x64 C++20 工具與 MASM、含 DXC 的 Windows SDK、CMake 3.25 以上版本、Ninja 及 Rust（`x86_64-pc-windows-msvc`）。請在專案根目錄開啟 PowerShell，執行以下命令。

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>建置選項與選用的 SDK</summary>

- 若原版遊戲存放在其他位置，可執行 `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`。加上 `-Test` 可執行測試。
- 如需 FSR 3 或 XeSS，請先將對應的 SDK 放在 `sdk\FidelityFX-SDK-2.4.0` 或 `sdk\XeSS-SDK-3.0.2`。可用 `-SdkRoot` 指定其他上層目錄。
- 首次建置時，Cargo 會下載鎖定版本的相依套件。`GMV.AOT64.exe` 與 `translated.obj` 含轉譯後的遊戲程式碼，僅供本機使用。
- [建置 Windows 可攜版](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 相容性

建置時，轉譯器會在本機將 Mac 主程式轉為 x64 程式碼。Windows 端使用 Direct3D 12 與 XAudio2 處理畫面及音效。Gameloft Live 和「更多遊戲」已停用，尚未測試完整劇情。

## ⚖️ 授權條款

[MIT](../../LICENSE) 授權條款僅適用於本專案原創的移植程式碼。原版遊戲、轉譯後的遊戲程式碼、美術素材、圖示、螢幕截圖及字型不在授權範圍內。[第三方元件](../../THIRD_PARTY_NOTICES.md)各自適用原有的授權條款。

本專案為非官方移植，與 Gameloft 無關。
