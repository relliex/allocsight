import base64
import math
import os
import subprocess
import tempfile
from PIL import Image


def load_backdrop_data_uri(repo_root: str) -> str:
    backdrop_path = os.path.join(repo_root, "benchmarks", "backdrop.jpg")
    with open(backdrop_path, "rb") as f:
        b64 = base64.b64encode(f.read()).decode("ascii")
    return f"data:image/jpeg;base64,{b64}"


LOCALES = {
    "en": {
        "dir": "ltr",
        "eyebrow": "WINDOWS OPEN-SOURCE & INDUSTRY PEER BENCHMARK • 100K FILES",
        "title": "AllocSight v1.2.0 vs. Open-Source CLI Peers & Native Scanners",
        "tag": "Same-Volume Warm Cache",
        "subtitle": "100,000 files / 1,101 dirs (NTFS 4 KB clusters) • Win11 x64 NVMe SSD (12C/16T) • Native >NUL redirect, median of 5 runs (2-3 for >1s)",
        "col_tool": "Tool / Project",
        "col_bar": "Wall-Clock Latency (Log Scale, Lower is Better)",
        "col_fps": "Throughput",
        "col_rel": "Relative Latency",
        "takeaway_label": "Full-Volume Context (~2.75M files):",
        "takeaway": "Everything (<50 ms live USN index) • AllocSight --admin (2.04 s warm / 4.96 s cold $MFT) • WizTree v4.35 (4.77 s $MFT + GUI) • AllocSight --non-admin (7.63 s) • dua (8.78 s) • gdu (9.89 s).",
        "suite": "Open-Source Peer Suite • 14 Same-Volume Runs",
        "badges": {
            "16": "16 THREADS",
            "4": "4 THREADS",
            "1": "1 THREAD",
            "rust": "RUST • OSS",
            "rust_ref": "RUST • REF",
            "go": "GO • OSS",
            "ms": "MICROSOFT",
        },
        "baseline": "1.00x (Baseline)",
        "slower_fmt": "{ratio} slower",
        "descs": {
            1: "C++17 NtOpenFile relative handles + NtQueryDirectoryFile + 4 KB cluster accounting (Win-only)",
            2: "Byron/dua-cli (MIT) — Cross-platform Rust jwalk/rayon, TUI & flamegraphs; beats AllocSight -t 4",
            3: "Quad-thread AI agent budget (-t 4) with full FsNode hierarchy & dual physical/logical sizes",
            4: "sharkdp/fd (MIT) — Pure parallel traversal reference (ignore crate; lists paths, no size sum)",
            5: "dundee/gdu (MIT) — Cross-platform Go analyzer with interactive TUI, Web UI & SQLite/BadgerDB",
            6: "robocopy /L /S /BYTES /NFL /NDL /MT:16 — Windows built-in flat text summary (logical bytes)",
            7: "[System.IO.DirectoryInfo]::EnumerateFiles — .NET parallel-free iterator (logical bytes)",
            8: "Single-thread simulation (-t 1); trades places closely with Robocopy MT:16 and .NET",
            9: "Recursive os.scandir + cached DirEntry.stat (single-threaded GIL, logical bytes)",
            10: "solidiquis/erdtree (MIT) — Cross-platform Rust tree (logical mode; Win physical mode: 23.3 s)",
            11: "fs.readdirSync + fs.statSync (same non-system NTFS volume, no C:\\ Defender stat penalty)",
            12: "sharkdp/diskus (MIT) — Minimalist Rust du -sh (per-file Win32 filesize query; pdu: 1,566.8 ms)",
            13: "bootandy/dust (Apache-2.0) — Popular cross-platform tree bar CLI (per-file Win32 stat cost)",
            14: "Microsoft Sysinternals du64 -q — Official Win32 CLI (single-threaded + per-file compressed query)",
        },
    },
    "zh-CN": {
        "dir": "ltr",
        "eyebrow": "WINDOWS 开源同行与业界标杆横评 • 十万文件同盘实测",
        "title": "AllocSight v1.2.0 与开源扫盘标杆及内置工具实测对比",
        "tag": "同卷热缓存中位数",
        "subtitle": "100,000 文件 / 1,101 目录 (NTFS 4 KB 簇) • Win11 x64 NVMe SSD (12核16线程) • 统一原生 >NUL 重定向，5 轮中位数 (>1s 为 2-3 轮)",
        "col_tool": "工具 / 开源项目",
        "col_bar": "端到端耗时 (对数坐标条，越短越快)",
        "col_fps": "吞吐速率",
        "col_rel": "相对耗时倍率",
        "takeaway_label": "百万级全盘对照 (~275万文件)：",
        "takeaway": "Everything (<50 ms 常驻 USN 索引) • AllocSight --admin (2.04 s 热 / 4.96 s 冷 $MFT) • WizTree v4.35 (4.77 s $MFT+GUI) • AllocSight 无管 (7.63 s) • dua (8.78 s) • gdu (9.89 s)。",
        "suite": "开源同行同盘基准套件 • 14 项实测",
        "badges": {
            "16": "16 线程",
            "4": "4 线程",
            "1": "1 线程",
            "rust": "RUST • 开源",
            "rust_ref": "RUST • 参考",
            "go": "GO • 开源",
            "ms": "微软官方",
        },
        "baseline": "1.00x (基准)",
        "slower_fmt": "慢 {ratio}",
        "descs": {
            1: "原生 C++17 NtOpenFile 相对句柄 + NtQueryDirectoryFile + 4 KB 物理簇计量（仅 Windows）",
            2: "Byron/dua-cli (MIT) — 跨平台 Rust 标杆，自带交互 TUI 与火焰图，实测反超 AllocSight -t 4",
            3: "AI 智能体四线程配额模式 (-t 4)，完整构建内存树与物理/逻辑双口径统计",
            4: "sharkdp/fd (MIT) — 纯并行目录遍历天花板参考（ignore 库，不统计体积）",
            5: "dundee/gdu (MIT) — 跨平台 Go 标杆，自带交互 TUI、Web UI 与 SQLite/BadgerDB 缓存",
            6: "robocopy /L /S /BYTES /NFL /NDL /MT:16（Windows 内置多线程，仅逻辑字节）",
            7: "[System.IO.DirectoryInfo]::EnumerateFiles（.NET 枚举，仅逻辑字节）",
            8: "单线程模式 (-t 1)；与 16 线程 Robocopy 及 .NET 基本持平",
            9: "Python 递归 os.scandir + DirEntry.stat 缓存（受 GIL 限制，仅逻辑字节）",
            10: "solidiquis/erdtree (MIT) — 跨平台 Rust 彩色目录树（逻辑模式；Windows 物理模式 23.3 s）",
            11: "Node.js fs.readdirSync + statSync（同块非系统盘无 C: 盘 Defender 额外惩罚）",
            12: "sharkdp/diskus (MIT) — 极简 Rust 汇总工具（Windows 逐文件查询开销；pdu 同为 1,566.8 ms）",
            13: "bootandy/dust (Apache-2.0) — 热门跨平台树形条 CLI（Linux/macOS 极快，Win 逐文件 stat）",
            14: "Microsoft Sysinternals du64 -q（微软官方单线程工具 + 逐文件压缩体积查询）",
        },
    },
    "es": {
        "dir": "ltr",
        "eyebrow": "BENCHMARK OPEN-SOURCE E INDUSTRIA WINDOWS • 100K ARCHIVOS",
        "title": "AllocSight v1.2.0 frente a Escáneres Open-Source y Nativos",
        "tag": "Mismo Volumen • Caché Activa",
        "subtitle": "100,000 archivos / 1,101 dirs (NTFS 4 KB) • Win11 x64 NVMe SSD (12C/16T) • Redirección nativa >NUL, mediana de 5 ejecuciones",
        "col_tool": "Herramienta / Proyecto",
        "col_bar": "Latencia Real (Escala Logarítmica, Menor es Mejor)",
        "col_fps": "Rendimiento",
        "col_rel": "Tiempo Relativo",
        "takeaway_label": "Volumen Completo (~2.75M archivos):",
        "takeaway": "Everything (<50 ms índice USN) • AllocSight --admin (2.04 s cálido / 4.96 s frío) • WizTree v4.35 (4.77 s $MFT+GUI) • AllocSight sin admin (7.63 s) • dua (8.78 s) • gdu (9.89 s).",
        "suite": "Suite Open-Source • 14 Pruebas en Mismo Volumen",
        "badges": {
            "16": "16 HILOS",
            "4": "4 HILOS",
            "1": "1 HILO",
            "rust": "RUST • OSS",
            "rust_ref": "RUST • REF",
            "go": "GO • OSS",
            "ms": "MICROSOFT",
        },
        "baseline": "1.00x (Base)",
        "slower_fmt": "{ratio} más lento",
        "descs": {
            1: "C++17 NtOpenFile relativo + NtQueryDirectoryFile + clústeres 4 KB (solo Windows)",
            2: "Byron/dua-cli (MIT) — Rust multiplataforma con TUI y flamegraphs; supera a AllocSight -t 4",
            3: "Presupuesto de 4 hilos para agentes IA (-t 4) con árbol completo y doble contabilidad",
            4: "sharkdp/fd (MIT) — Referencia pura de recorrido paralelo (crate ignore, sin sumar tamaños)",
            5: "dundee/gdu (MIT) — Analizador Go multiplataforma con TUI, Web UI y caché SQLite/BadgerDB",
            6: "robocopy /L /S /BYTES /NFL /NDL /MT:16 (resumen plano integrado, solo bytes lógicos)",
            7: "[System.IO.DirectoryInfo]::EnumerateFiles (iterador .NET, solo bytes lógicos)",
            8: "Simulación monohilo (-t 1); muy cerca de Robocopy MT:16 y .NET",
            9: "os.scandir recursivo + DirEntry.stat en caché (GIL monohilo, solo bytes lógicos)",
            10: "solidiquis/erdtree (MIT) — Árbol Rust multiplataforma (modo lógico; físico Win: 23.3 s)",
            11: "fs.readdirSync + fs.statSync (mismo volumen NTFS no de sistema, sin penalización C:\\)",
            12: "sharkdp/diskus (MIT) — Rust minimalista (consulta Win32 por archivo; pdu: 1,566.8 ms)",
            13: "bootandy/dust (Apache-2.0) — CLI popular multiplataforma (coste stat por archivo en Win)",
            14: "Microsoft Sysinternals du64 -q — CLI oficial Win32 (monohilo + consulta por archivo)",
        },
    },
    "fr": {
        "dir": "ltr",
        "eyebrow": "BENCHMARK OPEN-SOURCE & INDUSTRIE WINDOWS • 100K FICHIERS",
        "title": "AllocSight v1.2.0 face aux Outils Open-Source et Natifs",
        "tag": "Même Volume • Cache Chaud",
        "subtitle": "100,000 fichiers / 1,101 dossiers (NTFS 4 KB) • Win11 x64 NVMe SSD (12C/16T) • Redirection >NUL native, médiane sur 5 essais",
        "col_tool": "Outil / Projet",
        "col_bar": "Latence Réelle (Échelle Log, Plus Bas = Mieux)",
        "col_fps": "Débit",
        "col_rel": "Ratio Relatif",
        "takeaway_label": "Volume Complet (~2.75M fichiers) :",
        "takeaway": "Everything (<50 ms index USN) • AllocSight --admin (2.04 s chaud / 4.96 s froid) • WizTree v4.35 (4.77 s $MFT+GUI) • AllocSight sans admin (7.63 s) • dua (8.78 s) • gdu (9.89 s).",
        "suite": "Suite Pairs Open-Source • 14 Essais Même Volume",
        "badges": {
            "16": "16 THREADS",
            "4": "4 THREADS",
            "1": "1 THREAD",
            "rust": "RUST • OSS",
            "rust_ref": "RUST • REF",
            "go": "GO • OSS",
            "ms": "MICROSOFT",
        },
        "baseline": "1.00x (Référence)",
        "slower_fmt": "{ratio} plus lent",
        "descs": {
            1: "C++17 NtOpenFile relatif + NtQueryDirectoryFile + clusters 4 KB (Windows uniquement)",
            2: "Byron/dua-cli (MIT) — Rust multiplateforme avec TUI et flamegraphs ; bat AllocSight -t 4",
            3: "Budget agent 4 threads (-t 4) avec arbre complet et double comptage physique/logique",
            4: "sharkdp/fd (MIT) — Référence de parcours parallèle pur (crate ignore, sans somme de taille)",
            5: "dundee/gdu (MIT) — Analyseur Go multiplateforme avec TUI, Web UI et cache SQLite/BadgerDB",
            6: "robocopy /L /S /BYTES /NFL /NDL /MT:16 (résumé texte intégré, octets logiques seuls)",
            7: "[System.IO.DirectoryInfo]::EnumerateFiles (itérateur .NET, octets logiques seuls)",
            8: "Simulation monothread (-t 1) ; au coude-à-coude avec Robocopy MT:16 et .NET",
            9: "os.scandir récursif + cache DirEntry.stat (GIL monothread, octets logiques seuls)",
            10: "solidiquis/erdtree (MIT) — Arbre Rust multiplateforme (mode logique ; physique Win : 23.3 s)",
            11: "fs.readdirSync + fs.statSync (même volume NTFS non système, sans surcoût Defender C:\\)",
            12: "sharkdp/diskus (MIT) — Rust minimaliste (requête Win32 par fichier ; pdu : 1,566.8 ms)",
            13: "bootandy/dust (Apache-2.0) — CLI populaire multiplateforme (coût stat par fichier sous Win)",
            14: "Microsoft Sysinternals du64 -q — CLI officiel Win32 (monothread + requête par fichier)",
        },
    },
    "ru": {
        "dir": "ltr",
        "eyebrow": "ОТКРЫТЫЙ БЕНЧМАРК АНАЛОГОВ WINDOWS • 100 000 ФАЙЛОВ",
        "title": "AllocSight v1.2.0 против Open-Source CLI и системных утилит",
        "tag": "Один том • Тёплый кэш",
        "subtitle": "100,000 файлов / 1,101 папок (NTFS 4 KB) • Win11 x64 NVMe SSD (12C/16T) • Нативный >NUL, медиана 5 запусков",
        "col_tool": "Инструмент / Проект",
        "col_bar": "Время выполнения (лог. шкала, меньше — лучше)",
        "col_fps": "Скорость",
        "col_rel": "Отношение",
        "takeaway_label": "Полный том (~2.75 млн файлов):",
        "takeaway": "Everything (<50 ms USN-индекс) • AllocSight --admin (2.04 s тёпл. / 4.96 s холод.) • WizTree v4.35 (4.77 s $MFT+GUI) • AllocSight без админа (7.63 s) • dua (8.78 s) • gdu (9.89 s).",
        "suite": "Open-Source бенчмарк • 14 замеров на одном томе",
        "badges": {
            "16": "16 ПОТОКОВ",
            "4": "4 ПОТОКА",
            "1": "1 ПОТОК",
            "rust": "RUST • OSS",
            "rust_ref": "RUST • РЕФ",
            "go": "GO • OSS",
            "ms": "MICROSOFT",
        },
        "baseline": "1.00x (База)",
        "slower_fmt": "медл. в {ratio}",
        "descs": {
            1: "Нативный C++17 NtOpenFile + NtQueryDirectoryFile + кластеры 4 KB (только Windows)",
            2: "Byron/dua-cli (MIT) — Кроссплатформенный Rust с TUI и flamegraph; быстрее AllocSight -t 4",
            3: "Режим агента на 4 потока (-t 4) с полным деревом и двойным учётом размеров",
            4: "sharkdp/fd (MIT) — Эталон чистого параллельного обхода (crate ignore, без суммирования)",
            5: "dundee/gdu (MIT) — Кроссплатформенный Go-анализатор с TUI, Web UI и кэшем SQLite/BadgerDB",
            6: "robocopy /L /S /BYTES /NFL /NDL /MT:16 (встроенная сводка, только логические байты)",
            7: "[System.IO.DirectoryInfo]::EnumerateFiles (итератор .NET, только логические байты)",
            8: "Однопоточный режим (-t 1); почти вровень с Robocopy MT:16 и .NET",
            9: "Рекурсивный os.scandir + кэш DirEntry.stat (один поток GIL, логические байты)",
            10: "solidiquis/erdtree (MIT) — Кроссплатформенное дерево на Rust (логич.; физ. Win: 23.3 s)",
            11: "fs.readdirSync + fs.statSync (несистемный том NTFS, без штрафа Defender на C:\\)",
            12: "sharkdp/diskus (MIT) — Минималистичный Rust (пофайловый Win32-запрос; pdu: 1,566.8 ms)",
            13: "bootandy/dust (Apache-2.0) — Популярный кроссплатформенный CLI (накладные stat в Win)",
            14: "Microsoft Sysinternals du64 -q — Официальная утилита Win32 (1 поток + пофайловый stat)",
        },
    },
    "ar": {
        "dir": "rtl",
        "eyebrow": "مقارنة معيارية مع الأدوات مفتوحة المصدر والصناعية • 100,000 ملف",
        "title": "AllocSight v1.2.0 مقابل نظرائه مفتوحي المصدر وأدوات ويندوز",
        "tag": "نفس القرص • ذاكرة نشطة",
        "subtitle": "100,000 ملف / 1,101 مجلد (NTFS 4 KB) • Win11 x64 NVMe SSD (12C/16T) • توجيه >NUL أصلي، وسيط 5 جولات",
        "col_tool": "الأداة / المشروع",
        "col_bar": "زمن التنفيذ الفعلي (مقياس لوغاريتمي، الأقل أفضل)",
        "col_fps": "معدل المسح",
        "col_rel": "الزمن النسبي",
        "takeaway_label": "قرص كامل (~2.75 مليون ملف):",
        "takeaway": "<bdi>Everything</bdi> (<bdi>&lt;50 ms</bdi> فهرس <bdi>USN</bdi>) • <bdi>AllocSight --admin</bdi> (<bdi>2.04 s</bdi> دافئ / <bdi>4.96 s</bdi> بارد) • <bdi>WizTree v4.35</bdi> (<bdi>4.77 s</bdi>) • <bdi>dua</bdi> (<bdi>8.78 s</bdi>) • <bdi>gdu</bdi> (<bdi>9.89 s</bdi>).",
        "suite": "حزمة مقارنة مفتوحة المصدر • <bdi>14</bdi> اختباراً",
        "badges": {
            "16": "16 خيطاً",
            "4": "4 خيوط",
            "1": "خيط واحد",
            "rust": "RUST • مفتوح",
            "rust_ref": "RUST • مرجع",
            "go": "GO • مفتوح",
            "ms": "مايكروسوفت",
        },
        "baseline": "1.00x (الأساس)",
        "slower_fmt": "أبطأ {ratio}",
        "descs": {
            1: "C++17 مع NtOpenFile و NtQueryDirectoryFile وعناقيد 4 KB (ويندوز فقط)",
            2: "Byron/dua-cli (MIT) — أداة Rust متعددة المنصات مع TUI ورسوم لهب؛ تفوق على AllocSight -t 4",
            3: "وضع الوكيل بـ 4 خيوط (-t 4) مع بناء الشجرة الكاملة والحساب المزدوج",
            4: "sharkdp/fd (MIT) — مرجع التصفح المتوازي الخالص (حزمة ignore، بدون جمع الأحجام)",
            5: "dundee/gdu (MIT) — محلل Go متعدد المنصات مع TUI وواجهة ويب وذاكرة SQLite/BadgerDB",
            6: "robocopy /L /S /BYTES /NFL /NDL /MT:16 (ملخص نصي مدمج، بايتات منطقية فقط)",
            7: "[System.IO.DirectoryInfo]::EnumerateFiles (مكرر .NET، بايتات منطقية فقط)",
            8: "محاكاة خيط واحد (-t 1)؛ قريب جداً من Robocopy MT:16 و .NET",
            9: "os.scandir المتكرر مع ذاكرة DirEntry.stat (خيط واحد GIL، بايتات منطقية فقط)",
            10: "solidiquis/erdtree (MIT) — شجرة Rust متعددة المنصات (منطقي؛ الوضع الفيزيائي 23.3 s)",
            11: "fs.readdirSync + fs.statSync (على نفس القرص غير النظامي دون عبء Defender على C:\\)",
            12: "sharkdp/diskus (MIT) — أداة Rust مبسطة (استعلام Win32 لكل ملف؛ pdu: 1,566.8 ms)",
            13: "bootandy/dust (Apache-2.0) — أداة شجرة شهيرة متعددة المنصات (عبء stat لكل ملف بويندوز)",
            14: "Microsoft Sysinternals du64 -q — أداة مايكروسوفت الرسمية (خيط واحد + استعلام لكل ملف)",
        },
    },
}


BASE_ITEMS = [
    {"rank": 1,  "name": "AllocSight v1.2.0",          "ms": 61.0,    "display_ms": "61.0 ms",               "fps": "1,638,675 /s", "ratio": "1.00x",   "tier": "highlight_16", "badge_key": "16"},
    {"rank": 2,  "name": "dua v3.2.0",                 "ms": 77.4,    "display_ms": "77.4 ms",               "fps": "1,291,601 /s", "ratio": "1.27x",   "tier": "peer_rust",    "badge_key": "rust"},
    {"rank": 3,  "name": "AllocSight v1.2.0 (-t 4)",   "ms": 80.1,    "display_ms": "80.1 ms",               "fps": "1,248,995 /s", "ratio": "1.31x",   "tier": "highlight_4",  "badge_key": "4"},
    {"rank": 4,  "name": "fd v10.5.2 (traversal)",     "ms": 89.4,    "display_ms": "89.4 ms",               "fps": "1,118,750 /s", "ratio": "1.47x",   "tier": "peer_rust",    "badge_key": "rust_ref"},
    {"rank": 5,  "name": "gdu v6.0.0",                 "ms": 127.9,   "display_ms": "127.9 ms",              "fps": "782,048 /s",   "ratio": "2.10x",   "tier": "peer_go",      "badge_key": "go"},
    {"rank": 6,  "name": "Robocopy (MT:16)",           "ms": 165.1,   "display_ms": "165.1 ms",              "fps": "605,764 /s",   "ratio": "2.71x",   "tier": "normal",       "badge_key": ""},
    {"rank": 7,  "name": "PowerShell 7.6 (.NET)",      "ms": 165.7,   "display_ms": "165.7 ms",              "fps": "603,413 /s",   "ratio": "2.72x",   "tier": "normal",       "badge_key": ""},
    {"rank": 8,  "name": "AllocSight v1.2.0 (-t 1)",   "ms": 170.1,   "display_ms": "170.1 ms",              "fps": "587,923 /s",   "ratio": "2.79x",   "tier": "highlight_1",  "badge_key": "1"},
    {"rank": 9,  "name": "Python 3.13 (scandir)",      "ms": 261.1,   "display_ms": "261.1 ms",              "fps": "382,980 /s",   "ratio": "4.28x",   "tier": "normal",       "badge_key": ""},
    {"rank": 10, "name": "erdtree v3.1.2 (logical)",   "ms": 262.7,   "display_ms": "262.7 ms",              "fps": "380,734 /s",   "ratio": "4.31x",   "tier": "peer_rust",    "badge_key": "rust"},
    {"rank": 11, "name": "Node.js v24 (fs)",           "ms": 1001.5,  "display_ms": "1,001.5 ms",            "fps": "99,850 /s",    "ratio": "16.42x",  "tier": "normal",       "badge_key": ""},
    {"rank": 12, "name": "diskus v0.9.0",              "ms": 1558.0,  "display_ms": "1,558.0 ms",            "fps": "64,185 /s",    "ratio": "25.54x",  "tier": "peer_rust",    "badge_key": "rust"},
    {"rank": 13, "name": "dust v1.2.8",                "ms": 1573.7,  "display_ms": "1,573.7 ms",            "fps": "63,544 /s",    "ratio": "25.80x",  "tier": "peer_rust",    "badge_key": "rust"},
    {"rank": 14, "name": "Sysinternals du64",          "ms": 17687.2, "display_ms": "17.69 s (17,687.2 ms)", "fps": "5,654 /s",     "ratio": "289.95x", "tier": "warn",         "badge_key": "ms"},
]


def render_locale(lang: str, backdrop_uri: str, repo_root: str) -> str:
    loc = LOCALES[lang]
    min_log = math.log10(48.0)
    max_log = math.log10(25000.0)

    rows_html = []
    for it in BASE_ITEMS:
        ratio = max(0.0, min(1.0, (math.log10(it["ms"]) - min_log) / (max_log - min_log)))
        bar_width = int(58 + ratio * 390)

        tier = it["tier"]
        badge_text = loc["badges"].get(it["badge_key"], "") if it["badge_key"] else ""
        if tier == "highlight_16":
            row_class = "row-hl-16"
            bar_color = "linear-gradient(90deg, #10b981 0%, #34d399 100%)"
            badge_html = f'<span class="badge badge-16">{badge_text}</span>'
            name_color = "#34d399"
            rel_color = "#34d399"
        elif tier == "highlight_4":
            row_class = "row-hl-4"
            bar_color = "linear-gradient(90deg, #0d9488 0%, #2dd4bf 100%)"
            badge_html = f'<span class="badge badge-4">{badge_text}</span>'
            name_color = "#5eead4"
            rel_color = "#5eead4"
        elif tier == "highlight_1":
            row_class = "row-hl-1"
            bar_color = "linear-gradient(90deg, #0284c7 0%, #38bdf8 100%)"
            badge_html = f'<span class="badge badge-1">{badge_text}</span>'
            name_color = "#7dd3fc"
            rel_color = "#7dd3fc"
        elif tier == "peer_rust":
            row_class = "row-peer-rust"
            bar_color = "linear-gradient(90deg, #6366f1 0%, #818cf8 100%)"
            badge_html = f'<span class="badge badge-rust">{badge_text}</span>'
            name_color = "#c7d2fe"
            rel_color = "#a5b4fc"
        elif tier == "peer_go":
            row_class = "row-peer-go"
            bar_color = "linear-gradient(90deg, #0ea5e9 0%, #67e8f9 100%)"
            badge_html = f'<span class="badge badge-go">{badge_text}</span>'
            name_color = "#bae6fd"
            rel_color = "#7dd3fc"
        elif tier == "warn":
            row_class = "row-warn"
            bar_color = "linear-gradient(90deg, #b45309 0%, #f59e0b 100%)"
            badge_html = f'<span class="badge badge-ms">{badge_text}</span>' if badge_text else ""
            name_color = "#fde68a"
            rel_color = "#fbbf24"
        else:
            row_class = "row-normal"
            bar_color = "linear-gradient(90deg, #273244 0%, #475569 100%)"
            badge_html = ""
            name_color = "#e2e8f0"
            rel_color = "#94a3b8"

        rel_str = loc["baseline"] if it["rank"] == 1 else loc["slower_fmt"].format(ratio=it["ratio"])

        if bar_width < 195:
            bar_content = f'<div class="bar" style="width: {bar_width}px; background: {bar_color};"></div><span class="bar-text-outside" dir="ltr">{it["display_ms"]}</span>'
        else:
            bar_content = f'<div class="bar has-text" style="width: {bar_width}px; background: {bar_color};"><span class="bar-text-inside" dir="ltr">{it["display_ms"]}</span></div>'

        rows_html.append(f"""
        <div class="table-row {row_class}">
            <div class="col-tool">
                <div class="tool-title" style="color: {name_color};">
                    <span class="tool-name" dir="ltr">{it["name"]}</span>
                    {badge_html}
                </div>
                <div class="tool-desc">{loc["descs"][it["rank"]]}</div>
            </div>
            <div class="col-bar" dir="ltr">
                {bar_content}
            </div>
            <div class="col-fps font-mono" dir="ltr">{it["fps"]}</div>
            <div class="col-rel font-mono" style="color: {rel_color};">{rel_str}</div>
        </div>
        """)

    width, height = 1680, 1120
    full_html = f"""<!DOCTYPE html>
<html dir="{loc["dir"]}" lang="{lang}">
<head>
<meta charset="utf-8">
<style>
* {{
    box-sizing: border-box;
    margin: 0;
    padding: 0;
}}
body {{
    background-color: #0b0e14;
    background-image: url("{backdrop_uri}");
    background-size: cover;
    background-position: center;
    color: #f1f5f9;
    font-family: "Segoe UI", "Microsoft YaHei UI", "PingFang SC", Tahoma, Arial, sans-serif;
    padding: 26px 36px;
    width: {width}px;
    height: {height}px;
    overflow: hidden;
}}
.container {{
    background: linear-gradient(160deg, rgba(16, 23, 35, 0.85) 0%, rgba(11, 15, 23, 0.91) 100%);
    backdrop-filter: blur(16px);
    border: 1px solid rgba(56, 189, 248, 0.24);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.08), 0 24px 60px rgba(0, 0, 0, 0.65);
    border-radius: 16px;
    padding: 22px 32px 18px 32px;
    height: 100%;
    display: flex;
    flex-direction: column;
    justify-content: space-between;
}}
.header-eyebrow {{
    font-size: 11.5px;
    font-weight: 700;
    letter-spacing: 1.8px;
    color: #22d3ee;
    text-transform: uppercase;
    margin-bottom: 5px;
}}
.header-title {{
    font-size: 24px;
    font-weight: 800;
    letter-spacing: -0.2px;
    color: #f8fafc;
    display: flex;
    align-items: center;
    gap: 14px;
    flex-wrap: wrap;
}}
.header-tag {{
    background: rgba(245, 158, 11, 0.14);
    border: 1px solid rgba(245, 158, 11, 0.55);
    color: #fbbf24;
    font-size: 12px;
    font-weight: 700;
    padding: 3px 11px;
    border-radius: 999px;
    letter-spacing: 0.3px;
}}
.header-subtitle {{
    font-size: 12.5px;
    color: #94a3b8;
    margin-top: 5px;
}}
.table-header {{
    display: grid;
    grid-template-columns: 560px 1fr 140px 185px;
    gap: 16px;
    padding: 7px 16px;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 0.7px;
    color: #64748b;
    text-transform: uppercase;
    border-bottom: 1px solid rgba(148, 163, 184, 0.16);
    margin-top: 10px;
    margin-bottom: 5px;
}}
.table-row {{
    display: grid;
    grid-template-columns: 560px 1fr 140px 185px;
    gap: 16px;
    align-items: center;
    padding: 6.5px 16px;
    margin-bottom: 5px;
    border-radius: 9px;
    border: 1px solid transparent;
}}
.row-normal {{
    background: rgba(15, 23, 42, 0.55);
    border-color: rgba(51, 65, 85, 0.45);
}}
.row-peer-rust {{
    background: rgba(79, 70, 229, 0.11);
    border-color: rgba(129, 140, 248, 0.35);
}}
.row-peer-go {{
    background: rgba(14, 165, 233, 0.10);
    border-color: rgba(56, 189, 248, 0.35);
}}
.row-warn {{
    background: rgba(120, 53, 15, 0.16);
    border-color: rgba(245, 158, 11, 0.35);
}}
.row-hl-16 {{
    background: rgba(16, 185, 129, 0.14);
    border: 1.5px solid #34d399;
    box-shadow: 0 0 22px rgba(52, 211, 153, 0.20);
}}
.row-hl-4 {{
    background: rgba(13, 148, 136, 0.11);
    border: 1.2px solid rgba(45, 212, 191, 0.55);
}}
.row-hl-1 {{
    background: rgba(2, 132, 199, 0.10);
    border: 1.2px solid rgba(56, 189, 248, 0.48);
}}
.col-tool {{
    display: flex;
    flex-direction: column;
    justify-content: center;
    min-width: 0;
}}
.tool-title {{
    display: flex;
    align-items: center;
    gap: 9px;
    font-size: 14px;
    font-weight: 700;
}}
.tool-name {{
    white-space: nowrap;
}}
.tool-desc {{
    font-size: 10.8px;
    color: #94a3b8;
    margin-top: 2px;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
}}
.badge {{
    font-size: 9.5px;
    font-weight: 800;
    padding: 2px 7px;
    border-radius: 999px;
    letter-spacing: 0.4px;
}}
.badge-16   {{ background: #34d399; color: #022c22; }}
.badge-4    {{ background: #2dd4bf; color: #042f2e; }}
.badge-1    {{ background: #38bdf8; color: #082f49; }}
.badge-rust {{ background: rgba(129, 140, 248, 0.22); color: #c7d2fe; border: 1px solid rgba(129, 140, 248, 0.5); }}
.badge-go   {{ background: rgba(56, 189, 248, 0.20); color: #bae6fd; border: 1px solid rgba(56, 189, 248, 0.5); }}
.badge-ms   {{ background: rgba(245, 158, 11, 0.22); color: #fde68a; border: 1px solid rgba(245, 158, 11, 0.5); }}
.col-bar {{
    display: flex;
    align-items: center;
    gap: 12px;
}}
.bar {{
    height: 22px;
    border-radius: 6px;
    display: flex;
    align-items: center;
    justify-content: flex-end;
    padding-right: 10px;
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.18);
}}
.bar-text-outside {{
    font-family: "Cascadia Code", Consolas, monospace;
    font-size: 12.5px;
    font-weight: 700;
    color: #f8fafc;
    white-space: nowrap;
}}
.bar-text-inside {{
    font-family: "Cascadia Code", Consolas, monospace;
    font-size: 12px;
    font-weight: 700;
    color: #ffffff;
    text-shadow: 0 1px 3px rgba(0, 0, 0, 0.75);
    white-space: nowrap;
}}
.font-mono {{
    font-family: "Cascadia Code", Consolas, monospace;
}}
.col-fps {{
    font-size: 12.5px;
    color: #cbd5e1;
    text-align: end;
}}
.col-rel {{
    font-size: 12.5px;
    font-weight: 700;
    text-align: end;
}}
.footer {{
    margin-top: 6px;
    padding-top: 9px;
    border-top: 1px solid rgba(148, 163, 184, 0.16);
    font-size: 11.5px;
    color: #64748b;
    display: flex;
    justify-content: space-between;
    align-items: center;
    gap: 20px;
}}
.footer-note {{
    color: #94a3b8;
}}
.footer-note strong {{
    color: #22d3ee;
}}
.footer-suite {{
    color: #64748b;
    white-space: nowrap;
}}
</style>
</head>
<body>
<div class="container">
    <div>
        <div class="header-eyebrow">{loc["eyebrow"]}</div>
        <div class="header-title">
            <span>{loc["title"]}</span>
            <span class="header-tag">{loc["tag"]}</span>
        </div>
        <div class="header-subtitle">{loc["subtitle"]}</div>

        <div class="table-header">
            <div>{loc["col_tool"]}</div>
            <div style="text-align: {'left' if loc['dir'] == 'rtl' else 'start'};">{loc["col_bar"]}</div>
            <div style="text-align: end;">{loc["col_fps"]}</div>
            <div style="text-align: end;">{loc["col_rel"]}</div>
        </div>
    </div>

    <div>
        {''.join(rows_html)}
    </div>

    <div class="footer">
        <div class="footer-note">
            <strong>{loc["takeaway_label"]}</strong> {loc["takeaway"]}
        </div>
        <div class="footer-suite">{loc["suite"]}</div>
    </div>
</div>
</body>
</html>
"""

    temp_html = os.path.join(tempfile.gettempdir(), f"allocsight_benchmark_{lang}.html")
    temp_png = os.path.join(tempfile.gettempdir(), f"allocsight_benchmark_{lang}.png")

    with open(temp_html, "w", encoding="utf-8") as f:
        f.write(full_html)

    edge_exe = r"C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe"
    cmd = [
        edge_exe,
        "--headless",
        "--disable-gpu",
        "--hide-scrollbars",
        f"--screenshot={temp_png}",
        f"--window-size={width},{height}",
        temp_html,
    ]
    subprocess.run(cmd, check=True)

    img = Image.open(temp_png).crop((0, 0, width, height))
    if lang == "en":
        out_path = os.path.join(repo_root, "assets", "benchmark.png")
    else:
        out_path = os.path.join(repo_root, "docs", "i18n", "assets", lang, "benchmark.png")
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    img.save(out_path, format="PNG", optimize=True)
    print(f"Rendered {lang}: {out_path} ({os.path.getsize(out_path)} bytes)")
    return out_path


def generate_benchmark_images():
    repo_root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    backdrop_uri = load_backdrop_data_uri(repo_root)
    for lang in LOCALES:
        render_locale(lang, backdrop_uri, repo_root)


if __name__ == "__main__":
    generate_benchmark_images()
