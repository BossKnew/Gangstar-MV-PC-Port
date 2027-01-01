<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# Gangstar: Miami Vindication pour PC

**Retrouvez Miami sous Windows avec un clavier et une souris.**

[![Version PC](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | [Español](README_es.md) | **[Français](README_fr.md)** | [日本語](README_ja.md) | [한국어](README_ko.md) | [Português](README_pt.md) | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="Menu principal" width="49%"> <img src="../gmv-drive.png" alt="Les tours de Miami se reflètent dans l’eau près d’une voiture ornée de flammes" width="49%">

</div>

> [!NOTE]
> **Un grand merci** à [@Adriansyah101](https://github.com/Adriansyah101), dont le projet [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) nous a servi de référence pour ce portage.

## ✨ Points forts

- Jouez **jusqu’en 4K à 30 ou 60 images/s**, avec plein écran sans bordures et synchronisation verticale. La limite passe à 30 images/s en arrière-plan et à 10 lorsque la fenêtre est réduite.
- Choisissez **FSR 3 ou XeSS** séparément pour la mise à l’échelle et la génération d’images. Selon la carte graphique, la génération d’images prend en charge AMD Anti-Lag 2 ou Intel XeLL et un multiplicateur allant jusqu’à 2× avec FSR 3 ou 6× avec XeSS.
- Les textes et l’interface restent à la résolution de sortie. Optez pour **SMAA 1x Ultra** ou **MSAA 4×** avec Alpha to Coverage pour lisser le feuillage et les clôtures. Le filtrage anisotrope va jusqu’à **16×**.
- Les **reflets améliorés** rétablissent les textures d’environnement d’origine des voitures et ajoutent des reflets en temps réel dans l’espace écran sur la carrosserie et les ondulations de la mer.
- L’**éclairage de jour et de nuit** rétablit le soleil, la lune et leurs halos. Les lampadaires et les fenêtres s’illuminent à la tombée de la nuit. Activez les ombres dynamiques des personnages et véhicules, le brouillard selon la distance et l’altitude, l’occlusion ambiante (SSAO) et le halo lumineux (Bloom).
- Réglez séparément la **distance d’affichage et la densité des PNJ** jusqu’à **4×**. La mer s’étend au loin. Une densité accrue ajoute des passants, des véhicules en circulation et des voitures garées. Piétons et véhicules apparaissent et disparaissent en fondu.
- L’**IA de la circulation** gère mieux les virages, les distances de sécurité et les priorités. Les voitures peuvent reculer pour se dégager et s’arrêtent plus en douceur à faible vitesse.
- Déplacez-vous en diagonale et sprintez l’arme à la main. La caméra utilise les données brutes de la souris et se replace derrière la voiture après trois secondes d’inactivité de la souris. La mini-carte indique les armureries, les loueurs de voitures et les garages à proximité.
- **F6** affiche la profondeur et les paramètres de la caméra, **F7** les vecteurs de mouvement.

<a name="requirements"></a>

## 💻 Configuration requise

- Windows 10 ou 11 (x64), Direct3D 12 avec Shader Model 6.0 et MSAA 4×, ainsi que Media Foundation avec décodage H.264.
- Votre propre copie légale de **Gangstar: Miami Vindication 1.0.0 pour Mac (i386)**. Les fichiers du jeu ne sont pas inclus.

## 📦 Installation

La **version 1.1.0** corrige un plantage qui pouvait survenir après la vidéo d’introduction lorsqu’une manette XInput était connectée.

Téléchargez [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) ou [compilez le code source](#build).

1. Extrayez le ZIP dans un dossier où vous disposez des droits d’écriture.
2. Placez le dossier `GangstarMV.app` au complet à côté de `GangstarMV.exe`.
3. Lancez `GangstarMV.exe`. Au premier démarrage, le programme crée `GMV.AOT64.exe` sur votre PC. Laissez `GangstarMV.app` à sa place.

Pour mettre le jeu à jour, extrayez le ZIP dans un nouveau dossier et copiez-y `UserData\saves`. Laissez le lanceur recréer `GMV.AOT64.exe`.

<details>
<summary>Vérifier les fichiers du jeu</summary>

Exécutez `.\GangstarMV.exe --inspect .\GangstarMV.app` dans le dossier décompressé pour vérifier les fichiers sans lancer le jeu.

Pour choisir un autre dossier, exécutez `GangstarMV.exe --choose`.

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 Langues

Le jeu utilise les fichiers de langue d’origine. Si Windows est en chinois, le portage demande le chinois en priorité. L’anglais sert de langue de repli. Le nouveau menu **Graphics** est en anglais.

## 💾 Sauvegardes et paramètres

Avant toute mise à jour, sauvegardez `UserData\saves`. Le jeu enregistre votre progression aux points de contrôle.

| Fichier | Contenu |
| --- | --- |
| `Gangstar2.sav` | Progression |
| `Gangstar2.preferences` | Préférences du jeu |
| `display.bin` | Résolution et mode plein écran |
| `graphics.bin` | Limite d’images par seconde, VSync et graphismes |

## 🎮 Commandes

| Action | Commande |
| --- | --- |
| Se déplacer ou conduire | WASD |
| Sprinter | Shift |
| Monter dans un véhicule ou en sortir | F |
| Regarder autour de soi / viser / tirer | Déplacer la souris / bouton droit / bouton gauche |
| Libérer temporairement le pointeur | Alt |
| Ouvrir la carte ou revenir en arrière | Esc |
| Confirmer ou faire avancer le dialogue | Enter / Space |
| Profondeur et caméra / vecteurs de mouvement | F6 / F7 |

## 🖥️ Affichage et graphismes

Sans résolution enregistrée, le jeu démarre en **2560 × 1440** sur les écrans d’au moins 1440 pixels de haut et en **1280 × 720** sur les autres. Les résolutions disponibles sont 1280 × 720, 1920 × 1080, 2560 × 1440 et 3840 × 2160.

| Menu | Paramètres (valeurs par défaut en gras) |
| --- | --- |
| Video | **Mode fenêtré** · 30 / **60 images/s** · **VSync activée** |
| Graphics 1/4 | Mise à l’échelle et génération d’images **désactivées** · **Qualité** / Équilibré / Performances |
| Graphics 2/4 | **4× MSAA** · **AF 16×** · Reflets et ombres **activés** |
| Graphics 3/4 | Densité et distance **2×** · Brouillard et éclairage jour/nuit **activés** |
| Graphics 4/4 | SSAO et Bloom **activés** |

Validez les modifications de **Options → Video** avec **OK**. **Options → Graphics** enregistre les réglages automatiquement. La mise à l’échelle prend en charge l’anticrénelage. La génération d’images peut dépasser la limite de rendu à l’écran.

<a name="build"></a>

## 🛠️ Compilation à partir des sources

Placez le dossier `GangstarMV.app` complet à la racine du dépôt.

Installez les outils C++20 x64 de Visual Studio avec MASM, le SDK Windows avec DXC, CMake 3.25 ou ultérieur, Ninja et Rust (`x86_64-pc-windows-msvc`). Ouvrez PowerShell à la racine du dépôt.

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>Options de compilation et SDK facultatifs</summary>

- Pour un autre emplacement, utilisez `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`. Ajoutez `-Test` pour lancer les tests.
- Pour activer FSR 3 ou XeSS, placez le SDK correspondant dans `sdk\FidelityFX-SDK-2.4.0` ou `sdk\XeSS-SDK-3.0.2` avant de compiler. Utilisez `-SdkRoot` pour préciser le dossier parent.
- À la première compilation, Cargo télécharge les versions spécifiées des dépendances. Gardez `GMV.AOT64.exe` et `translated.obj` sur votre ordinateur, car ils contiennent du code traduit du jeu.
- [Créer le ZIP pour Windows](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 Compatibilité

La compilation traduit localement l’exécutable Mac en code x64. Le portage utilise Direct3D 12 et XAudio2. Gameloft Live et More Games sont désactivés. La campagne n’a pas encore été testée dans son intégralité.

## ⚖️ Licence

La licence [MIT](../../LICENSE) couvre uniquement le code original du portage. Elle n’accorde aucun droit sur le jeu, son code traduit, ses illustrations, son icône, les captures d’écran ou les polices. Les [composants tiers](../../THIRD_PARTY_NOTICES.md) conservent leurs licences respectives.

Ce projet non officiel est indépendant de Gameloft.
