#!/usr/bin/env python3
"""
根据 <答卷目录>/Driver/*.c 生成 <答卷目录>/User/208241317.uvproj（Keil 工程）。
Driver 里只放本题用到的驱动，工程就只包含这些文件（避免未调用函数占用 DATA 区）。

用法：python3 _tools/make_uvproj.py <答卷目录> [<答卷目录> ...]
"""
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TPL = open(os.path.join(ROOT, "_tools", "uvproj_template.xml"), encoding="utf-8").read()
PROJ_NAME = "208241317"


def file_entry(name, ftype, path):
    return ("            <File>\n"
            f"              <FileName>{name}</FileName>\n"
            f"              <FileType>{ftype}</FileType>\n"
            f"              <FilePath>{path}</FilePath>\n"
            "            </File>\n")


def make(exam):
    user = os.path.join(exam, "User")
    drv = os.path.join(exam, "Driver")
    user_c = sorted(f for f in os.listdir(user) if f.endswith(".c"))
    drv_c = sorted(f for f in os.listdir(drv) if f.endswith(".c")) if os.path.isdir(drv) else []
    groups = "      <Groups>\n        <Group>\n          <GroupName>User</GroupName>\n          <Files>\n"
    groups += file_entry("STARTUP.A51", 2, ".\\STARTUP.A51")
    for f in user_c:
        groups += file_entry(f, 1, ".\\" + f)
    groups += "          </Files>\n        </Group>\n"
    groups += "        <Group>\n          <GroupName>Driver</GroupName>\n          <Files>\n"
    for f in drv_c:
        groups += file_entry(f, 1, "..\\Driver\\" + f)
    groups += "          </Files>\n        </Group>\n      </Groups>"
    for old in os.listdir(user):
        if old.endswith(".uvproj"):
            os.remove(os.path.join(user, old))
    out = os.path.join(user, PROJ_NAME + ".uvproj")
    with open(out, "w", encoding="utf-8", newline="\n") as fp:
        fp.write(TPL.replace("{{GROUPS}}", groups))
    print("生成", os.path.relpath(out, ROOT), "驱动:", ", ".join(drv_c))


if __name__ == "__main__":
    for a in sys.argv[1:]:
        make(os.path.abspath(a))
