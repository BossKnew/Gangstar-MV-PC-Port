<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# Gangstar: Miami Vindication für PC

**Erkunde Miami unter Windows mit Maus und Tastatur.**

[![PC-Version](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | **[Deutsch](README_de.md)** | [Español](README_es.md) | [Français](README_fr.md) | [日本語](README_ja.md) | [한국어](README_ko.md) | [Português](README_pt.md) | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="Hauptmenü" width="49%"> <img src="../gmv-drive.png" alt="Miamis Skyline spiegelt sich im Wasser neben einem Wagen mit Flammenlackierung" width="49%">

</div>

> [!NOTE]
> **Besonderer Dank** gilt [@Adriansyah101](https://github.com/Adriansyah101). Das Projekt [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) war eine wertvolle Vorlage für diese Portierung.

## ✨ Highlights

- Spiele in **bis zu 4K mit 30 oder 60 FPS**. Randloses Vollbild und VSync sind verfügbar. Im Hintergrund sinkt das Limit auf 30 FPS, bei minimiertem Fenster auf 10 FPS.
- Wähle **FSR 3 oder XeSS** für Upscaling und Frame Generation unabhängig voneinander. Je nach GPU unterstützt die Frame Generation AMD Anti-Lag 2 oder Intel XeLL und bis zu 2× mit FSR 3 oder 6× mit XeSS.
- Text und HUD bleiben in der Ausgabeauflösung scharf. Wähle **SMAA 1x Ultra** oder **4× MSAA** mit Alpha-to-Coverage für Laub und Zäune. Die anisotrope Filterung reicht bis **16×**.
- **Verbesserte Reflexionen** stellen die ursprünglichen Umgebungstexturen der Fahrzeuge wieder her. Autolack und bewegte Wasserflächen spiegeln die Umgebung in Echtzeit per Screen Space Reflections.
- **Tag- und Nachtbeleuchtung** bringt Sonne, Mond und Lichthöfe zurück. Abends gehen Straßenlaternen und Fensterlichter an. Dazu kommen dynamische Schatten für Personen und Fahrzeuge, Entfernungs- und Höhennebel, SSAO und Bloom.
- Erhöhe **Sichtweite und NPC-Dichte** getrennt auf bis zu **4×**. Eine größere Sichtweite lässt das Meer weiter reichen. Bei höherer Dichte gibt es mehr Verkehr, Fußgänger und geparkte Autos. Fahrzeuge und Passanten werden sanft ein- und ausgeblendet.
- **Die Verkehrs-KI** lenkt präziser, hält Abstand und beachtet die Vorfahrt. Fahrzeuge können sich durch Zurücksetzen aus einem Stau lösen und kommen bei niedrigem Tempo sanfter zum Stehen.
- Laufe diagonal oder sprinte mit gezogener Waffe. Die Kamera nutzt rohe Mausdaten und schwenkt nach drei Sekunden ohne Mausbewegung hinter das Auto zurück. Die Minikarte zeigt Waffenläden, Autovermietungen und Werkstätten in der Nähe.
- **F6** zeigt Tiefenbild und Kameradaten, **F7** die Bewegungsvektoren.

<a name="requirements"></a>

## 💻 Systemanforderungen

- Windows 10 oder 11 (x64), Direct3D 12 mit Shader Model 6.0 und 4× MSAA sowie Media Foundation mit H.264-Decoder.
- Eine eigene, legal erworbene Kopie von **Gangstar: Miami Vindication 1.0.0 für Mac (i386)**. Die Spieldateien sind nicht enthalten.

## 📦 Installation

**Version 1.1.0** behebt einen Absturz, der nach dem Intro bei angeschlossenem XInput-Controller auftreten konnte.

Lade [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) herunter oder [kompiliere den Quellcode](#build).

1. Entpacke die ZIP-Datei in einen Ordner mit Schreibzugriff.
2. Lege den vollständigen Ordner `GangstarMV.app` neben `GangstarMV.exe` ab.
3. Starte `GangstarMV.exe`. Beim ersten Start wird `GMV.AOT64.exe` lokal erstellt. Lass `GangstarMV.app` an seinem Platz.

Entpacke die ZIP-Datei für ein Update in einen neuen Ordner und kopiere `UserData\saves` dorthin. Lass den Launcher `GMV.AOT64.exe` neu erstellen.

<details>
<summary>Spieldateien prüfen</summary>

Führe `.\GangstarMV.exe --inspect .\GangstarMV.app` im entpackten Ordner aus, um die Spieldateien zu prüfen, ohne das Spiel zu starten.

Mit `GangstarMV.exe --choose` kannst du einen anderen App-Ordner auswählen.

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 Sprachen

Die Portierung verwendet die Sprachdateien des Originals. Bei chinesischer Windows-Anzeigesprache wird zuerst Chinesisch angefordert, sonst Englisch. Das neue Menü **Graphics** ist auf Englisch.

## 💾 Spielstände und Einstellungen

Sichere vor einem Update den Ordner `UserData\saves`. Das Spiel speichert an Kontrollpunkten.

| Datei | Inhalt |
| --- | --- |
| `Gangstar2.sav` | Spielfortschritt |
| `Gangstar2.preferences` | Einstellungen im Spiel |
| `display.bin` | Auflösung und Vollbildmodus |
| `graphics.bin` | FPS-Limit, VSync und Grafikoptionen |

## 🎮 Steuerung

| Aktion | Steuerung |
| --- | --- |
| Bewegen oder fahren | WASD |
| Sprinten | Shift |
| Ein- oder aussteigen | F |
| Umsehen / zielen / schießen | Maus bewegen / rechte Taste / linke Taste |
| Mauszeiger vorübergehend freigeben | Alt |
| Karte öffnen oder zurück | Esc |
| Bestätigen oder Dialog fortsetzen | Enter / Space |
| Tiefenbild und Kamera / Bewegungsvektoren | F6 / F7 |

## 🖥️ Anzeige und Grafik

Ohne gespeicherte Auflösung startet das Spiel auf Bildschirmen ab 1440 Pixeln Höhe mit **2560 × 1440**, sonst mit **1280 × 720**. Zur Auswahl stehen 1280 × 720, 1920 × 1080, 2560 × 1440 und 3840 × 2160.

| Menü | Einstellungen (Standardwerte fett) |
| --- | --- |
| Video | **Fenstermodus** · 30 / **60 FPS** · **VSync ein** |
| Graphics 1/4 | Upscaling und Frame Generation **aus** · **Qualität** / Ausgewogen / Leistung |
| Graphics 2/4 | **4× MSAA** · **16× AF** · Reflexionen und Schatten **ein** |
| Graphics 3/4 | Dichte und Sichtweite **2×** · Nebel und Tag-/Nachtbeleuchtung **ein** |
| Graphics 4/4 | SSAO und Bloom **ein** |

Bestätige Änderungen unter **Options → Video** mit **OK**. **Options → Graphics** speichert sie automatisch. Upscaling übernimmt die Kantenglättung. Mit Frame Generation kann die angezeigte Bildrate über dem FPS-Limit liegen.

<a name="build"></a>

## 🛠️ Aus dem Quellcode kompilieren

Lege den vollständigen Ordner `GangstarMV.app` im Stammverzeichnis des Repositorys ab.

Du brauchst die x64-C++20-Tools von Visual Studio mit MASM, das Windows SDK mit DXC, CMake ab 3.25, Ninja und Rust (`x86_64-pc-windows-msvc`). Öffne PowerShell im Stammverzeichnis des Repositorys.

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>Build-Optionen und optionale SDKs</summary>

- Für einen anderen Speicherort nutze `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`. Mit `-Test` laufen auch die Tests.
- Für FSR 3 oder XeSS lege das jeweilige SDK vor dem Kompilieren in `sdk\FidelityFX-SDK-2.4.0` oder `sdk\XeSS-SDK-3.0.2` ab. Mit `-SdkRoot` änderst du das übergeordnete Verzeichnis.
- Beim ersten Build lädt Cargo die festgelegten Abhängigkeiten. `GMV.AOT64.exe` und `translated.obj` enthalten übersetzten Spielcode und sind nur für den lokalen Gebrauch bestimmt.
- [Windows-ZIP erstellen](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 Kompatibilität

Beim Kompilieren wird das Mac-Programm lokal in x64-Code übersetzt. Die Windows-Version nutzt Direct3D 12 und XAudio2. Gameloft Live und More Games sind deaktiviert. Die Kampagne wurde noch nicht vollständig getestet.

## ⚖️ Lizenz

Die [MIT](../../LICENSE)-Lizenz gilt nur für den eigens entwickelten Code dieser Portierung. Sie gewährt keine Rechte am Spiel, am übersetzten Spielcode, an Grafiken, Symbolen, Screenshots oder Schriften. Für [Drittanbieterkomponenten](../../THIRD_PARTY_NOTICES.md) gelten die jeweiligen Lizenzen.

Dieses inoffizielle Projekt ist unabhängig von Gameloft.
