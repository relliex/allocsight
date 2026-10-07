![AllocSight Banner](assets/banner.png?v=1.1.2)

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

**AllocSight** es un analizador de asignación de clústeres de disco de alta concurrencia y un motor automatizado de recuperación de espacio en línea de comandos para Windows, sin dependencias externas. Escrito en C++17 nativo directamente sobre las API de gestión de archivos de Win32, está diseñado para desarrolladores de software, administradores de sistemas y agentes autónomos de IA que requieren telemetría de almacenamiento en fracciones de segundo sin la sobrecarga del renderizado gráfico.

A diferencia de las utilidades convencionales que solo informan longitudes lógicas de archivo (`nFileSizeLow` / `nFileSizeHigh`), AllocSight calcula las **asignaciones físicas reales de clústeres NTFS**, contabilizando con precisión la alineación de clústeres del sistema de archivos, la compresión transparente NTFS (LZNT1/XPRESS), las regiones de archivos dispersos (sparse files), los marcadores de posición en la nube y los flujos de datos alternativos (ADS).

![AllocSight Terminal Output](assets/terminal-demo.png)

---

## Capacidades Técnicas Clave

1. **Enumeración de Directorios del Kernel Multihilo**
   Despliega un grupo de 8 a 16 hilos de trabajo sobre una cola sincronizada de baja contención (`ParallelScanner`). Cada hilo invoca `FindFirstFileExW` con `FindExInfoBasic` (omitiendo la búsqueda de nombres cortos 8.3) y `FIND_FIRST_EX_LARGE_FETCH` (habilitando lecturas de búfer de directorio grandes en el kernel).
2. **Contabilidad Exacta de Clústeres Físicos NTFS**
   - Alinea las asignaciones de archivos al tamaño exacto de clúster del volumen de destino (`GetDiskFreeSpaceW`).
   - Consulta la asignación física comprimida o dispersa mediante `GetCompressedFileSizeW` cuando están presentes `FILE_ATTRIBUTE_COMPRESSED` o `FILE_ATTRIBUTE_SPARSE_FILE`.
   - Identifica archivos residentes únicamente en la nube (`FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS`, `FILE_ATTRIBUTE_RECALL_ON_OPEN`, `FILE_ATTRIBUTE_OFFLINE`) con `0` bytes físicos locales.
   - Enumera opcionalmente flujos de datos alternativos NTFS (`:$DATA`) mediante las API documentadas `FindFirstStreamW` / `FindNextStreamW` (`--ads`).
3. **Prevención de Ciclos en Puntos de Reanálisis (Reparse Points)**
   Evalúa `WIN32_FIND_DATAW::dwReserved0` utilizando las macros estándar de `<winnt.h>` (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`) para evitar bucles infinitos causados por enlaces simbólicos y puntos de montaje de volumen.
4. **Motor Heurístico de Recuperación de Espacio**
   Clasifica el espacio recuperable en dos niveles operativos:
   - **`[SAFE]`**: Cachés deterministas de gestores de paquetes (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`), cachés de sombreadores (`DXCache`, `ShaderCache`), volcados de memoria y directorios temporales huérfanos.
   - **`[REVIEW]`**: Archivos comprimidos que ya han sido extraídos en una carpeta contigua con el mismo nombre base, carpetas de copia duplicadas, artefactos de compilación reconstruibles (`target`, `node_modules`, `.venv`) y archivos grandes sin modificar durante más de 180 días.
5. **Informes Markdown y JSON con Navegación Directa**
   Genera tablas Markdown estructuradas (`allocsight report`) y salidas JSON (`-j`) donde cada ruta incluye un URI `file:///` codificado según RFC 8089 para abrir carpetas o archivos con un solo clic.

---

## Arquitectura del Sistema

![AllocSight System Architecture](assets/architecture.png)

El código fuente está organizado como una tubería modular de cabeceras C++17 dentro de [`src/`](../../src/):

| Módulo | Responsabilidad Principal |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | Árbol de nodos `FsNode`, geometría de alineación de clústeres `VolumeMetrics`, adquisición del privilegio `SeBackupPrivilege`, conversión UTF-8/UTF-16 y codificación de URI `file:///`. |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | Cola de trabajo multihilo `ParallelScanner`, enumeración `FindFirstFileExW` de gran búfer, protección contra bucles de enlaces simbólicos e inspector `NtfsStreamInspector`. |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | Motor `QueryFilter` con algoritmo iterativo de dos punteros (`wildcardMatch`), evaluación de vectores `MetricPredicate` y `AttributePredicate`, y poda de subárboles. |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | Formateadores de salida `ReportEngine` (`drives`, `tree`, `top`, `categories`, `analyze`, `report`) y reglas heurísticas de diagnóstico. |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | Punto de entrada CLI Unicode (`wmain`), análisis de argumentos y resumen de telemetría. |

---

## Pruebas de Rendimiento: Comparativa con Métodos Actuales de Escaneo por IA

En una prueba determinista sobre un volumen NTFS con clústeres de 4 KB que contiene **100.000 archivos distribuidos en 1.100 directorios** (512 bytes por archivo: **48,8 MB lógicos frente a 390,6 MB de ocupación física real**), se midió la latencia de 11 herramientas en Windows (mediana de 5 ejecuciones con caché caliente; reproducible mediante [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/benchmark.png?v=1.1.2)

| Herramienta / Método | Latencia Medida | Rendimiento | Velocidad Relativa | Asignación Física (390,6 MB) | Salida JSON Estructurada | Seguridad contra Bucles y Cloud |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **dua v2.45.0 (Rust `jwalk` paralelo)** | **142,7 ms** | **700.771 archivos/s** | **0,85x (1,18x más rápido)** | Solo lógica (48,8 MB en Windows) | No (TUI interactivo / texto) | Filtro estándar de enlaces |
| **AllocSight v1.1.2 (16 Núcleos)** (`-t 16`) | **168,4 ms** | **593.824 archivos/s** | **1,00x (Base)** | **Exacta (Física + Lógica)** | **Nativa (`file:///` URIs)** | **Protección por kernel + Cloud Recall 0 B** |
| **AllocSight v1.1.2 (4 Núcleos)** (`-t 4`) | **215,8 ms** | 463.392 archivos/s | 1,28x más lento | **Exacta (Física + Lógica)** | **Nativa (`file:///` URIs)** | **Protección por kernel + Cloud Recall 0 B** |
| **Robocopy (`/L /S /BYTES /MT:16`)** | **223,7 ms** | 447.027 archivos/s | 1,33x más lento | Solo lógica (48,8 MB) | No (Solo resumen plano) | Recorrido estándar integrado |
| **AllocSight v1.1.2 (2 Núcleos)** (`-t 2`) | **341,6 ms** | 292.740 archivos/s | 2,03x más lento | **Exacta (Física + Lógica)** | **Nativa (`file:///` URIs)** | **Protección por kernel + Cloud Recall 0 B** |
| **PowerShell 7 (`.NET EnumerateFiles`)** | **398,6 ms** | 250.878 archivos/s | 2,37x más lento | Solo lógica (48,8 MB) | No (Requiere script) | Falla ante denegación de permisos sin catch |
| **Python 3.13 (`os.scandir` + stat en caché)** | **420,4 ms** | 237.869 archivos/s | 2,50x más lento | Solo lógica (48,8 MB) | Requiere script | Monohilo limitado por GIL |
| **AllocSight v1.1.2 (1 Núcleo)** (`-t 1`) | **612,3 ms** | 163.322 archivos/s | 3,64x más lento | **Exacta (Física + Lógica)** | **Nativa (`file:///` URIs)** | **Protección por kernel + Cloud Recall 0 B** |
| **CMD (`cmd.exe /c dir /s /a /-c`)** | **1.172,5 ms** | 85.288 archivos/s | 6,96x más lento | Solo lógica (48,8 MB) | No (Desborda contexto de IA) | Inseguro ante rutas profundas |
| **PowerShell 7 (`Get-ChildItem -Recurse`)** | **2.361,9 ms** | 42.339 archivos/s | 14,03x más lento | Solo lógica (48,8 MB) | No (Sobrecarga de `FileInfo`) | Sigue junctions por defecto; bucles |
| **dust v1.2.6 (Rust `rayon` paralelo)** | **3.313,3 ms** | 30.181 archivos/s | 19,68x más lento | Exacta (390,6 MB) | Opcional (`-j`) | Abre identificador kernel por archivo en Win32 |
| **Node.js v22 (`fs.readdirSync` + stat)** | **19.791,8 ms** | 5.053 archivos/s | 117,53x más lento | Solo lógica (48,8 MB) | Requiere script | `Dirent` carece de tamaño; 100k llamadas stat |
| **Python 3.13 (`os.walk` + `os.path.getsize`)** | **20.361,3 ms** | 4.911 archivos/s | 120,91x más lento | Solo lógica (48,8 MB) | Requiere script | 100.000 llamadas `GetFileAttributesExW` |
| **Sysinternals `du64.exe` v1.62** | **43.204,1 ms** | 2.315 archivos/s | 256,56x más lento | Exacta (390,6 MB) | No (Solo texto de consola) | Inspección de flujos monohilo por archivo |

### Escalabilidad Multinúcleo y Simulación de Dispositivos Heredados (1 ~ 16 Núcleos CPU)

Para garantizar un rendimiento subsegundo en equipos más antiguos o de especificaciones bajas (como máquinas virtuales de un solo núcleo, portátiles antiguos de doble núcleo o PCs industriales integrados), AllocSight permite limitar explícitamente los hilos de trabajo mediante el parámetro `-t <N>`. A continuación se muestra la curva de escalabilidad empírica en el conjunto de prueba (100.000 archivos, NTFS con clústeres de 4 KB):

| Perfil de Hardware / Hilos | Núcleos CPU Activos | Latencia (100k Archivos) | Rendimiento | Aceleración Relativa | Ventaja vs. Métodos de Escaneo Convencionales |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **AllocSight (Modo Heredado Mononúcleo)** (`-t 1`) | **1 Núcleo** (PC antiguo de 1 núcleo / VM económica) | **612,3 ms** | 163.322 archivos/s | 1,00x | **Aún 3,8x más rápido que PowerShell 7 y 33x más rápido que Node.js/Python** |
| **AllocSight (Bajo Consumo Doble Núcleo)** (`-t 2`) | **2 Núcleos** (Portátil antiguo de 2 núcleos / IPC) | **341,6 ms** | 292.740 archivos/s | 1,79x más rápido | **9,7x más rápido que dust (16 núcleos), 6,9x más rápido que PowerShell 7** |
| **AllocSight (Estándar Cuatro Núcleos)** (`-t 4`) | **4 Núcleos** (PC de oficina convencional de 4 núcleos) | **215,8 ms** | 463.392 archivos/s | 2,84x más rápido | **Finalización instantánea subsegundo; 1,9x más rápido que Python os.scandir** |
| **AllocSight v1.1.2 (Estación de Trabajo Completa)** (`-t 16`) | **16 Núcleos** (Procesador multinúcleo moderno) | **168,4 ms** | **593.824 archivos/s** | **3,64x más rápido** | **Cola híbrida con robo de trabajo; contención de mutex reducida en >80%** |

### Guía de Topología y Escaneo Concurrente para Múltiples Agentes y Discos

Cuando varios subagentes de IA autónomos escanean simultáneamente múltiples particiones de disco mediante procesos en segundo plano, es común observar que una unidad termina muy rápido mientras que otras parecen ralentizarse. El diagnóstico de ingeniería de AllocSight identifica cuatro factores físicos y arquitectónicos principales:

1. **Coubicación en el Mismo SSD Físico (Saturación de Canales y Bus)**:
   - Múltiples particiones lógicas a menudo comparten el mismo controlador SSD NVMe físico (por ejemplo, dos particiones lógicas en la misma unidad SSD física).
   - Escanear concurrentemente dos particiones en el *mismo disco físico* satura la cola del controlador NVMe y destruye la lectura anticipada del kernel.
   - **Mejor Práctica**: Escanear en paralelo particiones ubicadas en *discos físicos distintos*. Las particiones del mismo disco físico deben escanearse de forma secuencial. Compruebe la topología de antemano con `Get-Partition | Select DiskNumber, DriveLetter`.
2. **Sobresuscripción de Hilos de CPU (Presupuesto de Hilos)**:
   - Cada proceso de AllocSight detecta automáticamente los núcleos de CPU (p. ej., 16 núcleos) y lanza un grupo de trabajo coincidente.
   - Múltiples procesos simultáneos sin límites de hilos generan docenas de hilos compitiendo ferozmente por los núcleos de CPU, saturando las cachés L1/L2/L3.
   - **Mejor Práctica**: Asignar un presupuesto de hilos con `-t <núcleos / agentes>`. En un equipo de 16 núcleos con 4 agentes, use `-t 4` (`allocsight tree C:\ -t 4 -q`), reduciendo la sobrecarga de cambios de contexto hasta un 70%.
3. **Asimetría en la Cantidad de Archivos por Partición**:
   - La cantidad de archivos varía enormemente entre diferentes volúmenes. Por ejemplo, un volumen de datos pequeño puede contener solo decenas de miles de archivos (finalizando en tiempo subsegundo), mientras que un volumen grande con dependencias profundas de desarrollo contiene millones de archivos (requiriendo 10+ segundos). La diferencia de tiempo refleja el volumen real de archivos y no una degradación del escáner.
4. **Sobrecarga de Minifiltros en el Volumen del Sistema (C:)**:
   - La unidad del sistema (`C:\`) sufre latencia adicional debido a la inspección del controlador minifiltro de Windows Defender (`WdFilter.sys`), la paginación activa del sistema operativo y las comprobaciones de listas de control de acceso (ACL) en directorios protegidos.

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
| `analyze <ruta>` | Ejecuta el diagnóstico heurístico de limpieza (`[SAFE]` vs. `[REVIEW]`) en consola o JSON. |
| `report <ruta>` | Genera un informe Markdown completo con enlaces `file:///` clicables. |

### Opciones

| Opción | Argumento | Por Defecto | Descripción |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(ninguno)* | Aplica predicados de filtrado separados por punto y coma antes de agregar resultados. |
| `-d`, `--depth` | `<int>` | `2` | Profundidad máxima del árbol de directorios en el modo `tree`. |
| `-n`, `--top` | `<int>` | `20` | Número máximo de elementos mostrados por nivel o tabla. |
| `-m`, `--min-size` | `<size>` | `0` | Tamaño físico mínimo para mostrar un elemento (ej. `50mb`, `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | Número de hilos de trabajo (por defecto: concurrencia de hardware entre `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | Escribe la salida directamente en el archivo especificado (UTF-8). |
| `--files` | *(ninguno)* | `false` | Limita la salida de `top` o `tree` únicamente a archivos regulares. |
| `--folders` | *(ninguno)* | `false` | Limita la salida de `top` o `tree` únicamente a directorios. |
| `--ads` | *(ninguno)* | `false` | Inspecciona flujos de datos alternativos NTFS mediante `FindFirstStreamW`. |
| `--hardlinks` | *(ninguno)* | `false` | Desduplica enlaces duros NTFS (evita el doble cómputo en WinSxS o carpetas del sistema). |
| `--logical` | *(ninguno)* | `false` | Ordena y muestra tamaños lógicos en lugar de asignación de clústeres. |
| `--unlocaldisk` | *(ninguno)* | `false` | Habilita el escaneo de dispositivos no locales o portátiles (teléfonos móviles, almacenamiento MTP/WPD). Obligatorio para destinos `wpd:`. |
| `-j`, `--json` | *(ninguno)* | `false` | Emite salida en formato JSON estructurado para scripts o agentes de IA. |
| `-q`, `--quiet` | *(ninguno)* | `false` | Suprime el resumen de telemetría de escaneo en `stderr`. |

### Ejemplos de Uso

```powershell
# 1. Inspeccionar volúmenes locales montados
allocsight drives

# 2. Mostrar árbol de asignación de 3 niveles en D:\ (>= 100 MB)
allocsight tree D:\ -d 3 -m 100mb -n 20

# 3. Listar los 30 archivos individuales más grandes en D:\
allocsight top D:\ --files -n 30

# 4. Generar informe Markdown de diagnóstico de limpieza en C:\
allocsight report C:\ -n 40 -o informe_limpieza.md -q

# 5. Listar discos montados Y dispositivos portátiles conectados (smartphones / MTP)
allocsight drives --unlocaldisk

# 6. Escanear un teléfono móvil conectado (ej. carpeta de fotos DCIM)
allocsight tree "wpd:0\DCIM" -d 2 -n 20 --unlocaldisk -q

# 7. Diagnóstico inteligente de limpieza en el teléfono (APK, vídeos grandes, descargas)
allocsight analyze "wpd:0" -n 30 --unlocaldisk -q
```

### Escaneo de Smartphones y Almacenamiento Portátil (MTP / WPD)

Los teléfonos conectados por USB funcionan mediante el Protocolo de Transferencia Multimedia (MTP) en el espacio de nombres de Dispositivos Portátiles de Windows (WPD) sin letras de unidad. AllocSight incluye un motor de recorrido COM WPD nativo sin dependencias externas:

- **Aislamiento Seguro Explícito (`--unlocaldisk`)**: Debido a que los dispositivos MTP transfieren paquetes USB en serie sin asignación de clústeres físicos, el escaneo de dispositivos portátiles exige obligatoriamente la bandera `--unlocaldisk`.
- **Prevención de Escaneo Masivo**: Si conecta varios teléfonos simultáneamente, AllocSight **nunca** escaneará todos a ciegas; listará los dispositivos disponibles y le solicitará especificar el índice (`wpd:0`) o modelo (`wpd:Xiaomi`).
- **Navegación Directa a Subcarpetas**: Puede apuntar directamente a subdirectorios internos (ej. `"wpd:0\DCIM"` o `"wpd:0\Download"`) para evitar esperas y ahorrar batería.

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
| `safe_temp_cache` | `SAFE` | Directorios de caché/temporales conocidos (`temp`, `tmp`, `cache`, `dxcache`, `_cacache`, `pnpm-cache`, `squirreltemp`, `crashpad`, `shadercache`, `gpucache`) $\ge 10\text{ MB}$. |
| `orphan_staging` | `SAFE` | Directorios temporales de instaladores interrumpidos o perfiles de automatización de navegadores $\ge 20\text{ MB}$. |
| `logs_and_temp_files` | `SAFE` | Archivos individuales `.log`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.ushaderprecache` $\ge 10\text{ MB}$. |
| `already_extracted_archive` | `REVIEW` | Archivo comprimido (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ MB}$ cuyo nombre base coincide con un directorio contiguo ya extraído. |
| `duplicate_copy_folder` | `REVIEW` | Directorios con sufijos de copia (`- Copy`, `- 副本`, `old_backup`) $\ge 50\text{ MB}$. |
| `dev_artifacts` | `REVIEW` | Directorios de dependencias o compilación reconstruibles (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) $\ge 50\text{ MB}$. |
| `large_archives_installers` | `REVIEW` | Imágenes de disco, paquetes wheel, símbolos de depuración o instaladores (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ MB}$. |
| `wsl_docker_vhdx` | `REVIEW` | Imágenes de disco virtual WSL2 o Docker (`ext4.vhdx` $\ge 2\text{ GB}$); recuperable mediante `wsl --shutdown` y `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Cachés de herramientas de compilación, gestores de paquetes y modelos ML (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$). |
| `ide_system_caches` | `REVIEW` | Cachés de indexación de símbolos y espacios de trabajo de IDE (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$). |
| `bloated_git_pack` | `REVIEW` | Almacenamiento excesivo de paquetes de objetos Git (`.git/objects/pack` $\ge 200\text{ MB}$); recuperable mediante `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Archivos individuales $\ge 250\text{ MB}$ sin modificaciones durante más de 180 días. |

---

## Integración con Agentes de IA y JSON

Al pasar `-j` / `--json` a cualquier comando, se emite JSON UTF-8 estrictamente escapado en `stdout` con los campos `path` y `fileUri` para cada elemento. Consulte [`SKILL.md`](../../SKILL.md) para más detalles.

---

## Compilación desde el Código Fuente

### Opción 1: Script PowerShell (MinGW-w64)

```powershell
.\build.ps1
```

O directamente con `g++`:

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -o allocsight.exe
```

### Opción 2: CMake (MSVC o MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Licencia

Distribuido bajo los términos de la [Licencia MIT](../../LICENSE). Copyright (c) 2026 AllocSight Contributors.
