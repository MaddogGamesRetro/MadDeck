#!/usr/bin/env python3
"""compare.py EXPECTED [--stack-budget N --heap-budget N] -- COMMAND...
Run cartcheck and compare its report
with the expected (golden) one, ignoring only the platform name and the
bare-metal resource lines. Arguments '@FILE' expand to FILE's lines.
On the Cortex-M0+ build (the RP2040 reference) cartcheck also reports the
native stack and wasm3 heap the cart needs; those must fit the budgets.

Set MADDECK_UPDATE_CONFORMANCE=1 to (re)write EXPECTED from this run - only
do that when a cart or the ABI changed on purpose, never to make a platform
"pass".
"""
import os
import re
import subprocess
import sys


def expand(args):
    out = []
    for a in args:
        if a.startswith("@") and os.path.isfile(a[1:]):
            with open(a[1:]) as f:
                out += [line.rstrip("\n") for line in f if line.strip()]
        elif a:
            out.append(a)
    return out


def normalise(text):
    lines = []
    for line in text.replace("\r\n", "\n").splitlines():
        if line.startswith(("native stack used:", "wasm3 heap:")):
            continue
        line = re.sub(r"^cartcheck \S+:", "cartcheck:", line)
        lines.append(line)
    return "\n".join(lines).strip() + "\n"


def main():
    args = sys.argv[1:]
    if "--" not in args or not args:
        sys.exit(__doc__)
    sep = args.index("--")
    opts, cmd = args[:sep], expand(args[sep + 1:])
    expected_path = opts.pop(0)
    budgets = {}
    while opts:
        key, val = opts.pop(0), int(opts.pop(0))
        budgets[key] = val
    run = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True, timeout=900)
    sys.stdout.write(run.stdout)
    sys.stderr.write(run.stderr)
    got = normalise(run.stdout)

    over = []
    m = re.search(r"^native stack used: (\d+)", run.stdout, re.M)
    if m and "--stack-budget" in budgets and int(m.group(1)) > budgets["--stack-budget"]:
        over.append(f"native stack {m.group(1)} > budget {budgets['--stack-budget']} bytes")
    m = re.search(r"^wasm3 heap: (\d+)", run.stdout, re.M)
    if m and "--heap-budget" in budgets and int(m.group(1)) > budgets["--heap-budget"]:
        over.append(f"wasm3 heap {m.group(1)} > budget {budgets['--heap-budget']} bytes")
    if over:
        print("\nDOES NOT FIT THE RP2040: " + "; ".join(over))
        print("(split big functions with __attribute__((noinline)), see docs/cart_format.md)")
        return 1
    if os.environ.get("MADDECK_UPDATE_CONFORMANCE") == "1":
        with open(expected_path, "w") as f:
            f.write(got)
        print(f"updated {expected_path}")
        return 0
    try:
        with open(expected_path) as f:
            want = f.read()
    except FileNotFoundError:
        sys.exit(f"missing {expected_path} (run once with MADDECK_UPDATE_CONFORMANCE=1)")
    if got != want:
        print("\nCONFORMANCE MISMATCH - this platform runs the cart differently.")
        print("--- expected ---\n" + want + "--- got ---\n" + got)
        return 1
    print("conformance OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
