#!/usr/bin/env python3
"""Tests synthétiques de la machine d'état d'erreurs de v4l2_request_queue_decode().

Extrait littéralement les fonctions concernées de libavcodec/v4l2_request.c
(donc du code patché réellement compilé), remplace ioctl/select/close par des
mocks et injecte chaque transition (échecs QBUF, REQUEST_QUEUE, DQBUF, REINIT,
timeout, EINTR, V4L2_BUF_FLAG_ERROR, fermeture). Le template C fournit les
types FFmpeg/DRM minimaux et les assertions T0 à T27.
"""

import argparse
import subprocess
import sys
import tempfile
from pathlib import Path


def slice_between(text, start_marker, end_marker):
    start = text.index(start_marker)
    end = text.index(end_marker, start)
    return text[start:end]


def extract(source):
    parts = [
        slice_between(source, "static int v4l2_request_controls(",
                      "static int v4l2_request_set_controls("),
        slice_between(source, "static int v4l2_request_set_controls(",
                      "int ff_v4l2_request_set_controls("),
        slice_between(source, "static int v4l2_request_queue_buffer(",
                      "static int v4l2_request_dequeue_buffer("),
        slice_between(source, "static int v4l2_request_dequeue_buffer(",
                      "static int v4l2_request_stop_streaming("),
        slice_between(source, "static int v4l2_request_stop_streaming(",
                      "static const struct {"),
        slice_between(source, "static const struct {",
                      "static int v4l2_request_set_drm_descriptor("),
        slice_between(source, "static int v4l2_request_set_drm_descriptor(",
                      "static int v4l2_request_queue_decode("),
        slice_between(source, "static int v4l2_request_queue_decode(",
                      "int ff_v4l2_request_decode_slice("),
        slice_between(source, "#define V4L2_REQUEST_MAX_RECOVER",
                      "int ff_v4l2_request_uninit("),
        slice_between(source, "int ff_v4l2_request_uninit(",
                      "static int v4l2_request_buffer_alloc("),
        slice_between(source, "static int v4l2_request_init_context(",
                      "static int v4l2_request_probe_media_device("),
    ]
    return "\n".join(parts)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--source", required=True, type=Path,
                        help="chemin de libavcodec/v4l2_request.c patché")
    parser.add_argument("--cc", default="cc", help="compilateur C")
    parser.add_argument("--linux-headers", required=True,
                        help="répertoire include des en-têtes Linux")
    parser.add_argument("--template", type=Path,
                        help="template C (par défaut à côté du script)")
    args = parser.parse_args()

    template_path = args.template or Path(__file__).with_name(
        "test-v4l2-request-errors-template.c")
    template = template_path.read_text()
    code = template.replace("/*__EXTRACTED__*/", extract(args.source.read_text()))

    with tempfile.TemporaryDirectory() as tmp:
        cfile = Path(tmp) / "test-v4l2-request-errors.c"
        exe = Path(tmp) / "test-v4l2-request-errors"
        cfile.write_text(code)
        subprocess.run([
            args.cc, "-O2", "-g", "-Wall", "-Wextra", "-Wno-sign-compare",
            f"-I{args.linux_headers}", str(cfile), "-o", str(exe),
        ], check=True)
        subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    sys.exit(main())
