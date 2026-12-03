#!/usr/bin/env python3
"""
答卷编译检查（不是比赛用的东西，比赛请直接用 Keil 打开 User/*.uvproj 编译）。

Keil C51 无法在 Linux 上运行，这里做两道替代检查：
  1. gcc -std=gnu89 语法检查：抓 C51 不支持的“语句后声明变量”、未声明函数、类型错误等。
  2. SDCC 8051 真编译 + 链接：抓 sbit/sfr/中断写法、DATA/IDATA/XDATA 是否溢出、代码量。
Keil 专有语法（sbit/sfr/interrupt/code/idata/xdata/bit/_nop_/putchar）由本脚本自动转换。

用法：
  python3 _tools/check_build.py                # 检查全部答卷
  python3 _tools/check_build.py 15届-省赛 ...   # 只检查指定目录
"""
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SHIM = os.path.join(ROOT, "_tools", "shim")
PORT_BASE = {"P0": 0x80, "P1": 0x90, "P2": 0xA0, "P3": 0xB0, "P4": 0xC0, "P5": 0xC8}
SFR_ADDR = {}
for line in open(os.path.join(SHIM, "sdcc", "STC15F2K60S2.H"), encoding="utf-8"):
    m = re.match(r"__sfr __at\(0x([0-9A-F]+)\) (\w+);", line)
    if m:
        SFR_ADDR[m.group(2)] = int(m.group(1), 16)


def strip_comments(src):
    """去掉注释（保留换行，行号不变），只用于做 Keil 关键字替换前的检测。"""
    def repl(m):
        s = m.group(0)
        if s.startswith("/"):
            return "".join("\n" if c == "\n" else " " for c in s)
        return s
    return re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', repl, src, flags=re.S)


def keil_to(src, target, names):
    """把 Keil C51 语法转换成 sdcc / gcc 可编译的形式。"""
    out = []
    problems = []
    code = strip_comments(src)
    if re.search(r"\b(data|code|idata|xdata|pdata|bit|sbit|sfr)\s*[=;,\[\)]", code):
        problems.append("把 Keil 关键字(data/code/bit 等)当变量名用了")

    # sbit / sfr 声明
    def sbit_repl(m):
        name, port, b = m.group(1), m.group(2), int(m.group(3))
        if target == "gcc":
            return f"static volatile unsigned char {name}"
        if port in SFR_ADDR:
            base = SFR_ADDR[port]
        else:
            problems.append(f"未知端口 {port}")
            base = 0x80
        return f"__sbit __at(0x{base + b:02X}) {name}"
    src = re.sub(r"\bsbit\s+(\w+)\s*=\s*(\w+)\s*\^\s*(\d)", sbit_repl, src)

    def sfr_repl(m):
        name, addr = m.group(1), m.group(2)
        if target == "gcc":
            return f"static volatile unsigned char {name}"
        return f"__sfr __at({addr}) {name}"
    src = re.sub(r"\bsfr\s+(\w+)\s*=\s*(0x[0-9A-Fa-f]+)", sfr_repl, src)

    # interrupt N [using M]
    if target == "gcc":
        src = re.sub(r"\)\s*interrupt\s+\d+(\s+using\s+\d+)?", ")", src)
    else:
        src = re.sub(r"\)\s*interrupt\s+(\d+)\s+using\s+(\d+)", r") __interrupt(\1) __using(\2)", src)
        src = re.sub(r"\)\s*interrupt\s+(\d+)", r") __interrupt(\1)", src)

    # 存储类型关键字
    for kw in ("code", "idata", "xdata", "pdata", "data"):
        src = re.sub(r"\b%s\b" % kw, "" if target == "gcc" else "__" + kw, src)
    src = re.sub(r"\bbit\b", "unsigned char" if target == "gcc" else "__bit", src)

    # putchar 重定向的签名（Keil: char putchar(char)）
    src = re.sub(r"(extern\s+)?char\s+putchar\s*\(\s*char\s+(\w+)\s*\)", r"int putchar(int \2)", src)

    # 头文件大小写（Windows 不区分大小写，Linux 区分）
    def inc_repl(m):
        name = m.group(2)
        low = name.lower()
        if low == "stc15f2k60s2.h":
            return f'#include "STC15F2K60S2.H"'
        if low == "intrins.h":
            return '#include "intrins.h"'
        if low in names:
            return f'#include "{names[low]}"'
        return m.group(0)
    src = re.sub(r'#\s*include\s*([<"])([^>"]+)[>"]', inc_repl, src)

    if target == "sdcc" and "sscanf" in src:
        src = "int sscanf(const char *s, const char *fmt, ...);\n" + src
    return src, problems


def find_exams(args):
    if args:
        return [os.path.join(ROOT, a.rstrip("/")) if not os.path.isabs(a) else a for a in args]
    exams = []
    for d in sorted(os.listdir(ROOT)):
        p = os.path.join(ROOT, d)
        if os.path.isfile(os.path.join(p, "User", "main.c")):
            exams.append(p)
    return exams


def check_uvproj(exam, c_files):
    """uvproj 里登记的 .c 必须和 Driver/User 里实际存在的一致。"""
    msgs = []
    projs = [f for f in os.listdir(os.path.join(exam, "User")) if f.endswith(".uvproj")]
    if len(projs) != 1:
        return [f"User/ 下应恰好有 1 个 .uvproj（现在 {len(projs)} 个）"]
    txt = open(os.path.join(exam, "User", projs[0]), encoding="utf-8", errors="ignore").read()
    listed = set(os.path.basename(p.replace("\\", "/")) for p in re.findall(r"<FilePath>([^<]+\.c)</FilePath>", txt))
    actual = set(os.path.basename(f) for f in c_files)
    if listed != actual:
        msgs.append(f"uvproj 文件列表与实际不一致: 工程里有 {sorted(listed)}，目录里有 {sorted(actual)}")
    return msgs


def run(cmd, cwd):
    p = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    return p.returncode, p.stdout


def check_exam(exam):
    name = os.path.relpath(exam, ROOT)
    errors, warnings = [], []
    srcs = []
    for sub in ("User", "Driver"):
        d = os.path.join(exam, sub)
        if os.path.isdir(d):
            for f in sorted(os.listdir(d)):
                if f.endswith((".c", ".h")):
                    srcs.append(os.path.join(d, f))
    c_files = [s for s in srcs if s.endswith(".c")]
    names = {os.path.basename(s).lower(): os.path.basename(s) for s in srcs}
    errors += check_uvproj(exam, c_files)

    for s in srcs:
        raw = open(s, "rb").read()
        try:
            raw.decode("utf-8")
        except UnicodeDecodeError:
            errors.append(f"{os.path.relpath(s, exam)} 不是 UTF-8 编码")

    for target in ("gcc", "sdcc"):
        tmp = tempfile.mkdtemp(prefix=f"chk_{target}_")
        try:
            for s in srcs:
                txt = open(s, encoding="utf-8", errors="replace").read()
                conv, probs = keil_to(txt, target, names)
                for p in probs:
                    msg = f"{os.path.relpath(s, exam)}: {p}"
                    if msg not in errors:
                        errors.append(msg)
                open(os.path.join(tmp, os.path.basename(s)), "w", encoding="utf-8").write(conv)
            for f in os.listdir(os.path.join(SHIM, target)):
                shutil.copy(os.path.join(SHIM, target, f), tmp)
            cs = [os.path.basename(c) for c in c_files]
            if target == "gcc":
                for c in cs:
                    rc, out = run(["gcc", "-std=gnu89", "-fsyntax-only", "-I.", "-Wall",
                                   "-Werror=declaration-after-statement",
                                   "-Werror=implicit-function-declaration", "-Werror=implicit-int",
                                   "-Werror=return-type", "-Wno-format", "-Wno-main",
                                   "-Wno-unused-function", "-Wno-pointer-sign",
                                   "-Wno-char-subscripts", "-Wno-parentheses", c], tmp)
                    for line in out.splitlines():
                        if "error" in line:
                            errors.append("[gcc] " + line)
                        elif "warning" in line:
                            warnings.append("[gcc] " + line)
            else:
                rels = []
                for c in cs + ["keil_stubs.c"]:
                    rc, out = run(["sdcc", "-mmcs51", "--model-small", "--std-sdcc99", "-I.",
                                   "--disable-warning", "85", "--disable-warning", "283",
                                   "--disable-warning", "158", "--disable-warning", "126",
                                   "--disable-warning", "110", "-c", c], tmp)
                    for line in out.splitlines():
                        if "error" in line.lower():
                            errors.append("[sdcc] " + line)
                        elif "warning" in line.lower() and c != "keil_stubs.c":
                            warnings.append("[sdcc] " + line)
                    rels.append(c[:-2] + ".rel")
                main_rel = "main.rel"
                if main_rel in rels:
                    rels.remove(main_rel)
                    rels.insert(0, main_rel)
                if not errors:
                    rc, out = run(["sdcc", "-mmcs51", "--model-small", "--iram-size", "256",
                                   "--xram-size", "1792", "--code-size", "61432", "-o", "out.ihx"] + rels, tmp)
                    for line in out.splitlines():
                        if line.strip():
                            (errors if ("error" in line.lower() or "overflow" in line.lower()) else warnings).append("[link] " + line)
                    mem = os.path.join(tmp, "out.mem")
                    if os.path.exists(mem):
                        txt = open(mem).read()
                        m = re.search(r"ROM/EPROM/FLASH\s+0x\w+\s+0x\w+\s+(\d+)", txt)
                        info = []
                        if m:
                            info.append(f"code {m.group(1)} B")
                        m = re.search(r"Stack starts at: 0x(\w+) \(sp set to 0x\w+\) with (\d+) bytes available", txt)
                        if m:
                            info.append(f"stack {m.group(2)} B 可用")
                            if int(m.group(2)) < 24:
                                errors.append(f"[link] 内部 RAM 栈空间只剩 {m.group(2)} 字节，变量太多，请把数组放 idata/xdata")
                        m = re.search(r"EXTERNAL RAM\s+0x\w+\s+0x\w+\s+(\d+)", txt)
                        if m:
                            info.append(f"xdata {m.group(1)} B")
                        warnings.insert(0, "[mem] " + ", ".join(info))
        finally:
            shutil.rmtree(tmp, ignore_errors=True)
    return name, errors, warnings


def main():
    exams = find_exams(sys.argv[1:])
    bad = 0
    for e in exams:
        name, errs, warns = check_exam(e)
        status = "PASS" if not errs else "FAIL"
        if errs:
            bad += 1
        print(f"[{status}] {name}")
        for w in warns:
            print("    " + w)
        for x in errs:
            print("    !! " + x)
    print(f"\n{len(exams) - bad}/{len(exams)} 通过")
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
