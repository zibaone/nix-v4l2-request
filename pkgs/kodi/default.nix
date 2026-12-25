# Kodi 21.3 patché pour le décodeur stateless V4L2 Request (sunxi H616/H618).
#
# Adaptations par rapport à `kodi-gbm` de nixpkgs :
#  - fenêtrage GBM (et non Wayland) : Kodi envoie sa requête plein écran avant
#    le mapping de sa surface (xbmc#20629, #27882) ; les compositeurs stricts
#    (wlroots, weston) l'ignorent et Kodi n'obtient jamais de taille valide —
#    il ne dessine alors rien. En GBM direct il n'y a pas de compositeur, donc
#    pas de négociation à rater ;
#  - `ffmpeg` remplacé par le paquet v4l2-request (voir ../ffmpeg-v4l2request) ;
#  - backport xbmc#25467 (mergée dans master, +29/−25) : `FindHWConfig()`
#    n'exige plus `device_type == AV_HWDEVICE_TYPE_DRM`, il accepte toute
#    hw config HW_DEVICE_CTX dont le pix_fmt est DRM_PRIME.
#  - défaut de `videoplayer.useprimedecoder` à true (0002) : sans lui
#    `CDVDVideoCodecDRMPRIME::Create()` renvoie nullptr et Kodi décode en CPU
#    sans le dire — le reste du paquet ne servirait à rien.
#  - garde `KODI_GBM_DISABLE_ASYNC_FENCE` (0003) : sur panfrost/H618, le chemin
#    « atomic asynchrone à fences EGL » d'amont fuit un descripteur par fence
#    non duplicable (mesuré : 986 en 40 min, table à 1 024 → EGL_BAD_DISPLAY
#    puis abandon). La variable force les commits bloquants, comme Kodi 20.
#  - délai de configuration du renderer porté à 30 s (0004) : sur H618, ouvrir
#    la fenêtre vidéo prend 3,5 à 13,5 s côté thread applicatif, alors que le
#    thread vidéo n'attendait que 1 s — écran noir avec le son en décodage
#    matériel, et première image retardée de 5 à 10 s en logiciel.
#  - import de la fence de lecture GPU dans le dma-buf du buffer vidéo (0005) :
#    sans lui le décodeur peut réécrire un buffer que le GPU lit encore. La
#    fence native est dupliquée puis importée par DMA_BUF_IOCTL_IMPORT_SYNC_FILE
#    (DMA_BUF_SYNC_READ) — l'ordre passe ensuite par `dma_resv` côté noyau
#    (patch cedrus), et `NeedBuffer()` n'a plus à retenir les buffers sur une
#    fence EGL que panfrost ne signale pas pour les imports DRM PRIME.
#  - sélection dynamique du plan DRM sur (format, modificateur) (0006) et
#    offsets de crop AFBC (0007) : backport de xbmc#24431 (merge
#    bf45dda5, 2024-10-09), absent de tous les tags 21.x. Sans lui, le plan
#    vidéo est figé sur NV12 linéaire à l'initialisation et un buffer AFBC
#    (`AS01` + DRM_FORMAT_MOD_ARM_AFBC) est refusé par le rendu direct —
#    voir docs/afbc-h618.md.
#  - choix AFBC par flux (0013) : `Open()` publie le mode du CRTC sur le
#    hwdevice DRM (`afbc_mode=WxH`) quand le flux fait exactement cette
#    taille ; FFmpeg ne prend l'AFBC que dans ce cas 1:1 et garde le P010
#    linéaire sinon (10 bits seulement, fourcc DRM YU10). La garde 0010
#    reste le filet pour le 10 bits linéaire large. Le choix n'est plus une
#    variable d'environnement globale, donc deux flux ne se marchent plus
#    dessus.
#  - garde-fou AddData (0017) : sur erreur fatale de avcodec_send_packet(),
#    `CDVDVideoCodecDRMPRIME::AddData()` renvoyait false ; `CVideoPlayerVideo`
#    réémettait alors le même paquet à l'infini. false est désormais réservé à
#    `AVERROR(EAGAIN)` ; les autres erreurs consomment le paquet et le journal
#    est limité à la première erreur de la rafale.
#
# Sur 21.3 + la série ffmpeg 6.0/6.1 (device_type = DRM) le comportement est
# identique SANS le patch 0001 ; il est là pour la variante ffmpeg 7+, où le
# device_type devient V4L2REQUEST (série LibreELEC master) — sans lui, Kodi
# 21.3 retomberait silencieusement sur le décodage CPU.
{
  lib,
  kodi-gbm,
  kodi-wayland,
  ffmpeg-v4l2request,
  sambaSupport ? false,
  # Système de fenêtrage : "gbm" (défaut, DRM direct, pas de compositeur) ou
  # "wayland" (client d'un compositeur). Un seul paquet, un seul jeu de
  # patches : le retour à cage ne rebase rien, il change cet argument.
  windowing ? "gbm",
}:
let
  base = if windowing == "wayland" then kodi-wayland else kodi-gbm;
in
(base.override {
  inherit sambaSupport;
  ffmpeg = ffmpeg-v4l2request;
}).overrideAttrs
  (old: {
    patches = (old.patches or [ ]) ++ [
      ./patches/0001-DVDVideoCodecDRMPRIME-v4l2request-hwdevice.patch
      ./patches/0002-linux-default-useprimedecoder.patch
      ./patches/0003-gbm-async-fence-disable-env.patch
      ./patches/0004-renderer-configure-timeout.patch
      ./patches/0005-drmprime-import-sync-file.patch
      ./patches/0006-gbm-dynamic-plane-selection.patch
      ./patches/0007-drmprime-crop-offsets.patch
      ./patches/0008-gbm-gui-plane-active-crtc.patch
      ./patches/0009-drmprime-preferer-plan-natif.patch
      ./patches/0010-drmprime-10bits-large-vers-gles.patch
      ./patches/0011-drmprime-fence-de-flip.patch
      ./patches/0012-gbm-gui-blocking-fence.patch
      # 0012 (videoplayer) : ne pas journaliser de faux timeout quand
      # m_bAbortOutput a avorte l'attente (zapping / flush).
      ./patches/0012-videoplayer-no-false-timeout-on-abort.patch
      ./patches/0013-drmprime-afbc-mode-par-flux.patch
      # 0015 : le renderer DRMPRIME natif ne doit pas epinger le buffer
      # affiche. Sans 0011 le flip n'etait pas attendu ; avec 0011 la fence de
      # sortie suffit et l'epinglage ne fait que vider le pool de rendu.
      ./patches/0015-drmprime-ne-pas-epingle-le-buffer.patch
      # 0016 : pool de rendu de 12 buffers. CRenderManager dimensionne ses
      # files depuis NUM_BUFFERS ; avec 6 slots le decodeur restait limite a
      # ~35 img/s dans Kodi, alors que le CLI tient 77 img/s.
      ./patches/0016-pool-rendu-12.patch
      ./patches/0017-drmprime-adddata-no-loop.patch
      # 0018/0019/0020 : backport des 3 commits DRMPRIME pools de Kodi
      # 22.0rc2-Piers (cfd5fdb03ac1, 76f18da8e2d2, ff6429871e6e), sans toucher
      # ni FFmpeg 6.1.6 ni Kodi 21.3. Le codec possède son propre pool DMA
      # logiciel recréé sur changement de (pix_fmt, taille) — le gestionnaire
      # de buffers de 21.3 retombait sur SysMem et faisait échouer get_buffer2
      # après un changement de résolution en cours de flux —, les deux pools
      # exposent des types concrets (m_hwVideoBufferPool / m_swVideoBufferPool)
      # et un garde IsConfigured() protège l'allocation. La numérotation commence
      # à 0018 car 0012 est réservé à un autre chantier, 0013/0015/0016/0017
      # existent déjà à cette base et 0014 est le journal injecté par postPatch.
      ./patches/0018-drmprime-pool-logiciel-recreate.patch
      ./patches/0019-drmprime-pools-types-concrets.patch
      ./patches/0020-drmprime-pool-garde-configure.patch
    ];

    # Le 0002 est un patch de données (system/settings/linux.xml) : s'il cesse
    # de s'appliquer, `patch` échoue déjà, mais s'il s'applique ailleurs que sur
    # le bon bloc il passerait inaperçu. On vérifie la valeur finale.
    postPatch = (old.postPatch or "") + ''
      grep -A5 'id="videoplayer.useprimedecoder"' system/settings/linux.xml \
        | grep -q '<default>true</default>' \
        || { echo "0002 : videoplayer.useprimedecoder n'est pas à true" >&2; exit 1; }

      # Le 0003 est une garde conditionnelle : s'il s'appliquait au mauvais
      # endroit, la compilation passerait sans que la variable soit jamais lue.
      grep -q 'std::getenv("KODI_GBM_DISABLE_ASYNC_FENCE")' \
        xbmc/windowing/gbm/WinSystemGbmEGLContext.cpp \
        || { echo "0003 : la garde KODI_GBM_DISABLE_ASYNC_FENCE est absente" >&2; exit 1; }

      # Le 0004 est un changement de constante : s'il s'appliquait au mauvais
      # Wait(), la compilation passerait et le correctif serait inerte.
      grep -A1 'm_stateEvent.Wait(30000ms)' \
        xbmc/cores/VideoPlayer/VideoRenderers/RenderManager.cpp >/dev/null \
        || { echo "0004 : le délai de configuration du renderer n'est pas à 30 s" >&2; exit 1; }

      # Le 0005 est un appel noyau inséré dans Render() : s'il s'appliquait au
      # mauvais endroit, la compilation passerait et la fence ne serait jamais
      # importée — le décodeur écraserait des buffers encore lus par le GPU.
      grep -q 'DMA_BUF_IOCTL_IMPORT_SYNC_FILE' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIMEGLES.cpp \
        || { echo "0005 : l'import de la fence GPU dans le dma-buf est absent" >&2; exit 1; }

      # Le 0006 change la signature de la sélection de plan. S'il s'appliquait
      # partiellement, la compilation passerait (l'ancien FindPlanes resterait
      # en place) et le plan vidéo serait toujours choisi sans modificateur :
      # les trois marqueurs doivent être présents ensemble.
      grep -q 'FindVideoPlane(format, modifier)' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        || { echo "0006 : Create() ne demande pas le plan pour (format, modifier)" >&2; exit 1; }
      grep -q 'std::optional<std::array<uint64_t, 2>> GetRangePropertyLimits' \
        xbmc/windowing/gbm/drm/DRMObject.h \
        || { echo "0006 : GetRangePropertyLimits n'est pas adapté à C++17 (std::array)" >&2; exit 1; }
      grep -q 'bool FindGuiPlane()' xbmc/windowing/gbm/drm/DRMUtils.h \
        || { echo "0006 : FindGuiPlane est absent de DRMUtils.h" >&2; exit 1; }

      # Le 0007 alimente les quatre offsets de crop : sans les champs, le
      # framebuffer garderait la taille visible et une marge basse/droite non
      # nulle serait scannée comme du padding (zone rose en AFBC).
      grep -q 'm_xOffset' xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodec.h \
        || { echo "0007 : VideoPicture n'a pas m_xOffset" >&2; exit 1; }
      grep -q 'm_bottomOffset' xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodec.h \
        || { echo "0007 : VideoPicture n'a pas m_bottomOffset" >&2; exit 1; }
      grep -q 'pVideoPicture->m_bottomOffset = m_pFrame->crop_bottom;' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        || { echo "0007 : crop_bottom n'est pas propagé à VideoPicture" >&2; exit 1; }
      grep -q 'buffer->GetXOffset() << 16' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
        || { echo "0007 : SRC_X ne porte pas l'offset de crop" >&2; exit 1; }
      grep -q 'buffer->GetRightOffset()' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
        || { echo "0007 : le framebuffer n'inclut pas le crop droit" >&2; exit 1; }
      grep -q 'buffer->GetBottomOffset()' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
        || { echo "0007 : le framebuffer n'inclut pas le crop bas" >&2; exit 1; }

      # Le 0008 restreint la recherche du plan GUI au CRTC du connecteur. Sans
      # lui la compilation passe et Kodi continue de choisir un plan d'un CRTC
      # sans sortie sur les SoC a deux moteurs d'affichage (H616).
      grep -q 'm_crtcs\[crtc_offset\]->GetCrtcId() != m_encoder->GetCrtcId()' \
        xbmc/windowing/gbm/drm/DRMUtils.cpp \
        || { echo "0008 : FindGuiPlane ne filtre pas sur le CRTC du connecteur" >&2; exit 1; }

      # Le 0009 fait passer la main au plan natif des que celui-ci accepte le
      # buffer decode ; sans lui l'import EGL gagne toujours et l'AFBC est
      # refuse a l'import.
      sed -n '/id="videoplayer.useprimerenderer"/,/^\s*<\/setting>/p' system/settings/linux.xml \
        | grep -q '<default>0</default>' \
        || { echo "0009 : le defaut n'est pas DIRECT (0)" >&2; exit 1; }
      awk '/CRendererDRMPRIME::Register\(\)/ { n = NR } /CRendererDRMPRIMEGLES::Register\(\)/ { g = NR } END { exit !(n && g && n < g) }' \
        xbmc/windowing/gbm/WinSystemGbmGLESContext.cpp \
        || { echo "0009 : le plan natif n'est pas enregistre en premier" >&2; exit 1; }

      # Le 0010 renvoie le 10 bits large *lineaire* au GLES : au-dela de 2560 le
      # scaler VI sous-alimente et l image part en lignes chaotiques. L AFBC est
      # exclu du garde-fou : il ne passe pas par le scaler mais par le
      # decompresseur DE33, valide en 4K10 temps reel.
      grep -q 'modifier == DRM_FORMAT_MOD_LINEAR &&' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        && grep -q 'buf->GetWidth() > 2560' \
             xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        || { echo "0010 : le 10 bits lineaire large n'est pas renvoye au GLES" >&2; exit 1; }

      # Le 0011 doit poser la demande de fence de sortie *hors* du bloc conditionnel
      # de la fence d'entree, sinon elle n'existe que lorsque la GUI est composee,
      # et l'attente du flip serait inerte en lecture plein ecran.
      grep -q 'OUT_FENCE_PTR", reinterpret_cast<uint64_t>(&m_outFenceFd))' \
        xbmc/windowing/gbm/drm/DRMAtomic.cpp \
        || { echo "0011 : la fence de sortie n'est pas demandee" >&2; exit 1; }
      grep -q 'WaitFlipDone()' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
        || { echo "0011 : le tampon n'attend pas la fin du flip" >&2; exit 1; }
      # Sans ce drain, chaque commit fuit un descripteur de fence : Kodi tombe
      # en "Too many open files" apres quelques minutes (mesure du 2026-12-04).
      grep -q 'close(m_outFenceFd);' \
        xbmc/windowing/gbm/drm/DRMAtomic.cpp \
        || { echo "0011 : la fence de sortie non consommee n'est pas fermee" >&2; exit 1; }
      # La fence ne doit etre demandee que pour le plan video, sinon chaque
      # commit de l'interface en cree une que personne ne consomme.
      awk '/if \(videoLayer\)/{v=1} v&&/OUT_FENCE_PTR/{found=1} END{exit !found}' \
        xbmc/windowing/gbm/drm/DRMAtomic.cpp \
        || { echo "0011 : la fence de sortie n'est pas reservee au plan video" >&2; exit 1; }

      # 0013 : le choix AFBC est par flux. Il doit publier le mode du CRTC sur
      # le hwdevice (afbc_mode), et seulement quand le flux fait exactement
      # cette taille ; sinon FFmpeg garde le P010 lineaire. Un patch applique a
      # moitie compilerait sans bruit (pas d'option posee, AFBC jamais choisi).
      grep -q 'av_dict_set(&deviceOpts, "afbc_mode"' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        || { echo "0013 : le mode AFBC n'est pas publie sur le hwdevice" >&2; exit 1; }
      grep -q 'static_cast<unsigned int>(hints.width) == modeWidth' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        || { echo "0013 : le mode n'est pas compare a la taille du flux" >&2; exit 1; }
      grep -q 'bool GetVideoMode(unsigned int& width, unsigned int& height) const' \
        xbmc/windowing/gbm/drm/DRMUtils.h \
        || { echo "0013 : GetVideoMode est absent de DRMUtils.h" >&2; exit 1; }
      grep -q 'm_mode->hdisplay' xbmc/windowing/gbm/drm/DRMUtils.cpp \
        || { echo "0013 : GetVideoMode ne lit pas le mode du CRTC" >&2; exit 1; }

      # 0015 : le correctif doit retirer l'epinglage dans le renderer DRMPRIME
      # natif, pas dans le GLES (qui garde sa propre logique de fence).
      grep -A12 'bool CRendererDRMPRIME::NeedBuffer(int index)' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        | grep -q 'return false;' \
        || { echo "0015 : le buffer affiche est encore epingle" >&2; exit 1; }

      # 0016 : le define doit etre a 12, sinon CRenderManager garde 6 files.
      grep -q '^#define NUM_BUFFERS 12' \
        xbmc/cores/VideoPlayer/VideoRenderers/BaseRenderer.h \
        || { echo "0016 : le pool de rendu n'est pas a 12" >&2; exit 1; }

      # 0014 : journaliser fourcc, taille, plans, modificateur, flags et les
      # quatre marges de crop juste avant drmModeAddFB2WithModifiers, point de
      # bascule du tampon decode vers le plan DRM. Un diff ne s applique plus
      # ici : 0007 et 0011 ont deja reecrit ce bloc (hunk en echec a la ligne
      # 117). Le saut de ligne vient d un ANSI-C quoting, car dans une chaine
      # Nix le \n reste litteral. Les quatre marges rendent visible un crop
      # bas/droit non nul (crop=0+0+0+554 sur le flux 3840x1606).
      substituteInPlace \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
        --replace-fail '  // add the video frame FB' \
        $'  CLog::Log(LOGINFO, "CVideoLayerBridgeDRMPRIME::Map fourcc=0x{:x} {}x{} planes={} modifier=0x{:x} flags=0x{:x} crop={}+{}+{}+{}", layer->format, buffer->GetWidth(), buffer->GetHeight(), layer->nb_planes, modifier[0], flags, buffer->GetXOffset(), buffer->GetYOffset(), buffer->GetRightOffset(), buffer->GetBottomOffset());\n  // add the video frame FB'
      grep -q 'VideoLayerBridgeDRMPRIME::Map fourcc=' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/VideoLayerBridgeDRMPRIME.cpp \
        || { echo "0014 : le journal AddFB2 est absent" >&2; exit 1; }

      # 0015 : la fabrique du renderer natif, ou le tampon 10 bits est refuse
      # avant Map(). En 10 bits, aucune ligne Map n apparait : Create() retourne
      # nullptr plus tot. On journalise le fourcc, le modificateur, la taille,
      # le verdict de la garde 0010 et la selection de plan.
      substituteInPlace \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        --replace-fail '    uint64_t modifier = desc->objects[0].format_modifier;' \
        $'    uint64_t modifier = desc->objects[0].format_modifier;\n\n    CLog::Log(LOGINFO,\n              "CRendererDRMPRIME::Create format=0x{:x} modifier=0x{:x} size={}x{} linear10={}",\n              format, modifier, buf->GetWidth(), buf->GetHeight(),\n              modifier == DRM_FORMAT_MOD_LINEAR &&\n                  (format == DRM_FORMAT_P010 || format == DRM_FORMAT_P210) &&\n                  buf->GetWidth() > 2560);'
      substituteInPlace \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        --replace-fail '    if (!drm->FindVideoPlane(format, modifier))' \
        $'    bool found = drm->FindVideoPlane(format, modifier);\n    CLog::Log(LOGINFO, "CRendererDRMPRIME::Create findPlane={}", found);\n    if (!found)'
      grep -q 'CRendererDRMPRIME::Create format=0x' \
        xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIME.cpp \
        || { echo "0015 : le journal de Create est absent" >&2; exit 1; }
      # Le 0017 garde false pour EAGAIN : s'il s'appliquait au mauvais endroit,
      # la boucle de réémission du paquet pourrait revenir sans bruit.
      grep -q 'if (m_sendPacketErrors++ == 0)' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        || { echo "0017 : le garde-fou AddData est absent" >&2; exit 1; }

      # Le 0012 (videoplayer) ajoute !m_bAbortOutput a la condition de log :
      # sans lui, chaque avortement d'attente au zapping journalise un faux
      # "timeout waiting for buffer".
      grep -q 'if (m_speed != DVD_PLAYSPEED_PAUSE && !m_bAbortOutput)' \
        xbmc/cores/VideoPlayer/VideoPlayerVideo.cpp \
        || { echo "0012 : le faux timeout sur avortement n'est pas filtre" >&2; exit 1; }

      # 0018/0019/0020 : backport des pools DRMPRIME de Kodi 22. Un patch
      # partiellement appliqué compilerait sans bruit mais laisserait
      # GetBuffer() dépendre du CVideoBufferManager de 21.3 (échec sur
      # changement de résolution). On vérifie les trois marqueurs ensemble.
      grep -q 'ctx->m_swVideoBufferPool->IsCompatible(avctx->pix_fmt, size)' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        || { echo "0018 : le pool logiciel n'est pas recréé sur changement de format/taille" >&2; exit 1; }
      ! grep -q 'GetVideoBufferManager().Get(avctx->pix_fmt, size, nullptr)' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        || { echo "0018 : GetBuffer() utilise encore le gestionnaire de buffers" >&2; exit 1; }
      grep -q 'std::shared_ptr<CVideoBufferPoolDRMPRIMEFFmpeg> m_hwVideoBufferPool;' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.h \
        || { echo "0019 : m_hwVideoBufferPool est absent" >&2; exit 1; }
      grep -q 'CVideoBufferDMA\* CVideoBufferPoolDMA::Get()' \
        xbmc/cores/VideoPlayer/Buffers/VideoBufferPoolDMA.cpp \
        || { echo "0019 : le retour concret du pool DMA est absent" >&2; exit 1; }
      grep -q 'CVideoBufferDRMPRIMEFFmpeg\* Get() override;' \
        xbmc/cores/VideoPlayer/Buffers/VideoBufferDRMPRIME.h \
        || { echo "0019 : le retour concret du pool DRMPRIME est absent" >&2; exit 1; }
      grep -A1 'if (!ctx->m_swVideoBufferPool->IsConfigured())' \
        xbmc/cores/VideoPlayer/DVDCodecs/Video/DVDVideoCodecDRMPRIME.cpp \
        | grep -q 'return -1;' \
        || { echo "0020 : le garde IsConfigured du pool logiciel est absent" >&2; exit 1; }
    '';

    # Kodi interroge ce repertoire au demarrage pour charger les addons ;
    # absent du packaging Nix, il laissait
    # "GetDirectory - Error getting .../lib/kodi/addons" dans kodi.log.
    postInstall = (old.postInstall or "") + ''
      mkdir -p $out/lib/kodi/addons

    '';

    # Élagage : bluez (télécommandes BT passent par le noyau/rc-core),
    # libplist (support iOS/USB → openssl ~6 Mo), lirc (les télécommandes
    # passent par rc-core/input, pas par le daemon lirc).
    buildInputs = builtins.filter (
      p:
      let
        n = lib.getName p;
      in
      n != "bluez" && n != "libplist" && n != "lirc"
    ) old.buildInputs;
  })
