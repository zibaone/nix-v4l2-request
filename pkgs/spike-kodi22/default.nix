# Spike Kodi 22.0rc2-Piers — port H618 (NON VALIDE, NON PROMU).
#
# Source : xbmc-22.0rc2-Piers (d686683a55d5, sha256 verifie par fetchzip).
# 14 patchs verifies en application cumulative `patch -p1 --fuzz=0` :
#   - 7 rebasables tels quels : 0002, 0009, 0010, 0013, 0015, 0016, 0017 ;
#   - 7 reecrites sur les internes Kodi 22 :
#       0003 garde KODI_GBM_DISABLE_ASYNC_FENCE (WinSystemGbmEGLContext),
#       0004 delai Configure 30000ms (offset +19 + CTAD unique_lock),
#       0005 import DMA_BUF_IOCTL_IMPORT_SYNC_FILE (2 chemins de Render()),
#       0007 crop AFBC 4 marges (fbId, SRC_X/SRC_Y),
#       0008 FindGuiPlane sur le CRTC du connecteur (GetPossibleCrtcs 22),
#       0011 OUT_FENCE_PTR hors m_inFenceFd, close dans DrmAtomicCommit,
#           WaitFlipDone() dans Acquire(),
#       0012 CEGLFence::WaitSyncFence() + fence bloquante GUI.
# Les deux blocs de journalisation en ligne 0014/0015 sont adaptes a
# FindVideoAndGuiPlane(). Les patchs devenus inutiles (0001 xbmc#25467,
# 0006 xbmc#24431) ne sont pas forces.
#
# Ce paquet n'a PAS fait l'objet d'un build complet ni d'une validation
# materielle 4K30 .28. Voir docs/kodi22-ffmpeg9-rebase-notes.md.
{
  lib,
  fetchzip,
  kodi-gbm,
  ffmpeg,
  crossguid,
  expat,
  exiv2,
  pcre2,
  nlohmann_json,
  libsysprof-capture,
  meson,
  ninja,
  swig,
  libxslt,
  fetchurl,
}:
let
  # Archives internes de Kodi 22 (`tools/depends/target/libdvd*/LIBDVD*-VERSION`)
  # : en sandbox Nix le reseau est interdit, `BUILD_DEP_TARGET` les telecharge
  # via DownloadWithRetry.cmake. On les prefetch hors sandbox avec les SHA512
  # exacts du VERSION file, puis on pointe `*_FULL_URL` en `file://` (non
  # re-ecrit par `get_filename_component(... ABSOLUTE)` de ModuleHelpers.cmake).
  dvdArchives = {
    libdvdcss = fetchurl {
      url = "https://mirrors.kodi.tv/build-deps/sources/libdvdcss-1.5.0.tar.bz2";
      hash = "sha512-Q5+9na5guaEU00KaGXA0eMc06FJaxoUtpvBfctnKRMoKxeh0q2oQAX5/MYafzSnwHRvBVsTwMxtOSr2Y7C+VzQ==";
    };
    libdvdread = fetchurl {
      url = "https://mirrors.kodi.tv/build-deps/sources/libdvdread-7.0.1.tar.bz2";
      hash = "sha512-tTkKGsuP324kGI+SWRmesP7y3UszJEe6K/pXH5/Aw7+tAMHSeouIBhgKhTwEqBi3gC0wdf94cULBoXWteYxqPQ==";
    };
    libdvdnav = fetchurl {
      url = "https://mirrors.kodi.tv/build-deps/sources/libdvdnav-7.0.0.tar.bz2";
      hash = "sha512-jRLUduNS3vlxbsvXuhhKcN2brofc3mabhkeg75rBmR9hfJkYwEPhWes1MwLEzFD7cbxZHOrrodO51Hr3f6cscQ==";
    };
  };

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
  # Source 22 : aucune des patches 21.3 de nixpkgs ne doit etre conservee.
  patches = [
    ./patches/0002-linux-default-useprimedecoder.patch
    ./kodi22-patches/0003-gbm-async-fence-disable-env.patch
    ./kodi22-patches/0004-renderer-configure-timeout.patch
    ./kodi22-patches/0005-drmprime-import-sync-file.patch
    ./kodi22-patches/0007-drmprime-crop-offsets.patch
    ./kodi22-patches/0008-gbm-gui-plane-active-crtc.patch
    ./patches/0009-drmprime-preferer-plan-natif.patch
    ./patches/0010-drmprime-10bits-large-vers-gles.patch
    ./kodi22-patches/0011-drmprime-fence-de-flip.patch
    ./kodi22-patches/0012-gbm-gui-blocking-fence.patch
    ./kodi22-patches/0021-estuary-lowercase-homemenu-ids.patch
    ./patches/0013-drmprime-afbc-mode-par-flux.patch
    ./patches/0015-drmprime-ne-pas-epingle-le-buffer.patch
    ./patches/0016-pool-rendu-12.patch
    ./patches/0017-drmprime-adddata-no-loop.patch
    # Surface AFBC AS01 (COMPOSE_BOUNDS) + cache KMS indexe par les dims du FB.
    ./kodi22-patches/0023-as01-surface-offsets.patch
    # Sondes AFBC-DIAG bornees (branche CI de diagnostic, non promue), en dernier.
    ./kodi22-patches/0022-diag-afbc-srcy.patch
  ];

  postPatch = (old.postPatch or "") + ''
    # Verifie qu'une fonction NeedBuffer() ne contient que le retour attendu,
    # sans branche d'epinglement (ni `IsSignaled`, ni `m_iLastRenderBuffer`).
    # Un simple `grep return false;` accepterait une reintroduction du pin
    # suivi d'un `return false;` plus bas : on exige donc une unique instruction
    # (hors commentaires et `(void)index;`) dans le corps de la fonction.
    needbuffer_check() {
      awk -v require_void="$2" '
        /CRendererDRMPRIME::NeedBuffer|CRendererDRMPRIMEGLES::NeedBuffer/ { in_fn = 1; next }
        in_fn && /^[[:space:]]*\{[[:space:]]*$/ { next }
        in_fn && /^}/ { in_fn = 0; next }
        in_fn {
          line = $0
          sub(/^[[:space:]]+/, "", line)
          sub(/[[:space:]]+$/, "", line)
          if (line == "" || line ~ /^\/\// || line ~ /^\/\*/ || line ~ /^\*/) next
          if (line == "(void)index;") { saw_void = 1; next }
          statements++
          if (line == "return false;") saw_false = 1
          if (line ~ /IsSignaled|m_iLastRenderBuffer/) saw_pin = 1
        }
        END { exit (statements == 1 && saw_false && !saw_pin && (!require_void || saw_void)) ? 0 : 1 }
      ' "$1"
    }

    # 0002 : defaut de videoplayer.useprimedecoder.
    grep -A5 'id="videoplayer.useprimedecoder"' system/settings/linux.xml \
      | grep -q '<default>true</default>' \
      || { echo "0002 : videoplayer.useprimedecoder n'est pas à true" >&2; exit 1; }

    # 0003 : garde de fuite de fences EGL (indispensable sur panfrost/H618).
    grep -q 'std::getenv("KODI_GBM_DISABLE_ASYNC_FENCE")' \
      xbmc/windowing/gbm/WinSystemGbmEGLContext.cpp \
      || { echo "0003 : la garde KODI_GBM_DISABLE_ASYNC_FENCE est absente" >&2; exit 1; }

    # 0004 : delai de configuration du renderer.
    grep -q 'm_stateEvent.Wait(30000ms)' \
      xbmc/cores/VideoPlayer/VideoRenderers/RenderManager.cpp \
      || { echo "0004 : le delai Configure n'est pas a 30000ms" >&2; exit 1; }

    # 0005 : import de la fence GPU dans le dma-buf, et NeedBuffer() sans pin.
    grep -q 'DMA_BUF_IOCTL_IMPORT_SYNC_FILE' \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIMEGLES.cpp \
      && grep -q 'DMA_BUF_SYNC_READ' \
           xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIMEGLES.cpp \
      && [ "$(grep -c 'ImportGPUFence(\*buf.fence, buffer);' \
            xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIMEGLES.cpp)" = 2 ] \
      || { echo "0005 : l'import de fence est incomplet (2 chemins de Render)" >&2; exit 1; }
    needbuffer_check \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIMEGLES.cpp 0 \
      || { echo "0005 : NeedBuffer() epingle encore le buffer GLES" >&2; exit 1; }

    # 0007 : crop AFBC quatre marges + SRC_X/SRC_Y.
    for field in m_xOffset m_yOffset m_rightOffset m_bottomOffset; do
      grep -q "$field" xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodec.h \
        || { echo "0007 : $field absent de VideoPicture" >&2; exit 1; }
    done
    grep -q 'm_DRM->AddProperty(plane, "SRC_X", buffer->GetXOffset() << 16)' \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
      || { echo "0007 : SRC_X n'utilise pas le crop" >&2; exit 1; }

    # 0008 : plan GUI restreint au CRTC du connecteur.
    grep -q 'm_encoder->GetCrtcId() && crtc->GetId() != m_encoder->GetCrtcId()' \
      xbmc/windowing/gbm/drm/DRMUtils.cpp \
      || { echo "0008 : le filtre de CRTC actif est absent" >&2; exit 1; }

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

    # 0011 : OUT_FENCE_PTR hors du bloc m_inFenceFd, fermeture et attente.
    grep -q 'if (videoLayer)' xbmc/windowing/gbm/drm/DRMAtomic.cpp \
      && grep -q 'close(m_outFenceFd)' xbmc/windowing/gbm/drm/DRMAtomic.cpp \
      && grep -q 'WaitFlipDone()' \
           xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
      || { echo "0011 : la fence de flip est incomplete" >&2; exit 1; }

    # 0012 : fence GPU bloquante pour le plan GUI.
    grep -q 'WaitSyncFence()' xbmc/utils/EGLFence.cpp \
      && grep -q 'blockingFence->WaitSyncFence()' \
           xbmc/windowing/gbm/WinSystemGbmGLESContext.cpp \
      || { echo "0012 : la fence GUI bloquante est absente" >&2; exit 1; }

    # 0013 : transport du mode CRTC vers le hwdevice DRM (inerte sans FFmpeg 0005).
    grep -q 'afbc_mode' xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
      || { echo "0013 : afbc_mode absent de DVDVideoCodecDRMPRIME.cpp" >&2; exit 1; }

    # 0015 : NeedBuffer() ne doit pas epinger le buffer affiche ; on exige
    # `(void)index;` et l'unique instruction `return false;` dans le corps.
    needbuffer_check \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp 1 \
      || { echo "0015 : NeedBuffer() epingle encore le buffer" >&2; exit 1; }

    # 0017 : seul AVERROR(EAGAIN) doit laisser AddData() renvoyer false.
    grep -q 'if (m_sendPacketErrors++ == 0)' \
      xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
      || { echo "0017 : le garde-fou AddData est absent" >&2; exit 1; }

    # 0016 : pool de rendu a 12 buffers.
    grep -q '#define NUM_BUFFERS 12' xbmc/cores/VideoPlayer/VideoRenderers/BaseRenderer.h \
      || { echo "0016 : NUM_BUFFERS n'est pas a 12" >&2; exit 1; }

    # 0014 : journal AddFB2 (fourcc, taille, plans, modificateur, crop 4 marges).
    substituteInPlace \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
      --replace-fail '  // add the video frame FB' \
      $'  CLog::Log(LOGINFO, "CVideoLayerBridgeDRMPRIME::Map fourcc=0x{:x} {}x{} planes={} modifier=0x{:x} flags=0x{:x} crop={}+{}+{}+{}", layer->format, buffer->GetWidth(), buffer->GetHeight(), layer->nb_planes, modifier[0], flags, buffer->GetXOffset(), buffer->GetYOffset(), buffer->GetRightOffset(), buffer->GetBottomOffset());\n  // add the video frame FB'
    grep -q 'VideoLayerBridgeDRMPRIME::Map fourcc=' \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
      || { echo "0014 : le journal AddFB2 est absent" >&2; exit 1; }

    # 0015 : journal de CRendererDRMPRIME::Create (format, modifier, linear10,
    # selection FindVideoAndGuiPlane de Kodi 22).
    substituteInPlace \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
      --replace-fail '    uint64_t modifier = desc->objects[0].format_modifier;' \
      $'    uint64_t modifier = desc->objects[0].format_modifier;\n\n    CLog::Log(LOGINFO,\n              "CRendererDRMPRIME::Create format=0x{:x} modifier=0x{:x} size={}x{} linear10={}",\n              format, modifier, buf->GetWidth(), buf->GetHeight(),\n              modifier == DRM_FORMAT_MOD_LINEAR &&\n                  (format == DRM_FORMAT_P010 || format == DRM_FORMAT_P210) &&\n                  buf->GetWidth() > 2560);'
    substituteInPlace \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
      --replace-fail '    if (!drm->FindVideoAndGuiPlane(format, modifier, width, height))' \
      $'    bool found = drm->FindVideoAndGuiPlane(format, modifier, width, height);\n    CLog::Log(LOGINFO, "CRendererDRMPRIME::Create findPlane={}", found);\n    if (!found)'
    grep -q 'CRendererDRMPRIME::Create format=0x' \
      xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
      || { echo "0015 : le journal de Create est absent" >&2; exit 1; }
  '';

  # Elagage identique a pkgs/kodi/default.nix, plus `libcrossguid` (2016,
  # API `guid.h`) remplace par le `crossguid` moderne de nixpkgs (0.2.2,
  # `crossguid/guid.hpp`, meme revision ca1bf4b8 que
  # `tools/depends/target/crossguid/CROSSGUID-VERSION` de Kodi 22).
  #
  # `kodi-gbm` 21.3 force `-DENABLE_INTERNAL_CROSSGUID=OFF` dans cmakeFlags :
  # Kodi 22 `CMakeLists.txt:246-247` exige CrossGUID et
  # `FindCrossGUID.cmake:45-70` resolut `crossguid-config.cmake` /
  # `crossguid.pc`, puis pose `HAVE_NEW_CROSSGUID` si
  # `include/crossguid/guid.hpp` existe. Passer `=ON` declencherait un
  # ExternalProject_Add avec telechargement reseau (`ModuleHelpers.cmake:555`),
  # impossible dans le sandbox Nix : on fournit donc la dependance dans
  # `expat` complete `expat.pc` requis par `fontconfig.pc`.
  #
  # Comparaison exhaustive de `CMakeLists.txt:246-269` (`required_deps` de
  # Kodi 22) avec la closure `buildInputs` de `kodi-gbm` 21.3 : trois
  # dependances requises manquaient (Exiv2 >= 0.28.8, PCRE2 >= 10.47,
  # NlohmannJSON >= 3.2.0 ; `Fmt` est deja propagate par `spdlog`).
  # `libsysprof-capture` fournit `sysprof-capture-4.pc` exige par
  # `glib-2.0.pc:15` (Requires.private), sinon pkg-config emit 4 avertissements.
  # Aucune de ces versions n'active `ExternalProject_Add` : les finds amont
  # resolvent `exiv2Config.cmake` (0.28.9), `libpcre2-8.pc` (10.49) et
  # `nlohmann_jsonConfig.cmake` (3.12.0).
  buildInputs = [
    crossguid
    expat
    exiv2
    pcre2
    nlohmann_json
    libsysprof-capture
  ]
  ++ builtins.filter (
    p:
    let
      n = lib.getName p;
    in
    n != "bluez" && n != "libplist" && n != "lirc" && n != "libcrossguid"
  ) old.buildInputs;

  # Kodi 22 construit libdvdcss/libdvdread/libdvdnav en interne via Meson
  # (`FindLibDvdCSS.cmake:16-17`, `FindLibDvdRead.cmake:16-17`), alors que
  # Kodi 21.3 utilisait autotools : `meson` et `ninja` manquaient a
  # `nativeBuildInputs` de `kodi-gbm` 21.3.
  nativeBuildInputs = (old.nativeBuildInputs or [ ]) ++ [
    meson
    ninja
  ];

  # `kodi-gbm` 21.3 (unwrapped.nix:432) pointe `-DSWIG_EXECUTABLE` sur
  # `buildPackages.swig` 4.4.1 ; Kodi 22 (xbmc/interfaces/swig/CMakeLists.txt:8)
  # exige >= 4.5.0. On remplace UNIQUEMENT ce drapeau, sans toucher `swig` dans
  # l'instance nixpkgs (sinon ~4000 paquets de la closure seraient reconstruits).
  cmakeFlags = builtins.filter (f: !lib.hasPrefix "-DSWIG_EXECUTABLE=" f) (old.cmakeFlags or [ ]) ++ [
    "-DSWIG_EXECUTABLE=${swig}/bin/swig"
    # `libxslt-config.cmake` (libxslt 1.1.45 dev) resout PACKAGE_PREFIX_DIR
    # sur le output -dev, qui ne contient pas libxslt.so :
    # `find_library(LIBXSLT_LIBRARY ... NO_DEFAULT_PATH)` retourne
    # LIBXSLT_LIBRARY-NOTFOUND et ninja echoue sur kodi.bin. On fournit les
    # deux bibliotheques depuis l'output `out` de libxslt.
    "-DLIBXSLT_LIBRARY=${lib.getLib libxslt}/lib/libxslt.so"
    "-DLIBXSLT_EXSLT_LIBRARY=${lib.getLib libxslt}/lib/libexslt.so"
    # Archives internes libdvd* en file:// (aucun reseau en sandbox) ;
    # *_FULL_URL n'est pas transforme par get_filename_component(... ABSOLUTE).
    "-DLIBDVDCSS_FULL_URL=file://${dvdArchives.libdvdcss}"
    "-DLIBDVDREAD_FULL_URL=file://${dvdArchives.libdvdread}"
    "-DLIBDVDNAV_FULL_URL=file://${dvdArchives.libdvdnav}"
  ];

  # `kodi-gbm` 21.3 herite un checkPhase `make kodi-test` ; la cible n'existe
  # plus dans le build CMake/Ninja de Kodi 22 (`make: *** No rule to make
  # target 'kodi-test'. Stop.` apres 1924/1924 compile/link reussis). On
  # neutrise UNIQUEMENT checkPhase en conservant `doCheck = true` : mettre
  # `doCheck = false` retirerait `nativeCheckInputs` (gtest) de
  # nativeBuildInputs et ferait echouer FindGtest.cmake:75 au configure.
  # Les gardes restent couvertes par `checks.*.ffmpeg9-*` et les postPatch.
  checkPhase = ''
    runHook preCheck
    runHook postCheck
  '';
}))
