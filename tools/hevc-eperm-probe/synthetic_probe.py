#!/usr/bin/env python3
"""Exécution synthétique locale (x86, sans matériel V4L2/DRM) du protocole
HEVC EPERM 6.1.6 vs 9.0.2.

Le code réel de v4l2_request_queue_decode() (et des helpers associés) est
extrait de chaque v4l2_request.c patché, compilé avec des stubs FFmpeg/DRM
minimaux, et exécuté avec le VRAI shim LD_PRELOAD eperm_ioctl_shim.c qui
injecte EPERM au N-ième MEDIA_REQUEST_IOC_QUEUE. Seule la transition d'état
HEVC (output_fifo vs ff_hevc_unref_frame) est modélisée d'après hevcdec.c.

Ce n'est PAS une validation matérielle : aucune image HEVC réelle n'est
décodée, aucun driver cedrus/vb2 ni Kodi n'est exercé. L'A/B sur le banc .23
reste à faire par l'utilisateur selon docs/hevc-eperm-probe.md.
"""

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def slice_between(text, start_marker, end_marker):
    start = text.index(start_marker)
    end = text.index(end_marker, start)
    return text[start:end]


def extract(source):
    """Même extraction que pkgs/ffmpeg-v4l2request/tests/test-v4l2-request-errors.py."""
    parts = [
        slice_between(source, "int ff_v4l2_request_reset_frame(",
                      "int ff_v4l2_request_append_output_buffer("),
        slice_between(source, "static int v4l2_request_controls(",
                      "static int v4l2_request_set_controls("),
        slice_between(source, "static int v4l2_request_set_controls(",
                      "int ff_v4l2_request_set_controls("),
        slice_between(source, "static int v4l2_request_queue_buffer(",
                      "static int v4l2_request_dequeue_buffer("),
        slice_between(source, "static int v4l2_request_dequeue_buffer(",
                      "static int v4l2_request_stop_streaming("),
        slice_between(source, "static int v4l2_request_stop_streaming(",
                      "static const struct v4l2_request_capture_pixelformat v4l2_request_capture_pixelformats[] = {"),
        slice_between(source, "static int v4l2_request_set_drm_descriptor(",
                      "static void v4l2_request_set_afbc_frame_geometry("),
        slice_between(source, "static int v4l2_request_queue_decode(",
                      "int ff_v4l2_request_decode_slice("),
        slice_between(source, "int ff_v4l2_request_uninit(",
                      "static int v4l2_request_buffer_alloc("),
        slice_between(source, "static int v4l2_request_init_context(",
                      "static int v4l2_request_probe_media_device("),
    ]
    return "\n".join(parts)


def build_shim(cc, src_dir, workdir):
    shim_src = src_dir / "eperm_ioctl_shim.c"
    shim_so = workdir / "libhevc_eperm_shim.so"
    subprocess.run([cc, "-O2", "-Wall", "-Wextra", "-shared", "-fPIC",
                    str(shim_src), "-ldl", "-o", str(shim_so)], check=True)
    return shim_so


def phase_of(line):
    for tok in line.split():
        if tok.startswith("phase="):
            return tok.split("=", 1)[1]
    return None


def check_shim_log(log_path, queue_n):
    lines = log_path.read_text().splitlines()
    eperm = [(i, l) for i, l in enumerate(lines)
             if "MEDIA_REQUEST_IOC_QUEUE" in l and "result=EPERM" in l]
    assert len(eperm) == 1, f"A1 shim: {len(eperm)} EPERM (attendu 1)"
    _, eperm_line = eperm[0]
    phase = phase_of(eperm_line)
    # A2 ne porte que sur la phase de l'échec (les QUEUE de la phase « reopen »
    # sont légitimes après fermeture/réouverture).
    same_phase = [l for l in lines
                  if phase is None or phase_of(l) in (None, phase)]
    idx = same_phase.index(eperm_line)
    eperm_fd = int(eperm_line.split("fd=")[1].split()[0])
    assert f"n={queue_n}" in eperm_line, f"A1 shim: mauvais rang: {eperm_line}"
    addfb2_after = [l for l in same_phase[idx + 1:] if "DRM_IOCTL_MODE_ADDFB2" in l]
    assert not addfb2_after, f"A2 shim: {len(addfb2_after)} AddFB2 après EPERM"
    addfb2_before = [l for l in same_phase[:idx] if "DRM_IOCTL_MODE_ADDFB2" in l]
    assert len(addfb2_before) == 1, "contrôle positif AddFB2 manquant avant EPERM"
    return {"shim_eperm_lines": len(eperm), "shim_eperm_fd": eperm_fd,
            "shim_phase": phase,
            "shim_addfb2_before": len(addfb2_before),
            "shim_addfb2_after": len(addfb2_after)}


def run_variant(name, tag, source, args, workdir, shim_so):
    code = args.template.read_text().replace("/*__EXTRACTED__*/",
                                             extract(source.read_text()))
    cfile = workdir / f"probe-{tag}.c"
    exe = workdir / f"probe-{tag}"
    cfile.write_text(code)
    subprocess.run([args.cc, "-O2", "-g", "-Wall", "-Wextra",
                    "-Wno-sign-compare", "-Wno-unused-function",
                    "-Wno-unused-parameter", "-Wno-format-overflow",
                    f"-I{args.linux_headers}", str(cfile), "-o", str(exe),
                    "-ldl"], check=True)
    log = workdir / f"shim-{tag}.log"
    if log.exists():
        log.unlink()
    env = os.environ.copy()
    env.update({
        "LD_PRELOAD": str(shim_so),
        "HEVC_EPERM_SHIM_QUEUE_N": str(args.queue_n),
        "HEVC_EPERM_SHIM_SYNTHETIC": "1",
        "HEVC_EPERM_SHIM_PHASE": "run1",
        "HEVC_EPERM_SHIM_LOG": str(log),
    })
    proc = subprocess.run([str(exe), tag, str(args.frames), str(args.queue_n)],
                          env=env, capture_output=True, text=True, check=False)
    metrics = {}
    for token in proc.stdout.split():
        if "=" in token:
            k, v = token.split("=", 1)
            metrics[k] = v
    if proc.returncode != 0:
        print(proc.stdout)
        print(proc.stderr, file=sys.stderr)
        raise SystemExit(f"{name}: échec du harnais synthétique (rc={proc.returncode})")
    shim = check_shim_log(log, args.queue_n)
    return {"variant": name, "source": str(source), "metrics": metrics,
            "shim": shim, "shim_log": str(log), "stderr": proc.stderr.strip()}


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--source-616", required=True, type=Path)
    p.add_argument("--source-902", required=True, type=Path)
    p.add_argument("--linux-headers", required=True)
    p.add_argument("--cc", default="cc")
    p.add_argument("--template", type=Path,
                   default=Path(__file__).with_name("hevc-eperm-probe-template.c"))
    p.add_argument("--queue-n", type=int, default=10)
    p.add_argument("--frames", type=int, default=60)
    p.add_argument("--out-dir", type=Path, help="conserver les logs et binaires")
    args = p.parse_args()

    src_dir = Path(__file__).parent
    if args.out_dir:
        workdir = args.out_dir
        workdir.mkdir(parents=True, exist_ok=True)
        tmp = None
    else:
        tmp = tempfile.TemporaryDirectory()
        workdir = Path(tmp.name)

    try:
        shim_so = build_shim(args.cc, src_dir, workdir)
        r616 = run_variant("6.1.6", "616", args.source_616, args, workdir, shim_so)
        r902 = run_variant("9.0.2", "902", args.source_902, args, workdir, shim_so)
        report = {
            "mode": "synthetique-x86-sans-materiel",
            "queue_n": args.queue_n,
            "frames": args.frames,
            "shim": str(shim_so),
            "6.1.6": r616,
            "9.0.2": r902,
            "ab_difference": {
                "616_stale_frames": int(r616["metrics"]["STALE_FRAMES"]),
                "902_stale_frames": int(r902["metrics"]["STALE_FRAMES"]),
                "902_stale_nb_layers_0": int(r902["metrics"]["STALE_ZERO_LAYERS"]),
            },
            "verdict": "PASS (synthétique ; aucune validation matérielle)",
        }
        print(json.dumps(report, indent=2, ensure_ascii=False))
    finally:
        if tmp:
            tmp.cleanup()


if __name__ == "__main__":
    sys.exit(main())
