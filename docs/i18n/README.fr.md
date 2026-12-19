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

## Benchmarks de Performance : AllocSight face aux Méthodes d'Analyse IA

Sur un ensemble de test déterministe de **100 000 fichiers répartis dans 1 101 répertoires** sur un volume NTFS avec clusters de 4 Ko (512 octets par fichier : **48,8 Mo logiques contre 390,6 Mo d'allocation physique réelle**), les mesures ont été effectuées sous **Windows 11 x64 NVMe SSD (12C/16T)** avec cache chaud (médiane de 5 exécutions pour les outils rapides, 2–3 pour les scripts ; reproductible via [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)) :

![AllocSight Benchmark Comparison](assets/fr/benchmark.png?v=1.2.0)

| Outil / Méthode d'exécution | Latence Mesurée | Débit de Traitement | Vitesse Relative | Allocation Physique (390,6 Mo) | Export JSON Structuré | Sécurité Boucles & Cloud Recall |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **AllocSight v1.2.0 (`-t 16`)** | **62,9 ms** *(45,2 ms scan)* | **1 589 825 fichiers/s** | **1,00x (Base)** | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **AllocSight v1.2.0 (`-t 4`)** | **82,6 ms** | **1 210 654 fichiers/s** | 1,31x plus lent | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **AllocSight v1.2.0 (`-t 2`)** | **130,5 ms** | 766 284 fichiers/s | 2,07x plus lent | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **188,8 ms** | 529 661 fichiers/s | 3,00x plus lent | Logique uniquement (48,8 Mo) | Non (Résumé texte brut) | Parcours standard intégré |
| **PowerShell 7.6 (`.NET EnumerateFiles`)** | **199,4 ms** | 501 505 fichiers/s | 3,17x plus lent | Logique uniquement (48,8 Mo) | Non (Script requis) | Échec sur refus d'accès sans gestion d'erreur |
| **AllocSight v1.2.0 (`-t 1`)** | **201,6 ms** | 496 032 fichiers/s | 3,21x plus lent | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **Python 3.13.3 (`os.scandir` + stat en cache)** | **330,9 ms** | 302 206 fichiers/s | 5,26x plus lent | Logique uniquement (48,8 Mo) | Script requis | Monothread limité par le GIL |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **981,0 ms** | 101 937 fichiers/s | 15,60x plus lent | Logique uniquement (48,8 Mo) | Non (Surcharge la fenêtre de contexte) | Vulnérable aux chemins profonds |
| **PowerShell 7.6 (`Get-ChildItem -Recurse`)** | **1 557,5 ms** | 64 205 fichiers/s | 24,76x plus lent | Logique uniquement (48,8 Mo) | Non (Surcharge mémoire `FileInfo`) | Traverse les jonctions par défaut |
| **Python 3.13.3 (`os.walk` + `os.path.getsize`)** | **12 199,2 ms** | 8 197 fichiers/s | 193,95x plus lent | Logique uniquement (48,8 Mo) | Script requis | 100 000 appels `GetFileAttributesExW` |
| **Node.js v24.19 (`fs.readdirSync` + stat)** | **12 291,1 ms** | 8 136 fichiers/s | 195,41x plus lent | Logique uniquement (48,8 Mo) | Script requis | `Dirent` sans taille : 100k appels stat |

> **Tests de Charge sur Volumes Multi-Millions de Fichiers & Mobile (Anonymisés)** :
> - **Grand volume NTFS (~2,75M fichiers, ~333k répertoires, cache chaud)** : En v1.2.0, le mode sans administrateur `win32-nt` a réduit `tree` de **14,02 s -> 7,54 s (1,86x plus rapide)**, accéléré `top`/`categories`/`analyze` de **1,98x–2,09x** et exécuté `--hardlinks` en **7,27 s** sans appel supplémentaire à `CreateFileW` ; le mode Administrateur `$MFT` brut (`--admin`) a terminé en **4,96 s (2,83x plus rapide)** avec `accessErrors = 0`.
> - **Smartphone Android (~56k fichiers `/sdcard` + partitions `/data` complètes)** : Le mode ADB sans fil a audité 100 % du stockage (`Android/data`, `/data/data`, `/data/app` et caches effaçables) en **24,05 s** (`accessErrors = 0`) ; le mode MTP sans ADB a atteint des requêtes de propriétés **5,4x plus rapides** que `GetValues` unitaire et **2,3x plus rapides** en mode `fast-5key`.

### Scalabilité Multi-Cœur et Simulation d'Appareils Anciens (1 ~ 16 Cœurs CPU)

Pour contrôler précisément la charge sur du matériel modeste ou allouer un budget multi-agents, utilisez `-t <N>` :

| Profil Matériel / Configuration Threads | Cœurs CPU Actifs | Latence (100k Fichiers) | Débit de Traitement | Accélération Relative | Avantage face aux Outils de Script Classiques |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (`-t 1`)** | **1 Thread** (VM monocœur / ancien PC) | **201,6 ms** | 496 032 fichiers/s | 1,00x | **1,6x plus rapide que Python `os.scandir`, 7,7x que `Get-ChildItem` et 60x que Node.js/`os.walk`** |
| **AllocSight (`-t 2`)** | **2 Threads** (Portable double-cœur / basse conso) | **130,5 ms** | 766 284 fichiers/s | 1,54x plus rapide | **1,4x plus rapide que Robocopy (`/MT:16`) et 2,5x plus rapide que Python `os.scandir`** |
| **AllocSight (`-t 4`)** | **4 Threads** (PC bureautique / budget 4 agents) | **82,6 ms** | **1 210 654 fichiers/s** | **2,44x plus rapide** | **2,3x plus rapide que Robocopy `/MT:16` tout en préservant 12 threads libres** |
| **AllocSight v1.2.0 (`-t 16`)** | **16 Threads** (CPU multicœur moderne) | **62,9 ms** | **1 589 825 fichiers/s** | **3,21x plus rapide** | **Descripteurs relatifs `NtOpenFile` + `NtQueryDirectoryFile` + `NodeArena` (`64Ko–1Mo`) + `FsNode` (`104 o`)** |

### Guide de Topologie et d'Exécution Concurrente Multi-Agents et Multi-Disques

Lorsqu'un essaim d'agents IA inspecte simultanément plusieurs partitions, quatre facteurs clés régissent les performances :

1. **Co-localisation sur le Même SSD Physique** : Parallélisez uniquement des partitions sur des *disques physiques distincts* (`Get-Partition | Select DiskNumber, DriveLetter`) et enchaînez séquentiellement celles d'un même NVMe.
2. **Budget de Threads CPU** : Spécifiez `-t <cœurs / agents>` (ex. `allocsight tree C:\ -t 4 -q` avec 4 agents sur 16 cœurs) pour réduire jusqu'à 70 % la commutation de contexte.
3. **Asymétrie du Nombre de Fichiers** : Un écart de durée entre volumes reflète la différence du nombre de fichiers plutôt qu'une dégradation.
4. **Surcoût Mini-filtre sur `C:`** : En mode `--admin` (`$MFT` brut), AllocSight contourne l'inspection par fichier de Windows Defender (`WdFilter.sys`) et les contrôles ACL.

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
| `top <chemin>` | Liste les Top-N fichiers et/ou répertoires les plus volumineux du sous-arbre analysé. |
| `categories <chemin>` | Agrège l'espace physique et logique par catégories de fichiers (IA/développement) et extensions. |
| `analyze <chemin>` | Exécute le diagnostic heuristique de nettoyage (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`) en console ou JSON. |
| `report <chemin>` | Génère un rapport Markdown complet avec des liens `file:///` cliquables. |

### Options

| Option | Argument | Défaut | Description |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(aucun)* | Applique des prédicats de filtrage séparés par des points-virgules avant l'agrégation. |
| `-d`, `--depth` | `<int>` | `2` | Profondeur maximale affichée en mode `tree` (`-1` = illimitée) sans tronquer le calcul réel. |
| `--scan-depth` | `<int>` | `-1` | Limite explicitement la profondeur de parcours lors du scan (utile pour MTP lent). |
| `-n`, `--top` | `<int>` | `20` | Nombre maximal d'entrées affichées par niveau ou tableau. |
| `-m`, `--min-size` | `<size>` | `0` | Taille minimale allouée pour afficher une entrée (ex. `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Nombre de threads de travail `1..256` (par défaut : concurrence matérielle bornée à `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Écrit la sortie directement dans le fichier spécifié (UTF-8). |
| `--files` | *(aucun)* | `false` | Restreint la sortie de `top` ou `tree` aux fichiers réguliers uniquement. |
| `--folders` | *(aucun)* | `false` | Restreint la sortie de `top` ou `tree` aux répertoires uniquement. |
| `--ads` | *(aucun)* | `false` | Inspecte les flux de données alternatifs NTFS via `FindFirstStreamW` ou `$MFT`. |
| `--hardlinks` | *(aucun)* | `false` | Déduplique les liens matériels NTFS sans aucun appel supplémentaire `CreateFileW`. |
| `--logical` | *(aucun)* | `false` | Trie et affiche selon la taille logique au lieu de la taille allouée en clusters. |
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

L'ajout de `-j` / `--json` à n'importe quelle commande produit un flux JSON UTF-8 strictement échappé sur `stdout` incluant `path`, `fileUri`, `protectedPaths`, `telemetry` (`version`, `scanMode`, `isAdmin`, `elapsedMs`, `filesCount`, `dirsCount`, `accessErrors`, `hardLinksDeduped`, `wasCancelled`) et des erreurs JSON `{"error": "..."}`. Consultez [`SKILL.md`](../../SKILL.md) et [`CHANGELOG.md`](../../CHANGELOG.md).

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
