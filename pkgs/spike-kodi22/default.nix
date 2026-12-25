# Spike Kodi 22.0rc2-Piers — amorce de port (NON VALIDÉ, NON PROMU).
#
# Contenu volontairement minimal et vérifié par `patch -p1 --dry-run --fuzz=0`
# sur l'arbre amont `xbmc-22.0rc2-Piers` (d686683a55d5, sha256 ci-dessous) :
# seuls les 7 patchs qui s'appliquent sans conflit sont repris ici.
#
# Les autres correctifs H618 (0003 garde de fence, 0004 délai renderer,
# 0005 fence DMA-BUF, 0007 crop AFBC, 0008 CRTC actif, 0011 fence de flip,
# 0012 fence GUI, 0014/0015 journaux, 0001 devenu inutile, 0006 majoritairement
# amont) sont documentés dans docs/kodi22-ffmpeg9-port-plan.md et ne sont PAS
# forcés : ils exigent une réécriture sur l'API Kodi 22.
#
# Ce paquet n'a PAS fait l'objet d'un build complet ni d'une validation
# matérielle 4K30 .28. Voir le plan pour la séquence et les gates à prévoir.
{
  lib,
  fetchzip,
  kodi-gbm,
  ffmpeg,
}:
let
  # fetchzip (et non fetchurl) : nixpkgs `unwrapped.nix` construit son outil
  # JsonSchemaBuilder avec `sourceRoot = "${src.name}/tools/depends/native/..."`
  # et `src.name == "source"`, donc `src` doit etre une archive deja decompressee.
  src = fetchzip {
    url = "https://github.com/xbmc/xbmc/archive/refs/tags/22.0rc2-Piers.tar.gz";
    hash = "sha256-Y5oJ7QMp6n2y4IxtTxgWO1Zgmcd+1B+4mNtRPODPwkk=";
  };
in
((kodi-gbm.override { inherit ffmpeg; }).overrideAttrs (old: {
  version = "22.0rc2-Piers";
  inherit src;
  # Source 22 : aucune des patches 21.3 de nixpkgs ne doit être conservée.
  patches = [
    ./patches/0002-linux-default-useprimedecoder.patch
    ./patches/0009-drmprime-preferer-plan-natif.patch
    ./patches/0010-drmprime-10bits-large-vers-gles.patch
    ./patches/0013-drmprime-afbc-mode-par-flux.patch
    ./patches/0015-drmprime-ne-pas-epingle-le-buffer.patch
    ./patches/0016-pool-rendu-12.patch
    ./patches/0017-drmprime-adddata-no-loop.patch
  ];

  postPatch = (old.postPatch or "") + ''
    # 0002 : defaut de videoplayer.useprimedecoder (les 7 patchs sont verifies
    # applicables sur 22.0rc2-Piers, mais une mauvaise application resterait
    # silencieuse pour les patches de donnees).
    grep -A5 'id="videoplayer.useprimedecoder"' system/settings/linux.xml \
      | grep -q '<default>true</default>' \
      || { echo "0002 : videoplayer.useprimedecoder n'est pas à true" >&2; exit 1; }

    # 0009 : plan natif enregistre avant l'import EGL et defaut DIRECT (0).
    sed -n '/id="videoplayer.useprimerenderer"/,/^[[:space:]]*<\/setting>/p' system/settings/linux.xml \
      | grep -q '<default>0</default>' \
      || { echo "0009 : le defaut n'est pas DIRECT (0)" >&2; exit 1; }
    awk '/CRendererDRMPRIME::Register\(\)/ { n = NR } /CRendererDRMPRIMEGLES::Register\(\)/ { g = NR } END { exit !(n && g && n < g) }' \
      xbmc/windowing/gbm/WinSystemGbmGLESContext.cpp \
      || { echo "0009 : le plan natif n'est pas enregistre en premier" >&2; exit 1; }

    # 0010 : 10 bits lineaire large renvoye au GLES (AFBC exclu).
    grep -q 'modifier == DRM_FORMAT_MOD_LINEAR &&' \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
      && grep -q 'buf->GetWidth() > 2560' \
           xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
      || { echo "0010 : le 10 bits lineaire large n'est pas renvoye au GLES" >&2; exit 1; }

    # 0013 : transport du mode CRTC vers le hwdevice DRM (inerte sans FFmpeg 0005).
    grep -q 'afbc_mode' xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
      || { echo "0013 : afbc_mode absent de DVDVideoCodecDRMPRIME.cpp" >&2; exit 1; }

    # 0015 : NeedBuffer() ne doit pas epinger le buffer affiche.
    awk '/CRendererDRMPRIME::NeedBuffer/ { in_fn = 1 } in_fn && /return false;/ { found = 1 } in_fn && /^}/ { exit found ? 1 : 0 } END { exit found ? 1 : 0 }' \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
      || { echo "0015 : NeedBuffer() epingle encore le buffer" >&2; exit 1; }

    # 0017 : seul AVERROR(EAGAIN) doit laisser AddData() renvoyer false.
    grep -q 'if (m_sendPacketErrors++ == 0)' \
      xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
      || { echo "0017 : le garde-fou AddData est absent" >&2; exit 1; }

    # 0016 : pool de rendu a 12 buffers.
    grep -q '#define NUM_BUFFERS 12' xbmc/cores/VideoPlayer/VideoRenderers/BaseRenderer.h \
      || { echo "0016 : NUM_BUFFERS n'est pas a 12" >&2; exit 1; }
  '';

  # Elagage identique a pkgs/kodi/default.nix.
  buildInputs = builtins.filter (
    p:
    let
      n = lib.getName p;
    in
    n != "bluez" && n != "libplist" && n != "lirc"
  ) old.buildInputs;
}))
