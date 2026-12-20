![AllocSight Banner](assets/ar/banner.png?v=1.1.3-2)

[![License: MIT](https://img.shields.io/badge/License-MIT-0284c7.svg?style=flat-square)](../../LICENSE)
[![Standard: C++17](https://img.shields.io/badge/C%2B%2B-17-4f46e5.svg?style=flat-square)](../../src/allocsight.cpp)
[![Platform: Windows x64](https://img.shields.io/badge/Platform-Windows%20x64-0f766e.svg?style=flat-square)](../../CMakeLists.txt)
[![Dependencies: Zero](https://img.shields.io/badge/Dependencies-None-059669.svg?style=flat-square)](../../build.ps1)

[**English**](../../README.md) | [**简体中文**](README.zh-CN.md) | [**Español**](README.es.md) | [**Français**](README.fr.md) | [**Русский**](README.ru.md) | [**العربية**](README.ar.md)

---

## جدول المحتويات

- [نظرة عامة](#نظرة-عامة)
- [القدرات التقنية الأساسية](#القدرات-التقنية-الأساسية)
- [بنية النظام](#بنية-النظام)
- [اختبارات الأداء القياسية](#اختبارات-الأداء-القياسية)
- [مرجع واجهة سطر الأوامر](#مرجع-واجهة-سطر-الأوامر)
- [قواعد تعبيرات التصفية](#قواعد-تعبيرات-التصفية)
- [القواعد الاستدلالية لتشخيص المساحة](#القواعد-الاستدلالية-لتشخيص-المساحة)
- [التكامل مع وكلاء الذكاء الاصطناعي و JSON](#التكامل-مع-وكلاء-الذكاء-الاصطناعي-و-json)
- [البناء من الكود المصدري](#البناء-من-الكود-المصدري)
- [الترخيص](#الترخيص)

---

## نظرة عامة

**AllocSight** هو محرك سطر أوامر عالي التوازي لتحليل تخصيص مجموعات الأقراص وتنظيف المساحة بدقة لوكلاء الذكاء الاصطناعي على حواسيب Windows وهواتف Android المتصلة، دون أي تبعيات خارجية. كُتب بلغة C++17 الأصلية مباشرة فوق واجهات نواة NT/Win32، وسجلات `$MFT` الخام في NTFS، وواجهات Windows Portable Devices (WPD/MTP)، و Android Debug Bridge (ADB)، وصُمم لمطوري البرمجيات ومسؤولي الأنظمة ووكلاء الذكاء الاصطناعي المستقلين الذين يحتاجون إلى قياسات تخزين فائقة السرعة في أجزاء من الثانية دون عبء رسومي.

على عكس الأدوات التقليدية التي تعرض الحجم المنطقي للملفات فقط (`nFileSizeLow` / `nFileSizeHigh`)، يقوم AllocSight بحساب **التخصيص الفعلي لمجموعات NTFS الفيزيائية**، مع معالجة دقيقة لمحاذاة حجم المجموعة، وضغط NTFS (LZNT1/XPRESS)، و Windows CompactOS (`WofCompressedData`)، والملفات المتناثرة، وملفات الاستدعاء السحابية، والروابط الثابتة، وتدفقات البيانات البديلة (ADS).

![AllocSight Terminal Output](assets/ar/terminal-demo.png?v=1.1.3-2)

---

## القدرات التقنية الأساسية

1. **بنية الدخول المزدوج 2x2 (الحاسوب والهاتف)**
   - **وضع الحاسوب 1 — بدون مسؤول (`--non-admin`، الافتراضي)**: بدون نوافذ UAC؛ يستخدم مقابض مجلدات نسبية عبر `NtOpenFile` و `NtQueryDirectoryFile` (`FileFullDirectoryInformation` / `FileIdFullDirectoryInformation`) محملة ديناميكياً من `ntdll.dll` مع تراجع تلقائي إلى Win32.
   - **وضع الحاسوب 2 — مسؤول / `$MFT` خام لـ NTFS (`--admin` / `--mft`)**: يقرأ جدول الملفات الرئيسي `$MFT` بكتل DMA تسلسلية بحجم 4 ميجابايت بالتوازي مع محلل بدون `malloc` (`accessErrors = 0` ورؤية كاملة لقرص `C:\`). عند استدعائه من وكيل ذكاء اصطناعي أو مستخدم عادي، يُطلق AllocSight نافذة موافقة UAC الرسمية في Windows عبر `ShellExecuteExW("runas")` ويعيد توجيه المخرجات و JSON ورمز الخروج للطرفية المستدعية (مرّر `--no-elevate` في بيئات CI).
   - **وضع الهاتف 1 — Android ADB (`"adb:0"`، `"adb:<IP>:<PORT>"`، `--adb`)**: فحص شامل بنسبة 100% لتخزين الهاتف يجمع `df -k` و `dumpsys diskstats` و `pm list packages` (لاكتشاف المجلدات اليتيمة للتطبيقات المحذوفة) ومسح `find -printf` أحادي العملية عبر `/sdcard` (بما يشمل `Android/data` و `Android/obb`) عبر USB أو ADB اللاسلكي.
   - **وضع الهاتف 2 — بدون ADB عبر MTP/WPD (`"mtp:0"` / `"wpd:0"`، `--no-adb`)**: لا يتطلب تفعيل تصحيح USB؛ دمج جماعي لخصائص 512 كائناً عبر المجلدات (`IPortableDevicePropertiesBulk`)، ووضع `fast-5key` التلقائي، واسترداد مرن من انقطاعات USB.
   - **مدخل موحد تلقائي**: استخدم `"mobile:0" --unlocaldisk` (أو `--mode <auto|non-admin|admin|mft|adb|no-adb|mtp>`) لاختيار ADB المتصل تلقائياً والتراجع بسلاسة إلى MTP بدون ADB.
2. **حساب دقيق للمجموعات الفيزيائية في NTFS وإزالة تكرار الروابط الثابتة بدون `CreateFileW`**
   - محاذاة التخصيص مع حجم المجموعة الفعلي (`GetDiskFreeSpaceW`)، واحتساب الحجم الفيزيائي للملفات المضغوطة والمتناثرة و CompactOS، وعدّ الملفات السحابية غير المحملة `0 B` محلياً.
   - يقرأ `--hardlinks` معرّف `FileId` ذي 64 بت مباشرة من `FileIdFullDirectoryInformation` (أو `$MFT`) داخل 64 جدول `FlatUint64Set` مقسم — صفر استدعاءات إضافية لـ `CreateFileW`.
   - يفحص `--ads` تدفقات البيانات البديلة (`:$DATA`) عبر `FindFirstStreamW` أو سمات `$DATA` في `$MFT`.
3. **منع الحلقات اللانهائية لنقاط إعادة التحليل (Reparse Points)**
   يفحص الوسوم باستخدام ماكروهات `<winnt.h>` القياسية (`IsReparseTagNameSurrogate`، `IO_REPARSE_TAG_SYMLINK`، `IO_REPARSE_TAG_MOUNT_POINT`) لمنع التكرار اللانهائي.
4. **محرك التنظيف الدقيق ثلاثي المستويات (`[SAFE]` / `[REVIEW]` / `[PROTECTED]`)**
   - **`[SAFE]`**: ذاكرات التخزين المؤقت الحتمية (`uv`، `pip`، `conda/pkgs`، `npm/_cacache`، `pnpm-cache`، `DXCache`، `ShaderCache`)، سلال المحذوفات، ذاكرات مصغرات الهاتف (`.thumbnails`، `.photoShare\thumb`)، ذاكرات تطبيقات Android القابلة للمسح، مجلدات OBB اليتيمة للتطبيقات المحذوفة، السجلات الدورية، وتفريغات الأعطال.
   - **`[REVIEW]`**: الأرشيفات المفكوكة مسبقاً، مجلدات النسخ المكررة، مخرجات البناء القابلة لإعادة الإنشاء (`node_modules`، `.venv`، `target`)، وسائط تطبيقات المحادثة، حزم التثبيت `.apk`/`.exe`/`.msi`، بقايا `Android/data` اليتيمة، والملفات الضخمة القديمة (دون احتساب مزدوج بين `[SAFE]` و `[REVIEW]`).
   - **`[PROTECTED]`**: حواجز حماية صريحة للبيانات الشخصية (`DCIM\Camera`، `CallRecord`/`Recordings`، `Documents`، النسخ الاحتياطية) تُستثنى من التنظيف التلقائي وتُعرض تحت `"protectedPaths"` كي لا يحذف أي وكيل ذكاء اصطناعي ملفات لا يمكن تعويضها.
5. **تقارير Markdown و JSON قابلة للنقر المباشر**
   ينشئ جداول Markdown منظمة (`allocsight report`) ومخرجات JSON (`-j`) مع روابط `file:///` وفق معيار RFC 8089 وبيانات `telemetry` كاملة.

---

## بنية النظام

![AllocSight System Architecture](assets/ar/architecture.png?v=1.1.3-2)

ينظم الكود المصدري كخط أنابيب معياري بلغة C++17 داخل المجلد [`src/`](../../src/):

| الوحدة | المسؤولية الأساسية |
| :--- | :--- |
| [`src/alloc_types.hpp`](../../src/alloc_types.hpp) | مجمع الذاكرة `NodeArena` (`64 KB`–`1 MB`)، عقد `FsNode` (`104 B`) مع `FsNodePtr`، دالة `aggregateParallel()` ثنائية المستوى، `FlatUint64Set` / `FlatStringMap`، `VolumeMetrics`، `ScanSummary`، صلاحيات (`SeBackupPrivilege`، `SeManageVolumePrivilege`)، وترميز روابط RFC 8089. |
| [`src/alloc_scanner.hpp`](../../src/alloc_scanner.hpp) | فهرسة NT الأصلية بالمقابض النسبية (`NtOpenFile` + `NtQueryDirectoryFile` مع تراجع `FindFirstFileExW`)، إزالة تكرار الروابط الثابتة بـ 64 قسماً بدون `CreateFileW`، الحماية من الحلقات، وفاحص التدفقات `NtfsStreamInspector`. |
| [`src/alloc_mft.hpp`](../../src/alloc_mft.hpp) | محرك المسؤول `MftScanner` لقراءة `$MFT` الخام بتدفق DMA تسلسلي 4 ميجابايت + محلل متوازٍ بدون `malloc` (معالجة USA، دمج السجلات الممتدة، تجاهل أسماء 8.3، الروابط الثابتة، ADS، و CompactOS `WofCompressedData`). |
| [`src/alloc_wpd.hpp`](../../src/alloc_wpd.hpp) | محركا `WpdManager` و `WpdScanner` بدون تبعيات لوضع MTP/WPD بدون ADB (`mtp:` / `wpd:`) مع دمج جماعي لـ 512 كائناً عبر المجلدات (`IPortableDevicePropertiesBulk`)، ووضع `fast-5key`، وجلسات قراءة فقط، والتعافي من تعليق USB. |
| [`src/alloc_adb.hpp`](../../src/alloc_adb.hpp) | محركا Android ADB `AdbManager` و `AdbScanner` (`adb:0`، `adb:<IP>:<PORT>`) بدمج `df -k` و `dumpsys diskstats` وكشف التطبيقات اليتيمة عبر `pm list packages` وبناء شجرة `/sdcard` عبر `find -printf` أحادي العملية. |
| [`src/alloc_filter.hpp`](../../src/alloc_filter.hpp) | محرك التصفية `QueryFilter` (`wildcardMatch` غير العودي)، خريطة الامتدادات `FlatStringMap`، تقليم الأشجار الفرعية بالحد الأدنى للحجم، التقييم الرقمي أولاً، والحفاظ على الروابط الثابتة. |
| [`src/alloc_views.hpp`](../../src/alloc_views.hpp) | محركات العرض `ReportEngine` (`drives`، `tree`، `top`، `categories`، `analyze`، `report`)، كومة Top-K فورية، تصنيف فئات O(1)، قواعد التنظيف ثلاثية المستويات `[SAFE]`/`[REVIEW]`/`[PROTECTED]`، وقياسات JSON. |
| [`src/allocsight.cpp`](../../src/allocsight.cpp) | نقطة الدخول (`wmain`)، التوجيه المزدوج 2x2، الرفع التلقائي للصلاحيات عبر UAC (`ShellExecuteExW("runas")`) مع تمرير stdout/JSON، وأخطاء JSON المهيكلة. |

---

## اختبارات الأداء القياسية

> **مقارنة مفتوحة المصدر، رواد الصناعة، واختيار الأداة الأنسب**

مقارنة أداة C++ أصلية بالسكربتات فقط يعطي انطباعاً مبالغاً فيه. من منطلق الشفافية الهندسية ومنح المستخدم حرية اختيار الأفضل، وضعنا AllocSight جنباً إلى جنب مع **أقوى محللات الأقراص مفتوحة المصدر** (`dua`، `gdu`، `erdtree`، `diskus`، `pdu`، `dust` و `fd` كمرجع للتصفح الخالص)، وأداة مايكروسوفت الرسمية **`Sysinternals du64`**، ورواد `$MFT` والفهرسة الفورية على ويندوز (**`WizTree`** و **`Everything`**).

### 1. اختبار شجرة فرعية (100,000 ملف NTFS، بدون مسؤول، على نفس القرص)

أُجريت جميع الاختبارات الـ 16 **على نفس وحدة NTFS (عناقيد 4 KB) وفي نفس الجلسة مع توجيه `> NUL` أصلي** على **Windows 11 x64 NVMe SSD (12C/16T)** بذاكرة تخزين مؤقت دافئة (وسيط 5 جولات للأدوات `< 1 s`، و2–3 جولات للأبطأ؛ قابل لإعادة الإنتاج عبر [`benchmarks/run_benchmark.ps1`](../../benchmarks/run_benchmark.ps1)):

![AllocSight Benchmark Comparison](assets/ar/benchmark.png?v=1.2.0-peers)

| الأداة / المشروع | الترخيص / اللغة | الزمن | الإنتاجية | النسبة | متعدد المنصات | أبرز المزايا والمفاضلات |
| :--- | :---: | :---: | :---: | :---: | :---: | :--- |
| **AllocSight v1.2.0 (`-t 16`)** | MIT / C++17 | **61.0 ms** | **1,638,675 /s** | **1.00x (أساس)** | Windows (+Android) | مقابض NT نسبية + عناقيد 4 KB + JSON + تنظيف IA ثلاثي المستويات |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | MIT / Rust | **77.4 ms** | **1,291,601 /s** | **1.27x** | **Win / Linux / macOS** | **يتفوق على AllocSight `-t 4`**؛ واجهة TUI تفاعلية ورسوم لهب SVG |
| **AllocSight v1.2.0 (`-t 4`)** | MIT / C++17 | **80.1 ms** | **1,248,995 /s** | 1.31x | Windows (+Android) | حصة 4 خيوط لوكلاء الذكاء الاصطناعي مع ترك 12 خيطاً متاحاً |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** *(مرجع تصفح)* | MIT / Rust | **89.4 ms** | **1,118,750 /s** | 1.47x | **Win / Linux / macOS** | مرجع تصفح متوازٍ خالص (`ignore`؛ بدون جمع الأحجام) |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | MIT / Go | **127.9 ms** | **782,048 /s** | 2.10x | **Win / Linux / macOS** | واجهة TUI و**واجهة ويب** وذاكرة SQLite/BadgerDB وتصفح أرشيفات |
| **Robocopy** (`/MT:16 /NFL /NDL`) | مدمج بويندوز | **165.1 ms** | 605,764 /s | 2.71x | Windows | بلا تثبيت؛ ملخص نصي مسطح وبايتات منطقية فقط |
| **PowerShell 7.6** (`.NET EnumFiles`) | MIT / .NET | **165.7 ms** | 603,413 /s | 2.72x | متعدد المنصات | مكرر سريع؛ بايتات منطقية فقط |
| **AllocSight v1.2.0 (`-t 1`)** | MIT / C++17 | **170.1 ms** | 587,923 /s | 2.79x | Windows (+Android) | وضع خيط واحد؛ قريب جداً من Robocopy MT:16 و .NET |
| **Python 3.13** (`os.scandir`) | PSF / Python | **261.1 ms** | 382,980 /s | 4.28x | متعدد المنصات | مقيد بـ GIL؛ تخزين مؤقت لـ `DirEntry.stat` |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | MIT / Rust | **262.7 ms** | 380,734 /s | 4.31x | **Win / Linux / macOS** | شجرة ملونة مع دعم `.gitignore` *(الوضع الفيزيائي بويندوز: 23.3 s)* |
| **Node.js v24** (`fs.readdir+stat`) | MIT / JS | **1,001.5 ms** | 99,850 /s | 16.42x | متعدد المنصات | نفس القرص غير النظامي (دون عبء Defender على `C:\`) |
| **[`diskus` v0.9.0](https://github.com/sharkdp/diskus)** | MIT / Rust | **1,558.0 ms** | 64,185 /s | 25.54x | **Win / Linux / macOS** | أداة `du -sh` مبسطة؛ استعلام Win32 لكل ملف (سريعة جداً على Linux) |
| **[`pdu` v0.24.1](https://github.com/KSXGitHub/parallel-disk-usage)** | Apache-2.0 / Rust | **1,566.8 ms** | 63,822 /s | 25.69x | **Win / Linux / macOS** | مخطط شجري و JSON؛ عبء بيانات وصفية لكل ملف بويندوز |
| **[`dust` v1.2.8](https://github.com/bootandy/dust)** | Apache-2.0 / Rust | **1,573.7 ms** | 63,544 /s | 25.80x | **Win / Linux / macOS** | شجرة مرئية شائعة؛ تتألق على Linux/macOS |
| **PowerShell 7.6** (`Get-ChildItem`) | MIT / .NET | **2,399.5 ms** | 41,675 /s | 39.34x | متعدد المنصات | عبء كائنات `FileInfo` |
| **Sysinternals `du64`** (`-q`) | مايكروسوفت | **17,687.2 ms** | 5,654 /s | 289.95x | Windows | أداة Win32 رسمية أحادية الخيط + استعلام لكل ملف |

### 2. مواجهة القرص الكامل (~2.75 مليون ملف، ~333 ألف مجلد، مجهول الهوية)

| الأداة / المحرك | مستوى الوصول | الزمن (~2.75 مليون ملف) | ملاحظات ومفاضلات |
| :--- | :---: | :---: | :--- |
| **[`Everything`](https://www.voidtools.com/)** *(مرجع معماري)* | خدمة مقيمة (`$MFT` + USN) | **< 0.05 s** *(استعلام)* | فهرس ذاكرة دائم؛ لا يُضاهى للبحث الفوري على سطح المكتب |
| **AllocSight v1.2.0 (`--admin`)** | `$MFT` خام (`SEQUENTIAL_SCAN`) | **2.04 s** *(دافئ)* / **~4.96 s** *(بارد+UAC)* | CLI بلا خدمة خلفية (`1.95 s` داخلي، `accessErrors = 0`) مع JSON وتنظيف ثلاثي المستويات |
| **[`WizTree` v4.35](https://diskanalyzer.com/)** (`/admin=1`) | `$MFT` خام (`/exportmaxdepth=2`) | **4.77 s** *(ثابت)* | رائد خرائط Treemap الرسومية بويندوز + تصدير CSV (مجاني للاستخدام الشخصي) |
| **AllocSight v1.2.0 (`--non-admin`)** | مقابض NT نسبية (`-t 16`) | **7.63 s** | بدون UAC؛ شجرة كاملة في الذاكرة (`--hardlinks`: `7.27 s`) |
| **[`fd` v10.5.2](https://github.com/sharkdp/fd)** (`--unrestricted`) | Rust `ignore` (`> NUL`) | **8.38 s** | مرجع التصفح المتوازي الخالص |
| **[`dua` v3.2.0](https://github.com/Byron/dua-cli)** (`aggregate`) | Rust `jwalk`/rayon | **8.78 s** | أبطأ بـ **15%** فقط من AllocSight بدون مسؤول، متعدد المنصات + TUI |
| **[`gdu` v6.0.0](https://github.com/dundee/gdu)** (`-n -p -c`) | Go goroutines | **9.89 s** | متعدد المنصات مع TUI وواجهة ويب وذاكرة DB |
| **Robocopy** (`/MT:16 /NFL /NDL`) | مدمج بويندوز | **28.34 s** | ملخص نصي مسطح فقط |
| **[`erdtree` v3.1.2](https://github.com/solidiquis/erdtree)** (`logical`) | شجرة Rust | **33.44 s** | عرض شجري ملون غني |

> **اختبار Android (~56 ألف ملف `/sdcard` + `/data` الكامل، مجهول الهوية)**: فحص ADB اللاسلكي 100% من الهاتف خلال **24.05 s** (`accessErrors = 0`)؛ وسرّع MTP بدون ADB الاستعلامات الجماعية بـ **5.4x** ووضع `fast-5key` بـ **2.3x**.

### 3. اختيار الأداة الأنسب (بدائل صريحة)

- **بحث فوري (<50 ms) على كامل الحاسوب**: اختر **[Everything](https://www.voidtools.com/)** (فهرس USN دائم في الذاكرة).
- **استكشاف رسومي تفاعلي (Treemap GUI)**: اختر **[WizTree](https://diskanalyzer.com/)** أو **[WinDirStat 2.x](https://github.com/windirstat/windirstat)** مفتوح المصدر — AllocSight أداة CLI فقط.
- **CLI متعدد المنصات (Linux/macOS/Windows) + TUI / Web UI**: اختر **[dua](https://github.com/Byron/dua-cli)** أو **[gdu](https://github.com/dundee/gdu)** أو **[dust](https://github.com/bootandy/dust)**.
- **CLI لنظام Windows + Android بلا خدمة خلفية لوكلاء الذكاء الاصطناعي والتنظيف الآمن**: اختر **AllocSight**.

### دليل طوبولوجيا التزامن للوكلاء المتعددين

1. **الأقراص الفيزيائية**: افحص الأقسام على *أقراص فيزيائية مختلفة* بالتوازي (`Get-Partition | Select DiskNumber, DriveLetter`).
2. **ميزانية الخيوط**: استخدم `-t <النوى / الوكلاء>` (مثل `allocsight tree C:\ -t 4 -q`).
3. **عبء `C:`**: يتجاوز وضع `--admin` (`ntfs-mft`) فحص `WdFilter.sys` وفحوصات ACL مباشرة.

---

## مرجع واجهة سطر الأوامر

### الصيغة العامة

```text
allocsight <command> [path] [options]
```

### الأوامر

| الأمر | الوصف |
| :--- | :--- |
| `drives` | عرض جميع الأقراص المنطقية المتصلة مع نوع نظام الملفات وحجم المجموعة والسعة الكلية ونسبة الاستخدام. |
| `tree <path>` | عرض شجرة مجلدات هرمية مرتبة تنازلياً حسب التخصيص الفعلي للمجموعات. |
| `audit <path>` | **موصى به للذكاء الاصطناعي**: تقرير شامل كامل في تمريرة واحدة دون اقتطاع (`volume`، `tree`، كل الفئات والامتدادات، الملفات والمجلدات الضخمة، تشخيص 3 مستويات، `osManagedPaths`، `topUnclassifiedDirs`، وإرشادات `aiGuidance` المدمجة مع `telemetry`). |
| `dump <path>` | تصدير متدفق بنسبة 100% لكل ملف ومجلد ممسوح بصيغة NDJSON/JSONL دون أي اقتطاع (ذاكرة O(1)). |
| `top <path>` | عرض أكبر الملفات و/أو المجلدات في المسار الممسوح (دون اقتطاع عند استخدام `-m` أو `-n 0`). |
| `categories <path>` | تجميع الاستهلاك الفيزيائي والمنطقي لجميع الفئات وامتدادات الملفات دون اقتطاع. |
| `analyze <path>` | تشخيص كامل دون اقتطاع (`[SAFE]` / `[REVIEW]` / `[PROTECTED]` + `osManagedPaths` + `topUnclassifiedDirs` + `aiGuidance`). |
| `report <path>` | إنشاء تقرير Markdown شامل مع روابط `file:///` قابلة للنقر وإرشادات سلامة الذكاء الاصطناعي. |

### الخيارات

| الخيار | المعامل | الافتراضي | الوصف |
| :--- | :--- | :--- | :--- |
| `-f`, `--filter` | `<expr>` | *(لا يوجد)* | تطبيق تعبيرات التصفية المفصولة بفاصلة منقوطة قبل التجميع والعرض. |
| `-d`, `--depth` | `<int>` | `2` حاسوب / `4` هاتف (`3` لـ `audit`) | أقصى عمق عرض (`-1` = غير محدود) دون اقتطاع دقة الفحص. |
| `--scan-depth` | `<int>` | `-1` | تحديد عمق المسح صراحةً أثناء الفحص (مفيد لأجهزة MTP البطيئة). |
| `-n`, `--top` | `<int>` | `0` (غير محدود) | حد العناصر لكل مستوى/قائمة (`0` = غير محدود افتراضياً في `audit`/`analyze`/`tree`/`categories`/`report`/`dump`؛ و`100` في `top` بدون `-m`). |
| `-m`, `--min-size` | `<size>` | `0` | الحد الأدنى للحجم المخصص لعرض العنصر (مثل `50mb`، `1gb`). |
| `-t`, `--threads` | `<int>` | `auto` | عدد خيوط العمل المتوازية `1..256` (افتراضياً: التوازي المادي بين `8..16`). |
| `-o`, `--output` | `<file>` | `stdout` | كتابة المخرجات مباشرة إلى الملف المحدد بترميز UTF-8. |
| `--files` | *(لا يوجد)* | `false` | قصر مخرجات `top` أو `tree` أو `dump` على الملفات العادية فقط. |
| `--folders` | *(لا يوجد)* | `false` | قصر مخرجات `top` أو `tree` أو `dump` على المجلدات فقط. |
| `--ads` | *(لا يوجد)* | `false` | فحص تدفقات البيانات البديلة NTFS عبر `FindFirstStreamW` أو `$MFT`. |
| `--hardlinks` | *(لا يوجد)* | `false` | إزالة تكرار الروابط الثابتة NTFS مع تقليم انتقائي لكل شجرة فرعية. |
| `--logical` | *(لا يوجد)* | `false` | الترتيب والعرض حسب الحجم المنطقي بدلاً من حجم المجموعات الفيزيائية. |
| `--no-cache` | *(لا يوجد)* | `false` | تجاوز ذاكرة اللقطات المحلية لمدة 180 ثانية لـ ADB/MTP وفرض فحص مباشر جديد. |
| `--direct-io` | *(لا يوجد)* | `false` | تفعيل `FILE_FLAG_NO_BUFFERING` لقراءات `$MFT` لتفادي تلويث ذاكرة صفحات النظام. |
| `--non-admin` | *(لا يوجد)* | `auto` | فرض المحرك القياسي بدون مسؤول `win32-nt` (بدون نوافذ UAC). |
| `--admin`, `--mft` | *(لا يوجد)* | `auto` | فرض محرك `$MFT` الخام بتدفق DMA؛ يطلب موافقة UAC رسمياً تلقائياً عند الحاجة. |
| `--no-elevate` | *(لا يوجد)* | `false` | فشل فوري مع JSON `requiresAdmin: true` بدون نافذة UAC (مناسب لبيئات CI). |
| `--adb` | *(لا يوجد)* | `auto` | فرض وضع Android ADB العميق (يتضمن `--unlocaldisk`). |
| `--no-adb`, `--mtp` | *(لا يوجد)* | `auto` | فرض وضع MTP/WPD الجماعي بدون تصحيح USB (يتضمن `--unlocaldisk`). |
| `--mode` | `<name>` | `auto` | محدد الوضع الموحد: `auto`، `non-admin`، `admin`، `mft`، `adb`، `no-adb`، `mtp`. |
| `--unlocaldisk` | *(لا يوجد)* | `false` | تفعيل فحص الأجهزة المحمولة/Android (`mobile:0`، `adb:0`، `adb:<IP>:<PORT>`، `mtp:0`، `wpd:0`). |
| `-j`, `--json` | *(لا يوجد)* | `false` | إخراج JSON مهيكل (`telemetry` و `protectedPaths` وأخطاء JSON) لوكلاء الذكاء الاصطناعي. |
| `-q`, `--quiet` | *(لا يوجد)* | `false` | إخفاء ملخص قياسات المسح من `stderr`. |

### أمثلة الاستخدام

```powershell
# 1. معاينة الأقراص المحلية (أضف --unlocaldisk لإظهار الهواتف المتصلة)
allocsight drives
allocsight drives --unlocaldisk

# 2. فحص قياسي للحاسوب بدون مسؤول (بدون UAC)
allocsight tree D:\ --non-admin -d 3 -m 100mb -n 20

# 3. فحص بوضع المسؤول / NTFS $MFT الخام لقرص C:\ (يطلب UAC تلقائياً)
allocsight analyze C:\ --admin -n 40 -j
allocsight tree C:\ --admin --hardlinks -d 2

# 4. تصدير تقرير تنظيف Markdown بجداول [SAFE] / [REVIEW] / [PROTECTED]
allocsight report C:\ --admin -n 40 -o cleanup_report.md -q

# 5. الفحص الموحد للهاتف (يختار ADB المتصل أو يتراجع تلقائياً إلى MTP بدون ADB)
allocsight analyze "mobile:0" --unlocaldisk -n 30

# 6. وضع ADB الصريح (USB أو لاسلكي IP:PORT مع اتصال تلقائي؛ 100% /data + /sdcard + التطبيقات اليتيمة)
allocsight tree "adb:0" --unlocaldisk -d 2
allocsight analyze "adb:192.168.x.x:5555" --unlocaldisk -n 30 -j
allocsight tree "adb:0/DCIM" --unlocaldisk -d 2

# 7. وضع بدون ADB الصريح (MTP/WPD — بدون تفعيل تصحيح USB)
allocsight analyze "mtp:0" --unlocaldisk -n 30
allocsight tree "mtp:0\Download" --unlocaldisk -d 2
```

### فحص الهواتف الذكية ووسائط التخزين المحمولة (دخول مزدوج للهاتف: ADB وبدون ADB MTP)

يوفر AllocSight **محركين متكاملين للهواتف** عبر `--unlocaldisk` (أو `--adb` / `--no-adb`):

- **وضع ADB (`"adb:0"`، `"adb:<IP>:<PORT>"`، `--adb`) — رؤية كاملة بنسبة 100% للجهاز**:
  - يجمع بين `df -k` و `dumpsys diskstats` و `pm list packages` و `find -printf` أحادي العملية عبر `/storage/emulated/0` (بما يشمل `Android/data` و `Android/obb`).
  - يكشف `/data/data` و `/data/app` والذاكرة المؤقتة القابلة للمسح لكل تطبيق (`>= 2 MB`) وشجرة `/sdcard` الكاملة و**المجلدات اليتيمة للتطبيقات المحذوفة**.
  - يدعم ADB عبر USB و TCP اللاسلكي (`"adb:<IP>:<PORT>"` يتصل تلقائياً).
- **وضع بدون ADB / MTP (`"mtp:0"` / `"wpd:0"`، `--no-adb`) — بدون إعداد تصحيح USB**:
  - يستخدم Windows Portable Devices COM مع **دمج جماعي لـ 512 كائناً عبر المجلدات**، ووضع `fast-5key`، وجلسات قراءة فقط، والتعافي المرن من تعليق USB (`0x802A0006`).
  - يعرض صراحةً مساحة قسم `/data` المخفي بواسطة النظام (`visibilityNote`) حتى لا يخلط وكلاء الذكاء الاصطناعي بين قيود MTP والملفات المفقودة.
- **المدخل الموحد (`"mobile:0"`) والمجلدات الفرعية**: يختار `"mobile:0" --unlocaldisk` وضع ADB المتصل ويتراجع بسلاسة إلى MTP بدون ADB، ويدعم كلا الوضعين فحص المجلدات الفرعية مباشرة (`"adb:0/DCIM"`، `"mtp:0\Download"`).

---

## قواعد تعبيرات التصفية

تتكون تعبيرات التصفية (`-f "<expr>"`) من شرط واحد أو أكثر مفصولة بفاصلة منقوطة (`;`). إضافة البادئة `!` أو `-` قبل أي شرط تقوم بنفيه (استبعاد).

| نوع الشرط | الصيغة | أمثلة | الدلالة |
| :--- | :--- | :--- | :--- |
| **نمط اسم الملف** | `<pattern>` | `*.gguf;*.safetensors` / `!*.log` | مطابقة أحرف البدل (`*`، `?`) عبر خوارزمية المؤشرين غير العودية. |
| **نمط اسم المجلد** | `dir:<pattern>` أو `<pattern>/` | `dir:node_modules;dir:.venv` / `!dir:windows` | تضمين أو استبعاد الملفات الموجودة داخل مجلدات أب مطابقة في أي مستوى. |
| **حدود الحجم** | `[metric]<op><value><unit>` | `>100mb` / `allocated>1gb` / `logical<4kb` | المقاييس: `allocated` (`alloc`، `cluster`، `disk`)، `logical` (`log`، `size`). الوحدات: `b`، `kb`، `mb`، `gb`، `tb`. |
| **حدود العمر الزمني** | `[field]<op><value><unit>` | `>6months` / `created>30days` / `accessed<7d` | الحقول: `modified` (`mtime`، `mod`، `age`)، `created` (`ctime`)، `accessed` (`atime`). الوحدات: `s`، `m`، `h`، `d`، `w`، `mo`، `y`. |
| **الفئة** | `category:<name>` | `category:AI Models` / `!category:Archives` | التصفية حسب فئات الملفات المدمجة (أوزان نماذج الذكاء الاصطناعي، الأرشيفات، الأقراص الافتراضية). |
| **السمات** | `attr:<flags>` | `attr:hidden+system` / `attr:sparse-readonly` | السمات: `archive`، `system`، `readonly`، `hidden`، `compressed`، `encrypted`، `offline`، `temporary`، `sparse`، `ads`. |

---

## القواعد الاستدلالية لتشخيص المساحة

| معرف القاعدة | المستوى | منطق الاكتشاف |
| :--- | :---: | :--- |
| `recycle_bin` | `SAFE` | مجلدات سلة المحذوفات `$Recycle.Bin` أو `RECYCLER` غير الفارغة. |
| `mobile_trash_thumbnails` | `SAFE` | سلال محذوفات الهاتف وذاكرات المصغرات القابلة لإعادة الإنشاء (`.RecycleBinHW`، `.Trash`، `.thumbnails`، `.photoShare\thumb` $\ge 1\text{ MB}$). |
| `android_orphan_obb` | `SAFE` | مجلدات توسعة ألعاب OBB اليتيمة (`Android/obb/<pkg>`) لتطبيقات محذوفة (مطابقة `pm list packages`). |
| `safe_temp_cache` | `SAFE` | مجلدات التخزين المؤقت والسجلات المعروفة (`temp`، `cache`، `dxcache`، `_cacache`، `crashpad`، `shadercache`، `xlog`، `flog`، `msflogs`، `ad_cache`) بحجم $\ge 10\text{ MB}$ (حاسوب) / $\ge 2\text{ MB}$ (هاتف). |
| `orphan_staging` | `SAFE` | مجلدات التثبيت المؤقتة المتبقية أو ملفات تعريف المتصفحات المؤقتة بحجم $\ge 20\text{ MB}$. |
| `logs_and_temp_files` | `SAFE` | ملفات `.log`، `.log.*`، `.xlog`، `.xcrash`، `.dmp`، `.tmp`، `.bak`، `.old`، `.crdownload`، `.part` بحجم $\ge 10\text{ MB}$ (حاسوب) / $\ge 1\text{ MB}$ (هاتف). |
| `android_orphan_app_data` | `REVIEW` | بقايا `Android/data/<pkg>` أو `Android/media/<pkg>` لتطبيقات محذوفة (تحقق من عدم وجود ملفات مصدّرة). |
| `mobile_app_media_cache` | `REVIEW` | مجلدات وسائط تطبيقات المراسلة الكبيرة (`WeiXin`، `MicroMsg`، `QQ`، `Telegram`، `Screenshots` $\ge 50\text{ MB}$). |
| `mobile_installers` | `REVIEW` | حزم التثبيت (`.apk`، `.xapk`، `.apks`، `.exe`، `.msi` $\ge 10\text{ MB}$) — لا تُحذف تلقائياً دون مراجعة. |
| `already_extracted_archive` | `REVIEW` | ملفات الأرشيف (`.zip`، `.7z`، `.rar`، `.tar.gz`، `.tgz`) بحجم $\ge 50\text{ MB}$ التي يطابق اسمها الأساسي مجلداً مجاوراً تم فك ضغطه بالفعل. |
| `duplicate_copy_folder` | `REVIEW` | المجلدات التي تحمل لواحق النسخ (`- Copy`، `- 副本`، `old_backup`) بحجم $\ge 50\text{ MB}$. |
| `dev_artifacts` | `REVIEW` | مجلدات التبعيات ومخرجات البناء القابلة لإعادة الإنشاء (`node_modules`، `.venv`، `venv`، `__pycache__`، `target`) بحجم $\ge 50\text{ MB}$. |
| `large_archives_installers` | `REVIEW` | صور الأقراص وحزم التثبيت المستقلة (`.iso`، `.whl`، `.conda`، `.msi`، `.pdb`) بحجم $\ge 100\text{ MB}$. |
| `wsl_docker_vhdx` | `REVIEW` | صور الأقراص الافتراضية لـ WSL2 أو Docker (`ext4.vhdx` $\ge 2\text{ GB}$)؛ يمكن استرجاعها عبر `wsl --shutdown` و `diskpart compact`. |
| `package_manager_caches` | `REVIEW` | ذاكرة التخزين المؤقت لأدوات البناء ومديري الحزم ونماذج ML (`.gradle`, `.m2`, `go-build`, `huggingface` $\ge 50\text{ MB}$). |
| `ide_system_caches` | `REVIEW` | ذاكرة التخزين المؤقت لفهرسة الرموز وبيئات التطوير (`.vs`, `.idea`, `workspaceStorage` $\ge 50\text{ MB}$). |
| `bloated_git_pack` | `REVIEW` | حزم كائنات Git المتضخمة (`.git/objects/pack` $\ge 200\text{ MB}$)؛ يمكن تحسينها عبر `git gc --prune=now`. |
| `stale_large_files` | `REVIEW` | الملفات الضخمة ($\ge 250\text{ MB}$ للحاسوب / $\ge 50\text{ MB}$ للهاتف خارج المجلدات المحمية) غير المعدلة منذ $> 180$ يوماً. |
| `protected_personal_data` | `PROTECTED` | حواجز حماية البيانات الشخصية الحيوية (`DCIM\Camera`، `CallRecord`/`Recordings`، `Documents`، النسخ الاحتياطية) — مستثناة من التنظيف ومُدرجة في `"protectedPaths"`. |

---

## التكامل مع وكلاء الذكاء الاصطناعي و JSON

عند تمرير `-j` / `--json` (أو `audit -j` / `dump`)، يُصدر البرنامج JSON كاملاً دون اقتطاع بترميز UTF-8 مع `aiGuidance` المدمج (مناطق الخطورة العالية وقواعد السلامة)، و`osManagedPaths`، و`topUnclassifiedDirs`، و`protectedPaths`، و`telemetry` الكاملة (`inaccessiblePaths`، `reparsePoints`، `cloudPlaceholdersCount`، `ntfsMetadataBytes`) وأخطاء JSON `{"error": "..."}`. راجع [`SKILL.md`](../../SKILL.md) و [`CHANGELOG.md`](../../CHANGELOG.md).

---

## البناء من الكود المصدري

### الخيار الأول: نص PowerShell البرمجي (MinGW-w64)

```powershell
.\build.ps1
```

أو الترجمة المباشرة بأمر واحد:

```powershell
g++ -O3 -s -std=c++17 -municode -static src/allocsight.cpp -lole32 -loleaut32 -lportabledeviceguids -luuid -ladvapi32 -lshell32 -o allocsight.exe
```

### الخيار الثاني: CMake (مترجم MSVC أو MinGW-w64)

```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

---

## الترخيص

موزع بموجب شروط [ترخيص MIT](../../LICENSE). جميع الحقوق محفوظة (c) 2026 لمساهمي AllocSight.
