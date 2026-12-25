# ffmpeg-v4l2request — FFmpeg 6.1 + hwaccel stateless V4L2 Request API.
#
# Pourquoi ce paquet : nixpkgs n'expose que `withV4l2` (libv4l2) et
# `withV4l2M2m` (`--enable-v4l2-m2m`, API *stateful*). Le décodeur stateless du
# H616/H618 (driver `cedrus`) et des SoC Rockchip passe par la Request API, dont
# le support n'existe qu'en aval — d'où le jeu LibreELEC `v4l2-request`
# vendorisé ici (voir l'en-tête du patch pour la provenance et les adaptations
# 6.0 → 6.1).
#
# Le paquet dérive de `ffmpeg_6` (6.1.6) et non d'FFmpeg 7 : Kodi 21.3 lie la
# soname libavcodec 60. Le jeu fournit les hwaccels sous le contrat
# HW_CONFIG_HWACCEL(1,0,0, DRM_PRIME, DRM) — pix_fmt AV_PIX_FMT_DRM_PRIME,
# méthode HW_DEVICE_CTX, device_type DRM — exactement ce que
# FindHWConfig() de Kodi 21.3 accepte.
#
# Consommation (profil kodi-standalone) :
#   ffmpeg_6 = pkgs.callPackage ../../pkgs/ffmpeg-v4l2request { };
#   (l'élagage x264/x265/vpx/aom reste appliqué sur le paquet retourné)
#
# Gates :
#   nix build .#ffmpeg-v4l2request
#   nix build .#checks.x86_64-linux.ffmpeg-v4l2request   (test C du contrat)
#   ffmpeg -buildconf | grep -- --enable-v4l2-request
{
  lib,
  stdenv,
  ffmpeg_6,
  pkg-config,
  runCommandLocal,
  udev,
  libdrm,
  linuxHeaders,
  python3,
}:

let
  # `--enable-v4l2-request` n'est pas dans le configure amont : il vient du
  # patch. `--enable-libudev` est requis par la RCU (deps
  # `v4l2_request_deps="… libdrm libudev"`) et n'est pas câblé par generic.nix.
  patched = ffmpeg_6.overrideAttrs (old: {
    patches = (old.patches or [ ]) ++ [
      ./patches/0001-v4l2-request-ffmpeg-6.1.6.patch
      # 0002 : capture multi-plan (NV12M). Requis par meson-amvdec (Amlogic
      # GXL/GXM), qui n'expose que NV12M en capture ; 0001 ne négocie que des
      # formats mono-plan et échoue donc à `select capture format failed`.
      # Additif : les formats mono-plan (NV12, sunxi tiled, P010, AFBC) sont
      # inchangés.
      ./patches/0002-v4l2-request-nv12m-capture.patch
      # 0003 : sonde VP9. `v4l2_request_vp9_init()` appelle `fill_frame()` alors
      # qu'aucun en-tête n'a encore été analysé : le descripteur envoyé au probe
      # a `bit_depth` nul, pas de drapeau de sous-échantillonnage et des
      # dimensions à -1. Le `try_ctrl` du driver `meson-amvdec` le rejette par
      # EINVAL, et ffmpeg conclut « No V4L2 media device found for VP9F » alors
      # que le matériel est capable. On sonde avec un descripteur de référence
      # valide (profil 0, 8 bits, 4:2:0) ; les contrôles par image portent les
      # paramètres réels.
      ./patches/0003-v4l2-request-vp9-probe-descriptor.patch
      # 0004 : capacité de tranches HEVC. `meson-amvdec` annonce
      # AMVDEC_HEVC_MAX_SLICES = 800 pour SLICE_PARAMS, alors que cette série
      # code en dur MAX_SLICES 600 et refuse l'initialisation (« unsupported
      # max slices, 800 ») avant la moindre image. Aligner l'array sur la
      # capacité réelle du driver.
      ./patches/0004-v4l2-request-hevc-max-slices.patch
      # 0005 : le choix AFBC devient une propriété du hwdevice DRM
      # (`afbc_mode=WxH`, lue dans av_hwdevice_ctx_create), donc par flux, et
      # la sélection exige la taille *affichée* == ce mode au lieu du seuil
      # « largeur > 2560 ». La taille codée ne peut pas servir : HEVC la padde
      # au multiple de CTU (4K = 3840x2176 codé pour 3840x2160 affiché), et le
      # mode du CRTC décrit l'affichage. Le seuil, lui, choisissait l'AFBC pour
      # du 4K 10 bits mis à l'échelle, où le scaler VI ramène la chroma à zéro
      # (image verte). Sans mode, l'AFBC n'est plus demandé : P010 linéaire, et
      # la garde 0010 de Kodi renvoie le 10 bits linéaire large au GLES.
      # V4L2_REQUEST_AFBC=0 ne veto plus que le repli par variable
      # d'environnement (V4L2_REQUEST_AFBC_MODE, bancs en ligne de commande) :
      # un mode publié sur le hwdevice est autoritaire, sinon l'unité kiosque
      # du banc qui exporte =0 neutraliserait silencieusement Kodi 0013.
      ./patches/0005-v4l2-request-afbc-mode-par-flux.patch
      # 0006 : rend la decision AFBC testable sans materiel. La boucle
      # d'enumeration, le filtre de profondeur et la comparaison taille
      # affichee/mode sont extraits dans un header utilise aussi par le check
      # `afbc-selection`. P010 enumere avant AS01 ne peut plus etre choisi.
      ./patches/0006-v4l2-request-afbc-select-helper.patch
      # 0007 : sonde VP9 avec un descriptif neutre 10 bits/4:2:0 au lieu du
      # 8 bits de 0003. cedrus latche bit_depth au premier controle et refuse
      # une frame plus profonde des que la file de capture est occupee
      # (ctx->bit_depth < dec->bit_depth -> EINVAL). Le descriptif 10 bits
      # laisse la place aux frames 8 et 10 bits ; les controles par frame
      # portent toujours les vrais parametres.
      ./patches/0007-v4l2-request-vp9-probe-10bit.patch
      # 0008 : geometrie AFBC. L'AVFrame publie la taille visible
      # (avctx->width/height) et le padding en crop_right/crop_bottom : sans
      # cela Kodi mappe SRC_W/SRC_H sur le tampon entier et scanne le padding
      # comme de l'image (zone rose sur un VOD 3840x1606 dans un mode 4K).
      # La selection accepte aussi une picture plus courte que le mode, a
      # largeur egale : les lignes en plus sont du padding recadre, pas un
      # scalage VI (qui ramenerait la chroma AFBC a zero). Le calcul pur est
      # dans v4l2_request_afbc.h et est couvert par le test `afbc-selection`.
      ./patches/0008-v4l2-request-afbc-visible-geometry.patch
      # 0009 : le S_FMT AFBC doit réellement suivre le mode du CRTC. Sans ça,
      # le pilote garde la hauteur codée du flux (3840x1604), non multiple de
      # 16 : le plan DRM recadre un buffer AFBC non aligné et affiche des
      # stries horizontales. Le mode fournit un tampon 3840x2160 et 0008
      # publie alors crop_bottom=556 pour ne scanner que l'image visible.
      ./patches/0009-v4l2-request-afbc-buffer-suit-le-mode.patch
      # 0010 : lire le rectangle COMPOSE/BOUNDS publie par le noyau pour le
      # H.265 AFBC (image decalee de 4 lignes, surface = image + 4). Kodi
      # recadre ainsi SRC_Y/SRC_H sur la vraie image et construit le FB sur la
      # surface ecrite ; sans selection, le comportement 0008 reste.
      ./patches/0010-v4l2-request-afbc-compose.patch
    ];

    configureFlags = (old.configureFlags or [ ]) ++ [
      "--enable-v4l2-request"
      "--enable-libudev"
    ];

    buildInputs = (old.buildInputs or [ ]) ++ [
      udev
      libdrm
    ];
  });

  # Test exécuté (x86_64, natif) : interroge avcodec_get_hw_config et exige le
  # contrat de Kodi 21.3 pour h264 et hevc. `ffmpeg -hwaccels` ne peut pas
  # servir de gate ici : il liste les AVHWDeviceType et le type V4L2REQUEST
  # n'existe que dans la série LibreELEC master (FFmpeg 7+).
  hwconfigTest =
    runCommandLocal "ffmpeg-v4l2request-hwconfig"
      {
        nativeBuildInputs = [ pkg-config ];
        buildInputs = [ patched ];
      }
      ''
        ${stdenv.cc}/bin/cc -Wall -Wextra -Werror -O2 \
          ${./test-hwconfig.c} -o check \
          $(pkg-config --cflags --libs libavcodec libavutil)
        ./check | tee "$out"
      '';
  # Tests synthétiques d'injection (QBUF/DQBUF/REQUEST_QUEUE/REINIT/timeout/
  # EINTR/buffer_error/fermeture) exécutés sur les fonctions extraites du
  # libavcodec/v4l2_request.c patché : le template remplace ioctl/select/close
  # par des mocks et vérifie les transitions de la machine d'état, notamment
  # le suivi CAPTURE persistant entre les slices et le nettoyage STREAMOFF.
  v4l2RequestErrorsTest = stdenv.mkDerivation {
    pname = "ffmpeg-v4l2request-errors-test";
    version = "0";
    inherit (patched) src patches;
    nativeBuildInputs = [
      python3
      linuxHeaders
    ];
    dontConfigure = true;
    buildPhase = ''
      runHook preBuild
      python3 ${./tests/test-v4l2-request-errors.py} \
        --source libavcodec/v4l2_request.c \
        --template ${./tests/test-v4l2-request-errors-template.c} \
        --cc ${stdenv.cc}/bin/cc \
        --linux-headers ${linuxHeaders}/include
      runHook postBuild
    '';
    installPhase = ''
      runHook preInstall
      touch "$out"
      runHook postInstall
    '';
  };
in
patched.overrideAttrs (old: {
  passthru = (old.passthru or { }) // {
    tests = (old.passthru.tests or { }) // {
      inherit hwconfigTest;
      v4l2RequestErrors = v4l2RequestErrorsTest;
    };
  };
})
