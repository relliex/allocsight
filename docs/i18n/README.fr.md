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

**AllocSight** est un analyseur d'allocation de clusters de disque à haute concurrence et un moteur automatisé de récupération d'espace en ligne de commande pour Windows, sans aucune dépendance externe. Écrit en C++17 natif directement au-dessus des API de gestion de fichiers Win32, il est conçu pour les ingénieurs logiciels, les administrateurs système et les agents IA autonomes nécessitant une télémétrie de stockage en une fraction de seconde, sans la surcharge liée au rendu graphique.

Contrairement aux utilitaires classiques qui ne rapportent que la taille logique des fichiers (`nFileSizeLow` / `nFileSizeHigh`), AllocSight calcule **l'allocation physique réelle des clusters NTFS**, en prenant en compte l'alignement des clusters du système de fichiers, la compression NTFS transparente (LZNT1/XPRESS), les fichiers clairsemés (sparse files), les fichiers de rappel cloud et les flux de données alternatifs (ADS).

![AllocSight Terminal Output](assets/fr/terminal-demo.png?v=1.1.3-2)

---

## Capacités Techniques Clés

1. **Énumération de Répertoires Kernel Multi-Threads**
   Déploie un pool de 8 à 16 threads de travail sur une file d'attente à contention minimale (`ParallelScanner`). Chaque thread appelle `FindFirstFileExW` avec `FindExInfoBasic` (en ignorant la recherche des noms courts 8.3) et `FIND_FIRST_EX_LARGE_FETCH` (activant les lectures de tampons de répertoires larges dans le noyau).
2. **Comptabilité Physique Exacte des Clusters NTFS**
   - Aligne les allocations sur la taille exacte des clusters du volume cible (`GetDiskFreeSpaceW`).
   - Interroge la taille physique réelle sur disque via `GetCompressedFileSizeW` lorsque les attributs `FILE_ATTRIBUTE_COMPRESSED` ou `FILE_ATTRIBUTE_SPARSE_FILE` sont présents.
   - Identifie les fichiers résidant uniquement dans le cloud (`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`, `FILE_ATTRIBUTE_RECALL_ON_OPEN`, `FILE_ATTRIBUTE_OFFLINE`) comme occupant `0` octet physique local.
   - Énumère en option les flux de données alternatifs NTFS (`:$DATA`) via les API publiques `FindFirstStreamW` / `FindNextStreamW` (`--ads`).
3. **Prévention des Boucles sur les Points d'Analyse (Reparse Points)**
   Inspecte `WIN32_FIND_DATAW::dwReserved0` à l'aide des macros standard de `<winnt.h>` (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`) afin d'empêcher toute récursion infinie causée par les liens symboliques ou les points de montage.
4. **Moteur Heuristique de Récupération d'Espace**
   Classe l'espace récupérable en deux niveaux d'action :
   - **`[SAFE]`** : Caches déterministes de gestionnaires de paquets (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`), caches de shaders (`DXCache`, `ShaderCache`), vidages sur incident (crash dumps) et répertoires temporaires orphelins.
   - **`[REVIEW]`** : Archives déjà extraites dans un dossier frère portant le même nom de base, dossiers de copie dupliqués, artefacts de compilation reconstructibles (`target`, `node_modules`, `.venv`) et fichiers volumineux non modifiés depuis plus de 180 jours.
5. **Rapports Markdown et JSON à Navigation Directe**
   Génère des tableaux Markdown structurés (`allocsight report`) et des flux JSON (`-j`) dans lesquels chaque chemin est accompagné d'un URI `file:///` encodé selon la norme RFC 8089 permettant une ouverture en un clic.

---

## Architecture du Système

![AllocSight System Architecture](assets/fr/architecture.png?v=1.1.3-2)

Le code source est organisé sous forme de pipeline modulaire d'en-têtes C++17 dans [`src/`](../../src/) :

| Module | Responsabilité Principale |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | Pool `NodeArena` (`64 Ko`–`1 Mo`), nœuds `FsNode` (`104 o`) à destruction triviale avec `FsNodePtr`, `VolumeMetrics`, `ScanSummary`, `SeBackupPrivilege` et encodage URI (`file:///`, `wpd:///`, `adb:///`). |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | File adaptative `ParallelScanner`, énumération `FindFirstFileExW` à grand tampon, déduplication des liens matériels à 64 partitions, garde-fou de boucles et `NtfsStreamInspector`. |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | Moteurs `WpdManager` & `WpdScanner` pour périphériques MTP/WPD (`--unlocaldisk`) avec gestion RAII `ComScope`. |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | Scanner Android ADB (`AdbManager` / `AdbScanner`) avec isolation des handles dans `CreateProcessW` et cache par numéro de série. |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | Moteur `QueryFilter` (`wildcardMatch`), évaluation `MetricPredicate` / `AttributePredicate`, élagage préservant les liens matériels et analyse numérique sécurisée. |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | Moteurs de rendu `ReportEngine` (`drives`, `tree`, `top`, `categories`, `analyze`, `report`), télémétrie JSON et heuristiques de nettoyage. |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | Point d'entrée CLI Unicode (`wmain`), analyseur d'options en une passe et erreurs JSON structurées. |

---

## Benchmarks de Performance : AllocSight face aux Méthodes d'Analyse IA

Sur un ensemble de test déterministe de **100 000 fichiers répartis dans 1 101 répertoires** sur un volume NTFS avec clusters de 4 Ko (512 octets par fichier : **48,8 Mo logiques contre 390,6 Mo d'allocation physique réelle**), les mesures ont été effectuées sous **Windows 11 x64 NVMe SSD (Intel Core i5-12500H, 12C/16T)** avec cache chaud (médiane de 5 exécutions pour les outils rapides, 2–3 pour les scripts ; reproductible via [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)) :

![AllocSight Benchmark Comparison](assets/fr/benchmark.png?v=1.1.3-2)

| Outil / Méthode d'exécution | Latence Mesurée | Débit de Traitement | Vitesse Relative | Allocation Physique (390,6 Mo) | Export JSON Structuré | Sécurité Boucles & Cloud Recall |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **AllocSight v1.1.3 (`-t 16`)** | **78,1 ms** | **1 280 410 fichiers/s** | **1,00x (Base)** | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **AllocSight v1.1.3 (`-t 4`)** | **112,3 ms** | 890 472 fichiers/s | 1,44x plus lent | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **AllocSight v1.1.3 (`-t 2`)** | **137,0 ms** | 729 927 fichiers/s | 1,75x plus lent | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **188,8 ms** | 529 661 fichiers/s | 2,42x plus lent | Logique uniquement (48,8 Mo) | Non (Résumé texte brut) | Parcours standard intégré |
| **PowerShell 7.6 (`.NET EnumerateFiles`)** | **199,4 ms** | 501 505 fichiers/s | 2,55x plus lent | Logique uniquement (48,8 Mo) | Non (Script requis) | Échec sur refus d'accès sans gestion d'erreur |
| **AllocSight v1.1.3 (`-t 1`)** | **216,0 ms** | 462 963 fichiers/s | 2,77x plus lent | **Exacte (Double Physique + Logique)** | **Natif (`file:///` + `telemetry`)** | **Contrôle noyau + Cloud Recall 0 o** |
| **Python 3.13.3 (`os.scandir` + stat en cache)** | **330,9 ms** | 302 206 fichiers/s | 4,24x plus lent | Logique uniquement (48,8 Mo) | Script requis | Monothread limité par le GIL |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **981,0 ms** | 101 937 fichiers/s | 12,56x plus lent | Logique uniquement (48,8 Mo) | Non (Surcharge la fenêtre de contexte) | Vulnérable aux chemins profonds |
| **PowerShell 7.6 (`Get-ChildItem -Recurse`)** | **1 557,5 ms** | 64 205 fichiers/s | 19,94x plus lent | Logique uniquement (48,8 Mo) | Non (Surcharge mémoire `FileInfo`) | Traverse les jonctions par défaut |
| **Python 3.13.3 (`os.walk` + `os.path.getsize`)** | **12 199,2 ms** | 8 197 fichiers/s | 156,20x plus lent | Logique uniquement (48,8 Mo) | Script requis | 100 000 appels `GetFileAttributesExW` |
| **Node.js v24.19 (`fs.readdirSync` + stat)** | **12 291,1 ms** | 8 136 fichiers/s | 157,38x plus lent | Logique uniquement (48,8 Mo) | Script requis | `Dirent` sans taille : 100k appels stat |

> **Vérification sur Volume Réel (Même Hôte, sans Privilèges Admin)** : L'analyse d'une partition NTFS de 465,7 Go contenant **2 754 399 fichiers et 333 612 répertoires** a pris **26,32 s** (cache froid) et **15,60 s** (cache chaud).

### Scalabilité Multi-Cœur et Simulation d'Appareils Anciens (1 ~ 16 Cœurs CPU)

Pour garantir des performances sub-seconde sur des configurations modestes ou anciennes (machines virtuelles monocœur, ordinateurs portables double-cœur anciens ou PC industriels embarqués), AllocSight permet de contrôler explicitement les threads de travail via l'option `-t <N>`. Voici la courbe empirique de montée en charge sur le corpus de test (100 000 fichiers, NTFS avec clusters de 4 Ko) :

| Profil Matériel / Configuration Threads | Cœurs CPU Actifs | Latence (100k Fichiers) | Débit de Traitement | Accélération Relative | Avantage face aux Outils de Script Classiques |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (`-t 1`)** | **1 Thread** (VM monocœur / ancien PC) | **216,0 ms** | 462 963 fichiers/s | 1,00x | **1,5x plus rapide que Python `os.scandir`, 7,2x plus rapide que `Get-ChildItem` et 56x plus rapide que Node.js/`os.walk`** |
| **AllocSight (`-t 2`)** | **2 Threads** (Portable double-cœur / basse conso) | **137,0 ms** | 729 927 fichiers/s | 1,58x plus rapide | **1,4x plus rapide que Robocopy (`/MT:16`) et 2,4x plus rapide que Python `os.scandir`** |
| **AllocSight (`-t 4`)** | **4 Threads** (PC bureautique / budget 4 agents) | **112,3 ms** | 890 472 fichiers/s | 1,92x plus rapide | **1,7x plus rapide que Robocopy `/MT:16` tout en préservant 12 threads libres** |
| **AllocSight v1.1.3 (`-t 16`)** | **16 Threads** (CPU multicœur moderne) | **78,1 ms** | **1 280 410 fichiers/s** | **2,77x plus rapide** | **Partage adaptatif racine + `NodeArena` (`64Ko–1Mo`) + `FsNode` trivial (`104 o`)** |

### Guide de Topologie et d'Exécution Concurrente Multi-Agents et Multi-Disques

Lorsqu'un essaim d'agents IA autonomes inspecte simultanément plusieurs partitions de disque via des sous-agents en arrière-plan, il est fréquent qu'un lecteur se termine très rapidement tandis que les autres semblent ralentir. L'analyse technique d'AllocSight révèle quatre facteurs physiques et architecturaux déterminants :

1. **Co-localisation sur le Même SSD Physique (Saturation des Canaux et du Bus)** :
   - Plusieurs partitions logiques partagent souvent le même contrôleur physique NVMe (par exemple, deux partitions logiques résidant sur le même SSD physique).
   - Analyser simultanément deux partitions situées sur le *même disque physique* sature la file d'attente du contrôleur NVMe et détruit la pré-lecture séquentielle du noyau.
   - **Bonne Pratique** : Paralléliser l'analyse sur des partitions situées sur des *disques physiques distincts*. Les partitions partageant le même disque physique doivent être analysées séquentiellement. Vérifiez la topologie au préalable via `Get-Partition | Select DiskNumber, DriveLetter`.
2. **Surallocation de Threads CPU (Budget de Threads)** :
   - Chaque instance d'AllocSight détecte automatiquement les cœurs logiques du processeur (ex. 16 cœurs) et démarre un groupe de threads de travail adapté.
   - Plusieurs processus simultanés non limités créent des dizaines de threads se disputant férocement les cœurs CPU, provoquant des changements de contexte massifs et l'invalidation des caches L1/L2/L3.
   - **Bonne Pratique** : Allouer un budget de threads avec `-t <cœurs / agents>`. Par exemple, sur une machine 16 cœurs avec 4 agents, spécifiez `-t 4` (`allocsight tree C:\ -t 4 -q`), ce qui réduit la pénalité de commutation de contexte jusqu'à 70%.
3. **Asymétrie du Volume de Fichiers par Lecteur** :
   - Le nombre de fichiers varie de façon spectaculaire d'un volume à l'autre. Par exemple, un petit volume de données ne contient que quelques dizaines de milliers de fichiers (se terminant en une fraction de seconde), alors qu'un grand volume contenant de profondes dépendances de développement contient des millions de fichiers (nécessitant plus de 10 secondes). L'écart de temps reflète le volume réel de métadonnées et non un blocage du processus.
4. **Surcoût du Mini-filtre Antivirus sur le Volume Système (C:)** :
   - Le lecteur système (`C:\`) subit une latence additionnelle due à l'interception systématique des appels d'énumération par le pilote mini-filtre de Windows Defender (`WdFilter.sys`), à la pagination active de la mémoire virtuelle de l'OS et aux vérifications des descripteurs de sécurité (ACL) sur les répertoires système protégés.

---


## Interface en Ligne de Commande

### Synopsis

```text
allocsight <commande> [chemin] [options]
```

### Commandes

| Commande | Description |
| :--- | :--- |
| `drives` | Énumère tous les volumes logiques montés avec le type de système de fichiers, la taille de cluster, la capacité et le taux d'occupation. |
| `tree <chemin>` | Affiche un arbre hiérarchique proportionnel trié par allocation physique de clusters. |
| `top <chemin>` | Liste les Top-N fichiers et/ou répertoires les plus volumineux du sous-arbre analysé. |
| `categories <chemin>` | Agrège l'espace physique et logique par catégories de fichiers (IA/développement) et par extensions. |
| `analyze <chemin>` | Exécute le diagnostic heuristique de nettoyage (`[SAFE]` vs `[REVIEW]`) en console ou en JSON. |
| `report <chemin>` | Génère un rapport Markdown complet avec des liens `file:///` cliquables. |

### Options

| Option | Argument | Défaut | Description |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(aucun)* | Applique des prédicats de filtrage séparés par des points-virgules avant l'agrégation. |
| `-d`, `--depth` | `<int>` | `2` | Profondeur maximale affichée en mode `tree` (`-1` = illimitée) sans tronquer le calcul réel. |
| `--scan-depth` | `<int>` | `-1` | Limite explicitement la profondeur de parcours lors du scan (utile pour MTP lent). |
| `-n`, `--top` | `<int>` | `20` | Nombre maximal d'entrées affichées par niveau ou tableau. |
| `-m`, `--min-size` | `<size>` | `0` | Taille minimale allouée pour afficher une entrée (ex. `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Nombre de threads de travail (par défaut : concurrence matérielle bornée à `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Écrit la sortie directement dans le fichier spécifié (UTF-8). |
| `--files` | *(aucun)* | `false` | Restreint la sortie de `top` ou `tree` aux fichiers réguliers uniquement. |
| `--folders` | *(aucun)* | `false` | Restreint la sortie de `top` ou `tree` aux répertoires uniquement. |
| `--ads` | *(aucun)* | `false` | Inspecte les flux de données alternatifs NTFS via `FindFirstStreamW`. |
| `--hardlinks` | *(aucun)* | `false` | Déduplique les liens matériels NTFS (évite le double comptage dans WinSxS et les dossiers système). |
| `--logical` | *(aucun)* | `false` | Trie et affiche selon la taille logique au lieu de la taille allouée en clusters. |
| `--unlocaldisk` | *(aucun)* | `false` | Active l'analyse des périphériques non locaux ou portables (smartphones, stockage MTP/WPD). Requis pour les cibles `wpd:`. |
| `-j`, `--json` | *(aucun)* | `false` | Émet une sortie JSON structurée pour les scripts ou les agents IA. |
| `-q`, `--quiet` | *(aucun)* | `false` | Supprime le résumé de télémétrie sur `stderr`. |

### Exemples d'Utilisation

```powershell
# 1. Inspecter les volumes locaux montés
allocsight drives

# 2. Afficher l'arborescence à 3 niveaux sur D:\ (>= 100 Mo)
allocsight tree D:\ -d 3 -m 100mb -n 20

# 3. Lister les 30 plus gros fichiers individuels sur D:\
allocsight top D:\ --files -n 30

# 4. Générer un rapport Markdown de diagnostic de nettoyage sur C:\
allocsight report C:\ -n 40 -o rapport_nettoyage.md -q

# 5. Lister les disques montés ET les périphériques portables connectés (smartphones / MTP)
allocsight drives --unlocaldisk

# 6. Analyser un smartphone connecté (ex. dossier photos DCIM)
allocsight tree "wpd:0\DCIM" -d 2 -n 20 --unlocaldisk -q

# 7. Diagnostic intelligent de nettoyage sur téléphone (fichiers APK, vidéos lourdes, téléchargements)
allocsight analyze "wpd:0" -n 30 --unlocaldisk -q
```

### Analyse des Smartphones et du Stockage Portable (MTP / WPD)

Les smartphones connectés via USB fonctionnent selon le protocole de transfert multimédia (MTP) au sein de l'espace de noms Windows Portable Devices (WPD), sans lettres de lecteur. AllocSight intègre un moteur de parcours WPD COM natif et sans dépendance :

- **Isolation de Sécurité Explicite (`--unlocaldisk`)** : Étant donné que les appareils MTP échangent des paquets USB sérialisés sans allocation de clusters physiques, l'analyse des appareils portables exige obligatoirement le drapeau `--unlocaldisk`.
- **Prévention du Balayage Massif** : Si plusieurs téléphones sont connectés simultanément, AllocSight n'analyse **jamais** l'ensemble des appareils à l'aveugle ; il liste les appareils détectés et invite l'utilisateur à cibler un index (`wpd:0`) ou un modèle (`wpd:Xiaomi`).
- **Ciblage Précis de Sous-Dossiers** : Vous pouvez analyser directement des sous-dossiers spécifiques (ex. `"wpd:0\DCIM"` ou `"wpd:0\Download"`) afin d'éviter les délais et d'économiser la batterie du téléphone.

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
| `safe_temp_cache` | `SAFE` | Répertoires de cache/temporaires connus (`temp`, `tmp`, `cache`, `dxcache`, `_cacache`, `pnpm-cache`, `squirreltemp`, `crashpad`, `shadercache`, `gpucache`) $\ge 10\text{ Mo}$. |
| `orphan_staging` | `SAFE` | Répertoires temporaires d'installateurs interrompus ou profils de navigateur d'automatisation $\ge 20\text{ Mo}$. |
| `logs_and_temp_files` | `SAFE` | Fichiers individuels `.log`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.ushaderprecache` $\ge 10\text{ Mo}$. |
| `already_extracted_archive` | `REVIEW` | Archive (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ Mo}$ dont le nom de base correspond à un répertoire frère déjà extrait. |
| `duplicate_copy_folder` | `REVIEW` | Répertoires comportant un suffixe de copie (`- Copy`, `- 副本`, `old_backup`) $\ge 50\text{ Mo}$. |
| `dev_artifacts` | `REVIEW` | Arborescences de dépendances ou de build reconstructibles (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) $\ge 50\text{ Mo}$. |
| `large_archives_installers` | `REVIEW` | Images disque, paquets wheel, symboles de débogage ou installateurs (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ Mo}$. |
| `wsl_docker_vhdx` | `REVIEW` | Images disque virtuel WSL2 ou Docker (`ext4.vhdx` $\ge 2\text{ Go}$) ; récupérable via `wsl --shutdown` et `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Caches d'outils de compilation, gestionnaires de paquets et modèles ML (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ Mo}$). |
| `ide_system_caches` | `REVIEW` | Caches d'indexation de symboles et d'espaces de travail IDE (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ Mo}$). |
| `bloated_git_pack` | `REVIEW` | Stockage excessif de packs d'objets Git (`.git/objects/pack` $\ge 200\text{ Mo}$) ; récupérable via `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Fichiers individuels $\ge 250\text{ Mo}$ non modifiés depuis plus de 180 jours. |

---

## Intégration Agents IA et JSON

L'ajout de `-j` / `--json` à n'importe quelle commande produit un flux JSON UTF-8 strictement échappé sur `stdout` incluant `path`, `fileUri`, un objet `telemetry` (`version`, `elapsedMs`, `filesCount`, `dirsCount`, `accessErrors`, `hardLinksDeduped`, `wasCancelled`) et des erreurs JSON `{"error": "..."}`. Consultez [`SKILL.md`](../../SKILL.md) et [`CHANGELOG.md`](../../CHANGELOG.md).

---

## Compilation depuis les Sources

### Option 1 : Script PowerShell (MinGW-w64)

```powershell
.\build.ps1
```

Ou directement avec `g++` :

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -luuid -o allocsight.exe
```

### Option 2 : CMake (MSVC ou MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Licence

Distribué sous les termes de la [Licence MIT](../../LICENSE). Copyright (c) 2026 AllocSight Contributors.
