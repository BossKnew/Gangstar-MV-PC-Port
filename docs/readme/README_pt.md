<div align="center">

<img src="../icon.png" alt="Gangstar: Miami Vindication" width="120" height="120">

# Gangstar: Miami Vindication para PC

**Volte a Miami no Windows com mouse e teclado.**

[![Versão para PC](https://img.shields.io/badge/release-v1.1.0-4de7ca?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/tag/v1.1.0)
[![Windows x64](https://img.shields.io/badge/platform-Windows%20x64-8cc8eb?style=for-the-badge&labelColor=313f53)](#requirements)
[![MIT](https://img.shields.io/badge/license-MIT-fa99eb?style=for-the-badge&labelColor=313f53)](https://github.com/BossKnew/Gangstar-MV-PC-Port/blob/main/LICENSE)

[English](../../README.md) | [Deutsch](README_de.md) | [Español](README_es.md) | [Français](README_fr.md) | [日本語](README_ja.md) | [한국어](README_ko.md) | **[Português](README_pt.md)** | [Русский](README_ru.md) | [简体中文](README_zh-Hans.md) | [繁體中文](README_zh-Hant.md)

<img src="../gmv-menu.png" alt="Menu principal" width="49%"> <img src="../gmv-drive.png" alt="Prédios de Miami refletidos na água ao lado de um carro com pintura de chamas" width="49%">

</div>

> [!NOTE]
> **Agradecimento especial** a [@Adriansyah101](https://github.com/Adriansyah101). Seu projeto [GangstarMiamiVindication-PC-Port](https://github.com/Adriansyah101/GangstarMiamiVindication-PC-Port) foi uma referência importante para esta adaptação.

## ✨ Destaques

- Jogue **em até 4K a 30 ou 60 FPS**, com tela cheia sem bordas e sincronização vertical. O limite cai para 30 FPS em segundo plano e para 10 FPS com a janela minimizada.
- Escolha **FSR 3 ou XeSS** de forma independente para a super-resolução e a geração de quadros. Dependendo da GPU, a geração de quadros permite usar AMD Anti-Lag 2 ou Intel XeLL e multiplicadores de até 2× com FSR 3 ou 6× com XeSS.
- Os textos e o HUD mantêm a resolução de saída. Escolha **SMAA 1x Ultra** ou **MSAA 4×** com Alpha to Coverage para suavizar as bordas de folhas e cercas. A filtragem anisotrópica chega a **16×**.
- Os **reflexos aprimorados** restauram os mapas de ambiente originais dos carros e acrescentam reflexos em tempo real no espaço da tela à pintura e às ondulações do mar.
- A **iluminação diurna e noturna** traz de volta o sol, a lua e seus halos. Ao anoitecer, os postes e as janelas se iluminam. Ative sombras dinâmicas de pessoas e veículos, neblina por distância e altura, oclusão de ambiente (SSAO) e brilho (Bloom).
- Ajuste a **distância de renderização e a densidade de NPCs** separadamente até **4×**. Ao aumentar a distância, o mar se estende até mais longe. Aumentar a densidade adiciona tráfego, pedestres e carros estacionados. Veículos e pedestres aparecem e desaparecem gradualmente.
- A **IA do trânsito** faz curvas melhores, mantém distância e dá preferência nos cruzamentos. Os carros podem dar ré para sair de congestionamentos e freiam mais suavemente em baixa velocidade.
- Mova-se na diagonal e corra com a arma em mãos. A câmera usa a entrada bruta do mouse e volta para trás do carro após três segundos sem movimento do mouse. O minimapa mostra lojas de armas, locadoras e oficinas próximas.
- Pressione **F6** para ver a profundidade e os dados da câmera ou **F7** para ver os vetores de movimento.

<a name="requirements"></a>

## 💻 Requisitos do sistema

- Windows 10 ou 11 (x64), Direct3D 12 com Shader Model 6.0 e MSAA 4×, além do Media Foundation com decodificação H.264.
- Uma cópia própria e legal de **Gangstar: Miami Vindication 1.0.0 para Mac (i386)**. Os arquivos do jogo não estão incluídos.

## 📦 Instalação

A **versão 1.1.0** corrige uma falha que podia fechar o jogo após a abertura quando havia um controle XInput conectado.

Baixe [GangstarMV-PC-1.1.0-Windows-x64.zip](https://github.com/BossKnew/Gangstar-MV-PC-Port/releases/download/v1.1.0/GangstarMV-PC-1.1.0-Windows-x64.zip) ou [compile o código-fonte](#build).

1. Extraia o ZIP para uma pasta com permissão de gravação.
2. Coloque a pasta `GangstarMV.app` inteira ao lado de `GangstarMV.exe`.
3. Execute `GangstarMV.exe`. Na primeira execução, o programa gera `GMV.AOT64.exe` no seu PC. Mantenha `GangstarMV.app` no mesmo local.

Para atualizar, extraia o ZIP em uma nova pasta e copie `UserData\saves` para ela. Deixe o inicializador gerar um novo `GMV.AOT64.exe`.

<details>
<summary>Verificar os arquivos do jogo</summary>

Execute `.\GangstarMV.exe --inspect .\GangstarMV.app` na pasta extraída para verificar os arquivos sem iniciar o jogo.

Para selecionar outra cópia, execute `GangstarMV.exe --choose`.

**SHA-256** · `Contents/MacOS/GangstarMV`

`3f8a8b3f7ff91f65e9f207fe5892e1bc37a1fa79d4b34abc9ee1d9b954c41933`

</details>

## 🌐 Idiomas

O jogo usa os arquivos de idioma originais. Quando o Windows está em chinês, a adaptação solicita primeiro o chinês e usa o inglês como alternativa. O novo painel **Graphics** está em inglês.

## 💾 Progresso e configurações

Antes de atualizar, faça uma cópia de `UserData\saves`. O jogo salva o progresso nos pontos de controle.

| Arquivo | Conteúdo |
| --- | --- |
| `Gangstar2.sav` | Progresso no jogo |
| `Gangstar2.preferences` | Preferências do jogo |
| `display.bin` | Resolução e tela cheia |
| `graphics.bin` | Limite de FPS, VSync e configurações gráficas |

## 🎮 Controles

| Ação | Controle |
| --- | --- |
| Mover-se ou dirigir | WASD |
| Correr | Shift |
| Entrar ou sair de um veículo | F |
| Olhar ao redor / mirar / atirar | Mover o mouse / botão direito / botão esquerdo |
| Liberar o cursor temporariamente | Alt |
| Abrir o mapa ou voltar | Esc |
| Confirmar ou avançar o diálogo | Enter / Space |
| Profundidade e câmera / vetores de movimento | F6 / F7 |

## 🖥️ Exibição e gráficos

Se não houver uma resolução salva, o jogo inicia em **2560 × 1440** em telas com pelo menos 1440 pixels de altura e em **1280 × 720** nas demais. Você pode escolher entre 1280 × 720, 1920 × 1080, 2560 × 1440 e 3840 × 2160.

| Menu | Configurações (padrões em negrito) |
| --- | --- |
| Video | **Modo janela** · 30 / **60 FPS** · **VSync ativada** |
| Graphics 1/4 | Super-resolução e geração de quadros **desativadas** · **Qualidade** / Equilibrado / Desempenho |
| Graphics 2/4 | **4× MSAA** · **AF 16×** · Reflexos e sombras **ativados** |
| Graphics 3/4 | Densidade e distância **2×** · Neblina e iluminação diurna e noturna **ativadas** |
| Graphics 4/4 | SSAO e Bloom **ativados** |

Clique em **OK** para aplicar as mudanças em **Options → Video**. As opções de **Options → Graphics** são salvas automaticamente. A super-resolução assume a suavização de bordas. Com a geração de quadros, a taxa exibida pode ultrapassar o limite de renderização.

<a name="build"></a>

## 🛠️ Compilar a partir do código-fonte

Coloque a pasta `GangstarMV.app` completa na raiz do repositório.

Instale as ferramentas de C++20 para x64 do Visual Studio com MASM, o SDK do Windows com DXC, CMake 3.25 ou posterior, Ninja e Rust (`x86_64-pc-windows-msvc`). Abra o PowerShell na raiz do repositório.

```powershell
.\Build.ps1
.\out\Release\GangstarMV.exe
```

<details>
<summary>Opções de compilação e SDKs opcionais</summary>

- Para usar outro caminho, execute `.\Build.ps1 -Bundle 'D:\Games\GangstarMV.app'`. Acrescente `-Test` para executar os testes.
- Para ativar o FSR 3 ou o XeSS, coloque o SDK correspondente em `sdk\FidelityFX-SDK-2.4.0` ou `sdk\XeSS-SDK-3.0.2` antes de compilar. Use `-SdkRoot` para indicar outra pasta principal.
- Na primeira compilação, o Cargo baixa as versões definidas das dependências. Mantenha `GMV.AOT64.exe` e `translated.obj` apenas no seu computador, pois contêm código traduzido do jogo.
- [Criar o ZIP para Windows](../../packaging/README.md) · `.\Build.ps1 -Portable -Test`

</details>

## 🧩 Compatibilidade

A compilação traduz o executável do Mac para x64 no seu computador. A versão para Windows usa Direct3D 12 e XAudio2. Gameloft Live e More Games estão desativados. A campanha ainda não foi testada por completo.

## ⚖️ Licença

A licença [MIT](../../LICENSE) cobre apenas o código original desta adaptação. Ela não concede direitos sobre o jogo, o código traduzido, a arte, o ícone, as capturas de tela ou as fontes. Os [componentes de terceiros](../../THIRD_PARTY_NOTICES.md) mantêm suas próprias licenças.

Este projeto não oficial é independente da Gameloft.
