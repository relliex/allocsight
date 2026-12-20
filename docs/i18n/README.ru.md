![AllocSight Banner](assets/ru/banner.png?v=1.1.3-2)

[![License: MIT](https://img.shields.io/badge/License-MIT-0284c7.svg?style=flat-square)](../../LICENSE)
[![Standard: C++17](https://img.shields.io/badge/C%2B%2B-17-4f46e5.svg?style=flat-square)](../../src/allocsight.cpp)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0f766e.svg?style=flat-square)](../../CMakeLists.txt)
[![Dependencies: Zero](https://img.shields.io/badge/Dependencies-None-059669.svg?style=flat-square)](../../build.ps1)

[**English**](../../README.md) | [**简体中文**](README.zh-CN.md) | [**Español**](README.es.md) | [**Français**](README.fr.md) | [**Русский**](README.ru.md) | [**العربية**](README.ar.md)

---

## Содержание

- [Обзор проекта](#обзор-проекта)
- [Ключевые технические возможности](#ключевые-технические-возможности)
- [Архитектура системы](#архитектура-системы)
- [Тесты производительности](#тесты-производительности)
- [Справочник командной строки](#справочник-командной-строки)
- [Грамматика фильтров запросов](#грамматика-фильтров-запросов)
- [Эвристические правила диагностики](#эвристические-правила-диагностики)
- [Интеграция с ИИ-агентами и JSON](#интеграция-с-ии-агентами-и-json)
- [Сборка из исходного кода](#сборка-из-исходного-кода)
- [Лицензия](#лицензия)

---

## Обзор проекта

**AllocSight** — это высокопараллельный анализатор распределения дисковых кластеров и движок точной ИИ-очистки памяти для ПК на Windows и подключенных смартфонов Android без внешних зависимостей. Написанный на чистом C++17 непосредственно поверх системных API ядра NT/Win32, сырых записей NTFS `$MFT`, Windows Portable Devices (WPD/MTP) и Android Debug Bridge (ADB), инструмент создан для разработчиков, системных администраторов и автономных ИИ-агентов, которым нужна субсекундная телеметрия накопителей без накладных расходов GUI.

В отличие от обычных утилит, учитывающих лишь логическую длину файла (`nFileSizeLow` / `nFileSizeHigh`), AllocSight вычисляет **реальное физическое распределение кластеров NTFS**, точно обрабатывая выравнивание по кластеру, сжатие NTFS (LZNT1/XPRESS), Windows CompactOS (`WofCompressedData`), разреженные файлы (sparse files), облачные файлы-заполнители, жесткие ссылки и альтернативные потоки данных (ADS).

![AllocSight Terminal Output](assets/ru/terminal-demo.png?v=1.1.3-2)

---

## Ключевые технические возможности

1. **Двойная архитектура входа 2x2 (ПК и смартфон)**
   - **ПК Режим 1 — Без администратора (`--non-admin`, по умолчанию)**: Без запросов UAC; использует динамически загружаемые функции `ntdll.dll` `NtOpenFile` (относительные дескрипторы каталогов) и `NtQueryDirectoryFile` (`FileFullDirectoryInformation` / `FileIdFullDirectoryInformation`) с автоматическим откатом на Win32.
   - **ПК Режим 2 — Администратор / Raw NTFS `$MFT` (`--admin` / `--mft`)**: Последовательно читает экстенты главной таблицы файлов `$MFT` блоками DMA по 4 МБ с параллельным разбором без выделений `malloc` (`accessErrors = 0`, полная видимость `C:\`). При запуске от обычного пользователя или ИИ-агента AllocSight сам вызывает официальный запрос UAC через `ShellExecuteExW("runas")` и возвращает stdout/stderr/JSON/код возврата в исходный терминал (`--no-elevate` для безголового CI).
   - **Смартфон Режим 1 — Android ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`)**: Полный 100% аудит хранилища телефона, объединяющий `df -k`, `dumpsys diskstats`, `pm list packages` (поиск осиротевших папок удаленных приложений) и однопроцессный `find -printf` по `/sdcard` (включая `Android/data` и `Android/obb`) по USB или беспроводному ADB.
   - **Смартфон Режим 2 — Без ADB MTP/WPD (`"mtp:0"` / `"wpd:0"`, `--no-adb`)**: Без включения отладки по USB; пакетное слияние свойств до 512 объектов между каталогами (`IPortableDevicePropertiesBulk`), автоматический режим `fast-5key` и отказоустойчивое восстановление после зависаний USB.
   - **Единый авто-вход**: Цель `"mobile:0" --unlocaldisk` (или `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`) автоматически выбирает активный ADB и при его отсутствии плавно переключается на MTP без ADB.
2. **Точный учет физических кластеров NTFS и дедупликация жестких ссылок без `CreateFileW`**
   - Выравнивает размеры по геометрии кластера (`GetDiskFreeSpaceW`), учитывает реальный размер сжатых/разреженных/CompactOS-файлов и считает облачные файлы-заполнители как `0 Б` на диске.
   - `--hardlinks` извлекает 64-битный `FileId` прямо из `FileIdFullDirectoryInformation` (или записей `$MFT`) в 64-сегментную хеш-таблицу `FlatUint64Set` — ноль лишних вызовов `CreateFileW`.
   - `--ads` проверяет альтернативные потоки NTFS (`:$DATA`) через `FindFirstStreamW` или атрибуты `$DATA` в `$MFT`.
3. **Защита от зацикливания на точках повторной обработки (Reparse Points)**
   Проверяет теги макросами `<winnt.h>` (`IsReparseTagNameSurrogate`, `IO_REPARSE_TAG_SYMLINK`, `IO_REPARSE_TAG_MOUNT_POINT`), исключая бесконечную рекурсию по симлинкам и точкам монтирования.
4. **Трехуровневый движок точной ИИ-очистки (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**
   - **`[SAFE]`**: Детерминированные кэши (`uv`, `pip`, `conda/pkgs`, `npm/_cacache`, `pnpm-cache`, `DXCache`, `ShaderCache`), корзины, мобильные кэши миниатюр (`.thumbnails`, `.photoShare\thumb`), очищаемые кэши Android-приложений, осиротевшие игровые OBB удаленных приложений, ротируемые логи и крэш-дампы.
   - **`[REVIEW]`**: Уже распакованные архивы, папки-дубликаты, пересобираемые артефакты (`node_modules`, `.venv`, `target`), медиа-папки мессенджеров, установщики `.apk`/`.exe`/`.msi`, остатки `Android/data` и старые крупные файлы (без двойного учета `[SAFE]` внутри `[REVIEW]`).
   - **`[PROTECTED]`**: Явные барьеры защиты личных данных (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, резервные копии) — исключаются из автоочистки и выводятся в `"protectedPaths"`, чтобы ИИ-агенты не удалили незаменимые файлы пользователя.
5. **Отчеты Markdown и JSON с прямыми ссылками навигации**
   Формирует таблицы Markdown (`allocsight report`) и JSON (`-j`) с RFC 8089 URI `file:///` и полной телеметрией `telemetry`.

---

## Архитектура системы

![AllocSight System Architecture](assets/ru/architecture.png?v=1.1.3-2)

Исходный код организован в виде модульного конвейера заголовочных файлов C++17 в каталоге [`src/`](../../src/):

| Модуль | Основное назначение |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | Пул `NodeArena` (`64 КБ`–`1 МБ`), тривиально разрушаемые узлы `FsNode` (`104 Б`) с `FsNodePtr`, двухуровневая `aggregateParallel()`, `FlatUint64Set` / `FlatStringMap`, `VolumeMetrics`, `ScanSummary`, привилегии (`SeBackupPrivilege`, `SeManageVolumePrivilege`) и кодирование URI RFC 8089. |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | Нативный NT-обход по относительным дескрипторам (`NtOpenFile` + `NtQueryDirectoryFile` с резервным `FindFirstFileExW`), 64-сегментная дедупликация жестких ссылок без `CreateFileW`, защита от циклов и `NtfsStreamInspector`. |
| [`src/alloc_mft.hpp`](../../src/alloc_mft.hpp) | Административный движок `MftScanner`: последовательное чтение DMA 4 МБ сырого `$MFT` NTFS + параллельный парсер без `malloc` (USA fixups, объединение записей расширения, подавление 8.3, жесткие ссылки, ADS и CompactOS `WofCompressedData`). |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | Движки `WpdManager` и `WpdScanner` без зависимостей для MTP/WPD без ADB (`mtp:` / `wpd:`): пакетное слияние свойств до 512 объектов между папками (`IPortableDevicePropertiesBulk`), режим `fast-5key`, сеансы только для чтения и восстановление USB. |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | Движки Android ADB `AdbManager` и `AdbScanner` (`adb:0`, `adb:<IP>:<PORT>`): интеграция `df -k`, `dumpsys diskstats`, поиск сирот через `pm list packages` и построение дерева `/sdcard` однопроцессным `find -printf`. |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | Фильтр `QueryFilter` (итеративный `wildcardMatch`), таблица расширений `FlatStringMap`, отсечение поддеревьев по минимальному размеру, приоритет числовых предикатов и сохранение жестких ссылок. |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | Генераторы `ReportEngine` (`drives`, `tree`, `top`, `categories`, `analyze`, `report`), потоковая Top-K куча, O(1) корзины категорий, 3-уровневые эвристики `[SAFE]`/`[REVIEW]`/`[PROTECTED]` и JSON-телеметрия. |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | Точка входа CLI (`wmain`), маршрутизация 2x2, автоповышение прав UAC через `ShellExecuteExW("runas")` с ретрансляцией stdout/JSON и структурированные JSON-ошибки. |

---

## Тесты производительности

> **Открытые аналоги, лидеры индустрии и честный выбор инструмента**

Сравнивать нативный C++ инструмент только со скриптами — нечестно. Чтобы дать пользователям реальную свободу выбора и задать ориентиры для дальнейшей оптимизации, мы протестировали AllocSight наравне с **лучшими open-source CLI-анализаторами** (`dua`, `gdu`, `erdtree`, `diskus`, `pdu`, `dust`, а также `fd` как эталон обхода), **Microsoft Sysinternals `du64`** и **лидерами Windows `$MFT` / резидентной индексации** (`WizTree`, `Everything`).

### 1. Тест поддерева (100 000 файлов NTFS, без админа, один и тот же том)

Все 16 замеров выполнены **на одном несистемном томе NTFS (4 КБ), в одной сессии и с нативным перенаправлением `> NUL`** на **Windows 11 x64 NVMe SSD (12C/16T)** в тёплом кэше (медиана 5 запусков для `< 1 с`, 2–3 для `> 1 с`; воспроизводится через [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/ru/benchmark.png?v=1.2.0-peers)

| Инструмент / Проект | Лицензия / Язык | Время | Скорость | Отношение | Кроссплатформенность | Сильные стороны и компромиссы |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **AllocSight v1.2.0 (`-t 16`)** | MIT / C++17 | **61,0 мс** | **1 638 675 /с** | **1,00x (База)** | Windows (+Android) | Относительные дескрипторы NT + кластеры 4 КБ + JSON + 3-уровневая ИИ-очистка |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | MIT / Rust | **77,4 мс** | **1 291 601 /с** | **1,27x** | **Win / Linux / macOS** | **Обогнал AllocSight `-t 4`**; интерактивный TUI (`dua i`), SVG flamegraph, снимки |
| **AllocSight v1.2.0 (`-t 4`)** | MIT / C++17 | **80,1 мс** | **1 248 995 /с** | 1,31x | Windows (+Android) | Бюджет 4 потока для ИИ-агентов (12 потоков свободны) |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** *(эталон обхода)* | MIT / Rust | **89,4 мс** | **1 118 750 /с** | 1,47x | **Win / Linux / macOS** | Чистый параллельный обход (`ignore`; без подсчёта размеров) |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | MIT / Go | **127,9 мс** | **782 048 /с** | 2,10x | **Win / Linux / macOS** | Интерактивный TUI, встроенный **Web UI**, кэш SQLite/BadgerDB, просмотр архивов |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Встроен в Win | **165,1 мс** | 605 764 /с | 2,71x | Windows | Без установки; только текстовая сводка и логические байты |
| **PowerShell 7.6** (`.NET EnumFiles`) | MIT / .NET | **165,7 мс** | 603 413 /с | 2,72x | Кроссплатформенный | Быстрый итератор; только логические байты |
| **AllocSight v1.2.0 (`-t 1`)** | MIT / C++17 | **170,1 мс** | 587 923 /с | 2,79x | Windows (+Android) | Однопоточный режим; почти наравне с Robocopy MT:16 и .NET |
| **Python 3.13** (`os.scandir`) | PSF / Python | **261,1 мс** | 382 980 /с | 4,28x | Кроссплатформенный | Ограничен GIL; кэшированный `DirEntry.stat` |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | MIT / Rust | **262,7 мс** | 380 734 /с | 4,31x | **Win / Linux / macOS** | Красивое цветное дерево и `.gitignore` *(физ. режим в Win: 23,3 с)* |
| **Node.js v24** (`fs.readdir+stat`) | MIT / JS | **1 001,5 мс** | 99 850 /с | 16,42x | Кроссплатформенный | Тот же несистемный том (без штрафа Defender на `C:\`) |
| **[`diskus` v0.9.0](https://github.com/sharkdp/diskus)** | MIT / Rust | **1 558,0 мс** | 64 185 /с | 25,54x | **Win / Linux / macOS** | Минималистичный `du -sh`; пофайловый Win32-запрос (очень быстр на Linux) |
| **[`pdu` v0.24.1](https://github.com/KSXGitHub/parallel-disk-usage)** | Apache-2.0 / Rust | **1 566,8 мс** | 63 822 /с | 25,69x | **Win / Linux / macOS** | ASCII-график и JSON; пофайловые накладные в Windows |
| **[`dust` v1.2.8](https://github.com/bootandy/dust)** | Apache-2.0 / Rust | **1 573,7 мс** | 63 544 /с | 25,80x | **Win / Linux / macOS** | Популярное дерево со шкалами; отлично работает на Linux/macOS |
| **PowerShell 7.6** (`Get-ChildItem`) | MIT / .NET | **2 399,5 мс** | 41 675 /с | 39,34x | Кроссплатформенный | Тяжёлое выделение объектов `FileInfo` |
| **Sysinternals `du64`** (`-q`) | Microsoft | **17 687,2 мс** | 5 654 /с | 289,95x | Windows | Официальный однопоточный CLI + пофайловый запрос |

### 2. Битва на полном томе (~2,75 млн файлов, ~333 тыс. папок, обезличено)

| Инструмент / Движок | Уровень доступа | Время (~2,75 млн файлов) | Особенности и компромиссы |
| :--- | :---: | :---: | :--- |
| **[`Everything`](https://www.voidtools.com/)** *(арх. ориентир)* | Фоновая служба (`$MFT` + USN) | **< 0,05 с** *(запрос)* | Постоянный индекс в ОЗУ; непревзойдённый мгновенный поиск по ПК |
| **AllocSight v1.2.0 (`--admin`)** | Сырой `$MFT` (`SEQUENTIAL_SCAN`) | **2,04 с** *(тёпл.)* / **~4,96 с** *(холод.+UAC)* | CLI без демона (`1,95 с` внутри, `accessErrors = 0`), JSON и 3-уровневая очистка |
| **[`WizTree` v4.35](https://diskanalyzer.com/)** (`/admin=1`) | Сырой `$MFT` (`/exportmaxdepth=2`) | **4,77 с** *(стабильно)* | Король визуальной карты Treemap в Windows + экспорт CLI CSV (бесплатно для личного использования) |
| **AllocSight v1.2.0 (`--non-admin`)** | Относительные дескрипторы NT (`-t 16`) | **7,63 с** | Без UAC; полное дерево в памяти (`--hardlinks`: `7,27 с`) |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** (`--unrestricted`) | Rust `ignore` (`> NUL`) | **8,38 с** | Эталон чистого параллельного обхода |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | Rust `jwalk`/rayon | **8,78 с** | Всего на **15%** медленнее AllocSight без админа, кроссплатформенный + TUI |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | Go goroutines | **9,89 с** | Кроссплатформенный с TUI, Web UI и кэшем БД |
| **Robocopy** (`/MT:16 /NFL /NDL`) | Встроен в Windows | **28,34 с** | Только плоская сводка |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | Дерево Rust | **33,44 с** | Богатый цветной вывод дерева |

> **Проверка на Android (~56 тыс. файлов `/sdcard` + весь `/data`, обезличено)**: Беспроводной ADB проанализировал 100% хранилища за **24,05 с** (`accessErrors = 0`); MTP без ADB ускорил пакетные запросы в **5,4x**, а `fast-5key` — ещё в **2,3x**.

### 3. Как выбрать подходящий инструмент (честные альтернативы)

- **Мгновенный (<50 мс) поиск файлов по всему ПК**: Выбирайте **[Everything](https://www.voidtools.com/)** (постоянная служба USN-индексации в ОЗУ).
- **Визуальная карта диска Treemap (GUI)**: Выбирайте **[WizTree](https://diskanalyzer.com/)** или открытый **[WinDirStat 2.x](https://github.com/windirstat/windirstat)** — у AllocSight нет GUI.
- **Кроссплатформенный CLI (Linux/macOS/Windows) + TUI / Web UI**: Выбирайте **[dua](https://github.com/Byron/dua-cli)**, **[gdu](https://github.com/dundee/gdu)** или **[dust](https://github.com/bootandy/dust)**.
- **CLI для Windows + Android без демона под ИИ-агентов и безопасную очистку**: Выбирайте **AllocSight** (NT-дескрипторы, `$MFT`/UAC, ADB/MTP и барьеры `[SAFE]`/`[REVIEW]`/`[PROTECTED]`).

### Руководство по топологии многоагентного сканирования

1. **Общий физический SSD**: Сканируйте параллельно только разделы на *разных физических дисках* (`Get-Partition | Select DiskNumber, DriveLetter`).
2. **Бюджет потоков**: Задавайте `-t <ядра / агенты>` (например, `allocsight tree C:\ -t 4 -q`).
3. **Минифильтр на `C:`**: Режим `--admin` (`ntfs-mft`) напрямую обходит пофайловую проверку `WdFilter.sys` и ACL.

---

## Справочник командной строки

### Синтаксис

```text
allocsight <команда> [путь] [опции]
```

### Команды

| Команда | Описание |
| :--- | :--- |
| `drives` | Выводит список всех логических томов с типом ФС, размером кластера, емкостью и процентом заполнения. |
| `tree <путь>` | Отображает иерархическое дерево каталогов, отсортированное по физическому объему кластеров. |
| `audit <путь>` | **Рекомендуется для ИИ**: Полная сводка за один проход без усечения (`volume`, `tree`, все категории/расширения, крупные файлы/папки, 3-уровневая диагностика, `osManagedPaths`, `topUnclassifiedDirs`, встроенный `aiGuidance` и полная `telemetry`). |
| `dump <путь>` | Потоковый экспорт 100% всех файлов и каталогов в формате NDJSON/JSONL без усечения (память O(1)). |
| `top <путь>` | Выводит крупнейшие файлы и/или каталоги (без усечения при `-m` или `-n 0`). |
| `categories <путь>` | Группирует физический и логический объем по всем категориям файлов и расширениям. |
| `analyze <путь>` | Полная диагностика без усечения (`[SAFE]` / `[REVIEW]` / `[PROTECTED]` + `osManagedPaths` + `topUnclassifiedDirs` + `aiGuidance`). |
| `report <путь>` | Генерирует подробный Markdown-отчет с кликабельными ссылками `file:///` и инструкциями безопасности для ИИ. |

### Опции

| Флаг | Аргумент | По умолчанию | Описание |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<выражение>` | *(нет)* | Применяет предикаты фильтрации (разделенные `;`) перед агрегацией дерева. |
| `-d`, `--depth` | `<число>` | `2` ПК / `4` Смартфон (`3` для `audit`) | Максимальная глубина отображения (`-1` = без ограничений), не обрезает подсчет. |
| `--scan-depth` | `<число>` | `-1` | Явно ограничивает глубину обхода при сканировании (удобно для медленных MTP-устройств). |
| `-n`, `--top` | `<число>` | `0` (без лимита) | Лимит элементов (`0` = без усечения по умолчанию для `audit`/`analyze`/`tree`/`categories`/`report`/`dump`; для обычного `top` без `-m` — `100`). |
| `-m`, `--min-size` | `<размер>` | `0` | Минимальный физический размер элемента для отображения (например, `50mb`, `1gb`). |
| `-t`, `--threads` | `<число>` | `auto` | Количество рабочих потоков `1..256` (по умолчанию: аппаратный параллелизм `8..16`). |
| `-o`, `--output` | `<файл>` | `stdout` | Записывает результат непосредственно в указанный файл (UTF-8). |
| `--files` | *(нет)* | `false` | Отображает только обычные файлы в режимах `top`, `tree` и `dump`. |
| `--folders` | *(нет)* | `false` | Отображает только каталоги в режимах `top`, `tree` и `dump`. |
| `--ads` | *(нет)* | `false` | Включает проверку альтернативных потоков NTFS через `FindFirstStreamW` или `$MFT`. |
| `--hardlinks` | *(нет)* | `false` | Дедупликация жестких ссылок NTFS с покаталожным отсечением поддеревьев. |
| `--logical` | *(нет)* | `false` | Сортирует и выводит логический размер вместо физического размера в кластерах. |
| `--no-cache` | *(нет)* | `false` | Обходит 180-секундный локальный кэш снимков ADB/MTP и запускает живое пересканирование. |
| `--direct-io` | *(нет)* | `false` | Включает `FILE_FLAG_NO_BUFFERING` для DMA-чтения `$MFT`, не засоряя страничный кэш ОС. |
| `--non-admin` | *(нет)* | `auto` | Принудительно использует стандартный режим `win32-nt` без прав администратора (без UAC). |
| `--admin`, `--mft` | *(нет)* | `auto` | Принудительно использует DMA-движок сырого NTFS `$MFT`; сам запрашивает официальный UAC при отсутствии прав. |
| `--no-elevate` | *(нет)* | `false` | Немедленно возвращает JSON `requiresAdmin: true` без окна UAC (для CI без GUI). |
| `--adb` | *(нет)* | `auto` | Принудительно включает глубокий режим Android ADB (подразумевает `--unlocaldisk`). |
| `--no-adb`, `--mtp` | *(нет)* | `auto` | Принудительно включает пакетный режим MTP/WPD без отладки USB (подразумевает `--unlocaldisk`). |
| `--mode` | `<имя>` | `auto` | Единый выбор режима: `auto`, `non-admin`, `admin`, `mft`, `adb`, `no-adb`, `mtp`. |
| `--unlocaldisk` | *(нет)* | `false` | Включает сканирование портативных/Android устройств (`mobile:0`, `adb:0`, `adb:<IP>:<PORT>`, `mtp:0`, `wpd:0`). |
| `-j`, `--json` | *(нет)* | `false` | Выводит структурированный JSON (`telemetry`, `protectedPaths` и JSON-ошибки) для ИИ-агентов. |
| `-q`, `--quiet` | *(нет)* | `false` | Отключает вывод сводки телеметрии сканирования в `stderr`. |

### Примеры использования

```powershell
# 1. Просмотр логических томов (добавьте --unlocaldisk для подключенных смартфонов)
allocsight drives
allocsight drives --unlocaldisk

# 2. Стандартное сканирование ПК без прав администратора (без UAC)
allocsight tree D:\ --non-admin -d 3 -m 100mb -n 20

# 3. Аудит диска C:\ с правами администратора / raw NTFS $MFT (автоматический запрос UAC)
allocsight analyze C:\ --admin -n 40 -j
allocsight tree C:\ --admin --hardlinks -d 2

# 4. Экспорт Markdown-отчета очистки с таблицами [SAFE] / [REVIEW] / [PROTECTED]
allocsight report C:\ --admin -n 40 -o report_cleanup.md -q

# 5. Единый мобильный вход (выбирает ADB в сети, иначе переключается на MTP без ADB)
allocsight analyze "mobile:0" --unlocaldisk -n 30

# 6. Явный режим ADB (USB или беспроводной IP:PORT с автоподключением; 100% /data + /sdcard + сироты)
allocsight tree "adb:0" --unlocaldisk -d 2
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -n 30 -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 7. Явный режим без ADB (MTP/WPD — без отладки по USB)
allocsight analyze "mtp:0" --unlocaldisk -n 30
allocsight tree "mtp:0\Download" --unlocaldisk -d 2
```

### Сканирование смартфонов и портативных накопителей (Двойной мобильный вход: ADB и без ADB MTP)

AllocSight предоставляет **два взаимодополняющих мобильных движка**, включаемых через `--unlocaldisk` (или `--adb` / `--no-adb`):

- **Режим ADB (`"adb:0"`, `"adb:<IP>:<PORT>"`, `--adb`) — 100% видимость памяти устройства**:
  - Объединяет `df -k`, `dumpsys diskstats`, `pm list packages` и однопроцессный `find -printf` по `/storage/emulated/0` (включая `Android/data` и `Android/obb`).
  - Показывает приватные `/data/data`, `/data/app`, очищаемые кэши каждого приложения (`>= 2 МБ`), полное дерево `/sdcard` и **осиротевшие папки удаленных приложений**.
  - Поддерживает USB ADB и беспроводной TCP ADB (`"adb:<IP>:<PORT>"` подключается автоматически).
- **Режим без ADB / MTP (`"mtp:0"` / `"wpd:0"`, `--no-adb`) — Без настройки отладки USB**:
  - Использует Windows Portable Devices COM с **пакетным слиянием свойств до 512 объектов между папками**, режимом `fast-5key`, сеансами только для чтения и устойчивым восстановлением после зависания USB (`0x802A0006`).
  - Явно сообщает скрытый системой объем раздела `/data` (`visibilityNote`), чтобы ИИ-агенты не путали ограничения MTP с отсутствующими файлами.
- **Единый вход (`"mobile:0"`) и подпапки**: `"mobile:0" --unlocaldisk` выбирает активный ADB и плавно откатывается на MTP без ADB. Оба режима поддерживают прямое сканирование подпапок (`"adb:0/DCIM"`, `"mtp:0\Download"`).

---

## Грамматика фильтров запросов

Выражения фильтрации (`-f "<выражение>"`) состоят из одного или нескольких условий, разделенных точкой с запятой (`;`). Префикс `!` или `-` перед условием инвертирует его (исключение).

| Тип условия | Синтаксис | Примеры | Семантика |
| :--- | :--- | :--- | :--- |
| **Маска файла** | `<маска>` | `*.gguf;*.safetensors` / `!*.log` | Итеративное двухкурсорное сопоставление шаблонов (`*`, `?`) по имени файла. |
| **Маска каталога** | `dir:<маска>` или `<маска>/` | `dir:node_modules;dir:.venv` / `!dir:windows` | Включает или исключает файлы внутри соответствующих родительских каталогов на любой глубине. |
| **Границы размера** | `[метрика]<оп><знач><ед>` | `>100mb` / `allocated>1gb` / `logical<4kb` | Метрики: `allocated` (`alloc`, `cluster`, `disk`), `logical` (`log`, `size`). Единицы: `b`, `kb`, `mb`, `gb`, `tb`. |
| **Возраст файла** | `[поле]<оп><знач><ед>` | `>6months` / `created>30days` / `accessed<7d` | Поля: `modified` (`mtime`, `mod`, `age`), `created` (`ctime`), `accessed` (`atime`). Единицы: `s`, `m`, `h`, `d`, `w`, `mo`, `y`. |
| **Категория** | `category:<имя>` | `category:AI Models` / `!category:Archives` | Фильтрация по встроенным группам файлов (веса моделей ИИ, архивы, виртуальные диски и др.). |
| **Атрибуты** | `attr:<флаги>` | `attr:hidden+system` / `attr:sparse-readonly` | Флаги: `archive`, `system`, `readonly`, `hidden`, `compressed`, `encrypted`, `offline`, `temporary`, `sparse`, `ads`. |

---

## Эвристические правила диагностики

| Идентификатор правила | Уровень | Логика обнаружения |
| :--- | :---: | :--- |
| `recycle_bin` | `SAFE` | Непустые системные контейнеры корзины (`$Recycle.Bin` или `RECYCLER`). |
| `mobile_trash_thumbnails` | `SAFE` | Мобильные корзины и пересоздаваемые кэши миниатюр (`.RecycleBinHW`, `.Trash`, `.thumbnails`, `.photoShare\thumb` $\ge 1\text{ МБ}$). |
| `android_orphan_obb` | `SAFE` | Осиротевшие игровые каталоги OBB (`Android/obb/<pkg>`) удаленных приложений (сверка с `pm list packages`). |
| `safe_temp_cache` | `SAFE` | Известные кэш/временные/лог-каталоги (`temp`, `cache`, `dxcache`, `_cacache`, `crashpad`, `shadercache`, `xlog`, `flog`, `msflogs`, `ad_cache`) $\ge 10\text{ МБ}$ (ПК) / $\ge 2\text{ МБ}$ (Смартфон). |
| `orphan_staging` | `SAFE` | Осиротевшие каталоги распаковки установщиков или временные профили браузерной автоматизации $\ge 20\text{ МБ}$. |
| `logs_and_temp_files` | `SAFE` | Файлы `.log`, `.log.*`, `.xlog`, `.xcrash`, `.dmp`, `.tmp`, `.bak`, `.old`, `.crdownload`, `.part` $\ge 10\text{ МБ}$ (ПК) / $\ge 1\text{ МБ}$ (Смартфон). |
| `android_orphan_app_data` | `REVIEW` | Остаточные папки `Android/data/<pkg>` или `Android/media/<pkg>` удаленных приложений (проверьте наличие экспортированных данных). |
| `mobile_app_media_cache` | `REVIEW` | Крупные папки медиафайлов мессенджеров (`WeiXin`, `MicroMsg`, `QQ`, `Telegram`, `Screenshots` $\ge 50\text{ МБ}$). |
| `mobile_installers` | `REVIEW` | Установочные пакеты (`.apk`, `.xapk`, `.apks`, `.exe`, `.msi` $\ge 10\text{ МБ}$) — никогда не удаляются вслепую. |
| `already_extracted_archive` | `REVIEW` | Архив (`.zip`, `.7z`, `.rar`, `.tar.gz`, `.tgz`) $\ge 50\text{ МБ}$, базовое имя которого совпадает с уже существующей соседней папкой. |
| `duplicate_copy_folder` | `REVIEW` | Каталоги с суффиксами копий (`- Copy`, `- 副本`, `old_backup`) объемом $\ge 50\text{ МБ}$. |
| `dev_artifacts` | `REVIEW` | Воспроизводимые каталоги сборки и зависимостей (`node_modules`, `.venv`, `venv`, `__pycache__`, `target`) объемом $\ge 50\text{ МБ}$. |
| `large_archives_installers` | `REVIEW` | Образы дисков, пакеты wheel, отладочные символы или установщики (`.iso`, `.whl`, `.conda`, `.msi`, `.pdb`) $\ge 100\text{ МБ}$. |
| `wsl_docker_vhdx` | `REVIEW` | Образы виртуальных дисков WSL2 или Docker (`ext4.vhdx` $\ge 2\text{ ГБ}$); освобождается через `wsl --shutdown` и `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | Кэши инструментов сборки, пакетных менеджеров и моделей ML (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ МБ}$). |
| `ide_system_caches` | `REVIEW` | Кэши индексации символов и рабочих пространств IDE (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ МБ}$). |
| `bloated_git_pack` | `REVIEW` | Разросшиеся пакеты объектов Git (`.git/objects/pack` $\ge 200\text{ МБ}$); сжимается через `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | Отдельные файлы $\ge 250\text{ МБ}$ (ПК) / $\ge 50\text{ МБ}$ (Смартфон, вне защищенных папок), не изменявшиеся $> 180$ дней. |
| `protected_personal_data` | `PROTECTED` | Защитные барьеры личных данных (`DCIM\Camera`, `CallRecord`/`Recordings`, `Documents`, резервные копии) — исключены из очистки и выводятся в `"protectedPaths"`. |

---

## Интеграция с ИИ-агентами и JSON

Передача `-j` / `--json` (или `audit -j` / `dump`) выводит полный неусеченный UTF-8 JSON со встроенным `aiGuidance` (зоны высокого риска и правила безопасности), `osManagedPaths`, `topUnclassifiedDirs`, `protectedPaths`, полной `telemetry` (`inaccessiblePaths`, `reparsePoints`, `cloudPlaceholdersCount`, `ntfsMetadataBytes`) и структурированными ошибками `{"error": "..."}`. См. [`SKILL.md`](../../SKILL.md) и [`CHANGELOG.md`](../../CHANGELOG.md).

---

## Сборка из исходного кода

### Вариант 1: Скрипт PowerShell (MinGW-w64)

```powershell
.\build.ps1
```

Или прямая компиляция одной командой:

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -lportabledeviceguids -luuid -ladvapi32 -lshell32 -o allocsight.exe
```

### Вариант 2: CMake (MSVC или MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## Лицензия

Распространяется на условиях [лицензии MIT](../../LICENSE). Copyright (c) 2026 AllocSight Contributors.
