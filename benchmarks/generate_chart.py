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
        "eyebrow": "WINDOWS STORAGE TELEMETRY • 100K-FILE BENCHMARK",
        "title": "AllocSight v1.2.0 Performance vs. Native & Scripting Scanners",
        "tag": "NTFS Warm Cache",
        "subtitle": "100,000 files across 1,101 dirs • 48.8 MB logical vs. 390.6 MB physical (4 KB NTFS clusters) • Win11 x64 NVMe SSD (12C/16T) • Warm-cache median",
        "col_tool": "Tool / Execution Method",
        "col_bar": "Wall-Clock Latency (Log Scale, Lower is Better)",
        "col_fps": "Throughput",
        "col_rel": "Relative Latency",
        "takeaway_label": "Key Takeaway:",
        "takeaway": "AllocSight v1.2.0 (NT relative-handle engine) builds a full in-memory FsNode tree with dual physical/logical cluster accounting and JSON telemetry in 62.9 ms (1.59M files/s) — 3.00x faster than Robocopy MT:16 and 195x faster than Node.js.",
        "suite": "AllocSight v1.2.0 Benchmark Suite • 11 Local Runs",
        "badges": {
            "16": "16 THREADS",
            "4": "4 THREADS",
            "2": "2 THREADS",
            "1": "1 THREAD",
        },
        "baseline": "1.00x (Baseline)",
        "slower_fmt": "{ratio} slower",
        "descs": {
            1: "Native C++17 NtOpenFile relative handles + NtQueryDirectoryFile + NodeArena + 4 KB clusters",
            2: "Quad-thread agent budget (-t 4) with full FsNode hierarchy & dual accounting",
            3: "Dual-thread budget (-t 2) for legacy laptops / constrained containers",
            4: "robocopy /L /S /NJH /BYTES /MT:16 (flat text summary only, logical bytes)",
            5: "[System.IO.DirectoryInfo]::EnumerateFiles (logical only, fails on restricted ACLs)",
            6: "Single-thread simulation (-t 1); faster than Python os.scandir & CMD dir",
            7: "Recursive os.scandir + cached DirEntry.stat (single-threaded GIL, logical only)",
            8: "cmd.exe /c dir /s /a /-c (built-in recursive listing, flat text, logical only)",
            9: "Get-ChildItem -Recurse -File -Force | Measure-Object (logical only)",
            10: "Recursive os.walk + os.path.getsize (100,000 separate GetFileAttributesExW calls)",
            11: "Recursive fs.readdirSync + fs.statSync (Dirent lacks size; 100k extra stat calls)",
        },
    },
    "zh-CN": {
        "dir": "ltr",
        "eyebrow": "WINDOWS 存储遥测 • 十万文件实测基准",
        "title": "AllocSight v1.2.0 与主流扫描工具 / 脚本性能实测对比",
        "tag": "NTFS 热缓存中位数",
        "subtitle": "100,000 文件 / 1,101 目录 • 48.8 MB 逻辑大小 vs 390.6 MB 物理占用 (4 KB 簇) • Win11 x64 NVMe SSD (12核16线程) • 预热五轮取中位数",
        "col_tool": "扫描工具 / 执行方式",
        "col_bar": "端到端耗时 (对数坐标条，越短越快)",
        "col_fps": "吞吐速率",
        "col_rel": "相对耗时倍率",
        "takeaway_label": "实测结论：",
        "takeaway": "AllocSight v1.2.0（NT 相对句柄引擎）在 62.9 ms (~159 万文件/秒) 内完成全量 FsNode 内存树构建、双口径簇统计与 JSON 遥测输出，比 16 线程 Robocopy 快 3.00x，比 Node.js 快 195x。",
        "suite": "AllocSight v1.2.0 基准套件 • 11 项同机实测",
        "badges": {
            "16": "16 线程",
            "4": "4 线程",
            "2": "2 线程",
            "1": "1 线程",
        },
        "baseline": "1.00x (基准)",
        "slower_fmt": "慢 {ratio}",
        "descs": {
            1: "原生 C++17 NtOpenFile 相对句柄 + NtQueryDirectoryFile + NodeArena + 4 KB 物理簇计量",
            2: "AI 智能体四线程模式 (-t 4)，完整构建内存树与双口径空间审计",
            3: "双线程模式 (-t 2)，面向老旧笔记本与低功耗容器环境",
            4: "robocopy /L /S /NJH /BYTES /MT:16（仅纯文本汇总，无树结构与物理簇占用）",
            5: "[System.IO.DirectoryInfo]::EnumerateFiles（仅逻辑大小，遇受限 ACL 易中断）",
            6: "单线程模拟 (-t 1)；仍显著快于 Python os.scandir 与原生 CMD dir",
            7: "Python 递归 os.scandir + DirEntry.stat 缓存（受单线程 GIL 限制，仅逻辑字节）",
            8: "cmd.exe /c dir /s /a /-c（系统内置递归列表，仅逻辑字节）",
            9: "Get-ChildItem -Recurse -File -Force | Measure-Object（仅逻辑字节）",
            10: "Python os.walk + os.path.getsize（触发 10 万次独立 GetFileAttributesExW）",
            11: "Node.js fs.readdirSync + fs.statSync（Dirent 无文件体积，额外 10 万次 stat）",
        },
    },
    "es": {
        "dir": "ltr",
        "eyebrow": "TELEMETRÍA WINDOWS • PRUEBA DE 100.000 ARCHIVOS",
        "title": "Rendimiento de AllocSight v1.2.0 frente a Escáneres y Scripts",
        "tag": "Caché NTFS Activa",
        "subtitle": "100,000 archivos en 1,101 dirs • 48.8 MB lógicos vs 390.6 MB físicos (clústeres 4 KB) • Win11 x64 NVMe SSD (12C/16T) • Mediana en caliente",
        "col_tool": "Herramienta / Método",
        "col_bar": "Latencia Real (Escala Logarítmica, Menor es Mejor)",
        "col_fps": "Rendimiento",
        "col_rel": "Tiempo Relativo",
        "takeaway_label": "Conclusión:",
        "takeaway": "AllocSight v1.2.0 (motor NT relativo) construye el árbol FsNode completo en RAM con contabilidad física/lógica y telemetría JSON en 62.9 ms (1.59M arch./s): 3.00x más rápido que Robocopy MT:16 y 195x más que Node.js.",
        "suite": "Suite AllocSight v1.2.0 • 11 Pruebas Locales",
        "badges": {
            "16": "16 HILOS",
            "4": "4 HILOS",
            "2": "2 HILOS",
            "1": "1 HILO",
        },
        "baseline": "1.00x (Base)",
        "slower_fmt": "{ratio} más lento",
        "descs": {
            1: "C++17 NtOpenFile relativo + NtQueryDirectoryFile + NodeArena + clústeres 4 KB",
            2: "Modo agente de 4 hilos (-t 4) con jerarquía completa y doble contabilidad",
            3: "Presupuesto de 2 hilos (-t 2) para portátiles antiguos o contenedores",
            4: "robocopy /L /S /NJH /BYTES /MT:16 (solo texto plano, bytes lógicos)",
            5: "[System.IO.DirectoryInfo]::EnumerateFiles (solo lógico, falla en ACL restringidas)",
            6: "Simulación monohilo (-t 1); más rápido que Python os.scandir y CMD dir",
            7: "os.scandir + DirEntry.stat en caché (GIL monohilo, solo bytes lógicos)",
            8: "cmd.exe /c dir /s /a /-c (listado recursivo integrado, solo bytes lógicos)",
            9: "Get-ChildItem -Recurse -File -Force | Measure-Object (solo lógico)",
            10: "os.walk + os.path.getsize (100,000 llamadas GetFileAttributesExW separadas)",
            11: "fs.readdirSync + fs.statSync (Dirent sin tamaño; 100k llamadas stat extra)",
        },
    },
    "fr": {
        "dir": "ltr",
        "eyebrow": "TÉLÉMÉTRIE WINDOWS • BENCHMARK 100 000 FICHIERS",
        "title": "Performance d'AllocSight v1.2.0 vs Scanners Natifs et Scripts",
        "tag": "Cache NTFS Chaud",
        "subtitle": "100,000 fichiers / 1,101 dossiers • 48.8 MB logiques vs 390.6 MB physiques (clusters 4 KB) • Win11 x64 NVMe SSD (12C/16T) • Médiane à chaud",
        "col_tool": "Outil / Méthode d'Exécution",
        "col_bar": "Latence Réelle (Échelle Log, Plus Bas = Mieux)",
        "col_fps": "Débit",
        "col_rel": "Ratio Relatif",
        "takeaway_label": "À retenir :",
        "takeaway": "AllocSight v1.2.0 (moteur NT relatif) bâtit un arbre FsNode complet en mémoire avec double comptage physique/logique et télémétrie JSON en 62.9 ms (1,59M fich./s) — 3,00x plus rapide que Robocopy MT:16 et 195x que Node.js.",
        "suite": "Suite Benchmark AllocSight v1.2.0 • 11 Outils",
        "badges": {
            "16": "16 THREADS",
            "4": "4 THREADS",
            "2": "2 THREADS",
            "1": "1 THREAD",
        },
        "baseline": "1.00x (Référence)",
        "slower_fmt": "{ratio} plus lent",
        "descs": {
            1: "C++17 natif NtOpenFile relatif + NtQueryDirectoryFile + NodeArena + clusters 4 KB",
            2: "Budget agent 4 threads (-t 4) avec hiérarchie complète et double comptage",
            3: "Mode 2 threads (-t 2) pour anciens portables ou conteneurs limités",
            4: "robocopy /L /S /NJH /BYTES /MT:16 (résumé texte brut, octets logiques seuls)",
            5: "[System.IO.DirectoryInfo]::EnumerateFiles (logique seul, échoue sur ACL restreints)",
            6: "Simulation monothread (-t 1) ; plus rapide que Python os.scandir et CMD dir",
            7: "os.scandir + cache DirEntry.stat (GIL monothread, octets logiques seuls)",
            8: "cmd.exe /c dir /s /a /-c (listage récursif intégré, texte brut logique)",
            9: "Get-ChildItem -Recurse -File -Force | Measure-Object (logique seul)",
            10: "os.walk + os.path.getsize (100 000 appels GetFileAttributesExW distincts)",
            11: "fs.readdirSync + fs.statSync (Dirent sans taille ; 100k appels stat en sus)",
        },
    },
    "ru": {
        "dir": "ltr",
        "eyebrow": "ТЕЛЕМЕТРИЯ WINDOWS • ТЕСТ НА 100 000 ФАЙЛОВ",
        "title": "Производительность AllocSight v1.2.0 против аналогов и скриптов",
        "tag": "Тёплый кэш NTFS",
        "subtitle": "100,000 файлов в 1,101 папок • 48.8 MB логич. vs 390.6 MB физич. (кластеры 4 KB) • Win11 x64 NVMe SSD (12C/16T) • Медиана",
        "col_tool": "Инструмент / Метод запуска",
        "col_bar": "Время выполнения (лог. шкала, меньше — лучше)",
        "col_fps": "Скорость",
        "col_rel": "Отношение",
        "takeaway_label": "Вывод:",
        "takeaway": "AllocSight v1.2.0 (движок NT relative handles) строит полное дерево FsNode в памяти с учётом физических/логических кластеров и JSON-телеметрией за 62.9 ms (1.59 млн/с) — в 3.00x быстрее Robocopy MT:16 и в 195x быстрее Node.js.",
        "suite": "Бенчмарк AllocSight v1.2.0 • 11 замеров",
        "badges": {
            "16": "16 ПОТОКОВ",
            "4": "4 ПОТОКА",
            "2": "2 ПОТОКА",
            "1": "1 ПОТОК",
        },
        "baseline": "1.00x (База)",
        "slower_fmt": "медл. в {ratio}",
        "descs": {
            1: "Нативный C++17 NtOpenFile + NtQueryDirectoryFile + NodeArena + кластеры 4 KB",
            2: "Режим агента на 4 потока (-t 4) с полным деревом и двойным учётом",
            3: "Бюджет 2 потока (-t 2) для слабых ноутбуков и контейнеров",
            4: "robocopy /L /S /NJH /BYTES /MT:16 (только текстовая сводка, логич. байты)",
            5: "[System.IO.DirectoryInfo]::EnumerateFiles (логич. размер, сбой на закрытых ACL)",
            6: "Однопоточный режим (-t 1); быстрее Python os.scandir и CMD dir",
            7: "Рекурсивный os.scandir + кэш DirEntry.stat (один поток GIL, логич. байты)",
            8: "cmd.exe /c dir /s /a /-c (встроенный вывод текста, только логич. байты)",
            9: "Get-ChildItem -Recurse -File -Force | Measure-Object (логич. байты)",
            10: "os.walk + os.path.getsize (100 000 отдельных вызовов GetFileAttributesExW)",
            11: "fs.readdirSync + fs.statSync (Dirent без размера; 100k доп. вызовов stat)",
        },
    },
    "ar": {
        "dir": "rtl",
        "eyebrow": "قياسات تخزين ويندوز • اختبار 100,000 ملف",
        "title": "أداء AllocSight v1.2.0 مقارنةً بأدوات المسح والسكربتات",
        "tag": "ذاكرة NTFS النشطة",
        "subtitle": "100,000 ملف في 1,101 مجلد • 48.8 MB منطقي مقابل 390.6 MB فعلي (عناقيد 4 KB) • Win11 x64 NVMe SSD (12C/16T) • الوسيط الدافئ",
        "col_tool": "الأداة / طريقة التنفيذ",
        "col_bar": "زمن التنفيذ الفعلي (مقياس لوغاريتمي، الأقل أفضل)",
        "col_fps": "معدل المسح",
        "col_rel": "الزمن النسبي",
        "takeaway_label": "الخلاصة:",
        "takeaway": "يبني <bdi>AllocSight v1.2.0</bdi> شجرة <bdi>FsNode</bdi> كاملة في الذاكرة مع حساب العناقيد الفيزيائية والمنطقية وإخراج <bdi>JSON</bdi> خلال <bdi>62.9 ms</bdi> (<bdi>1.59</bdi> مليون ملف/ث) — أسرع بـ <bdi>3.00x</bdi> من <bdi>Robocopy</bdi> و <bdi>195x</bdi> من <bdi>Node.js</bdi>.",
        "suite": "حزمة قياس <bdi>AllocSight v1.2.0</bdi> • <bdi>11</bdi> اختباراً محلياً",
        "badges": {
            "16": "16 خيطاً",
            "4": "4 خيوط",
            "2": "خيطان",
            "1": "خيط واحد",
        },
        "baseline": "1.00x (الأساس)",
        "slower_fmt": "أبطأ {ratio}",
        "descs": {
            1: "لغة C++17 الأصلية مع NtOpenFile و NtQueryDirectoryFile و NodeArena وعناقيد 4 KB",
            2: "وضع الوكيل بـ 4 خيوط (-t 4) مع بناء الشجرة والحساب المزدوج",
            3: "وضع خيطين (-t 2) للأجهزة المحمولة القديمة أو الحاويات المحدودة",
            4: "robocopy /L /S /NJH /BYTES /MT:16 (ملخص نصي مسطح، بايتات منطقية فقط)",
            5: "[System.IO.DirectoryInfo]::EnumerateFiles (منطقي فقط، يفشل مع قيود ACL)",
            6: "محاكاة خيط واحد (-t 1)؛ أسرع من Python os.scandir وأمر CMD dir",
            7: "os.scandir مع ذاكرة DirEntry.stat المؤقتة (خيط واحد GIL، منطقي فقط)",
            8: "cmd.exe /c dir /s /a /-c (سرد نصي مدمج متكرر، بايتات منطقية فقط)",
            9: "Get-ChildItem -Recurse -File -Force | Measure-Object (منطقي فقط)",
            10: "os.walk + os.path.getsize (يطلق 100,000 استدعاء منفصل لـ GetFileAttributesExW)",
            11: "fs.readdirSync + fs.statSync (كائن Dirent بلا حجم؛ 100k استدعاء stat إضافي)",
        },
    },
}


BASE_ITEMS = [
    {"rank": 1, "name": "AllocSight v1.2.0", "ms": 62.9, "display_ms": "62.9 ms", "fps": "1,589,825 /s", "ratio": "1.00x", "tier": "highlight_16", "badge_key": "16"},
    {"rank": 2, "name": "AllocSight v1.2.0 (-t 4)", "ms": 82.6, "display_ms": "82.6 ms", "fps": "1,210,654 /s", "ratio": "1.31x", "tier": "highlight_4", "badge_key": "4"},
    {"rank": 3, "name": "AllocSight v1.2.0 (-t 2)", "ms": 130.5, "display_ms": "130.5 ms", "fps": "766,284 /s", "ratio": "2.07x", "tier": "highlight_2", "badge_key": "2"},
    {"rank": 4, "name": "Robocopy (MT:16)", "ms": 188.8, "display_ms": "188.8 ms", "fps": "529,661 /s", "ratio": "3.00x", "tier": "normal", "badge_key": ""},
    {"rank": 5, "name": "PowerShell 7.6 (.NET)", "ms": 199.4, "display_ms": "199.4 ms", "fps": "501,505 /s", "ratio": "3.17x", "tier": "normal", "badge_key": ""},
    {"rank": 6, "name": "AllocSight v1.2.0 (-t 1)", "ms": 201.6, "display_ms": "201.6 ms", "fps": "496,032 /s", "ratio": "3.21x", "tier": "highlight_1", "badge_key": "1"},
    {"rank": 7, "name": "Python 3.13 (scandir)", "ms": 330.9, "display_ms": "330.9 ms", "fps": "302,206 /s", "ratio": "5.26x", "tier": "normal", "badge_key": ""},
    {"rank": 8, "name": "CMD (dir /s /a)", "ms": 981.0, "display_ms": "981.0 ms", "fps": "101,937 /s", "ratio": "15.60x", "tier": "normal", "badge_key": ""},
    {"rank": 9, "name": "PowerShell 7.6 (GCI)", "ms": 1557.5, "display_ms": "1,557.5 ms", "fps": "64,205 /s", "ratio": "24.76x", "tier": "normal", "badge_key": ""},
    {"rank": 10, "name": "Python 3.13 (os.walk)", "ms": 12199.2, "display_ms": "12.20 s (12,199.2 ms)", "fps": "8,197 /s", "ratio": "193.95x", "tier": "warn", "badge_key": ""},
    {"rank": 11, "name": "Node.js v24 (fs)", "ms": 12291.1, "display_ms": "12.29 s (12,291.1 ms)", "fps": "8,136 /s", "ratio": "195.41x", "tier": "warn", "badge_key": ""},
]


def render_locale(lang: str, backdrop_uri: str, repo_root: str) -> str:
    loc = LOCALES[lang]
    min_log = math.log10(50.0)
    max_log = math.log10(20000.0)

    rows_html = []
    for it in BASE_ITEMS:
        ratio = max(0.0, min(1.0, (math.log10(it["ms"]) - min_log) / (max_log - min_log)))
        bar_width = int(60 + ratio * 380)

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
        elif tier == "highlight_2":
            row_class = "row-hl-2"
            bar_color = "linear-gradient(90deg, #0891b2 0%, #22d3ee 100%)"
            badge_html = f'<span class="badge badge-2">{badge_text}</span>'
            name_color = "#67e8f9"
            rel_color = "#67e8f9"
        elif tier == "highlight_1":
            row_class = "row-hl-1"
            bar_color = "linear-gradient(90deg, #0284c7 0%, #38bdf8 100%)"
            badge_html = f'<span class="badge badge-1">{badge_text}</span>'
            name_color = "#7dd3fc"
            rel_color = "#7dd3fc"
        elif tier == "warn":
            row_class = "row-warn"
            bar_color = "linear-gradient(90deg, #b45309 0%, #f59e0b 100%)"
            badge_html = ""
            name_color = "#fde68a"
            rel_color = "#fbbf24"
        else:
            row_class = "row-normal"
            bar_color = "linear-gradient(90deg, #273244 0%, #475569 100%)"
            badge_html = ""
            name_color = "#e2e8f0"
            rel_color = "#94a3b8"

        rel_str = loc["baseline"] if it["rank"] == 1 else loc["slower_fmt"].format(ratio=it["ratio"])

        if bar_width < 185:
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

    width, height = 1680, 960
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
    padding: 28px 36px;
    width: {width}px;
    height: {height}px;
    overflow: hidden;
}}
.container {{
    background: linear-gradient(160deg, rgba(16, 23, 35, 0.84) 0%, rgba(11, 15, 23, 0.90) 100%);
    backdrop-filter: blur(16px);
    border: 1px solid rgba(56, 189, 248, 0.24);
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.08), 0 24px 60px rgba(0, 0, 0, 0.65);
    border-radius: 16px;
    padding: 24px 32px 20px 32px;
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
    margin-bottom: 6px;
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
    font-size: 13px;
    color: #94a3b8;
    margin-top: 6px;
}}
.table-header {{
    display: grid;
    grid-template-columns: 540px 1fr 145px 195px;
    gap: 16px;
    padding: 8px 16px;
    font-size: 11px;
    font-weight: 700;
    letter-spacing: 0.7px;
    color: #64748b;
    text-transform: uppercase;
    border-bottom: 1px solid rgba(148, 163, 184, 0.16);
    margin-top: 10px;
    margin-bottom: 6px;
}}
.table-row {{
    display: grid;
    grid-template-columns: 540px 1fr 145px 195px;
    gap: 16px;
    align-items: center;
    padding: 7px 16px;
    margin-bottom: 5px;
    border-radius: 9px;
    border: 1px solid transparent;
}}
.row-normal {{
    background: rgba(15, 23, 42, 0.55);
    border-color: rgba(51, 65, 85, 0.45);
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
.row-hl-2 {{
    background: rgba(8, 145, 178, 0.10);
    border: 1.2px solid rgba(34, 211, 238, 0.50);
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
    font-size: 14.5px;
    font-weight: 700;
}}
.tool-name {{
    white-space: nowrap;
}}
.tool-desc {{
    font-size: 11px;
    color: #94a3b8;
    margin-top: 2px;
    white-space: nowrap;
    overflow: hidden;
    text-overflow: ellipsis;
}}
.badge {{
    font-size: 10px;
    font-weight: 800;
    padding: 2px 8px;
    border-radius: 999px;
    letter-spacing: 0.4px;
}}
.badge-16 {{ background: #34d399; color: #022c22; }}
.badge-4  {{ background: #2dd4bf; color: #042f2e; }}
.badge-2  {{ background: #22d3ee; color: #083344; }}
.badge-1  {{ background: #38bdf8; color: #082f49; }}
.col-bar {{
    display: flex;
    align-items: center;
    gap: 12px;
}}
.bar {{
    height: 24px;
    border-radius: 6px;
    display: flex;
    align-items: center;
    justify-content: flex-end;
    padding-right: 10px;
    box-shadow: inset 0 1px 0 rgba(255, 255, 255, 0.18);
}}
.bar-text-outside {{
    font-family: "Cascadia Code", Consolas, monospace;
    font-size: 13px;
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
    font-size: 13px;
    color: #cbd5e1;
    text-align: end;
}}
.col-rel {{
    font-size: 13px;
    font-weight: 700;
    text-align: end;
}}
.footer {{
    margin-top: 8px;
    padding-top: 10px;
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
