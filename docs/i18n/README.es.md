![AllocSight Banner](assets/es/banner.png?v=1.1.3-2)

[![License: MIT](https://img.shields.io/badge/License-MIT-0284c7.svg?style=flat-square)](../../LICENSE)
[![Standard: C++17](https://img.shields.io/badge/C%2B%2B-17-4f46e5.svg?style=flat-square)](../../src/allocsight.cpp)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0f766e.svg?style=flat-square)](../../CMakeLists.txt)
[![Dependencies: Zero](https://img.shields.io/badge/Dependencies-None-059669.svg?style=flat-square)](../../build.ps1)

[**English**](../../README.md) | [**简体中文**](README.zh-CN.md) | [**Español**](README.es.md) | [**Français**](README.fr.md) | [**Русский**](README.ru.md) | [**العربية**](README.ar.md)

---

## Tabla de Contenidos

- [Descripción General](#descripción-general)
- [Capacidades Técnicas Clave](#capacidades-técnicas-clave)
- [Arquitectura del Sistema](#arquitectura-del-sistema)
- [Pruebas de Rendimiento](#pruebas-de-rendimiento)
- [Referencia de Línea de Comandos](#referencia-de-línea-de-comandos)
- [Gramática de Filtros de Consulta](#gramática-de-filtros-de-consulta)
- [Heurística de Diagnóstico de Espacio](#heurística-de-diagnóstico-de-espacio)
- [Integración con Agentes de IA y JSON](#integración-con-agentes-de-ia-y-json)
- [Compilación desde el Código Fuente](#compilación-desde-el-código-fuente)
- [Licencia](#licencia)

---

## Descripción General

**AllocSight** es un analizador de asignación de clústeres de disco de alta concurrencia y un motor de limpieza de precisión para agentes de IA en Windows PC y smartphones Android conectados, sin dependencias externas. Escrito en C++17 nativo directamente sobre las API del kernel NT/Win32, registros raw `$MFT` de NTFS, Windows Portable Devices (WPD/MTP) y Android Debug Bridge (ADB), está diseñado para desarrolladores, administradores de sistemas y agentes autónomos de IA que requieren telemetría de almacenamiento en fracciones de segundo sin sobrecarga gráfica.

A diferencia de las utilidades convencionales que solo informan longitudes lógicas de archivo (`nFileSizeLow` / `nFileSizeHigh`), AllocSight calcula las **asignaciones físicas reales de clústeres NTFS**, contabilizando con precisión la alineación de clústeres, la compresión NTFS (LZNT1/XPRESS), Windows CompactOS (`WofCompressedData`), archivos dispersos (sparse files), marcadores de posición en la nube, enlaces duros y flujos de datos alternativos (ADS).

![AllocSight Terminal Output](assets/es/terminal-demo.png?v=1.1.3-2)

---

## Capacidades Técnicas Clave

1. **Arquitectura de Doble Entrada 2x2 (PC y Móvil)**
   - **PC Modo 1 — Sin Administrador (`--non-admin`, por defecto)**: Sin solicitudes UAC; utiliza manejadores relativos `NtOpenFile` + `NtQueryDirectoryFile` (`FileFullDirectoryInformation` / `FileIdFullDirectoryInformation`) resueltos dinámicamente desde `ntdll.dll`, con respaldo automático en Win32.
   - **PC Modo 2 — Administrador / NTFS `$MFT` Raw (`--admin` / `--mft`)**: Lee la tabla maestra `$MFT` de NTFS mediante bloques DMA secuenciales de 4 MB superpuestos con análisis paralelo sin `malloc` (`accessErrors = 0`, visibilidad completa de `C:\`). Cuando lo ejecuta un agente de IA o usuario estándar, AllocSight invoca el diálogo oficial UAC de Windows mediante `ShellExecuteExW("runas")` y retransmite stdout/stderr/JSON/código de salida al terminal llamante (use `--no-elevate` en CI sin pantalla).
   - **Móvil Modo 1 — Android ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`)**: Auditoría completa al 100% del almacenamiento del teléfono combinando `df -k`, `dumpsys diskstats`, `pm list packages` (detección de carpetas huérfanas de apps desinstaladas) y escaneo `find -printf` de proceso único sobre `/sdcard` (incluyendo `Android/data` y `Android/obb`) por USB o ADB inalámbrico.
   - **Móvil Modo 2 — Sin ADB MTP/WPD (`"mtp:0"` / `"wpd:0"`, `--no-adb`)**: No requiere depuración USB; agrupa propiedades masivas de 512 objetos entre carpetas (`IPortableDevicePropertiesBulk`), modo `fast-5key` automático y recuperación robusta ante bloqueos USB.
   - **Entrada Unificada**: Use `"mobile:0" --unlocaldisk` (o `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`) para elegir ADB en línea automáticamente y recurrir a MTP sin ADB si no está activo.
2. **Contabilidad Exacta de Clústeres Físicos NTFS y Deduplicación de Enlaces Duros sin `CreateFileW`**
   - Alinea las asignaciones al tamaño exacto de clúster (`GetDiskFreeSpaceW`), consulta la ocupación real de archivos comprimidos/dispersos/CompactOS y marca archivos solo en la nube como `0 B` locales.
   - `--hardlinks` lee el `FileId` NTFS de 64 bits directamente desde `FileIdFullDirectoryInformation` (o `$MFT`) en 64 tablas `FlatUint64Set` fragmentadas — cero llamadas extra a `CreateFileW`.
   - `--ads` inspecciona flujos de datos alternativos NTFS (`:$DATA`) mediante `FindFirstStreamW` o atributos `$DATA` en `$MFT`.
3. **Prevención de Ciclos en Puntos de Reanálisis (Reparse Points)**
   Evalúa etiquetas mediante macros estándar de `<winnt.h>` (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`) para evitar bucles infinitos en enlaces simbólicos y puntos de montaje.
4. **Motor de Limpieza de Precisión de 3 Niveles (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**
   - **`[SAFE]`**: Cachés deterministas (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`, `DXCache`, `ShaderCache`), papeleras, cachés de miniaturas móviles (`.thumbnails`, `.photoShare\thumb`), cachés borrables de apps Android, carpetas OBB huérfanas de apps desinstaladas, logs rotados y volcados de fallo.
   - **`[REVIEW]`**: Archivos ya extraídos, carpetas duplicadas, artefactos reconstruibles (`node_modules`, `.venv`, `target`), carpetas multimedia de mensajería, instaladores `.apk`/`.exe`/`.msi`, restos de `Android/data` huérfanos y archivos grandes antiguos (sin doble conteo cuando `[SAFE]` está dentro de `[REVIEW]`).
   - **`[PROTECTED]`**: Salvaguardas explícitas de datos personales (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, copias de seguridad) excluidas de limpieza automática y reportadas en `"protectedPaths"` para que ningún agente de IA borre archivos irremplazables.
5. **Informes Markdown y JSON con Navegación Directa**
   Genera tablas Markdown (`allocsight report`) y cargas JSON (`-j`) con URIs `file:///` RFC 8089 y objeto `telemetry` completo.

---

## Arquitectura del Sistema

![AllocSight System Architecture](assets/es/architecture.png?v=1.1.3-2)

El código fuente está organizado como una tubería modular de cabeceras C++17 dentro de [`src/`](../../src/):

| Módulo | Responsabilidad Principal |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | Pool `NodeArena` (`64 KB`–`1 MB`), nodos `FsNode` (`104 B`) con destructor trivial y `FsNodePtr`, `aggregateParallel()` de 2 niveles, `FlatUint64Set` / `FlatStringMap`, `VolumeMetrics`, `ScanSummary`, privilegios (`SeBackupPrivilege`, `SeManageVolumePrivilege`) y codificación URI RFC 8089. |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | Recorrido nativo NT con manejadores relativos (`NtOpenFile` + `NtQueryDirectoryFile` y respaldo `FindFirstFileExW`), deduplicación de enlaces duros en 64 fragmentos sin `CreateFileW`, protección contra bucles e inspector `NtfsStreamInspector`. |
| [`src/alloc_mft.hpp`](../../src/alloc_mft.hpp) | Motor `MftScanner` en modo Administrador: lectura DMA secuencial de 4 MB del `$MFT` de NTFS + análisis paralelo sin `malloc` (fixups USA, fusión de registros extendidos, supresión 8.3, enlaces duros, ADS y CompactOS `WofCompressedData`). |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | Motores `WpdManager` y `WpdScanner` sin dependencias para MTP/WPD sin ADB (`mtp:` / `wpd:`) con agrupación masiva de 512 objetos entre carpetas (`IPortableDevicePropertiesBulk`), modo `fast-5key`, sesiones de solo lectura y recuperación ante bloqueos USB. |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | Motores `AdbManager` y `AdbScanner` para Android ADB (`adb:0`, `adb:<IP>:<PORT>`) combinando `df -k`, `dumpsys diskstats`, detección de huérfanos con `pm list packages` y reconstrucción de `/sdcard` vía `find -printf` de proceso único. |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | Motor `QueryFilter` (`wildcardMatch` iterativo), mapa de extensiones `FlatStringMap`, poda por límite inferior de tamaño, evaluación numérica prioritaria y preservación de enlaces duros. |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | Formateadores `ReportEngine` (`drives`, `tree`, `top`, `categories`, `analyze`, `report`), montículo Top-K en línea, cubetas de categorías O(1), heurísticas de 3 niveles `[SAFE]`/`[REVIEW]`/`[PROTECTED]` y telemetría JSON. |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | Punto de entrada CLI Unicode (`wmain`), enrutamiento 2x2, autoelevación UAC vía `ShellExecuteExW("runas")` con retransmisión stdout/JSON y errores JSON estructurados. |

---

## Pruebas de Rendimiento

> **Comparativa con Herramientas Open-Source, Industria y Compromisos**

Comparar una herramienta nativa en C++ solo contra scripts produce una ilusión de liderazgo. Para ofrecer transparencia real y dar a los usuarios plena libertad de elección, comparamos AllocSight directamente frente a los **principales analizadores CLI open-source** (`dua`, `gdu`, `erdtree`, `diskus`, `pdu`, `dust`, además de `fd` como referencia pura de recorrido), **Microsoft Sysinternals `du64`** y los **líderes de `$MFT` / índice residente en Windows** (`WizTree`, `Everything`).

### 1. Prueba de Subárbol (100.000 Archivos NTFS, Sin Administrador, Mismo Volumen)

Todas las 16 pruebas se ejecutaron **en el mismo volumen NTFS (4 KB), en la misma sesión y con redirección nativa `> NUL`** sobre **Windows 11 x64 NVMe SSD (12C/16T)** con caché caliente (mediana de 5 ejecuciones para `< 1 s`, 2–3 para `> 1 s`; reproducible con [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/es/benchmark.png?v=1.2.0-peers)

| Herramienta / Proyecto | Licencia / Leng. | Latencia | Rendimiento | Relativo | Multiplataforma | Fortalezas y Compromisos |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **AllocSight v1.2.0 (`-t 16`)** | MIT / C++17 | **61,0 ms** | **1.638.675 /s** | **1,00x (Base)** | Windows (+Android) | Manejadores relativos NT + clústeres 4 KB + JSON + limpieza IA 3 niveles |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | MIT / Rust | **77,4 ms** | **1.291.601 /s** | **1,27x** | **Win / Linux / macOS** | **Supera a AllocSight `-t 4`**; TUI interactivo (`dua i`), flamegraphs SVG, instantáneas |
| **AllocSight v1.2.0 (`-t 4`)** | MIT / C++17 | **80,1 ms** | **1.248.995 /s** | 1,31x | Windows (+Android) | Presupuesto de 4 hilos para agentes IA dejando 12 hilos libres |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** *(ref. recorrido)* | MIT / Rust | **89,4 ms** | **1.118.750 /s** | 1,47x | **Win / Linux / macOS** | Referencia pura de recorrido paralelo (`ignore`; no suma tamaños) |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | MIT / Go | **127,9 ms** | **782.048 /s** | 2,10x | **Win / Linux / macOS** | TUI interactivo, **Web UI** integrada, caché SQLite/BadgerDB, exploración de archivos comprimidos |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Integrado Win | **165,1 ms** | 605.764 /s | 2,71x | Windows | Sin instalación; solo texto plano y bytes lógicos |
| **PowerShell 7.6** (`.NET EnumFiles`) | MIT / .NET | **165,7 ms** | 603.413 /s | 2,72x | Multiplataforma | Iterador rápido; solo bytes lógicos |
| **AllocSight v1.2.0 (`-t 1`)** | MIT / C++17 | **170,1 ms** | 587.923 /s | 2,79x | Windows (+Android) | Modo monohilo; casi empatado con Robocopy MT:16 y .NET |
| **Python 3.13** (`os.scandir`) | PSF / Python | **261,1 ms** | 382.980 /s | 4,28x | Multiplataforma | Limitado por GIL; `DirEntry.stat` en caché |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | MIT / Rust | **262,7 ms** | 380.734 /s | 4,31x | **Win / Linux / macOS** | Árbol en color y soporte `.gitignore` *(modo físico Win: 23,3 s)* |
| **Node.js v24** (`fs.readdir+stat`) | MIT / JS | **1.001,5 ms** | 99.850 /s | 16,42x | Multiplataforma | Mismo volumen no de sistema (sin penalización Defender `C:\`) |
| **[`diskus` v0.9.0](https://github.com/sharkdp/diskus)** | MIT / Rust | **1.558,0 ms** | 64.185 /s | 25,54x | **Win / Linux / macOS** | Minimalista `du -sh`; consulta Win32 por archivo (muy rápido en Linux) |
| **[`pdu` v0.24.1](https://github.com/KSXGitHub/parallel-disk-usage)** | Apache-2.0 / Rust | **1.566,8 ms** | 63.822 /s | 25,69x | **Win / Linux / macOS** | Gráfico ASCII y JSON; sobrecarga de metadatos por archivo en Windows |
| **[`dust` v1.2.8](https://github.com/bootandy/dust)** | Apache-2.0 / Rust | **1.573,7 ms** | 63.544 /s | 25,80x | **Win / Linux / macOS** | Árbol visual muy popular; sobresale en Linux/macOS |
| **PowerShell 7.6** (`Get-ChildItem`) | MIT / .NET | **2.399,5 ms** | 41.675 /s | 39,34x | Multiplataforma | Alta sobrecarga de objetos `FileInfo` |
| **Sysinternals `du64`** (`-q`) | Microsoft | **17.687,2 ms** | 5.654 /s | 289,95x | Windows | CLI oficial Win32 monohilo + consulta por archivo |

### 2. Duelo en Volumen Completo (~2,75M Archivos, ~333k Dirs, Anonimizado)

| Herramienta / Motor | Nivel de Acceso | Latencia (~2,75M Archivos) | Notas y Compromisos |
| :--- | :---: | :---: | :--- |
| **[`Everything`](https://www.voidtools.com/)** *(ref. arquitectónica)* | Servicio residente (`$MFT` + USN) | **< 0,05 s** *(consulta)* | Índice en RAM siempre activo; imbatible para búsqueda instantánea de escritorio |
| **AllocSight v1.2.0 (`--admin`)** | `$MFT` NTFS raw (`SEQUENTIAL_SCAN`) | **2,04 s** *(cálido)* / **~4,96 s** *(frío+UAC)* | CLI sin demonio (`1,95 s` interno cálido, `accessErrors = 0`), JSON y limpieza 3 niveles |
| **[`WizTree` v4.35](https://diskanalyzer.com/)** (`/admin=1`) | `$MFT` NTFS raw (`/exportmaxdepth=2`) | **4,77 s** *(constante)* | Rey del Treemap visual en Windows + exportación CLI CSV (gratis uso personal) |
| **AllocSight v1.2.0 (`--non-admin`)** | Manejadores relativos NT (`-t 16`) | **7,63 s** | Sin UAC; árbol completo en memoria (`--hardlinks`: `7,27 s`) |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** (`--unrestricted`) | Rust `ignore` (`> NUL`) | **8,38 s** | Referencia de recorrido paralelo puro |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | Rust `jwalk`/rayon | **8,78 s** | Solo **15%** detrás de AllocSight sin admin, multiplataforma + TUI |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | Go goroutines | **9,89 s** | Multiplataforma con TUI, Web UI y caché DB |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Integrado Windows | **28,34 s** | Solo resumen plano |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | Árbol Rust | **33,44 s** | Vista de árbol enriquecida |

> **Validación Android (~56k archivos `/sdcard` + `/data` completo, Anonimizado)**: ADB inalámbrico auditó el 100% del teléfono en **24,05 s** (`accessErrors = 0`); MTP sin ADB aceleró **5,4x** las consultas masivas y **2,3x** el modo `fast-5key`.

### 3. Cómo Elegir la Herramienta Adecuada (Alternativas Honestas)

- **Búsqueda instantánea (<50 ms) en todo el PC**: Elija **[Everything](https://www.voidtools.com/)** (índice residente en RAM con diario USN).
- **Exploración visual interactiva (Treemap GUI)**: Elija **[WizTree](https://diskanalyzer.com/)** o **[WinDirStat 2.x](https://github.com/windirstat/windirstat)** (open-source) — AllocSight es exclusivamente CLI.
- **CLI multiplataforma (Linux/macOS/Windows) + TUI / Web UI**: Elija **[dua](https://github.com/Byron/dua-cli)**, **[gdu](https://github.com/dundee/gdu)** o **[dust](https://github.com/bootandy/dust)**.
- **CLI Windows + Android sin demonio para agentes IA y limpieza segura**: Elija **AllocSight** (NT relativo, `$MFT`/UAC, ADB/MTP y `[SAFE]`/`[REVIEW]`/`[PROTECTED]`).

### Guía de Topología Multiagente y Multidisco

1. **SSD Físico Compartido**: Escanee en paralelo solo particiones en *discos físicos distintos* (`Get-Partition | Select DiskNumber, DriveLetter`).
2. **Presupuesto de Hilos**: Use `-t <núcleos / agentes>` (ej. `allocsight tree C:\ -t 4 -q`).
3. **Minifiltros en `C:`**: El modo `--admin` (`ntfs-mft`) evita la inspección por archivo de `WdFilter.sys` y las comprobaciones ACL.

---

## Referencia de Línea de Comandos

### Sinopsis

```text
allocsight <comando> [ruta] [opciones]
```

### Comandos

| Comando | Descripción |
| :--- | :--- |
| `drives` | Enumera todos los volúmenes lógicos montados con tipo de sistema de archivos, tamaño de clúster, capacidad y porcentaje de uso. |
| `tree <ruta>` | Muestra un árbol jerárquico proporcional ordenado por asignación física de clústeres. |
| `audit <ruta>` | **Recomendado para IA**: Informe completo en una sola pasada sin truncamiento (`volume`, `tree`, categorías/extensiones, archivos/directorios pesados, diagnóstico de 3 niveles, `osManagedPaths`, `topUnclassifiedDirs`, `aiGuidance` integrado y `telemetry`). |
| `dump <ruta>` | Exporta el 100% de todos los archivos y directorios escaneados en flujo NDJSON/JSONL sin truncamiento (memoria O(1)). |
| `top <ruta>` | Lista los archivos y/o directorios más grandes dentro del subárbol escaneado (sin truncamiento con `-m` o `-n 0`). |
| `categories <ruta>` | Desglosa el uso físico y lógico por todas las categorías de desarrollo/IA y extensiones de archivo. |
| `analyze <ruta>` | Ejecuta el diagnóstico completo sin truncamiento (`[SAFE]` / `[REVIEW]` / `[PROTECTED]` + `osManagedPaths` + `topUnclassifiedDirs` + `aiGuidance`). |
| `report <ruta>` | Genera un informe Markdown completo con enlaces `file:///` clicables y guía de seguridad para IA. |

### Opciones

| Opción | Argumento | Por Defecto | Descripción |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(ninguno)* | Aplica predicados de filtrado separados por punto y coma antes de agregar resultados. |
| `-d`, `--depth` | `<int>` | `2` PC / `4` Móvil (`3` para `audit`) | Profundidad máxima mostrada (`-1` = ilimitada); no trunca el cálculo del escaneo. |
| `--scan-depth` | `<int>` | `-1` | Limita explícitamente la profundidad de recorrido al escanear (útil para dispositivos MTP lentos). |
| `-n`, `--top` | `<int>` | `0` (ilimitado) | Limita elementos por nivel/lista (`0` = sin truncamiento por defecto en `audit`/`analyze`/`tree`/`categories`/`report`/`dump`; `top` simple sin `-m` usa `100`). |
| `-m`, `--min-size` | `<size>` | `0` | Tamaño físico mínimo para mostrar un elemento (ej. `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Número de hilos de trabajo `1..256` (por defecto: concurrencia de hardware entre `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Escribe la salida directamente en el archivo especificado (UTF-8). |
| `--files` | *(ninguno)* | `false` | Limita la salida de `top`, `tree` o `dump` únicamente a archivos regulares. |
| `--folders` | *(ninguno)* | `false` | Limita la salida de `top`, `tree` o `dump` únicamente a directorios. |
| `--ads` | *(ninguno)* | `false` | Inspecciona flujos de datos alternativos NTFS mediante `FindFirstStreamW` o `$MFT`. |
| `--hardlinks` | *(ninguno)* | `false` | Desduplica enlaces duros NTFS con poda selectiva por subárbol. |
| `--logical` | *(ninguno)* | `false` | Ordena y muestra tamaños lógicos en lugar de asignación de clústeres. |
| `--no-cache` | *(ninguno)* | `false` | Omite la caché local autoinvalidable de 180 s para ADB/MTP y fuerza un reescaneo en vivo. |
| `--direct-io` | *(ninguno)* | `false` | Activa `FILE_FLAG_NO_BUFFERING` en lectura DMA `$MFT` para evitar contaminar la caché de páginas del SO. |
| `--non-admin` | *(ninguno)* | `auto` | Fuerza el motor estándar sin Administrador `win32-nt` (sin diálogo UAC). |
| `--admin`, `--mft` | *(ninguno)* | `auto` | Fuerza el motor DMA raw NTFS `$MFT`; solicita consentimiento UAC oficial si no está elevado. |
| `--no-elevate` | *(ninguno)* | `false` | Falla rápidamente con JSON `requiresAdmin: true` sin mostrar diálogo UAC (para CI sin pantalla). |
| `--adb` | *(ninguno)* | `auto` | Fuerza el modo profundo Android ADB (implica `--unlocaldisk`). |
| `--no-adb`, `--mtp` | *(ninguno)* | `auto` | Fuerza el modo MTP/WPD masivo sin depuración USB (implica `--unlocaldisk`). |
| `--mode` | `<name>` | `auto` | Selector unificado: `auto`, `non-admin`, `admin`, `mft`, `adb`, `no-adb`, `mtp`. |
| `--unlocaldisk` | *(ninguno)* | `false` | Habilita el escaneo de dispositivos portátiles/Android (`mobile:0`, `adb:0`, `adb:<IP>:<PORT>`, `mtp:0`, `wpd:0`). |
| `-j`, `--json` | *(ninguno)* | `false` | Emite JSON estructurado (`telemetry`, `protectedPaths` y errores JSON) para agentes de IA. |
| `-q`, `--quiet` | *(ninguno)* | `false` | Suprime el resumen de telemetría de escaneo en `stderr`. |

### Ejemplos de Uso

```powershell
# 1. Inspeccionar volúmenes locales (añada --unlocaldisk para incluir teléfonos conectados)
allocsight drives
allocsight drives --unlocaldisk

# 2. Escaneo PC estándar sin Administrador (sin UAC)
allocsight tree D:\ --non-admin -d 3 -m 100mb -n 20

# 3. Auditoría Administrador / NTFS $MFT raw de C:\ (solicita confirmación UAC automáticamente)
allocsight analyze C:\ --admin -n 40 -j
allocsight tree C:\ --admin --hardlinks -d 2

# 4. Generar informe Markdown de limpieza con tablas [SAFE] / [REVIEW] / [PROTECTED]
allocsight report C:\ --admin -n 40 -o informe_limpieza.md -q

# 5. Escaneo móvil unificado (selecciona ADB si está conectado, o MTP sin ADB como respaldo)
allocsight analyze "mobile:0" --unlocaldisk -n 30

# 6. Modo ADB explícito (USB o inalámbrico IP:PORT con autoconexión; 100% /data + /sdcard + apps huérfanas)
allocsight tree "adb:0" --unlocaldisk -d 2
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -n 30 -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 7. Modo sin ADB explícito (MTP/WPD — sin depuración USB)
allocsight analyze "mtp:0" --unlocaldisk -n 30
allocsight tree "mtp:0\Download" --unlocaldisk -d 2
```

### Escaneo de Smartphones y Almacenamiento Portátil (Doble Entrada Móvil: ADB y Sin ADB MTP)

AllocSight ofrece **dos motores móviles complementarios** activados mediante `--unlocaldisk` (o `--adb` / `--no-adb`):

- **Modo ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`) — Visibilidad 100% del Dispositivo**:
  - Combina `df -k`, `dumpsys diskstats`, `pm list packages` y `find -printf` de proceso único sobre `/storage/emulated/0` (incluyendo `Android/data` y `Android/obb`).
  - Expone `/data/data`, `/data/app`, cachés borrables por aplicación (`>= 2 MB`), el árbol completo de `/sdcard` y **carpetas huérfanas de aplicaciones desinstaladas**.
  - Soporta ADB por USB y TCP inalámbrico (`"adb:<IP>:<PORT>"` se conecta automáticamente).
- **Modo Sin ADB / MTP (`"mtp:0"` / `"wpd:0"`, `--no-adb`) — Sin Depuración USB**:
  - Emplea Windows Portable Devices COM con **agrupación masiva de 512 objetos entre carpetas**, modo `fast-5key`, sesiones de solo lectura y recuperación ante bloqueos o desconexiones USB (`0x802A0006`).
  - Informa explícitamente los bytes de `/data` ocultos por el sistema operativo (`visibilityNote`) para que los agentes de IA no confundan los límites de MTP con archivos ausentes.
- **Entrada Unificada (`"mobile:0"`) y Subcarpetas**: `"mobile:0" --unlocaldisk` elige ADB en línea cuando está disponible y recurre limpiamente a MTP sin ADB. Ambos modos permiten apuntar directamente a subcarpetas (`"adb:0/DCIM"`, `"mtp:0\Download"`).

---

## Gramática de Filtros de Consulta

Las expresiones de filtro (`-f "<expr>"`) constan de una o más cláusulas separadas por punto y coma (`;`). Anteponga `!` o `-` a cualquier cláusula para excluir coincidencias.

| Tipo de Cláusula | Sintaxis | Ejemplos | Semántica |
| :--- | :--- | :--- | :--- |
| **Patrón de Archivo** | `<patrón>` | `*.gguf;*.safetensors` / `!*.log` | Coincidencia de comodines (`*`, `?`) mediante dos punteros iterativos sobre nombres de archivo. |
| **Patrón de Directorio** | `dir:<patrón>` o `<patrón>/` | `dir:node_modules;dir:.venv` / `!dir:windows` | Incluye o excluye archivos ubicados dentro de directorios ancestros coincidentes. |
| **Límite de Tamaño** | `[métrica]<op><valor><unidad>` | `>100mb` / `allocated>1gb` / `logical<4kb` | Métricas: `allocated` (`alloc`, `cluster`, `disk`), `logical` (`log`, `size`). Unidades: `b`, `kb`, `mb`, `gb`, `tb`. |
| **Límite de Antigüedad** | `[campo]<op><valor><unidad>` | `>6months` / `created>30days` / `accessed<7d` | Campos: `modified` (`mtime`, `mod`, `age`), `created` (`ctime`), `accessed` (`atime`). Unidades: `s`, `m`, `h`, `d`, `w`, `mo`, `y`. |
| **Categoría** | `category:<nombre>` | `category:AI Models` / `!category:Archives` | Filtra por categorías integradas (modelos de IA, archivos comprimidos, discos virtuales, etc.). |
| **Atributos** | `attr:<banderas>` | `attr:hidden+system` / `attr:sparse-readonly` | Banderas: `archive`, `system`, `readonly`, `hidden`, `compressed`, `encrypted`, `offline`, `temporary`, `sparse`, `ads`. |

---

## Heurística de Diagnóstico de Espacio

| Identificador de Regla | Nivel | Lógica de Detección |
| :--- | :---: | :--- |
| `recycle_bin` | `SAFE` | Contenedores `$Recycle.Bin` o `RECYCLER` con contenido no vacío. |
| `mobile_trash_thumbnails` | `SAFE` | Papeleras móviles y cachés de miniaturas regenerables (`.RecycleBinHW`, `.Trash`, `.thumbnails`, `.photoShare\thumb` $\ge 1\text{ MB}$). |
| `android_orphan_obb` | `SAFE` | Carpetas OBB de juegos (`Android/obb/<pkg>`) pertenecientes a apps desinstaladas (cruce con `pm list packages`). |
| `safe_temp_cache` | `SAFE` | Directorios conocidos de caché/temporales/logs (`temp`, `cache`, `dxcache`, `_cacache`, `crashpad`, `shadercache`, `xlog`, `flog`, `msflogs`, `ad_cache`) $\ge 10\text{ MB}$ (PC) / $\ge 2\text{ MB}$ (Móvil). |
| `orphan_staging` | `SAFE` | Directorios temporales de instaladores interrumpidos o perfiles de automatización de navegadores $\ge 20\text{ MB}$. |
| `logs_and_temp_files` | `SAFE` | Archivos `.log`, `.log.*`, `.xlog`, `.xcrash`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.part` $\ge 10\text{ MB}$ (PC) / $\ge 1\text{ MB}$ (Móvil). |
| `android_orphan_app_data` | `REVIEW` | Restos de `Android/data/<pkg>` o `Android/media/<pkg>` de apps desinstaladas (verificar si existen archivos exportados). |
| `mobile_app_media_cache` | `REVIEW` | Carpetas grandes de medios guardados por apps de mensajería (`WeiXin`, `MicroMsg`, `QQ`, `Telegram`, `Screenshots` $\ge 50\text{ MB}$). |
| `mobile_installers` | `REVIEW` | Paquetes instaladores móviles (`.apk`, `.xapk`, `.apks`, `.exe`, `.msi` $\ge 10\text{ MB}$) — nunca se borran automáticamente a ciegas. |
| `already_extracted_archive` | `REVIEW` | Archivo comprimido (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ MB}$ cuyo nombre base coincide con un directorio contiguo ya extraído. |
| `duplicate_copy_folder` | `REVIEW` | Directorios con sufijos de copia (`- Copy`, `- 副本`, `old_backup`) $\ge 50\text{ MB}$. |
| `dev_artifacts` | `REVIEW` | Directorios de dependencias o compilación reconstruibles (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) $\ge 50\text{ MB}$. |
| `large_archives_installers` | `REVIEW` | Imágenes de disco, paquetes wheel, símbolos de depuración o instaladores (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ MB}$. |
| `wsl_docker_vhdx` | `REVIEW` | Imágenes de disco virtual WSL2 o Docker (`ext4.vhdx` $\ge 2\text{ GB}$); recuperable mediante `wsl --shutdown` y `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Cachés de herramientas de compilación, gestores de paquetes y modelos ML (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$). |
| `ide_system_caches` | `REVIEW` | Cachés de indexación de símbolos y espacios de trabajo de IDE (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$). |
| `bloated_git_pack` | `REVIEW` | Almacenamiento excesivo de paquetes de objetos Git (`.git/objects/pack` $\ge 200\text{ MB}$); recuperable mediante `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Archivos individuales $\ge 250\text{ MB}$ (PC) / $\ge 50\text{ MB}$ (Móvil, fuera de carpetas protegidas) sin modificar durante $> 180$ días. |
| `protected_personal_data` | `PROTECTED` | Salvaguardas de datos personales vitales (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, copias de seguridad) — excluidos de limpieza y reportados en `"protectedPaths"`. |

---

## Integración con Agentes de IA y JSON

Al pasar `-j` / `--json` (o usar `audit -j` / `dump`), se emite JSON UTF-8 sin truncamiento con `aiGuidance` integrado (zonas de alto riesgo y reglas de seguridad), `osManagedPaths`, `topUnclassifiedDirs`, `protectedPaths`, `telemetry` completa (`inaccessiblePaths`, `reparsePoints`, `cloudPlaceholdersCount`, `ntfsMetadataBytes`) y errores estructurados `{"error": "..."}`. Consulte [`SKILL.md`](../../SKILL.md) y [`CHANGELOG.md`](../../CHANGELOG.md).

---

## Compilación desde el Código Fuente

### Opción 1: Script PowerShell (MinGW-w64)

```powershell
.\build.ps1
```

O directamente con `g++`:

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -lportabledeviceguids -luuid -ladvapi32 -lshell32 -o allocsight.exe
```

### Opción 2: CMake (MSVC o MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Licencia

Distribuido bajo los términos de la [Licencia MIT](../../LICENSE). Copyright (c) 2026 AllocSight Contributors.
