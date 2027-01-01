<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# 孤胆车神：雄霸迈阿密 PC 版

**在 Windows 上用键盘和鼠标重返迈阿密。**

[![PC 版本](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | [Español](README_es.md) | [Français](README_fr.md) | [日本語](README_ja.md) | [한국어](README_ko.md) | [Português](README_pt.md) | [Русский](README_ru.md) | **[简体中文](README_zh-Hans.md)** | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="游戏主菜单" width="49%"> <img src="../gmv-drive.png" alt="火焰涂装的跑车驶过海湾，对岸的高楼倒映在水面上" width="49%">

</div>

> [!NOTE]
> **特别感谢** [@Adriansyah101](https://github.com/Adriansyah101)。本次移植参考了作者的 [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) 项目。

## ✨ 主要特色

- 最高支持 **4K 分辨率**，可选 **30 或 60 FPS**、无边框全屏和垂直同步。切到后台时上限降至 30 FPS，最小化时降至 10 FPS。
- 超分辨率和帧生成可分别选择 **FSR 3 或 XeSS**，也可混用。帧生成支持 AMD Anti-Lag 2 或 Intel XeLL 低延迟技术，倍率取决于显卡，FSR 3 最高 2×，XeSS 最高 6×。
- 文字和 HUD 始终按输出分辨率绘制。可选 **SMAA 1x Ultra** 或 **4× MSAA**，后者自动启用 A2C，平滑树叶和围栏边缘。各向异性过滤最高支持 **16×**。
- **增强反射**恢复原版车身环境贴图，并为车漆和泛起波纹的海面加入实时屏幕空间反射。
- **昼夜光照**还原太阳、月亮和光晕，入夜后路灯和建筑窗户逐渐亮起。还可开启人物与车辆动态阴影、距离雾与高度雾、环境光遮蔽（SSAO）和泛光（Bloom）。
- **视距和 NPC 密度**可分别调至 **4×**。提高视距会向远处延伸海面。提高密度会增加车流、行人和路边停放的车辆，车辆和行人出入视野时会淡入淡出。
- **交通 AI** 改善了转向、跟车和路口让行。遇到拥堵时，车辆会尝试倒车脱困，低速刹停也更平稳。
- 支持斜向移动、持枪奔跑和鼠标原始输入。驾驶时，停止移动鼠标 3 秒后镜头平滑回正。小地图会标出附近的武器店、租车点和修车店。
- 按 **F6** 查看场景深度和相机参数，按 **F7** 查看运动矢量。

<a name="requirements"></a>

## 💻 系统要求

- Windows 10 或 11（x64），显卡须支持 Direct3D 12、Shader Model 6.0 和 4× MSAA，系统需具备 Media Foundation 和 H.264 解码器。
- 请自行准备合法获取的 **Gangstar: Miami Vindication 1.0.0 Mac 版（i386）**。仓库不含原版游戏文件。

## 📦 安装

**v1.1.0** 修复了连接 XInput 手柄后游戏可能在片头结束时闪退的问题。

下载 [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip)，或[从源码构建](#build)。

1. 将 ZIP 解压到有写入权限的文件夹。
2. 将完整的 `GangstarMV.app` 文件夹放在 `GangstarMV.exe` 旁边。
3. 运行 `GangstarMV.exe`。首次启动时会在本机生成 `GMV.AOT64.exe`。之后每次启动仍需保留原包。

升级时请将 ZIP 解压到新文件夹，把旧版的 `UserData\saves` 复制到新目录下的同一路径。请勿复制旧版的 `GMV.AOT64.exe`。

<details>
<summary>校验游戏文件</summary>

在解压目录运行 `.\GangstarMV.exe --inspect .\GangstarMV.app`，无需启动游戏即可校验原包。

要重新选择原包路径，请运行 `GangstarMV.exe --choose`。

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 游戏语言

游戏沿用原版语言文件。Windows 显示语言为中文时，启动器优先请求中文，其他情况下默认使用英语。新增的 **Graphics** 面板使用英文。

## 💾 存档与设置

更新前请备份 `UserData\saves`。游戏会在存档点保存进度。

| 文件 | 内容 |
| --- | --- |
| `Gangstar2.sav` | 游戏进度 |
| `Gangstar2.preferences` | 游戏内偏好设置 |
| `display.bin` | 分辨率与全屏状态 |
| `graphics.bin` | 帧率上限、垂直同步与画质设置 |

## 🎮 键鼠操作

| 操作 | 按键 |
| --- | --- |
| 移动或驾驶 | WASD |
| 奔跑 | Shift |
| 上下车 | F |
| 转动视角 / 瞄准 / 射击 | 移动鼠标 / 右键 / 左键 |
| 临时释放鼠标指针 | Alt |
| 打开地图或返回 | Esc |
| 确认或推进对白 | Enter / Space |
| 查看深度与相机参数 / 运动矢量 | F6 / F7 |

## 🖥️ 显示与图形

未保存分辨率时，屏幕纵向像素达到 1440 就默认使用 **2560 × 1440**，低于 1440 则使用 **1280 × 720**。可选分辨率为 1280 × 720、1920 × 1080、2560 × 1440 和 3840 × 2160。

| 菜单 | 设置（粗体为默认值） |
| --- | --- |
| Video | **窗口模式** · 30 / **60 FPS** · **垂直同步开启** |
| Graphics 1/4 | 超分辨率与帧生成**关闭** · **质量** / 平衡 / 性能 |
| Graphics 2/4 | **4× MSAA** · **16× 各向异性过滤** · 反射与阴影**开启** |
| Graphics 3/4 | 密度与视距 **2×** · 雾效与昼夜光照**开启** |
| Graphics 4/4 | 环境光遮蔽与泛光**开启** |

在 **设置 → 视频** 中点击「确定」应用更改。**设置 → Graphics** 中的更改会自动保存。开启超分辨率后，所选算法会接管抗锯齿。启用帧生成后，显示帧率可以高于渲染帧率上限。

<a name="build"></a>

## 🛠️ 从源码构建

将完整的 `GangstarMV.app` 文件夹放在仓库根目录。

需要 Visual Studio x64 C++20 工具和 MASM、包含 DXC 的 Windows SDK、CMake 3.25 或更高版本、Ninja 和 Rust（`x86_64-pc-windows-msvc`）。在仓库根目录打开 PowerShell，运行以下命令。

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>构建选项与可选 SDK</summary>

- 原包放在其他位置时，可运行 `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`。加上 `-Test` 可运行测试。
- 如需 FSR 3 或 XeSS，请在构建前将对应 SDK 放入 `sdk\FidelityFX-SDK-2.4.0` 或 `sdk\XeSS-SDK-3.0.2`。可用 `-SdkRoot` 指定其他父目录。
- 首次构建时，Cargo 会下载锁定版本的依赖。`GMV.AOT64.exe` 和 `translated.obj` 含翻译后的游戏代码，仅供本地使用。
- [构建 Windows 便携版](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 兼容性

构建时，翻译器会在本机将 Mac 主程序转换为 x64 代码。Windows 端使用 Direct3D 12 和 XAudio2 处理画面与声音。Gameloft Live 和「更多游戏」入口已禁用，尚未测试完整剧情。

## ⚖️ 许可协议

[MIT](../../LICENSE) 协议仅适用于本项目原创的移植代码。原版游戏、翻译后的游戏代码、美术资源、图标、截图和字体不在授权范围内。[第三方组件](../../THIRD_PARTY_NOTICES.md)沿用各自的许可协议。

本项目为非官方移植，与 Gameloft 无关。
