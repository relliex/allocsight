![AllocSight Banner](assets/fr/banner.png?v=1.1.3-2)

[![License: MIT](https://img.shields.io/badge/License-MIT-0284c7.svg?style=flat-square)](../../LICENSE)
[![Standard: C++17](https://img.shields.io/badge/C%2B%2B-17-4f46e5.svg?style=flat-square)](../../src/allocsight.cpp)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0f766e.svg?style=flat-square)](../../CMakeLists.txt)
[![Dependencies: Zero](https://img.shields.io/badge/Dependencies-None-059669.svg?style=flat-square)](../../build.ps1)

[**English**](../../README.md) | [**简体中文**](README.zh-CN.md) | [**Español**](README.es.md) | [**Français**](README.fr.md) | [**Русский**](README.ru.md) | [**العربية**](README.ar.md)

---

## Table des Matières

- [Présentation Générale](#présentation-générale)
- [Capacités Techniques Clés](#capacités-techniques-clés)
- [Architecture du Système](#architecture-du-système)
- [Benchmarks de Performance](#benchmarks-de-performance)
- [Interface en Ligne de Commande](#interface-en-ligne-de-commande)
- [Grammaire des Filtres de Requête](#grammaire-des-filtres-de-requête)
- [Heuristiques de Diagnostic d'Espace](#heuristiques-de-diagnostic-despace)
- [Intégration Agents IA et JSON](#intégration-agents-ia-et-json)
- [Compilation depuis les Sources](#compilation-depuis-les-sources)
- [Licence](#licence)

---

## Présentation Générale

**AllocSight** est un analyseur d'allocation de clusters de disque à haute concurrence et un moteur de nettoyage de précision par IA en ligne de commande pour PC Windows et smartphones Android connectés, sans aucune dépendance externe. Écrit en C++17 natif directement au-dessus des API noyau NT/Win32, des enregistrements bruts `$MFT` NTFS, de Windows Portable Devices (WPD/MTP) et d'Android Debug Bridge (ADB), il est conçu pour les ingénieurs logiciels, les administrateurs système et les agents IA autonomes exigeant une télémétrie de stockage en une fraction de seconde.

Contrairement aux utilitaires classiques qui ne rapportent que la taille logique des fichiers (`nFileSizeLow` / `nFileSizeHigh`), AllocSight calcule **l'allocation physique réelle des clusters NTFS**, en prenant en compte l'alignement des clusters, la compression NTFS (LZNT1/XPRESS), Windows CompactOS (`WofCompressedData`), les fichiers clairsemés (sparse files), les fichiers de rappel cloud, les liens matériels et les flux de données alternatifs (ADS).

![AllocSight Terminal Output](assets/fr/terminal-demo.png?v=1.1.3-2)

---

## Capacités Techniques Clés

1. **Architecture Double Entrée 2x2 (PC & Mobile)**
   - **PC Mode 1 — Sans Administrateur (`--non-admin`, par défaut)** : Zéro invite UAC ; utilise des descripteurs relatifs `NtOpenFile` + `NtQueryDirectoryFile` (`FileFullDirectoryInformation` / `FileIdFullDirectoryInformation`) résolus dynamiquement depuis `ntdll.dll`, avec repli automatique Win32.
   - **PC Mode 2 — Administrateur / NTFS `$MFT` Brut (`--admin` / `--mft`)** : Lit la table maître `$MFT` NTFS en blocs DMA séquentiels de 4 Mo en parallèle avec un analyseur sans `malloc` (`accessErrors = 0`, visibilité complète de `C:\`). Invoqué par un agent IA ou un utilisateur standard, AllocSight déclenche automatiquement la fenêtre officielle UAC Windows via `ShellExecuteExW("runas")` et relaie stdout/stderr/JSON/code de retour au terminal appelant (`--no-elevate` pour CI sans écran).
   - **Mobile Mode 1 — Android ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`)** : Audit complet à 100 % du stockage téléphone combinant `df -k`, `dumpsys diskstats`, `pm list packages` (détection de dossiers orphelins d'applications désinstallées) et `find -printf` monoprocessus sur `/sdcard` (dont `Android/data` et `Android/obb`) via USB ou ADB sans fil.
   - **Mobile Mode 2 — Sans ADB MTP/WPD (`"mtp:0"` / `"wpd:0"`, `--no-adb`)** : Aucun débogage USB requis ; regroupement en masse de 512 objets inter-dossiers (`IPortableDevicePropertiesBulk`), mode `fast-5key` automatique et reprise robuste après blocage USB.
   - **Entrée Unifiée** : Ciblez `"mobile:0" --unlocaldisk` (ou `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`) pour sélectionner automatiquement ADB en ligne ou basculer vers MTP sans ADB.
2. **Comptabilité Physique Exacte des Clusters NTFS & Déduplication Sans `CreateFileW`**
   - Aligne les allocations sur la géométrie exacte des clusters (`GetDiskFreeSpaceW`), interroge l'empreinte réelle des fichiers compressés/clairsemés/CompactOS et compte les fichiers purement cloud à `0 o` local.
   - `--hardlinks` lit le `FileId` NTFS 64 bits directement depuis `FileIdFullDirectoryInformation` (ou `$MFT`) dans 64 tables `FlatUint64Set` partitionnées — zéro appel supplémentaire à `CreateFileW`.
   - `--ads` inspecte les flux alternatifs NTFS (`:$DATA`) via `FindFirstStreamW` ou les attributs `$DATA` du `$MFT`.
3. **Prévention des Boucles sur les Points d'Analyse (Reparse Points)**
   Inspecte les balises via les macros standard de `<winnt.h>` (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`) afin d'empêcher toute récursion infinie.
4. **Moteur de Nettoyage de Précision à 3 Niveaux (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**
   - **`[SAFE]`** : Caches déterministes (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`, `DXCache`, `ShaderCache`), corbeilles, caches de vignettes mobiles (`.thumbnails`, `.photoShare\thumb`), caches effaçables d'apps Android, dossiers OBB orphelins d'apps désinstallées, journaux tournants et crash dumps.
   - **`[REVIEW]`** : Archives déjà extraites, dossiers de copie dupliqués, artefacts reconstructibles (`node_modules`, `.venv`, `target`), médias de messagerie, installateurs `.apk`/`.exe`/`.msi`, reliquats `Android/data` orphelins et fichiers volumineux anciens (sans double comptage entre `[SAFE]` et `[REVIEW]`).
   - **`[PROTECTED]`** : Garde-fous explicites de données personnelles (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, sauvegardes) exclus du nettoyage automatique et listés dans `"protectedPaths"` afin qu'aucun agent IA ne supprime de fichiers irremplaçables.
5. **Rapports Markdown et JSON à Navigation Directe**
   Génère des tableaux Markdown (`allocsight report`) et flux JSON (`-j`) accompagnés d'URIs `file:///` RFC 8089 et d'un objet `telemetry` complet.

---

## Architecture du Système

![AllocSight System Architecture](assets/fr/architecture.png?v=1.1.3-2)

Le code source est organisé sous forme de pipeline modulaire d'en-têtes C++17 dans [`src/`](../../src/) :

| Module | Responsabilité Principale |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | Pool `NodeArena` (`64 Ko`–`1 Mo`), nœuds `FsNode` (`104 o`) à destruction triviale avec `FsNodePtr`, `aggregateParallel()` à 2 niveaux, `FlatUint64Set` / `FlatStringMap`, `VolumeMetrics`, `ScanSummary`, privilèges (`SeBackupPrivilege`, `SeManageVolumePrivilege`) et encodage URI RFC 8089. |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | Parcours natif NT à descripteurs relatifs (`NtOpenFile` + `NtQueryDirectoryFile` et repli `FindFirstFileExW`), déduplication des liens matériels à 64 partitions sans `CreateFileW`, garde-fou de boucles et `NtfsStreamInspector`. |
| [`src/alloc_mft.hpp`](../../src/alloc_mft.hpp) | Moteur Administrateur `MftScanner` : lecture DMA séquentielle 4 Mo du `$MFT` NTFS + analyse parallèle sans `malloc` (fixups USA, fusion des enregistrements étendus, suppression 8.3, liens matériels, ADS et CompactOS `WofCompressedData`). |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | Moteurs `WpdManager` & `WpdScanner` sans dépendance pour MTP/WPD sans ADB (`mtp:` / `wpd:`) avec regroupement en masse de 512 objets inter-dossiers (`IPortableDevicePropertiesBulk`), mode `fast-5key`, sessions lecture seule et reprise USB. |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | Moteurs Android ADB `AdbManager` & `AdbScanner` (`adb:0`, `adb:<IP>:<PORT>`) combinant `df -k`, `dumpsys diskstats`, détection d'orphelins `pm list packages` et reconstruction de `/sdcard` par `find -printf` monoprocessus. |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | Moteur `QueryFilter` (`wildcardMatch` itératif), table d'extensions `FlatStringMap`, élagage par borne inférieure de taille, évaluation numérique prioritaire et préservation des liens matériels. |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | Moteurs de rendu `ReportEngine` (`drives`, `tree`, `top`, `categories`, `analyze`, `report`), tas Top-K en ligne, compartiments O(1), heuristiques 3 niveaux `[SAFE]`/`[REVIEW]`/`[PROTECTED]` et télémétrie JSON. |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | Point d'entrée CLI Unicode (`wmain`), routage 2x2, auto-élévation UAC via `ShellExecuteExW("runas")` avec relais stdout/JSON et erreurs JSON structurées. |

---

## Benchmarks de Performance

> **Pairs Open-Source, Industrie et Compromis Honnêtes**

Comparer un binaire C++ natif uniquement à des scripts crée une illusion de supériorité. Pour offrir une transparence totale et laisser aux utilisateurs la liberté de choisir le meilleur outil, nous avons confronté AllocSight directement aux **meilleurs analyseurs CLI open-source** (`dua`, `gdu`, `erdtree`, `diskus`, `pdu`, `dust`, plus `fd` comme référence pure de parcours), à **Microsoft Sysinternals `du64`** et aux **leaders Windows `$MFT` / index résident** (`WizTree`, `Everything`).

### 1. Benchmark Sous-Arbre (100 000 Fichiers NTFS, Sans Admin, Même Volume)

Les 16 tests ont été exécutés **sur le même volume NTFS (4 Ko), dans la même session et avec redirection native `> NUL`** sous **Windows 11 x64 NVMe SSD (12C/16T)** en cache chaud (médiane de 5 essais pour `< 1 s`, 2–3 pour `> 1 s` ; reproductible via [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)) :

![AllocSight Benchmark Comparison](assets/fr/benchmark.png?v=1.2.0-peers)

| Outil / Projet | Licence / Lang. | Latence | Débit | Ratio | Multiplateforme | Forces et Compromis |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **AllocSight v1.2.0 (`-t 16`)** | MIT / C++17 | **61,0 ms** | **1 638 675 /s** | **1,00x (Base)** | Windows (+Android) | Descripteurs relatifs NT + clusters 4 Ko + JSON + nettoyage IA 3 niveaux |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | MIT / Rust | **77,4 ms** | **1 291 601 /s** | **1,27x** | **Win / Linux / macOS** | **Bat AllocSight `-t 4`** ; TUI interactif (`dua i`), flamegraphs SVG, instantanés |
| **AllocSight v1.2.0 (`-t 4`)** | MIT / C++17 | **80,1 ms** | **1 248 995 /s** | 1,31x | Windows (+Android) | Budget 4 threads pour agents IA laissant 12 cœurs logiques libres |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** *(réf. parcours)* | MIT / Rust | **89,4 ms** | **1 118 750 /s** | 1,47x | **Win / Linux / macOS** | Référence pure de parcours parallèle (`ignore` ; sans somme de taille) |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | MIT / Go | **127,9 ms** | **782 048 /s** | 2,10x | **Win / Linux / macOS** | TUI interactif, **Web UI** intégrée, cache SQLite/BadgerDB, lecture d'archives |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Natif Windows | **165,1 ms** | 605 764 /s | 2,71x | Windows | Zéro installation ; résumé texte brut, octets logiques seuls |
| **PowerShell 7.6** (`.NET EnumFiles`) | MIT / .NET | **165,7 ms** | 603 413 /s | 2,72x | Multiplateforme | Itérateur rapide ; octets logiques seuls |
| **AllocSight v1.2.0 (`-t 1`)** | MIT / C++17 | **170,1 ms** | 587 923 /s | 2,79x | Windows (+Android) | Mode monothread ; au coude-à-coude avec Robocopy MT:16 et .NET |
| **Python 3.13** (`os.scandir`) | PSF / Python | **261,1 ms** | 382 980 /s | 4,28x | Multiplateforme | Limité par le GIL ; `DirEntry.stat` en cache |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | MIT / Rust | **262,7 ms** | 380 734 /s | 4,31x | **Win / Linux / macOS** | Arbre coloré et `.gitignore` *(mode physique Win : 23,3 s)* |
| **Node.js v24** (`fs.readdir+stat`) | MIT / JS | **1 001,5 ms** | 99 850 /s | 16,42x | Multiplateforme | Même volume non système (sans pénalité Defender `C:\`) |
| **[`diskus` v0.9.0](https://github.com/sharkdp/diskus)** | MIT / Rust | **1 558,0 ms** | 64 185 /s | 25,54x | **Win / Linux / macOS** | Minimaliste `du -sh` ; requête Win32 par fichier (très rapide sur Linux) |
| **[`pdu` v0.24.1](https://github.com/KSXGitHub/parallel-disk-usage)** | Apache-2.0 / Rust | **1 566,8 ms** | 63 822 /s | 25,69x | **Win / Linux / macOS** | Graphique ASCII et JSON ; coût métadonnées par fichier sous Windows |
| **[`dust` v1.2.8](https://github.com/bootandy/dust)** | Apache-2.0 / Rust | **1 573,7 ms** | 63 544 /s | 25,80x | **Win / Linux / macOS** | Arbre visuel très apprécié ; excelle sur Linux/macOS |
| **PowerShell 7.6** (`Get-ChildItem`) | MIT / .NET | **2 399,5 ms** | 41 675 /s | 39,34x | Multiplateforme | Surcoût lourd d'objets `FileInfo` |
| **Sysinternals `du64`** (`-q`) | Microsoft | **17 687,2 ms** | 5 654 /s | 289,95x | Windows | CLI officiel Win32 monothread + requête par fichier |

### 2. Confrontation sur Volume Complet (~2,75M Fichiers, ~333k Dossiers, Anonymisé)

| Outil / Moteur | Niveau d'Accès | Latence (~2,75M Fichiers) | Notes et Compromis |
| :--- | :---: | :---: | :--- |
| **[`Everything`](https://www.voidtools.com/)** *(réf. architecture)* | Service résident (`$MFT` + USN) | **< 0,05 s** *(requête)* | Index RAM permanent ; imbattable pour la recherche instantanée sur bureau |
| **AllocSight v1.2.0 (`--admin`)** | `$MFT` NTFS brut (`SEQUENTIAL_SCAN`) | **2,04 s** *(chaud)* / **~4,96 s** *(froid+UAC)* | CLI sans démon (`1,95 s` interne chaud, `accessErrors = 0`), JSON & nettoyage 3 niveaux |
| **[`WizTree` v4.35](https://diskanalyzer.com/)** (`/admin=1`) | `$MFT` NTFS brut (`/exportmaxdepth=2`) | **4,77 s** *(constant)* | Roi du Treemap visuel Windows + export CLI CSV (gratuit usage perso) |
| **AllocSight v1.2.0 (`--non-admin`)** | Descripteurs relatifs NT (`-t 16`) | **7,63 s** | Sans UAC ; arbre complet en mémoire (`--hardlinks` : `7,27 s`) |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** (`--unrestricted`) | Rust `ignore` (`> NUL`) | **8,38 s** | Référence de parcours parallèle pur |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | Rust `jwalk`/rayon | **8,78 s** | À seulement **15%** d'AllocSight sans admin, multiplateforme + TUI |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | Go goroutines | **9,89 s** | Multiplateforme avec TUI, Web UI et cache DB |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Natif Windows | **28,34 s** | Résumé texte brut seul |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | Arbre Rust | **33,44 s** | Vue d'arbre colorée riche |

> **Validation Android (~56k fichiers `/sdcard` + `/data` complet, Anonymisé)** : ADB sans fil a audité 100 % du stockage en **24,05 s** (`accessErrors = 0`) ; MTP sans ADB a accéléré les requêtes groupées de **5,4x** et le mode `fast-5key` de **2,3x**.

### 3. Choisir le Bon Outil (Alternatives Honnêtes)

- **Recherche instantanée (<50 ms) sur tout le PC** : Choisissez **[Everything](https://www.voidtools.com/)** (index RAM permanent + journal USN).
- **Exploration graphique interactive (Treemap GUI)** : Choisissez **[WizTree](https://diskanalyzer.com/)** ou **[WinDirStat 2.x](https://github.com/windirstat/windirstat)** (open-source) — AllocSight n'a pas d'interface graphique.
- **CLI multiplateforme (Linux/macOS/Windows) + TUI / Web UI** : Choisissez **[dua](https://github.com/Byron/dua-cli)**, **[gdu](https://github.com/dundee/gdu)** ou **[dust](https://github.com/bootandy/dust)**.
- **CLI Windows + Android sans démon pour agents IA et nettoyage sécurisé** : Choisissez **AllocSight** (NT relatif, `$MFT`/UAC, ADB/MTP et garde-fous `[SAFE]`/`[REVIEW]`/`[PROTECTED]`).

### Guide de Topologie Multi-Agents et Multi-Disques

1. **SSD Physique Partagé** : Parallélisez uniquement sur des *disques physiques distincts* (`Get-Partition | Select DiskNumber, DriveLetter`).
2. **Budget de Threads** : Utilisez `-t <cœurs / agents>` (ex. `allocsight tree C:\ -t 4 -q`).
3. **Mini-filtre sur `C:`** : Le mode `--admin` (`ntfs-mft`) contourne directement l'interception par fichier de `WdFilter.sys` et les contrôles ACL.

---

## Interface en Ligne de Commande

### Synopsis

```text
allocsight <commande> [chemin] [options]
```

### Commandes

| Commande | Description |
| :--- | :--- |
| `drives` | Énumère tous les volumes logiques montés avec type de FS, taille de cluster, capacité et taux d'occupation. |
| `tree <chemin>` | Affiche un arbre hiérarchique proportionnel trié par allocation physique de clusters. |
| `audit <chemin>` | **Recommandé pour l'IA** : Bilan complet en un seul passage sans troncature (`volume`, `tree`, catégories/extensions, fichiers/dossiers lourds, diagnostic 3 niveaux, `osManagedPaths`, `topUnclassifiedDirs`, `aiGuidance` intégré et `telemetry`). |
| `dump <chemin>` | Exporte en flux NDJSON/JSONL 100 % des fichiers et dossiers scannés sans troncature (mémoire O(1)). |
| `top <chemin>` | Liste les fichiers et/ou répertoires les plus volumineux (sans troncature avec `-m` ou `-n 0`). |
| `categories <chemin>` | Agrège l'espace physique et logique sur toutes les catégories (IA/développement) et extensions. |
| `analyze <chemin>` | Exécute le diagnostic complet sans troncature (`[SAFE]` / `[REVIEW]` / `[PROTECTED]` + `osManagedPaths` + `topUnclassifiedDirs` + `aiGuidance`). |
| `report <chemin>` | Génère un rapport Markdown complet avec liens `file:///` cliquables et guide de sécurité IA. |

### Options

| Option | Argument | Défaut | Description |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(aucun)* | Applique des prédicats de filtrage séparés par des points-virgules avant l'agrégation. |
| `-d`, `--depth` | `<int>` | `2` PC / `4` Mobile (`3` pour `audit`) | Profondeur maximale affichée (`-1` = illimitée) sans tronquer le calcul réel. |
| `--scan-depth` | `<int>` | `-1` | Limite explicitement la profondeur de parcours lors du scan (utile pour MTP lent). |
| `-n`, `--top` | `<int>` | `0` (illimité) | Limite d'entrées par niveau/liste (`0` = illimité par défaut pour `audit`/`analyze`/`tree`/`categories`/`report`/`dump` ; `100` pour `top` seul sans `-m`). |
| `-m`, `--min-size` | `<size>` | `0` | Taille minimale allouée pour afficher une entrée (ex. `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Nombre de threads de travail `1..256` (par défaut : concurrence matérielle bornée à `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Écrit la sortie directement dans le fichier spécifié (UTF-8). |
| `--files` | *(aucun)* | `false` | Restreint la sortie de `top`, `tree` ou `dump` aux fichiers réguliers uniquement. |
| `--folders` | *(aucun)* | `false` | Restreint la sortie de `top`, `tree` ou `dump` aux répertoires uniquement. |
| `--ads` | *(aucun)* | `false` | Inspecte les flux de données alternatifs NTFS via `FindFirstStreamW` ou `$MFT`. |
| `--hardlinks` | *(aucun)* | `false` | Déduplique les liens matériels NTFS avec élagage sélectif par sous-arbre. |
| `--logical` | *(aucun)* | `false` | Trie et affiche selon la taille logique au lieu de la taille allouée en clusters. |
| `--no-cache` | *(aucun)* | `false` | Contourne le cache instantané local 180 s (ADB/MTP) et force une analyse en direct. |
| `--direct-io` | *(aucun)* | `false` | Active `FILE_FLAG_NO_BUFFERING` pour les lectures DMA `$MFT` afin de préserver le cache de pages OS. |
| `--non-admin` | *(aucun)* | `auto` | Force le moteur standard sans Administrateur `win32-nt` (zéro UAC). |
| `--admin`, `--mft` | *(aucun)* | `auto` | Force le moteur DMA `$MFT` NTFS brut ; déclenche l'invite UAC officielle si non élevé. |
| `--no-elevate` | *(aucun)* | `false` | Échoue immédiatement avec JSON `requiresAdmin: true` sans ouvrir d'invite UAC (CI sans écran). |
| `--adb` | *(aucun)* | `auto` | Force le mode profond Android ADB (implique `--unlocaldisk`). |
| `--no-adb`, `--mtp` | *(aucun)* | `auto` | Force le mode MTP/WPD en masse sans débogage USB (implique `--unlocaldisk`). |
| `--mode` | `<name>` | `auto` | Sélecteur unifié : `auto`, `non-admin`, `admin`, `mft`, `adb`, `no-adb`, `mtp`. |
| `--unlocaldisk` | *(aucun)* | `false` | Active l'analyse des appareils portables/Android (`mobile:0`, `adb:0`, `adb:<IP>:<PORT>`, `mtp:0`, `wpd:0`). |
| `-j`, `--json` | *(aucun)* | `false` | Émet une sortie JSON structurée (`telemetry`, `protectedPaths` et erreurs JSON) pour agents IA. |
| `-q`, `--quiet` | *(aucun)* | `false` | Supprime le résumé de télémétrie sur `stderr`. |

### Exemples d'Utilisation

```powershell
# 1. Inspecter les volumes locaux (ajoutez --unlocaldisk pour inclure les smartphones connectés)
allocsight drives
allocsight drives --unlocaldisk

# 2. Scan PC standard sans Administrateur (zéro UAC)
allocsight tree D:\ --non-admin -d 3 -m 100mb -n 20

# 3. Audit Administrateur / NTFS $MFT brut sur C:\ (demande UAC automatique)
allocsight analyze C:\ --admin -n 40 -j
allocsight tree C:\ --admin --hardlinks -d 2

# 4. Exporter un rapport Markdown de nettoyage avec tableaux [SAFE] / [REVIEW] / [PROTECTED]
allocsight report C:\ --admin -n 40 -o rapport_nettoyage.md -q

# 5. Analyse mobile unifiée (choisit ADB en ligne, sinon repli vers MTP sans ADB)
allocsight analyze "mobile:0" --unlocaldisk -n 30

# 6. Mode ADB explicite (USB ou IP:PORT sans fil avec auto-connexion ; 100% /data + /sdcard + orphelins)
allocsight tree "adb:0" --unlocaldisk -d 2
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -n 30 -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 7. Mode sans ADB explicite (MTP/WPD — aucun débogage USB requis)
allocsight analyze "mtp:0" --unlocaldisk -n 30
allocsight tree "mtp:0\Download" --unlocaldisk -d 2
```

### Analyse des Smartphones et du Stockage Portable (Double Entrée Mobile : ADB & Sans ADB MTP)

AllocSight propose **deux moteurs mobiles complémentaires** activés via `--unlocaldisk` (ou `--adb` / `--no-adb`) :

- **Mode ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`) — Visibilité 100 % de l'Appareil** :
  - Combine `df -k`, `dumpsys diskstats`, `pm list packages` et `find -printf` monoprocessus sur `/storage/emulated/0` (incluant `Android/data` et `Android/obb`).
  - Expose `/data/data`, `/data/app`, les caches effaçables par application (`>= 2 Mo`), toute l'arborescence `/sdcard` et les **dossiers orphelins laissés par des apps désinstallées**.
  - Prend en charge ADB USB et TCP sans fil (`"adb:<IP>:<PORT>"` se connecte automatiquement).
- **Mode Sans ADB / MTP (`"mtp:0"` / `"wpd:0"`, `--no-adb`) — Zéro Configuration USB** :
  - Utilise Windows Portable Devices COM avec **regroupement en masse de 512 objets inter-dossiers**, mode `fast-5key`, sessions en lecture seule et reprise résiliente sur blocage USB (`0x802A0006`).
  - Signale explicitement les octets de la partition `/data` masqués par l'OS (`visibilityNote`) afin que les agents IA ne confondent pas les limites MTP avec des fichiers absents.
- **Entrée Unifiée (`"mobile:0"`) et Sous-Dossiers** : `"mobile:0" --unlocaldisk` privilégie ADB en ligne et bascule proprement sur MTP sans ADB. Les deux modes supportent le ciblage direct de sous-dossiers (`"adb:0/DCIM"`, `"mtp:0\Download"`).

---

## Grammaire des Filtres de Requête

Les expressions de filtre (`-f "<expr>"`) sont composées d'une ou plusieurs clauses séparées par un point-virgule (`;`). Préfixez une clause avec `!` ou `-` pour inverser la condition (exclusion).

| Type de Clause | Syntaxe | Exemples | Sémantique |
| :--- | :--- | :--- | :--- |
| **Motif de Fichier** | `<motif>` | `*.gguf;*.safetensors` / `!*.log` | Correspondance de caractères génériques (`*`, `?`) par algorithme itératif à deux pointeurs. |
| **Motif de Répertoire** | `dir:<motif>` ou `<motif>/` | `dir:node_modules;dir:.venv` / `!dir:windows` | Inclut ou exclut les fichiers situés dans des répertoires parents correspondants. |
| **Borne de Taille** | `[métrique]<op><val><unité>` | `>100mb` / `allocated>1gb` / `logical<4kb` | Métriques : `allocated` (`alloc`, `cluster`, `disk`), `logical` (`log`, `size`). Unités : `b`, `kb`, `mb`, `gb`, `tb`. |
| **Borne d'Ancienneté** | `[champ]<op><val><unité>` | `>6months` / `created>30days` / `accessed<7d` | Champs : `modified` (`mtime`, `mod`, `age`), `created` (`ctime`), `accessed` (`atime`). Unités : `s`, `m`, `h`, `d`, `w`, `mo`, `y`. |
| **Catégorie** | `category:<nom>` | `category:AI Models` / `!category:Archives` | Filtre selon les groupes de fichiers intégrés (modèles IA, archives, disques virtuels, etc.). |
| **Attributs** | `attr:<drapeaux>` | `attr:hidden+system` / `attr:sparse-readonly` | Drapeaux : `archive`, `system`, `readonly`, `hidden`, `compressed`, `encrypted`, `offline`, `temporary`, `sparse`, `ads`. |

---

## Heuristiques de Diagnostic d'Espace

| Identifiant de Règle | Niveau | Logique de Détection |
| :--- | :---: | :--- |
| `recycle_bin` | `SAFE` | Conteneurs système `$Recycle.Bin` ou `RECYCLER` non vides. |
| `mobile_trash_thumbnails` | `SAFE` | Corbeilles mobiles et caches de vignettes régénérables (`.RecycleBinHW`, `.Trash`, `.thumbnails`, `.photoShare\thumb` $\ge 1\text{ Mo}$). |
| `android_orphan_obb` | `SAFE` | Dossiers d'extension OBB (`Android/obb/<pkg>`) appartenant à des apps désinstallées (vérification `pm list packages`). |
| `safe_temp_cache` | `SAFE` | Répertoires de cache/temporaires/journaux (`temp`, `cache`, `dxcache`, `_cacache`, `crashpad`, `shadercache`, `xlog`, `flog`, `msflogs`, `ad_cache`) $\ge 10\text{ Mo}$ (PC) / $\ge 2\text{ Mo}$ (Mobile). |
| `orphan_staging` | `SAFE` | Répertoires temporaires d'installateurs interrompus ou profils de navigateur d'automatisation $\ge 20\text{ Mo}$. |
| `logs_and_temp_files` | `SAFE` | Fichiers `.log`, `.log.*`, `.xlog`, `.xcrash`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.part` $\ge 10\text{ Mo}$ (PC) / $\ge 1\text{ Mo}$ (Mobile). |
| `android_orphan_app_data` | `REVIEW` | Reliquats `Android/data/<pkg>` ou `Android/media/<pkg>` d'apps désinstallées (vérifier l'absence de fichiers exportés). |
| `mobile_app_media_cache` | `REVIEW` | Gros dossiers médias d'applications de messagerie (`WeiXin`, `MicroMsg`, `QQ`, `Telegram`, `Screenshots` $\ge 50\text{ Mo}$). |
| `mobile_installers` | `REVIEW` | Paquets d'installation mobiles (`.apk`, `.xapk`, `.apks`, `.exe`, `.msi` $\ge 10\text{ Mo}$) — jamais supprimés à l'aveugle. |
| `already_extracted_archive` | `REVIEW` | Archive (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ Mo}$ dont le nom de base correspond à un répertoire frère déjà extrait. |
| `duplicate_copy_folder` | `REVIEW` | Répertoires comportant un suffixe de copie (`- Copy`, `- 副本`, `old_backup`) $\ge 50\text{ Mo}$. |
| `dev_artifacts` | `REVIEW` | Arborescences de dépendances ou de build reconstructibles (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) $\ge 50\text{ Mo}$. |
| `large_archives_installers` | `REVIEW` | Images disque, paquets wheel, symboles de débogage ou installateurs (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ Mo}$. |
| `wsl_docker_vhdx` | `REVIEW` | Images disque virtuel WSL2 ou Docker (`ext4.vhdx` $\ge 2\text{ Go}$) ; récupérable via `wsl --shutdown` et `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Caches d'outils de compilation, gestionnaires de paquets et modèles ML (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ Mo}$). |
| `ide_system_caches` | `REVIEW` | Caches d'indexation de symboles et d'espaces de travail IDE (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ Mo}$). |
| `bloated_git_pack` | `REVIEW` | Stockage excessif de packs d'objets Git (`.git/objects/pack` $\ge 200\text{ Mo}$) ; récupérable via `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Fichiers individuels $\ge 250\text{ Mo}$ (PC) / $\ge 50\text{ Mo}$ (Mobile, hors dossiers protégés) non modifiés depuis $> 180$ jours. |
| `protected_personal_data` | `PROTECTED` | Garde-fous de données personnelles vitales (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, sauvegardes) — exclus du nettoyage et listés dans `"protectedPaths"`. |

---

## Intégration Agents IA et JSON

L'ajout de `-j` / `--json` (ou `audit -j` / `dump`) produit un flux JSON UTF-8 complet sans troncature incluant `aiGuidance` intégré (zones à haut risque et règles de sécurité), `osManagedPaths`, `topUnclassifiedDirs`, `protectedPaths`, `telemetry` complète (`inaccessiblePaths`, `reparsePoints`, `cloudPlaceholdersCount`, `ntfsMetadataBytes`) et des erreurs JSON `{"error": "..."}`. Consultez [`SKILL.md`](../../SKILL.md) et [`CHANGELOG.md`](../../CHANGELOG.md).

---

## Compilation depuis les Sources

### Option 1 : Script PowerShell (MinGW-w64)

```powershell
.\build.ps1
```

Ou directement avec `g++` :

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -lportabledeviceguids -luuid -ladvapi32 -lshell32 -o allocsight.exe
```

### Option 2 : CMake (MSVC ou MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Licence

Distribué sous les termes de la [Licence MIT](../../LICENSE). Copyright (c) 2026 AllocSight Contributors.
