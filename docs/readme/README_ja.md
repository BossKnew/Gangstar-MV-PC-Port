<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# ギャングスター：Miami Vindication PC 版

**Windows でキーボードとマウスを使い、再びマイアミの街へ。**

[![PC 版](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | [Español](README_es.md) | [Français](README_fr.md) | **[日本語](README_ja.md)** | [한국어](README_ko.md) | [Português](README_pt.md) | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="メインメニュー" width="49%"> <img src="../gmv-drive.png" alt="炎のペイントを施した車と、水面に映るマイアミの街並み" width="49%">

</div>

> [!NOTE]
> **謝辞**　PC への移植にあたり、[@Adriansyah101](https://github.com/Adriansyah101) さんのプロジェクト [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) を参考にしました。心より感謝します。

## ✨ 主な特徴

- **最大 4K、30 または 60 FPS** に対応。ボーダーレスフルスクリーンと垂直同期も選べます。バックグラウンドでは上限が 30 FPS、最小化すると 10 FPS になります。
- 超解像とフレーム生成には、それぞれ **FSR 3 または XeSS** を選択できます。フレーム生成時は対応環境で AMD Anti-Lag 2 または Intel XeLL が働きます。倍率は GPU によって異なり、FSR 3 では最大 2 倍、XeSS では最大 6 倍です。
- 文字と HUD は出力解像度で描画します。**SMAA 1x Ultra** と **4× MSAA** を選べます。MSAA では A2C で木の葉やフェンスの輪郭も滑らかになります。異方性フィルタリングは最大 **16×** です。
- **反射の強化**で車体の環境マップが復活。車の塗装や波打つ海面には、スクリーンスペース反射で周囲の景色がリアルタイムに映り込みます。
- **昼夜のライティング**で太陽、月、光輪が復活し、夕暮れには街灯や建物の窓が光り始めます。人物と車両の動的な影、距離と高さに応じた霧、環境遮蔽（SSAO）、ブルームも設定できます。
- **描画距離と NPC 密度**は個別に最大 **4 倍**まで調整できます。描画距離を伸ばすと海が遠くまで広がります。密度を上げると走行車両、歩行者、駐車車両が増え、車と歩行者は徐々に現れたり消えたりします。
- **交通 AI** がカーブ、車間距離、交差点での譲り合いに対応。道がふさがると車はバックして抜け出そうとします。低速からの停止も滑らかになりました。
- 斜め移動や武器を構えたままのダッシュが可能です。視点操作はマウスの Raw Input に対応し、運転中にマウスを 3 秒間動かさないと視点が車の後方に戻ります。ミニマップには近くの武器店、レンタカー店、修理工場が表示されます。
- **F6** で深度とカメラ情報、**F7** でモーションベクトルを確認できます。

<a name="requirements"></a>

## 💻 動作環境

- Windows 10 または 11（x64）、Direct3D 12、Shader Model 6.0、4× MSAA 対応の GPU、H.264 のデコードに対応した Media Foundation が必要です。
- 正規に入手した **Mac 版 Gangstar: Miami Vindication 1.0.0（i386）** をご用意ください。ゲーム本体は含まれていません。

## 📦 インストール

**v1.1.0** では、XInput 対応コントローラーを接続した状態でオープニング映像の終了後にゲームがクラッシュする不具合を修正しました。

[GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) をダウンロードするか、[ソースからビルド](#build)してください。

1. 書き込み可能なフォルダーに ZIP を展開します。
2. `GangstarMV.app` フォルダーを丸ごと `GangstarMV.exe` と同じ場所に置きます。
3. `GangstarMV.exe` を起動します。初回起動時に PC 上で `GMV.AOT64.exe` が生成されます。`GangstarMV.app` はそのまま残してください。

更新する場合は、ZIP を新しいフォルダーに展開し、旧版の `UserData\saves` をそこにコピーしてください。`GMV.AOT64.exe` は初回起動時にランチャーが新しく生成します。

<details>
<summary>ゲームファイルの確認</summary>

展開先のフォルダーで `.\GangstarMV.exe --inspect .\GangstarMV.app` を実行すると、ゲームを起動せずにファイルを確認できます。

場所を選び直すには `GangstarMV.exe --choose` を実行します。

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 対応言語

オリジナルの言語ファイルを使用します。Windows の表示言語が中国語の場合は中国語を優先し、それ以外は英語を使用します。新しい **Graphics** メニューは英語表記です。

## 💾 セーブデータと設定

更新前に `UserData\saves` をバックアップしてください。進行状況はチェックポイントで保存されます。

| ファイル | 内容 |
| --- | --- |
| `Gangstar2.sav` | ゲームの進行状況 |
| `Gangstar2.preferences` | ゲーム内の各種設定 |
| `display.bin` | 解像度とフルスクリーン設定 |
| `graphics.bin` | FPS 上限、垂直同期、画質設定 |

## 🎮 操作方法

| 操作 | キー・ボタン |
| --- | --- |
| 移動・運転 | WASD |
| ダッシュ | Shift |
| 車の乗り降り | F |
| 視点移動 / 狙う / 撃つ | マウス移動 / 右ボタン / 左ボタン |
| カーソルを一時的に解放 | Alt |
| マップを開く・戻る | Esc |
| 決定・会話を進める | Enter / Space |
| 深度とカメラ / モーションベクトル | F6 / F7 |

## 🖥️ 画面とグラフィックス

解像度が未設定の場合、画面の縦解像度が 1440 ピクセル以上なら **2560 × 1440**、それ未満なら **1280 × 720** で起動します。選べる解像度は 1280 × 720、1920 × 1080、2560 × 1440、3840 × 2160 の 4 種類です。

| メニュー | 設定（太字は初期値） |
| --- | --- |
| Video | **ウィンドウ表示** · 30 / **60 FPS** · **垂直同期オン** |
| Graphics 1/4 | 超解像とフレーム生成は**オフ** · **品質** / バランス / パフォーマンス |
| Graphics 2/4 | **4× MSAA** · **異方性フィルタリング 16×** · 反射と影は**オン** |
| Graphics 3/4 | 密度と描画距離は**2倍** · 霧と昼夜のライティングは**オン** |
| Graphics 4/4 | SSAO とブルームは**オン** |

**Options → Video** では **OK** で変更を適用します。**Options → Graphics** の設定は自動保存されます。超解像を有効にすると、選択した方式がアンチエイリアスも処理します。フレーム生成時は表示 FPS が描画上限を超える場合があります。

<a name="build"></a>

## 🛠️ ソースコードからのビルド

`GangstarMV.app` フォルダーを丸ごとリポジトリのルートに置きます。

Visual Studio の x64 用 C++20 ツールと MASM、DXC を含む Windows SDK、CMake 3.25 以降、Ninja、Rust（`x86_64-pc-windows-msvc`）が必要です。リポジトリのルートで PowerShell を開き、以下を実行します。

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>ビルドオプションと追加 SDK</summary>

- 別の場所にあるアプリを指定するには `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'` を実行します。`-Test` を加えるとテストも実行します。
- FSR 3 または XeSS を使う場合は、ビルド前に対応する SDK を `sdk\FidelityFX-SDK-2.4.0` または `sdk\XeSS-SDK-3.0.2` に置きます。親フォルダーは `-SdkRoot` で変更できます。
- 初回ビルド時に Cargo が指定バージョンの依存パッケージを取得します。`GMV.AOT64.exe` と `translated.obj` には変換後のゲームコードが含まれるため、ローカル環境でのみご利用ください。
- [Windows 用 ZIP の作成](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 互換性

ビルド時に Mac 版の実行ファイルをローカルで x64 コードに変換します。描画には Direct3D 12、音声には XAudio2 を使用します。Gameloft Live と More Games は無効です。全ストーリーの動作確認は済んでいません。

## ⚖️ ライセンス

[MIT](../../LICENSE) ライセンスの対象はこの移植用に独自に作成したコードのみです。ゲーム本体、変換後のゲームコード、アートワーク、アイコン、スクリーンショット、フォントの権利は含まれません。[サードパーティ製コンポーネント](../../THIRD_PARTY_NOTICES.md)にはそれぞれのライセンスが適用されます。

本プロジェクトは Gameloft とは独立した非公式の移植です。
