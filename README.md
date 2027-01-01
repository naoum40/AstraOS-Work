<div align="center">

<img src="logo-astraos/logo-astraos.png" width="180">

# ✦ AstraOS

<br>

![Status](https://img.shields.io/badge/Status-OnWork-818cf8?style=for-the-badge)
![Version](https://img.shields.io/badge/Version-0.1.0-8b5cf6?style=for-the-badge)
![Base](https://img.shields.io/badge/Base-Debian-1793d1?style=for-the-badge)
![License](https://img.shields.io/badge/Code-GPLv3-blue?style=for-the-badge)

</div>

## 🌟 À propos d'AstraOS

**AstraOS** est un système d'exploitation Linux basé sur Debian, conçu pour le grand public avec une philosophie claire : **performance, élégance, indépendance**.

Inspiré par la stratégie Apple Silicon (verticalisation du stack), AstraOS possède sa propre couche d'interface construite en C et C++, tout en restant compatible avec l'écosystème Debian.

### 🎯 Objectifs

- 🚀 **Performance maximale** — ~1.5 Go de RAM au boot (vs 5 Go pour Windows 11)
- 🎨 **Glassmorphism natif** — Transparence, blur, animations fluides
- 🛡️ **Indépendance totale** — UI AstraOS propriétaire + backends agnostiques
- 🇫🇷 **Grand public francophone** — Locale FR par défaut, multi-langue à venir
- 🔓 **100% open source** — Licence GPLv3, code transparent

---

## ⚠️ État du projet

> 🚧 **AstraOS est en cours de développement actif.**
>
> La version actuelle est **0.1.0 (ISO 1)**

### 📍 Composants actuels et à venir

| Composant | Langage | Statut | ISO |
|---|---|---|---|
| Base Debian + Compositor | C/C++ (existant) | ✅ OK | ISO 1 |
| Boot loaders + branding | Bash + configs | **🔜 En Cours** | ISO 1 |
| Astra Shell | C + C++ | **🔜 En Cours** | ISO 2 |
| Welcome screen (typing animation) | C | 🔜 | ISO 2 |
| Apps système | C++ | 🔜 | ISO 3 |
| Astra Apps | C | 🔜 | ISO 4 |
| Widgets desktop | C | 🔜 | ISO 4 |
| Sticky Notes | C | 🔜 | ISO 4 |
| Jeux (Démineur, Morpion, Snake) | C | 🔜 | ISO 4 |
| Astra Defender (antivirus) | C | 🔜 | ISO 5 |
| Task Manager | C++ | 🔜 | ISO 5 |
| Astra Assistant (chatbot IA opt-in) | C + Rust (MCP) | 🔜 | ISO 6 |
| Astra Gaming Launcher (unifié) | C + Rust | 🔜 | ISO 7 |
| Calamares installer (branding) | C++ (existant) | 🔜 | ISO 7 |
| Multi-langue (FR/EN/ES/DE) | i18n | 🔜 | ISO 7 |

---

## 🛠️ Stack technique

### Couches du système

```
┌──────────────────────────────────────────────────────┐
│                      AstraOS                         │
├──────────────────────────────────────────────────────┤
│  INTERFACE UTILISATEUR                               │
│  C/C++ + toolkit graphique natif (Skia)              │
│  → dock, barre, launcher, lock screen                │
│  → apps natives, glassmorphism au niveau du rendu    │
├──────────────────────────────────────────────────────┤
│  COMPOSITEUR WAYLAND                                 │
│  cutefish-compositor → Astra Compositor (Phase 3)    │
│  → blur natif, tiling, workspaces, multi-monitor     │
├──────────────────────────────────────────────────────┤
│  SERVICES                                            │
│  session, daemons, D-Bus org.astraos.* (Phase 3)     │
├──────────────────────────────────────────────────────┤
│  BASE DEBIAN 13 (non modifiée)                       │
│  Linux kernel + systemd + apt                        │
│  PipeWire (audio) + NetworkManager                   │
│  Mesa drivers (AMD/Intel/NVIDIA)                     │
└──────────────────────────────────────────────────────┘
```

### Pourquoi C (own shell) ?

| Critère | Rust | C pur | TypeScript |
|---|---|---|---|
| Performance native | ✅ 100% | ✅ 100% | ❌ 60-70% |
| Safety mémoire | ✅ Borrow checker | ❌ Segfaults | ✅ GC |
| Pas de runtime | ✅ Binaire natif | ✅ Binaire natif | ❌ V8 ~80 Mo |
| Pas de GC | ✅ Ownership | ✅ Manuel | ❌ GC pauses |
| Glassmorphism | ✅ GTK4-rs | ✅ | ✅ AGS v2 |
| Écosystème Linux | ✅ Mature | ✅ Mature | ❌ Limité desktop |

**Comparaison RAM au boot** :
- Windows 11 : 5 Go
- Ubuntu (GNOME/JS) : 2.5 Go
- macOS Sonoma (Swift/ARC) : 2-3 Go
- **AstraOS** : **~1.5 Go** ✅ le plus économe

---

## 📦 Packs ISO disponibles

AstraOS proposera plusieurs ISO packs selon l'usage :

| Pack | Cible | Apps préinstallées |
|---|---|---|
| **Core** ⭐ | Base minimale AstraOS | Hyprland + apps custom AstraOS |
| **Developer** 🖥️ | Développeurs | Core + VSCodium + Dragon Code + Docker + Git + Rust toolchain |
| **Bureautique** 🏢 | Grand public pro | Core + LibreOffice (rien d'autre) |
| **Gaming** 🎮 | Gamers (phase 3+) | Core + Astra Gaming Launcher + WinVmX + Waydroid|
| **Illustrateur** 🎨 | Créatifs / Design | Core + Art Craft |
| **Ultra** 🌟 | Ultra | Core + Developer + Bureautique + Gaming|

## 🏗️ Architecture du repository

```
AstraOS-Work/
├── README.md · LICENSE (GPLv3) · AGENTS.md · CONTRIBUTING.md
├── docs/                          # architecture, building, design-rules,
│   │                                translating, upstream-pins.txt
│   └── images/architecture/       # diagrammes
│
├── cutefish-toolkit/              # toolkit UI natif (Skia) — socle de tout
├── cutefish-framework/            # bibliothèques clients (fichiers, PDF…)
├── cutefish-compositor/           # compositeur Wayland + shell
├── cutefish-core/                 # session, services, screen recorder
├── cutefish-dm/                   # écran de connexion
├── xdg-desktop-portal-cutefish/   # portails (capture, file chooser…)
├── qt-plugins/                    # thème Qt6 pour apps tierces
├── cutefish-computer-use/         # contrôle desktop par agent (MCP)
│
├── filemanager/                   # fichiers + bureau
├── settings/                      # paramètres système
├── terminal/ · text-editor/ · preview/ · video-player/
├── calculator/ · calendar/ · clock/ · disk-utility/ · system-monitor/
├── cutefish-installer/            # installateur (ISO Phase 4)
│
├── icons/ · wallpapers/ · looks/ · plymouth-theme/   # données visuelles
├── packaging/                     # debian/ (build.sh) · iso/ (Phase 4)
│
└── logo-astraos.png · logo-astraos-transparent.png
```
> ℹ️ Les dossiers portent encore leur nom upstream ; le renommage complet
> `cutefish-* → astraos-*` (code, binaires, icônes, fastfetch) est la Phase 3.
---

## 🚀 Installation & Build 

>Pour installer AstraOS recuperer le iso sur le site

## 🚀 Build

> 🚧 **Les builds ne sont pas encore publics.** La CI GitHub Actions
> (compilation automatique de chaque composant) arrive en Phase 2, l'ISO
> installable en Phase 4.

Le build local (machine Linux) passe par l'orchestrateur :

```bash
git clone https://github.com/naoum40/AstraOS-Work.git
cd AstraOS-Work/packaging/debian
./build.sh --list                # vérifier l'ordre de dépendance
./build.sh --install             # tout compiler dans le bon ordre
```

### Test de l'ISO

**Avec VirtualBox** (recommandé) :
1. Téléchargez l'ISO dans `out/`
2. Créez une nouvelle VM VirtualBox (Linux 64-bit, 4 Go RAM, 30 Go disque)
3. Montez l'ISO dans le lecteur CD virtuel
4. Boot → AstraOS démarre en live

---

## 🗺️ Roadmap

### Phase 1 — v1.0 (7 ISOs itératifs)

| ISO | Version | Contenu | Statut |
|---|---|---|---|
| ISO 1 | 0.1 | Base Debian + Compositeur + branding AstraOS | ✅  |
| ISO 2 | 0.2 | + Astra Shell + welcome typing animation | **🔜 En cours** |
| ISO 3 | 0.3 | + Apps système | 🔜 |
| ISO 4 | 0.4 | + AstraPass, Widgets, Sticky Notes | 🔜|
| ISO 5 | 0.5 | + Astra Defender, Task Manager, Performance Mode | ⏳ À venir |
| ISO 6 | 0.6 | + Astra Assistant, Screen recorder, Screenshot | ⏳ À venir |
| ISO 7 | 1.0 | + Astra Gaming Launcher + Calamares + i18n | ⏳ À venir |

### Phases post-v1.0

| Phase | Features |
|---|---|
| **Phase 2** | Astra Bridge (WinBridgeX) + Astra Mail + Astra Sync + Astra Store |
| **Phase 3** | Astra Gaming Launcher (Steam/Epic/Ubisoft unifié) + Astra Phone Sync |
| **Phase 4** | Astra WinBox beta (WinVmX) |
| **Phase 5** | Astra WinBox stable + Sunshine streaming |
| **Phase 6** | AstraOS ARM (Support RTX Spark) avec Soretta 2|
| **Phase 7** | Waydroid (apps Android native) |
| **Phase 8** | Astra Container (WinContainerX) et (WinDriverX) |
Voir [`docs/ROADMAP.md`](docs/ROADMAP.md) pour les détails.

---
## Utilisation de l'IA

L'intelligence artificielle a été utilisée comme outil d'assistance au cours du développement du projet. Certaines tâches ont été réalisées avec son aide, notamment :

- **Script Plymouth :** création et adaptation du script utilisé pour l'animation de démarrage du système.
- **Rebranding :** assistance dans la modification et l'adaptation de l'identité visuelle du projet.
- **Logos :** création et exploration de propositions graphiques pour les différents logos.

L'IA a donc contribué à certaines étapes du développement graphique et technique, mais elle reste un outil d'assistance utilisé dans le cadre du projet.

---

## 🎨 Identité visuelle

### Palette de couleurs

| Couleur | Hex | Usage |
|---|---|---|
| Indigo primary | `#818cf8` | Accent principal |
| Violet | `#8b5cf6` | Gradient |
| Magenta néon | `#E040FB` | Highlights, glow |
| Dark deep | `#0b0d17` | Background |
| Panel glass | `rgba(22, 25, 40, 0.7)` | Glassmorphism |

### Typography

- **Outfit** — Display (titres, wordmark)
- **Inter** — Body text
- **JetBrains Mono** — Terminal, code

### Assets

- Logo officiel : 
- Logo boot : 
- Wallpaper violet  : 
- Wallpaper bleu (défaut): 
- Wallpaper classique : 

---

## 🤝 Philosophie du projet

### Indépendance (stratégie Apple Silicon)

AstraOS verticalise son stack : UI AstraOS + composants open source intégrés et maîtrisés de bout en bout.

### Open source et transparence

- Code ouvert : **GPLv3** pour AstraOS ; les composants issus de CutefishOS restent **BSD-3** (voir chaque dossier)
- Basé sur [CutefishOS](https://github.com/CutefishOS) — versions exactes dans [`docs/upstream-pins.txt`](docs/upstream-pins.txt)
- Build reproductible
- Aucune télémétrie, aucune donnée personnelle collectée
---

## 📜 Licence

Ce projet est sous licence **GNU GPL v3** — voir [`LICENSE`](LICENSE).
Les composants importés de CutefishOS conservent leur licence **BSD-3-Clause** d'origine.

```
GPLv3 License

                    GNU GENERAL PUBLIC LICENSE
                       Version 3, 29 June 2007

 Copyright (C) 2007 Free Software Foundation, Inc. <https://fsf.org/>
 Everyone is permitted to copy and distribute verbatim copies
 of this license document, but changing it is not allowed.

```

---

## 👥 Crédits

**AstraOS Project** — *Astra Corporation by (mmtstudio)*

- **Concept & Direction** : Naoum (@naoum40)
- **Développement & Architecture** : Naoum et GLM 5.2/5.3
- **Base technique** : Debian
- **Logo & branding** : MMT Studio

---

## 🔗 Liens utiles

- 📦 **Repo GitHub** : [https://github.com/naoum40/AstraOS-Work](https://github.com/naoum40/AstraOS-Work)
- 🐛 **Signaler un bug** : [Issues GitHub](https://github.com/naoum40/astraos-iso-test/issues)
- 🐦 **X (Twitter)** : 
- 📖 **Documentation** : [`docs/`](docs/)
- 🗺️ **Roadmap** : [`docs/ROADMAP.md`](docs/ROADMAP.md)
- 🏗️ **Architecture** : [`docs/ARCHITECTURE.md`](docs/ARCHITECTURE.md)
- 🚀 **Build guide** : [`docs/BUILD.md`](docs/BUILD.md)

---

<div align="center">

### ✦ The AstraOS Project

*Made with 🧡 by Astra Corporation (mmtstudio)*

</div>
