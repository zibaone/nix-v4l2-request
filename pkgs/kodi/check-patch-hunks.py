#!/usr/bin/env python3
"""Vérifie la cohérence des en-têtes `@@` des patches Kodi.

Un hunk unified diff compte les lignes de contexte (` `), supprimées (`-`) et
ajoutées (`+`) jusqu'au prochain en-tête : `@@ `, `diff --git `, `--- ` ou
`+++ `. Oublier `--- `/`+++ ` dans cette condition ajoute à tort 1 ligne
supprimée et 1 ligne ajoutée au dernier hunk de chaque fichier : c'est ce qui
avait fait signaler sept « off-by-1 » sur 0018–0020 alors que les en-têtes
étaient déjà exacts et que `git apply --check` / `patch --fuzz=0` réussissaient.
"""

import glob
import os
import re
import sys

HUNK = re.compile(r"^@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@")
STOP = ("@@ ", "diff --git ", "--- ", "+++ ")


def check(path: str) -> list[str]:
    errors: list[str] = []
    with open(path, encoding="utf-8") as fh:
        lines = fh.read().splitlines()
    starts = [i for i, line in enumerate(lines) if HUNK.match(line)]
    for idx, start in enumerate(starts):
        end = starts[idx + 1] if idx + 1 < len(starts) else len(lines)
        m = HUNK.match(lines[start])
        old_h, new_h = int(m.group(2) or 1), int(m.group(4) or 1)
        old = new = 0
        for line in lines[start + 1 : end]:
            if line.startswith(STOP):
                break
            if line.startswith(" "):
                old += 1
                new += 1
            elif line.startswith("-"):
                old += 1
            elif line.startswith("+"):
                new += 1
            elif line.startswith("\\"):
                continue  # "\ No newline at end of file"
        if (old, new) != (old_h, new_h):
            errors.append(
                f"{path}:{start + 1}: header={old_h}/{new_h}, actual={old}/{new}"
            )
    return errors


def main() -> int:
    directory = sys.argv[1] if len(sys.argv) > 1 else os.path.join(
        os.path.dirname(__file__), "patches"
    )
    patches = sorted(glob.glob(os.path.join(directory, "*.patch")))
    if not patches:
        print(f"aucun patch trouvé dans {directory}", file=sys.stderr)
        return 1
    errors = [e for p in patches for e in check(p)]
    if errors:
        for e in errors:
            print(e, file=sys.stderr)
        return 1
    print(f"{len(patches)} patches : tous les en-têtes @@ sont cohérents")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
