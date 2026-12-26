CC ?= cc
# Certains environnements exportent un CC absent (clang) : repli sur cc.
CC := $(shell command -v $(CC) >/dev/null 2>&1 && echo $(CC) || echo cc)
# En-têtes Linux (linux/media.h, linux/videodev2.h) : surchargeable.
HEADERS ?= $(shell ls -d /usr/include 2>/dev/null || ls -d /nix/store/*-linux-headers-*/include 2>/dev/null | head -1)
# Arbres FFmpeg 6.1.6 et 9.0.2 patchés, avec v4l2_request.c non dupliqué.
SRC_616 ?= ../ffmpeg-fuzz0-validate/libavcodec/v4l2_request.c
SRC_902 ?= ../ff9-rebase-us/libavcodec/v4l2_request.c

.PHONY: all shim synthetic clean

all: shim

shim: eperm_ioctl_shim.c
	$(CC) -O2 -Wall -Wextra -shared -fPIC $< -ldl -o libhevc_eperm_shim.so

# Exécution synthétique x86 sans matériel : nécessite les deux arbres FFmpeg patchés.
synthetic: shim
	python3 synthetic_probe.py \
	  --source-616 "$(SRC_616)" --source-902 "$(SRC_902)" \
	  --linux-headers "$(HEADERS)"

clean:
	rm -f libhevc_eperm_shim.so
