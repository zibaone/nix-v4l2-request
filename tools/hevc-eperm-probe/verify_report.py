#!/usr/bin/env python3
"""Vérification mécanique des 3 assertions du protocole docs/hevc-eperm-probe.md.

Entrées :
  --kodi-log       : journal Kodi (kodi.log) de la session EPERM
  --shim-log       : trace de eperm_ioctl_shim.c (HEVC_EPERM_SHIM_LOG)
  --queue-n        : rang injecté (défaut 10)
  --reopen-marker  : marqueur inséré dans kodi.log juste avant la réouverture
                     (défaut HEVC_EPERM_REOPEN)
  --fd-before      : nb de fds Kodi avant l'essai (ls /proc/$(pidof kodi)/fd | wc -l)
  --fd-after       : nb de fds Kodi après fermeture/réouverture
  --dmesg-after    : extrait dmesg après réouverture (0 avertissement vb2/cedrus)

La phase « reopen » du shim (HEVC_EPERM_SHIM_PHASE=reopen) est exclue de A2 :
les nouveaux MEDIA_REQUEST_IOC_QUEUE / AddFB2 y sont légitimes.

Sortie JSON + code de retour 0 si A1, A2 et A3 passent, 1 sinon.
"""

import argparse
import json
import re
import sys
from pathlib import Path

EPERM_KODI = re.compile(r"phase=request_queue.*Operation not permitted \(1\)")
ADDFB2_KODI = re.compile(r"AddFB2", re.IGNORECASE)
VB2_CEDRUS = re.compile(r"(vb2|cedrus).*(warn|error|fail)", re.IGNORECASE)


def read_lines(path):
    return path.read_text(errors="replace").splitlines() if path and path.exists() else []


def phase_of(line):
    for tok in line.split():
        if tok.startswith("phase="):
            return tok.split("=", 1)[1]
    return None


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--kodi-log", required=True, type=Path)
    p.add_argument("--shim-log", required=True, type=Path)
    p.add_argument("--queue-n", type=int, default=10)
    p.add_argument("--reopen-marker", default="HEVC_EPERM_REOPEN")
    p.add_argument("--fd-before", type=int)
    p.add_argument("--fd-after", type=int)
    p.add_argument("--dmesg-after", type=Path)
    a = p.parse_args()

    kodi = read_lines(a.kodi_log)
    shim = read_lines(a.shim_log)
    report = {"checks": {}, "errors": []}

    # A1 : une seule ligne phase=request_queue ... Operation not permitted (1)
    kodi_eperm = [i for i, l in enumerate(kodi) if EPERM_KODI.search(l)]
    shim_eperm = [i for i, l in enumerate(shim)
                  if "MEDIA_REQUEST_IOC_QUEUE" in l and "result=EPERM" in l]
    a1 = (len(kodi_eperm) == 1 and len(shim_eperm) == 1)
    if a1 and f"n={a.queue_n}" not in shim[shim_eperm[0]]:
        a1 = False
        report["errors"].append("A1: EPERM injecté à un autre rang que %d" % a.queue_n)
    if len(kodi_eperm) != 1:
        report["errors"].append("A1: %d ligne(s) kodi phase=request_queue EPERM (attendu 1)" % len(kodi_eperm))
    if len(shim_eperm) != 1:
        report["errors"].append("A1: %d ligne(s) shim result=EPERM (attendu 1)" % len(shim_eperm))
    report["checks"]["A1"] = "PASS" if a1 else "FAIL"
    report["A1"] = {"kodi_eperm_lines": len(kodi_eperm),
                    "shim_eperm_lines": len(shim_eperm),
                    "shim_eperm_line": shim[shim_eperm[0]] if shim_eperm else None}

    # A2 : aucun AddFB2 / QUEUE post-échec dans la phase de l'échec,
    #      avant le marqueur de réouverture.
    a2 = True
    phase = phase_of(shim[shim_eperm[0]]) if shim_eperm else None
    if shim_eperm:
        idx = shim_eperm[0]
        same_phase = [l for l in shim
                      if phase is None or phase_of(l) in (None, phase)]
        pos = same_phase.index(shim[idx])
        post_shim = same_phase[pos + 1:]
        addfb2_after = [l for l in post_shim if "DRM_IOCTL_MODE_ADDFB2" in l]
        queue_after = [l for l in post_shim if "MEDIA_REQUEST_IOC_QUEUE" in l]
        if addfb2_after:
            a2 = False
            report["errors"].append("A2: %d AddFB2 shim après EPERM (phase %s)" %
                                    (len(addfb2_after), phase))
        if queue_after:
            a2 = False
            report["errors"].append("A2: %d MEDIA_REQUEST_IOC_QUEUE après EPERM (phase %s)" %
                                    (len(queue_after), phase))
    else:
        addfb2_after, queue_after = [], []
        a2 = False

    reopen_idx = next((i for i, l in enumerate(kodi) if a.reopen_marker in l), len(kodi))
    kodi_before_reopen = kodi[:reopen_idx]
    kodi_after = kodi_before_reopen[kodi_eperm[0] + 1:] if kodi_eperm else []
    addfb2_kodi = [l for l in kodi_after if ADDFB2_KODI.search(l)]
    hw_fail = [l for l in kodi_before_reopen
               if "hardware accelerator failed to decode picture" in l]
    if addfb2_kodi:
        a2 = False
        report["errors"].append("A2: %d AddFB2 kodi après EPERM" % len(addfb2_kodi))
    if len(hw_fail) != 1:
        a2 = False
        report["errors"].append("A2: %d ligne(s) 'hardware accelerator failed' (attendu 1)" % len(hw_fail))
    report["checks"]["A2"] = "PASS" if a2 else "FAIL"
    report["A2"] = {"phase": phase,
                    "shim_addfb2_after": len(addfb2_after),
                    "shim_queue_after": len(queue_after),
                    "kodi_addfb2_after": len(addfb2_kodi),
                    "kodi_hw_fail_lines": len(hw_fail)}

    # A3 : reprise après fermeture/réouverture, fd revenu à l'initial,
    #      0 nouvel avertissement vb2/cedrus.
    a3 = True
    if a.fd_before is not None and a.fd_after is not None:
        if a.fd_after != a.fd_before:
            a3 = False
            report["errors"].append("A3: fd Kodi %d -> %d (attendu %d)" %
                                    (a.fd_before, a.fd_after, a.fd_before))
    else:
        report["errors"].append("A3: --fd-before/--fd-after non fournis")
        a3 = False
    dmesg_hits = [l for l in read_lines(a.dmesg_after) if VB2_CEDRUS.search(l)]
    if dmesg_hits:
        a3 = False
        report["errors"].append("A3: %d avertissement(s) vb2/cedrus" % len(dmesg_hits))
    if a.dmesg_after is None:
        report["errors"].append("A3: --dmesg-after non fourni")
        a3 = False
    report["checks"]["A3"] = "PASS" if a3 else "FAIL"
    report["A3"] = {"fd_before": a.fd_before, "fd_after": a.fd_after,
                    "vb2_cedrus_warnings": len(dmesg_hits)}

    report["verdict"] = "PASS" if all(v == "PASS" for v in report["checks"].values()) else "FAIL"
    print(json.dumps(report, indent=2, ensure_ascii=False))
    return 0 if report["verdict"] == "PASS" else 1


if __name__ == "__main__":
    sys.exit(main())
