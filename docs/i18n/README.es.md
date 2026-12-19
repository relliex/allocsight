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

## Pruebas de Rendimiento: Comparativa con Métodos Actuales de Escaneo por IA

En una prueba determinista sobre un volumen NTFS con clústeres de 4 KB que contiene **100.000 archivos distribuidos en 1.101 directorios** (512 bytes por archivo: **48,8 MB lógicos frente a 390,6 MB de ocupación física real**), se midió la latencia en **Windows 11 x64 NVMe SSD (12C/16T)** con caché caliente (mediana de 5 ejecuciones para herramientas rápidas, 2–3 para scripts; reproducible mediante [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/es/benchmark.png?v=1.2.0)

| Herramienta / Método | Latencia Medida | Rendimiento | Velocidad Relativa | Asignación Física (390,6 MB) | Salida JSON Estructurada | Seguridad contra Bucles y Cloud |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **AllocSight v1.2.0 (`-t 16`)** | **62,9 ms** *(45,2 ms escaneo)* | **1.589.825 archivos/s** | **1,00x (Base)** | **Exacta (Física + Lógica)** | **Nativa (`file:///` + `telemetry`)** | **Protección por kernel + Cloud Recall 0 B** |
| **AllocSight v1.2.0 (`-t 4`)** | **82,6 ms** | **1.210.654 archivos/s** | 1,31x más lento | **Exacta (Física + Lógica)** | **Nativa (`file:///` + `telemetry`)** | **Protección por kernel + Cloud Recall 0 B** |
| **AllocSight v1.2.0 (`-t 2`)** | **130,5 ms** | 766.284 archivos/s | 2,07x más lento | **Exacta (Física + Lógica)** | **Nativa (`file:///` + `telemetry`)** | **Protección por kernel + Cloud Recall 0 B** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **188,8 ms** | 529.661 archivos/s | 3,00x más lento | Solo lógica (48,8 MB) | No (Solo resumen plano) | Recorrido estándar integrado |
| **PowerShell 7.6 (`.NET EnumerateFiles`)** | **199,4 ms** | 501.505 archivos/s | 3,17x más lento | Solo lógica (48,8 MB) | No (Requiere script) | Falla ante denegación de permisos sin catch |
| **AllocSight v1.2.0 (`-t 1`)** | **201,6 ms** | 496.032 archivos/s | 3,21x más lento | **Exacta (Física + Lógica)** | **Nativa (`file:///` + `telemetry`)** | **Protección por kernel + Cloud Recall 0 B** |
| **Python 3.13.3 (`os.scandir` + stat en caché)** | **330,9 ms** | 302.206 archivos/s | 5,26x más lento | Solo lógica (48,8 MB) | Requiere script | Monohilo limitado por GIL |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **981,0 ms** | 101.937 archivos/s | 15,60x más lento | Solo lógica (48,8 MB) | No (Desborda contexto de IA) | Inseguro ante rutas profundas |
| **PowerShell 7.6 (`Get-ChildItem -Recurse`)** | **1.557,5 ms** | 64.205 archivos/s | 24,76x más lento | Solo lógica (48,8 MB) | No (Sobrecarga de `FileInfo`) | Sigue junctions por defecto; bucles |
| **Python 3.13.3 (`os.walk` + `os.path.getsize`)** | **12.199,2 ms** | 8.197 archivos/s | 193,95x más lento | Solo lógica (48,8 MB) | Requiere script | 100.000 llamadas `GetFileAttributesExW` |
| **Node.js v24.19 (`fs.readdirSync` + stat)** | **12.291,1 ms** | 8.136 archivos/s | 195,41x más lento | Solo lógica (48,8 MB) | Requiere script | `Dirent` carece de tamaño; 100k llamadas stat |

> **Pruebas de Estrés en Volúmenes de Varios Millones de Archivos y Móviles (Anonimizadas)**:
> - **Volumen NTFS grande (~2,75M archivos, ~333k directorios, caché caliente)**: En v1.2.0, el modo sin administrador `win32-nt` redujo `tree` de **14,02 s -> 7,54 s (1,86x más rápido)**, aceleró `top`/`categories`/`analyze` en **1,98x–2,09x** y completó `--hardlinks` en **7,27 s** sin llamadas adicionales a `CreateFileW`; el modo Administrador raw `$MFT` (`--admin`) finalizó en **4,96 s (2,83x más rápido)** con `accessErrors = 0`.
> - **Smartphone Android (~56k archivos en `/sdcard` + particiones `/data` completas)**: El modo ADB inalámbrico escaneó el 100% del almacenamiento (incluyendo `Android/data`, `/data/data`, `/data/app` y cachés borrables) en **24,05 s** (`accessErrors = 0`); el modo MTP sin ADB logró consultas masivas de propiedades **5,4x más rápidas** que `GetValues` por objeto y **2,3x más rápidas** en modo `fast-5key`.

### Escalabilidad Multinúcleo y Simulación de Dispositivos Heredados (1 ~ 16 Núcleos CPU)

Para garantizar un rendimiento subsegundo en equipos más antiguos o presupuestos de hilos multiagente, AllocSight permite limitar explícitamente los hilos mediante `-t <N>`:

| Perfil de Hardware / Hilos | Núcleos CPU Activos | Latencia (100k Archivos) | Rendimiento | Aceleración Relativa | Ventaja vs. Métodos de Escaneo Convencionales |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (`-t 1`)** | **1 Hilo** (VM de 1 núcleo / PC antiguo) | **201,6 ms** | 496.032 archivos/s | 1,00x | **1,6x más rápido que Python `os.scandir`, 7,7x sobre `Get-ChildItem` y 60x sobre Node.js/`os.walk`** |
| **AllocSight (`-t 2`)** | **2 Hilos** (Portátil antiguo / bajo consumo) | **130,5 ms** | 766.284 archivos/s | 1,54x más rápido | **1,4x más rápido que Robocopy (`/MT:16`) y 2,5x más rápido que Python `os.scandir`** |
| **AllocSight (`-t 4`)** | **4 Hilos** (PC estándar / presupuesto 4 agentes) | **82,6 ms** | **1.210.654 archivos/s** | **2,44x más rápido** | **2,3x más rápido que Robocopy `/MT:16` dejando 12 hilos libres** |
| **AllocSight v1.2.0 (`-t 16`)** | **16 Hilos** (CPU multinúcleo moderna) | **62,9 ms** | **1.589.825 archivos/s** | **3,21x más rápido** | **Manejadores relativos `NtOpenFile` + `NtQueryDirectoryFile` + `NodeArena` (64KB–1MB) + `FsNode` (`104 B`)** |

### Guía de Topología y Escaneo Concurrente para Múltiples Agentes y Discos

Cuando varios subagentes de IA autónomos escanean simultáneamente múltiples particiones de disco mediante procesos en segundo plano, considere estos cuatro factores físicos y arquitectónicos:

1. **Coubicación en el Mismo SSD Físico (Saturación de Canales y Bus)**:
   - Múltiples particiones lógicas suelen compartir el mismo controlador SSD NVMe físico. Escanearlas a la vez satura la cola NVMe y destruye la lectura anticipada del kernel.
   - **Mejor Práctica**: Escanee en paralelo particiones en *discos físicos distintos* y de forma secuencial las del mismo disco (`Get-Partition | Select DiskNumber, DriveLetter`).
2. **Sobresuscripción de Hilos de CPU (Presupuesto de Hilos)**:
   - Asigne un presupuesto de hilos con `-t <núcleos / agentes>` (ej. `-t 4` en 16 núcleos con 4 agentes: `allocsight tree C:\ -t 4 -q`), reduciendo hasta un 70% los cambios de contexto.
3. **Asimetría en la Cantidad de Archivos por Partición**:
   - La diferencia de tiempo entre unidades refleja el número real de archivos y no degradación del escáner.
4. **Sobrecarga de Minifiltros en el Volumen del Sistema (C:)**:
   - `C:\` sufre latencia adicional por Windows Defender (`WdFilter.sys`) y comprobaciones ACL; en modo `--admin` (raw `$MFT`), AllocSight evade la pila de minifiltros de archivos y accede directamente a la tabla NTFS.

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
| `top <ruta>` | Lista los Top-N archivos y/o directorios más grandes dentro del subárbol escaneado. |
| `categories <ruta>` | Desglosa el uso físico y lógico por categorías de desarrollo/IA y extensiones de archivo. |
| `analyze <ruta>` | Ejecuta el diagnóstico heurístico de limpieza (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`) en consola o JSON. |
| `report <ruta>` | Genera un informe Markdown completo con enlaces `file:///` clicables. |

### Opciones

| Opción | Argumento | Por Defecto | Descripción |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(ninguno)* | Aplica predicados de filtrado separados por punto y coma antes de agregar resultados. |
| `-d`, `--depth` | `<int>` | `2` | Profundidad máxima mostrada en el modo `tree` (`-1` = ilimitada); no trunca el cálculo del escaneo. |
| `--scan-depth` | `<int>` | `-1` | Limita explícitamente la profundidad de recorrido al escanear (útil para dispositivos MTP lentos). |
| `-n`, `--top` | `<int>` | `20` | Número máximo de elementos mostrados por nivel o tabla. |
| `-m`, `--min-size` | `<size>` | `0` | Tamaño físico mínimo para mostrar un elemento (ej. `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Número de hilos de trabajo `1..256` (por defecto: concurrencia de hardware entre `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Escribe la salida directamente en el archivo especificado (UTF-8). |
| `--files` | *(ninguno)* | `false` | Limita la salida de `top` o `tree` únicamente a archivos regulares. |
| `--folders` | *(ninguno)* | `false` | Limita la salida de `top` o `tree` únicamente a directorios. |
| `--ads` | *(ninguno)* | `false` | Inspecciona flujos de datos alternativos NTFS mediante `FindFirstStreamW` o `$MFT`. |
| `--hardlinks` | *(ninguno)* | `false` | Desduplica enlaces duros NTFS sin llamadas adicionales a `CreateFileW`. |
| `--logical` | *(ninguno)* | `false` | Ordena y muestra tamaños lógicos en lugar de asignación de clústeres. |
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

Al pasar `-j` / `--json` a cualquier comando, se emite JSON UTF-8 estrictamente escapado en `stdout` con `path`, `fileUri`, `protectedPaths`, `telemetry` (`version`, `scanMode`, `isAdmin`, `elapsedMs`, `filesCount`, `dirsCount`, `accessErrors`, `hardLinksDeduped`, `wasCancelled`) y errores estructurados `{"error": "..."}`. Consulte [`SKILL.md`](../../SKILL.md) y [`CHANGELOG.md`](../../CHANGELOG.md).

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
