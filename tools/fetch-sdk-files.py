#!/usr/bin/env python3
"""Build sdk-derived/ from YOUR OWN copy of the Renesas DA145xx SDK 6.0.22.1401.

Renesas SDK files cannot be redistributed, so this repo carries none of them. This script
copies the three SDK template headers the build needs and applies this project's settings
(overlay/*.overlay.h and the edits below). It also checks that the SDK is the expected one.

usage: tools/fetch-sdk-files.py /path/to/DA145xx_SDK/6.0.22.1401
"""
import os, re, shutil, sys

if len(sys.argv) != 2:
    sys.exit(__doc__)
sdk = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
cfg_src = os.path.join(sdk, "projects/target_apps/ble_examples/ble_app_barebone/src/config")
out = os.path.join(root, "sdk-derived")
if not os.path.isdir(cfg_src):
    sys.exit("not the expected SDK layout (missing %s)" % cfg_src)
os.makedirs(out, exist_ok=True)

def rd(p):
    with open(p, "rb") as f:
        return f.read().decode("utf-8").replace("\r\n", "\n")

def wr(name, text):
    with open(os.path.join(out, name), "w", newline="\n") as f:
        f.write(text)

# 1. The 535 configs the SDK's da1458x_config_*.h includes, copied unchanged.
for n in ("da1458x_config_basic.h", "da1458x_config_advanced.h",
          "da14535_config_basic.h", "da14535_config_advanced.h",
          "da14531_config_basic.h", "da14531_config_advanced.h",
          "da14585_config_basic.h", "da14585_config_advanced.h"):
    wr(n, rd(os.path.join(cfg_src, n)))

# 2. Append our overlay to the two umbrella headers (before the closing #endif).
for n in ("da1458x_config_basic.h", "da1458x_config_advanced.h"):
    body = rd(os.path.join(out, n)).rstrip()
    ov = rd(os.path.join(root, "overlay", n.replace(".h", ".overlay.h")))
    m = list(re.finditer(r"^#endif[^\n]*$", body, re.M))
    if not m:
        sys.exit("no closing #endif in " + n)
    k = m[-1].start()
    wr(n, body[:k] + "/* ---- overlay ---- */\n" + ov + "\n" + body[k:] + "\n")

# 3. user_config.h: exact-line edits; each must match exactly once or we stop.
uc = rd(os.path.join(cfg_src, "user_config.h"))
edits = [
    ("static const sleep_state_t app_default_sleep_mode = ARCH_SLEEP_OFF;",
     "static const sleep_state_t app_default_sleep_mode = ARCH_EXT_SLEEP_ON;"),
    (".intv_min = MS_TO_BLESLOTS(687.5),", ".intv_min = MS_TO_BLESLOTS(100),"),
    (".intv_max = MS_TO_BLESLOTS(687.5),", ".intv_max = MS_TO_BLESLOTS(100),"),
    (".max_txoctets = 251,", ".max_txoctets = 0,"),
    (".max_txtime = 2120,", ".max_txtime = 0,"),
    (".intv_min = MS_TO_DOUBLESLOTS(10),", ".intv_min = MS_TO_DOUBLESLOTS(100),"),
    (".intv_max = MS_TO_DOUBLESLOTS(20),", ".intv_max = MS_TO_DOUBLESLOTS(200),"),
    (".adv_scenario = DEF_ADV_FOREVER,", ".adv_scenario = DEF_ADV_WITH_TIMEOUT,"),
    (".advertise_period = MS_TO_TIMERUNITS(180000),", ".advertise_period = MS_TO_TIMERUNITS(3000),"),
    ('#define USER_DEVICE_NAME        "DLG-BRBN"', '#define USER_DEVICE_NAME        "Pebble Index CFW"'),
]
for old, new in edits:
    if uc.count(old) != 1:
        sys.exit("SDK user_config.h differs from 6.0.22.1401: %r matched %d times" % (old, uc.count(old)))
    uc = uc.replace(old, new)
uc, n = re.subn(r'#define USER_ADVERTISE_DATA\s+"\\x03"\\\n[^\n]*\\\n[^\n]*\n', '#define USER_ADVERTISE_DATA ""\n', uc)
if n != 1:
    sys.exit("could not blank USER_ADVERTISE_DATA")
wr("user_config.h", uc)
# 4. Linker script: the SDK's only pulls in the DA14531 ROM symbol table. The ring is a
# DA14535, whose ROM symbols live at other addresses, so pick by chip.
ld_src = os.path.join(sdk, "sdk/common_project_files/ldscripts/ldscript_DA14531.lds.S")
ld = rd(ld_src)
old = "INCLUDE da14531_symbols.lds"
if ld.count(old) != 1:
    sys.exit("ldscript: expected exactly one %r" % old)
ld = ld.replace(old, "#if defined(__DA14535__)\nINCLUDE da14535_symbols.lds\n#else\nINCLUDE da14531_symbols.lds\n#endif")
wr("ldscript_DA14531.lds.S", ld)
print("sdk-derived/ written from", sdk)
