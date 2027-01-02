# Notes de rebase — Kodi 22.0rc2-Piers + FFmpeg 9.0.2 + v4l2-request

**Statut : spike isole, non promu.** Aucun paquet livre modifie (`pkgs/ffmpeg-v4l2request`,
`pkgs/kodi`), aucun bump HavenOS, aucun deploiement, aucun `nix flake update`.

## Base et provenance

- Base zero-fuzz : `8a2e7ddd8b963a32a79b1e637dd3fbdfcff42c8e` (`fix/ffmpeg-series-fuzz0-20261225`),
  serie FFmpeg 6.1.6 `0001`–`0010` verifiee `patch -p1 --dry-run --fuzz=0` 10/10, CI ARM 51791286773 verte.
- Branche : `spike/kodi22-ffmpeg9-rebase-20261225` creee depuis `8a2e7dd` dans
  `/home/meh/.hermes/profiles/havenos/cache/scratch/wt-kodi22-rebase-us`.
- Cherry-picks sans conflit de `742416a`, `de9c737`, `4c61776` (branche
  `spike/kodi22-ffmpeg9-20261225`) : `6f079eb`, `02ec99e`, `feab71f`.
- Sources amont verifiees :
  - FFmpeg 9.0.2 : `sha256 8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e`
    (`/home/meh/.hermes/profiles/havenos/cache/scratch/k22-src/ffmpeg-9.0.2.tar.xz`).
  - Kodi `22.0rc2-Piers` (`d686683a55d5`) : `sha256 e704ca70bcccd41baf409f6d54119add52a03f34e6eea3f11c6304f1553b4397`.

## 1. Rebase FFmpeg : reproduction du resultat de Claude

### 1.1 Rebase 3 voies (2 conflits triviaux)

Arbre de travail de rebase : `/home/meh/.hermes/profiles/havenos/cache/scratch/ff9-rebase-us`
(repo git local avec trois commits : `aa064aa` FFmpeg 6.1.6 tarball, `603b30e` serie
`0001`–`0010` appliquee en `patch --fuzz=0`, `4a893b9` FFmpeg 9.0.2 vanille).
`git cherry-pick 603b30e` sur `4a893b9` = fusion 3 voies (base 6.1.6, notre 6.1.6
patche, amont 9.0.2) : **exactement 2 conflits**, tous deux triviaux :

1. `configure:7579-7588` : amont 9.0.2 a change la detection `vapoursynth`
   (`require_headers "vapoursynth/VSScript4.h …"` au lieu de `require_pkg_config`).
   Resolution : ajouter les 4 lignes `enabled v4l2_request && ...` avant la ligne
   `vapoursynth` amont, sans effacer cette derniere.
2. `libavcodec/hwconfig.h:80-86` : amont 9.0.2 a ajoute `HWACCEL_D3D12VA`.
   Resolution : conserver `HWACCEL_D3D12VA` **et** ajouter
   `HWACCEL_V4L2REQUEST(codec)` (`HW_CONFIG_HWACCEL(1,0,0, DRM_PRIME, DRM, ...)`).

En application directe `patch -p1 --dry-run --fuzz=0` de l'ancien `0001` sur 9.0.2,
21 hunks sont concernes (17 rejetes + 4 ignores) : `configure`, `libavcodec/Makefile`,
`h264_slice.c`, `hwaccels.h`, `hwconfig.h`, `vp9.c`, et `libavcodec/hevcdec.c` absent
(devenu `libavcodec/hevc/hevcdec.c`). Le rebase 3 voies les resorbe.

### 1.2 Adaptation des 6 fichiers nouveaux aux internes 9.0 (+57/-48)

Mesure : `git diff --stat 3f45c02` dans `ff9-rebase-us` (`3f45c02` = serie rebasee
avant adaptation) : **6 fichiers, +57/-48 lignes** (resultat de Claude : +55/-47,
ecart de 2 lignes dû au choix de `sh->data_offset` et au cast `%zu`).

| Fichier | Adaptation FFmpeg 9.0 | Erreur de compilation resolue |
|---|---|---|
| `libavcodec/v4l2_request.c` | `#include "libavutil/mem.h"` ; format `%zu` pour les 4 champs `AVFrame.crop_*` devenus `size_t` | `declaration implicite de av_mallocz/av_freep/av_free`, `-Wformat=` |
| `libavcodec/v4l2_request_h264.c` | `FFHWAccel.start_frame` 4 arguments (`av_unused const AVBufferRef *buf_ref`) | `initialisation ... pointeur incompatible` (6.1.6 : 3 args) |
| `libavcodec/v4l2_request_hevc.c` | `#include "hevc/hevcdec.h"` + `libavutil/mem.h` ; `h->ps.pps` → `h->pps`, `h->ps.sps` → `h->pps->sps`, `h->ref` → `h->cur_frame`, `h->DPB` → `h->layers[h->cur_layer].DPB`, `h->HEVClc->gb` → `sh->data_offset`, `frame->frame` → `frame->f`, `interlaced_frame` → `AV_FRAME_FLAG_INTERLACED`, champs `HEVCSPS` renommes (`separate_colour_plane`, `scaling_list_enabled`, `amp_enabled`, `pcm_enabled`, `pcm_loop_filter_disabled`, `long_term_ref_pics_present`, `temporal_mvp_enabled`, `strong_intra_smoothing_enabled`), `start_frame` 4 args | `hevcdec.h absent`, `HEVCFrame n'a pas de membre frame`, `AVFrame n'a pas de membre interlaced_frame`, `HEVCSPS n'a pas de membre ...`, `start_frame` |
| `libavcodec/v4l2_request_mpeg2.c` | `#include "mathops.h"` (`ff_zigzag_direct`) ; `current_picture_ptr` → `cur_pic.ptr`, `next_picture.f`/`last_picture.f` → `next_pic.ptr->f`/`last_pic.ptr->f` avec garde NULL ; `start_frame` 4 args | `MpegEncContext n'a pas de membre current_picture_ptr/next_picture/last_picture`, `ff_zigzag_direct non declare` |
| `libavcodec/v4l2_request_vp8.c` | `start_frame` 4 args | `initialisation ... pointeur incompatible` |
| `libavcodec/v4l2_request_vp9.c` | `#include "progressframe.h"`, `ThreadFrame` → `ProgressFrame`, `start_frame` 4 args | `nom de type ThreadFrame inconnu`, `start_frame` |

**Point non mentionne dans le plan ni dans le resultat de Claude** : le rebase 3 voies
a aussi ajoute **4 hunks dans `libavcodec/hevc/hevcdec.c`** (fichier deja present en
9.0.2, mais dont la liste `hw_configs` et `get_format()` n'exposaient plus
`CONFIG_HEVC_V4L2REQUEST_HWACCEL`). Sans ces 4 hunks, `hevc` ne declare aucune
hwconfig `DRM_PRIME` et le gate `hwconfig` echoue (`FAIL hevc: aucune hw config ...`).
Ils sont inclus dans le patch consolide (`libavcodec/hevc/hevcdec.c:569,606,638,4292`).

**5 hwaccels lies** : `nm libavcodec/libavcodec.a | grep ' D ff_.*_v4l2request_hwaccel'`
donne `ff_h264_v4l2request_hwaccel`, `ff_hevc_v4l2request_hwaccel`,
`ff_mpeg2_v4l2request_hwaccel`, `ff_vp8_v4l2request_hwaccel`,
`ff_vp9_v4l2request_hwaccel`.

### 1.3 Patch livre et gates reproductibles

La serie `0001`–`0010` + adaptations est consolidee en
`pkgs/spike-kodi22/ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch`
(4730 lignes, 25 fichiers). Verification :

```sh
sha256sum /home/meh/.hermes/profiles/havenos/cache/scratch/k22-src/ffmpeg-9.0.2.tar.xz
# 8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e  ...
mkdir -p /tmp/ff9 && tar xf ffmpeg-9.0.2.tar.xz -C /tmp/ff9 --strip-components=1
cd /tmp/ff9 && patch -p1 --dry-run --fuzz=0 < pkgs/spike-kodi22/ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch
# 25 `checking file ...`, 0 `FAILED`
```

Paquet isole : `pkgs/spike-kodi22/ffmpeg9-v4l2request.nix` (`ffmpeg-9-v4l2request-spike`,
`version = "9.0.2"`, `--enable-v4l2-request --enable-libudev`, `configureFlags`
filtrant `--disable-libcelt` et `--disable-libshaderc`). Cinq checks ajoutes dans
`flake.nix` et **reellement executes sur x86_64** :

| Commande | Resultat reel |
|---|---|
| `nix build -L .#packages.x86_64-linux.ffmpeg-9-v4l2request-spike` | `ffmpeg version 9.0.2`, `--enable-v4l2-request --enable-libudev --enable-libdrm` ; libavcodec 63.1.102 |
| `nix build -L .#checks.x86_64-linux.ffmpeg9-v4l2-errors` | `OK: T0-T22 synthetic error-state tests passed` |
| `nix build -L .#checks.x86_64-linux.ffmpeg9-hwconfig` | `OK h264: pix_fmt=drm_prime methods=HW_DEVICE_CTX device_type=drm` + `OK hevc: ...` |
| `nix build -L .#checks.x86_64-linux.ffmpeg9-afbc-fourcc` | passe (AS01/AS12 dans libavcodec, `afbc_mode` dans libavutil) |
| `nix build -L .#checks.x86_64-linux.ffmpeg9-afbc-hwdevice-opt` | `afbc_mode=3840x2160 -> 3840x2160`, `1920x1080 -> 1920x1080`, `(none) -> (null)`, `bogus -> (null)` |
| `nix build -L .#checks.x86_64-linux.ffmpeg9-afbc-selection` | `P010 before AS01 -> AS01`, `VOD 1606 dans 2160 -> 3840x1606 crop_right=0 crop_bottom=554`, `visible beyond capture -> refuse` |
| `nix build -L .#checks.x86_64-linux.formatting` | passe (`nixfmt --check`) |

## 2. Inventaire Kodi 22 patch par patch

Tous les patchs reecrites ont ete verifies en **application cumulative**
`patch -p1 --fuzz=0` sur `xbmc-22.0rc2-Piers` (14 patchs, 0 `FAILED`) et les
gardes `postPatch` ont ete executees sur cet arbre.

| Patch | Statut sur 22.0rc2 | Actions |
|---|---|---|
| `0001` v4l2request-hwdevice | **Devenu inutile** | `FindHWConfig()` amont (xbmc#25467) ; supprime de la serie 22 |
| `0002` useprimedecoder | Rebasable tel quel | conserve (offset +12) |
| `0003` garde `KODI_GBM_DISABLE_ASYNC_FENCE` | **Reecrit** (`kodi22-patches/`) | `WinSystemGbmEGLContext.cpp` : garde avant `HasExtension` + `SupportsFencing()`, log INFO |
| `0004` timeout Configure | Reecrit (offset +19) | `RenderManager.cpp:159` : `Wait(30000ms)` ; ligne de contexte `std::unique_lock lock(...)` (CTAD C++20) au lieu de `std::unique_lock<CCriticalSection>` |
| `0005` import sync file | **Reecrit** | `RendererDRMPRIMEGLES.cpp` : helper `ImportGPUFence(CEGLFence&, CVideoBufferDRMPRIME*)` appele sur les **2** chemins de `Render()` (YUV shader + OES) ; `NeedBuffer()` renvoie `false` |
| `0006` plane selection | **Devenu inutile** | `FindVideoPlane/FindGuiPlane(format, modifier)` amont (xbmc#24431) |
| `0007` crop offsets | **Reecrit** | 4 marges dans `VideoPicture`, `m_xOffset`..`m_bottomOffset`, `drmModeAddFB2WithModifiers(..., &fbId, ...)` (22 n'utilise plus `buffer->m_fb_id` dans `Map`), `SRC_X/SRC_Y << 16` |
| `0008` CRTC GUI actif | **Reecrit** | `DRMUtils.cpp:201` boucle `GetPossibleCrtcs(m_crtcs, m_crtc)` : filtre `m_encoder->GetCrtcId()` / `crtc->GetOffset() > 0` |
| `0009`, `0010`, `0013`, `0015`, `0016`, `0017` | Rebasables tels quels | conserves |
| `0011` fence de flip | **Reecrit** | `DRMAtomic.cpp` : `close(m_outFenceFd)` en tete de `DrmAtomicCommit`, `OUT_FENCE_PTR` hors du bloc `m_inFenceFd` sous `if (videoLayer)` ; `VideoLayerBridgeDRMPRIME::Acquire(buffer, fbId)` appelle `WaitFlipDone()` (`poll` 100 ms + `close`) |
| `0012` fence GUI bloquante | **Reecrit** | `CEGLFence::WaitSyncFence()` (`m_eglClientWaitSyncKHR` sorti du `#if EGL_ANDROID_native_fence_sync`), `blockingFence` dans `PresentRender()` avant `TrySwapBuffers()` |
| `0014` (en ligne `postPatch`) | **Reecrit** | journal `AddFB2` conserve sur `// add the video frame FB`, avec les 4 marges de crop |
| `0015` (en ligne `postPatch`) | **Reecrit** | `FindVideoPlane(format, modifier)` → `FindVideoAndGuiPlane(format, modifier, width, height)` (`RendererDRMPRIME.cpp:97`) |
| **Correction de garde** | `pkgs/spike-kodi22/default.nix:72` | la garde `awk` de `0015` de `de9c737` inversait `exit found ? 1 : 0` et **echouait quand le patch etait applique** ; corrigee en `exit found ? 0 : 1` |
| **Renforcement des gardes** | `pkgs/spike-kodi22/default.nix:66-86,105-114,161-164` | `needbuffer_check()` exige une unique instruction active (`return false;`, plus `(void)index;` pour `0015`) dans le corps de `NeedBuffer()` et rejette `IsSignaled`/`m_iLastRenderBuffer` ; `0005` exige en outre `DMA_BUF_SYNC_READ` et exactement 2 appels `ImportGPUFence(*buf.fence, buffer);` |

Verifiee par `needbuffer_check` sur arbre patche (sortie 0 pour 0005 et 0015)
et sur arbre 22.0rc2 non patche (sortie 1 pour les deux), plus un cas
synthetique avec `m_iLastRenderBuffer` suivi de `return false;` (sortie 1) :
l'ancien `grep -q 'return false;'` l'aurait accepte a tort.

`kodi-22-spike` est lie sur `ffmpeg-9-v4l2request-spike` (Kodi 22 `FindFFMPEG.cmake:302`
exige `REQUIRED_FFMPEG_VERSION 9.0.2`, libavcodec 63).

### Premier bloquant reel du build Kodi 22 (x86_64, sans materiel) — LEVE

`nix build -L .#packages.x86_64-linux.kodi-22-spike` : les 14 patchs et toutes
les gardes `postPatch` passent, CMake configure jusqu'a `CMakeLists.txt:303`, puis
echoue sur la dependance CrossGUID heritee des `cmakeFlags` de nixpkgs 21.3 :

```text
kodi> Package 'expat', required by 'fontconfig', not found   (x16)
kodi> CMake Error at cmake/modules/FindCrossGUID.cmake:102 (message):
kodi>   CrossGUID libraries were not found.  You may want to use
kodi>   -DENABLE_INTERNAL_CROSSGUID=ON
kodi> Call Stack (most recent call first):
kodi>   cmake/scripts/common/Macros.cmake:383 (find_package)
kodi>   cmake/scripts/common/Macros.cmake:395 (find_package_with_ver)
kodi>   CMakeLists.txt:303 (core_require_dep)
error: Cannot build '/nix/store/pyibjw7dczx4qav6zj2lb0fx3zpa8vwi-kodi-22.0rc2-Piers.drv'.
       Reason: builder failed with exit code 1.
```

Cause verifiee sur les sources extraites : `kodi-gbm` 21.3 force
`-DENABLE_INTERNAL_CROSSGUID=OFF` (`nixpkgs/pkgs/applications/video/kodi/unwrapped.nix:427`),
alors que Kodi 22 `CMakeLists.txt:246-247` exige `CrossGUID` et
`cmake/modules/FindCrossGUID.cmake:45-70` resout `crossguid-config.cmake` /
`crossguid.pc`, puis pose `HAVE_NEW_CROSSGUID` si `include/crossguid/guid.hpp`
est present (`xbmc/utils/StringUtils.cpp:21-22`). Passer `=ON` declencherait un
`ExternalProject_Add` avec telechargement reseau
(`cmake/scripts/common/ModuleHelpers.cmake:555`), impossible en sandbox Nix ;
`nixpkgs#crossguid` (0.2.2-unstable-2019-05-29, rev `ca1bf4b8`, identique a
`tools/depends/target/crossguid/CROSSGUID-VERSION` de Kodi 22) fournit deja
`crossguid-config.cmake` + `crossguid/guid.hpp`, et `expat` fournit `expat.pc`
requis par `fontconfig.pc`.

Correction dans `pkgs/spike-kodi22/default.nix` uniquement : `crossguid` et
`expat` ajoutes a `buildInputs`, `libcrossguid` (2016, `guid.h`) retire de
l'elagage. Apres `nix fmt` (`nixfmt`) et relance de
`nix build -L .#packages.x86_64-linux.kodi-22-spike` : **plus aucune erreur
CrossGUID ni `expat.pc`** ; les 14 patchs, `postPatch` et la resolution de
`CrossGUID` passent.

### Deuxieme bloquant reel du build Kodi 22 (x86_64, sans materiel) — LEVE

La meme commande echoue ensuite sur `Exiv2` (`/nix/store/83m62hmmllligcbkivzzgg2ycd936ssv-kodi-22.0rc2-Piers.drv`) :

```text
kodi> Package sysprof-capture-4 was not found in the pkg-config search path.
kodi> Package 'sysprof-capture-4', required by 'glib-2.0', not found   (x4)
kodi> CMake Error at cmake/modules/FindExiv2.cmake:131 (message):
kodi>   Could NOT find or build Exiv2 library.  You may want to try
kodi>   -DENABLE_INTERNAL_EXIV2=ON
kodi> Call Stack (most recent call first):
kodi>   cmake/scripts/common/Macros.cmake:383 (find_package)
kodi>   cmake/scripts/common/Macros.cmake:395 (find_package_with_ver)
kodi>   CMakeLists.txt:303 (core_require_dep)
kodi> -- Configuring incomplete, errors occurred!
error: Cannot build '/nix/store/83m62hmmllligcbkivzzgg2ycd936ssv-kodi-22.0rc2-Piers.drv'.
       Reason: builder failed with exit code 1.
```

Cause : Kodi 22 `CMakeLists.txt:248` ajoute `Exiv2` aux `required_deps`,
`CMakeLists.txt:126` laisse `ENABLE_INTERNAL_EXIV2` desactive par defaut, et
la closure `buildInputs` de `kodi-gbm` 21.3 ne contient pas `exiv2` (absent de
`nixpkgs/pkgs/applications/video/kodi/unwrapped.nix`). `nixpkgs#exiv2` est en
0.28.9, superieur a `tools/depends/target/exiv2/EXIV2-VERSION` (0.28.8).

**Comparaison exhaustive (une fois pour toutes)** de `CMakeLists.txt:246-269`
(`required_deps` : ASS, CrossGUID, Curl, Exiv2, FFMPEG, FlatBuffers, Fmt,
FreeType, FriBidi, Fstrcmp, HarfBuzz, Iconv, LibDvd, Lzo2, OpenSSL, PCRE2,
NlohmannJSON, Spdlog, Sqlite3, TagLib, TinyXML, TinyXML2, ZLIB) avec la
closure `buildInputs`/`nativeBuildInputs` de `kodi-gbm` 21.3
(`nix show-derivation .#packages.x86_64-linux.kodi-22-spike`) : trois
dependances requises manquaient — `exiv2` 0.28.9 (`exiv2Config.cmake`),
`pcre2` 10.49 (`libpcre2-8.pc`), `nlohmann_json` 3.12.0
(`nlohmann_jsonConfig.cmake`) ; `Fmt` 12.1.0 est deja procure par
`spdlog.propagatedBuildInputs`. `libsysprof-capture` (50.0) fournit
`sysprof-capture-4.pc` requis par `glib-2.0.pc:15` (`Requires.private`),
supprimant les 4 avertissements pkg-config. Aucune ne declenche
`ExternalProject_Add`.

Correction (tour 1) dans `pkgs/spike-kodi22/default.nix` uniquement :
`exiv2`, `pcre2`, `nlohmann_json`, `libsysprof-capture` ajoutes a
`buildInputs`. Relance `nix build -L .#packages.x86_64-linux.kodi-22-spike`
(`/nix/store/nfhlaad3wx0nrf1rlln5xyy42q9qc05f-kodi-22.0rc2-Piers.drv`) :
plus aucune erreur Exiv2, ni PCRE2, ni NlohmannJSON, ni `sysprof-capture-4` ;
le blocage se deplace sur `Meson`.

### Troisieme bloquant reel du build Kodi 22 (x86_64, sans materiel) — LEVE

```text
kodi> -- Building libdvdcss: (version "1.5.0")
kodi> CMake Error at /nix/store/v4m910fin3csvzhv8pq6aivvi6ghmzmp-cmake-4.1.6/share/cmake-4.1/Modules/FindPackageHandleStandardArgs.cmake:227 (message):
kodi>   Could NOT find Meson (missing: MESON_EXECUTABLE)
kodi> Call Stack (most recent call first):
kodi>   /nix/store/v4m910fin3csvzhv8pq6aivvi6ghmzmp-cmake-4.1.6/share/cmake-4.1/Modules/FindPackageHandleStandardArgs.cmake:591 (_FPHSA_FAILURE_MESSAGE)
kodi>   cmake/modules/buildtools/FindMeson.cmake:26 (find_package_handle_standard_args)
kodi>   cmake/modules/FindLibDvdCSS.cmake:16 (find_package)
kodi>   cmake/modules/FindLibDvdCSS.cmake:101:EVAL:2 (buildmacroLibDvdCSS)
kodi>   cmake/modules/FindLibDvdCSS.cmake:101 (cmake_language)
kodi>   cmake/scripts/common/ModuleHelpers.cmake:656 (find_package)
kodi>   cmake/modules/FindLibDvdRead.cmake:111 (check_dependency_build)
kodi>   cmake/scripts/common/ModuleHelpers.cmake:656 (find_package)
kodi>   cmake/modules/FindLibDvdNav.cmake:100 (check_dependency_build)
kodi>   cmake/scripts/common/ModuleHelpers.cmake:656 (find_package)
kodi>   cmake/modules/FindLibDvd.cmake:10 (find_package)
kodi>   cmake/scripts/common/Macros.cmake:383 (find_package)
kodi>   cmake/scripts/common/Macros.cmake:395 (find_package_with_ver)
kodi>   CMakeLists.txt:303 (core_require_dep)
kodi> -- Configuring incomplete, errors occurred!
error: Cannot build '/nix/store/nfhlaad3wx0nrf1rlln5xyy42q9qc05f-kodi-22.0rc2-Piers.drv'.
       Reason: builder failed with exit code 1.
```

Cause : Kodi 22 construit `libdvdcss`/`libdvdread`/`libdvdnav` en interne via
Meson + Ninja (`cmake/modules/FindLibDvdCSS.cmake:16-17`,
`cmake/modules/FindLibDvdRead.cmake:16-17`), la ou 21.3 utilisait autotools.

Correction (tour 2) dans `pkgs/spike-kodi22/default.nix` uniquement : `meson`
1.10.2 et `ninja` 1.13.2 ajoutes a `nativeBuildInputs`. Relance
(`/nix/store/dd5s3waxc547s7aww2yy20w8vr1s8dqp-kodi-22.0rc2-Piers.drv`) :
`-- Found Meson ... (found version "1.10.2")`,
`-- Found Ninja ... (found version "1.13.2")`,
`-- Building libdvdread: (version "7.0.1")`,
`-- Building libdvdnav: (version "7.0.0")`. Configure atteint alors
`xbmc/interfaces/swig/CMakeLists.txt`.

### Quatrieme bloquant reel du build Kodi 22 (x86_64, sans materiel) — ARRET

```text
kodi> Package xcb was not found in the pkg-config search path.
kodi> Perhaps you should add the directory containing `xcb.pc'
kodi> to the PKG_CONFIG_PATH environment variable
kodi> Package 'xcb', required by 'x11', not found   (x8)
kodi> CMake Error at xbmc/interfaces/swig/CMakeLists.txt:8 (message):
kodi>   The python bindings require SWIG 4.5.0 or newer (found 4.4.1).
kodi>   -DENABLE_INTERNAL_SWIG=ON builds a suitable one.
kodi>
kodi>
kodi> -- Configuring incomplete, errors occurred!
error: Cannot build '/nix/store/d29fzgb9ajgm9n7zibj3l6dd4g4nxcaq-kodi-22.0rc2-Piers.drv'.
       Reason: builder failed with exit code 1.
       Output paths:
         /nix/store/78wy2c29ckhqng3kh18ca7yqvakfyq7v-kodi-22.0rc2-Piers
```

Cause : `xbmc/interfaces/swig/CMakeLists.txt:4-9` exige `SWIG >= 4.5.0`
(`fix-swig-3535.cmake`), alors que le pin nixpkgs de ce flake fournit
`swig-4.4.1` (`-DSWIG_EXECUTABLE=.../swig-4.4.1/bin/swig`). Activer
`-DENABLE_INTERNAL_SWIG=ON` declencherait
`cmake/modules/buildtools/FindSWIG.cmake:39-64` → `BUILD_DEP_TARGET()`
(`cmake/scripts/common/ModuleHelpers.cmake:231-242`) et le telechargement
reseau de `swig-4.5.0.tar.gz`
(`tools/depends/native/swig/SWIG-VERSION:2`), impossible en sandbox Nix.
Les avertissements `xcb.pc` (`x11` → `xcb`, x8) ne sont pas fatal a ce stade.

Conformement a la regle d'arret (2 tours de dependances sans configure reussi,
et bloquant amont forcant SWIG 4.5.0 absent du pin), **on s'arrete ici** :
ni `-DENABLE_INTERNAL_SWIG=ON`, ni bump nixpkgs, ni paquet SWIG 4.5.0
artificial. Les gardes renforcees `0005`/`0015` passent sur cet arbre
(verification positive/negative documentee plus bas). La suite (SWIG 4.5.0,
compilation complete x86_64, etape CI ARM `kodi-22-spike`, banc H618 4K30
.28) reste a traiter ; **aucune etape CI spike n'a ete ajoutee** et aucun
nouveau run CI n'a ete lance, un tel job echouant au meme configure.

Verifications complemenaires sur `57201a4` :

- `nix flake check --system x86_64-linux` : **reussi** (`EXIT=0`, `all checks
  passed!`), y compris `checks.x86_64-linux.formatting` apres `nixfmt` du
  paquet spike.
- CI `gh workflow run build.yml --ref spike/kodi22-ffmpeg9-rebase-20261225` :
  run **51840789107**, conclusion `success` (`build-aarch64` 33m12s,
  `gate-x86_64` 10m17s). Ce workflow evalue `kodi-22-spike` via
  `nix flake check` mais ne le **compile pas** : il construit les paquets
  livres 21.3 / FFmpeg 6.1.6. Un CI vert ne prouve donc pas que
  `kodi-22-spike` configure.

Verifications sur l'etat final (apres les 2 tours de dependances et le
renforcement des gardes) :

- `nix flake check --system x86_64-linux` : **reussi** (`EXIT=0`,
  `all checks passed!`, dont `checks.x86_64-linux.formatting`).
- `nix build -L .#packages.x86_64-linux.kodi-22-spike` : **echoue** au
  configure sur `SWIG >= 4.5.0` (voir quatrieme bloquant) ; les 14 patchs
  `fuzz=0` et toutes les gardes `postPatch`, dont `0005`/`0015` renforcees,
  passent.
- Aucune etape `kodi-22-spike` ajoutee a `.github/workflows/build.yml`, aucun
  `gh workflow run` declenche sur cet etat, aucun paquet livre modifie.

## 3. Invariants preservés

- **EPERM non converti en EAGAIN** : le harnais T0-T22 (9 fonctions extraites par
  `slice_between`, marqueurs non assouplis) passe sur le `v4l2_request.c` rebase.
- **`failed` / `error_logged`** et **`capture_queued`** : intactes dans la machine
  d'etat, couvertes par T0-T22.
- **Pas de STREAMOFF injustifie** : identique a la serie 6.1.6 zero-fuzz (`8a2e7dd`).
- **AFBC 3840x1606 dans 3840x2160** : `crop_right=0 crop_bottom=554`, refuse de
  debordement, `afbc_mode` transporte par `av_hwdevice_ctx_create()`.
- **API FFmpeg 9 des 5 hwaccels** : `start_frame` 4 arguments, `HWACCEL_CAP_*`
  et `HW_CONFIG_HWACCEL(1,0,0, DRM_PRIME, DRM, ...)` inchanges.

## 4. Ecarts avec le plan `docs/kodi22-ffmpeg9-port-plan.md`

1. Le rebase FFmpeg 3 voies est **termine** (P0/P1 du plan) ; le patch est consolide
   en un fichier `0001` plutot que 10patchs separes, car les 10 patchs historiques
   se chevauchent sur `v4l2_request.c` et ne se decoupaient plus proprement apres
   fusion 3 voies.
2. `libavcodec/hevc/hevcdec.c` (+4 hunks) etait absent de l'inventaire initial :
   FFmpeg 9.0.2 avait retire `CONFIG_HEVC_V4L2REQUEST_HWACCEL` de `get_format()`
   et `hw_configs`, ce qui cassait silencieusement le gate `hevc`.
3. Le resultat de Claude annoncait +55/-47 sur 6 fichiers ; notre adaptation est
   +57/-48 (meme perimeter, `sh->data_offset` pour `data_byte_offset` et `%zu`
   sur les crops 9.0).
4. Les 9 elements « a reecrire » du cote Kodi (7 patchs + 2 blocs en ligne,
   `0004` etant un simple offset) sont reecrits et verifies `fuzz=0` ; le garde
   `0015` de `de9c737` etait inverse et a ete corrige, puis les gardes `0005`/
   `0015` ont ete renforcees.

## 5. Revue externe Claude et fermeture de l'angle mort du gate

- **Attribution CI** : le run **51832107838** (`success`, `gh run view
  51832107838 --json headSha` → `cd70a0878315c1367f01789df219106a93a2f763`)
  appartient au commit **`cd70a087`**, pas a `592752e5`. Le patch FFmpeg
  `pkgs/spike-kodi22/ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch`
  n'a **pas change** entre `cd70a087` et `592752e5`
  (`git diff --stat cd70a087..592752e -- pkgs/spike-kodi22/ffmpeg9-patches/` : vide).
- **Verdict Claude (revue externe, 2026-12-25)** : **OK** sur le patch
  FFmpeg 9.0.2 a `592752e5` (3 fichiers, +3/-4, aucun ecart de code ;
  confirme `%zu`, les 4 hunks `libavcodec/hevc/hevcdec.c`, les invariants
  T0-T22 / AFBC / DRM_PRIME sur les 5 codecs). Aucune correction de code requise.
- **Angle mort du gate ferme** (actions 1 et 2 de la revue) :
  - `pkgs/spike-kodi22/test-hwconfig.c` (utilise par
    `pkgs/spike-kodi22/ffmpeg9-v4l2request.nix:72`, `checks.*.ffmpeg9-hwconfig`)
    sonde desormais les **5 codecs** `h264`, `hevc`, `mpeg2`, `vp8`, `vp9`
    (au lieu de `h264`/`hevc` seuls). Le fichier livre
    `pkgs/ffmpeg-v4l2request/test-hwconfig.c` reste intact.
  - `postPatch` de `pkgs/spike-kodi22/ffmpeg9-v4l2request.nix:56-62` exige
    exactement **2** `*fmt++ = AV_PIX_FMT_DRM_PRIME;` dans
    `libavcodec/hevc/hevcdec.c` (les deux hunks `get_format()`), en plus de
    `HW_CONFIG_HWACCEL` : sans cette garde, `test-hwconfig` restait vert alors
    que `DRM_PRIME` n'etait plus propose au decodage HEVC.
  - Corrections de commentaires : `pkgs/spike-kodi22/ffmpeg9.nix:3-4`
    (21 hunks = 17 rejetes + 4 ignores), `flake.nix:139` (14 patchs Kodi).

### 5.1 Reduction du perimetre SWIG 4.5.1 (avant run CI final)

Le premier essai (`592752e`, `kodi22PkgsFor` avec `swig = 4.5.1` dans toute
l'instance nixpkgs + override `libapparmor`) faisait reconstruire la chaine
`swig → libcap-ng → util-linux-minimal → python3 → python3-env → ninja/llvm →
systemd → samba` : **4028 derivations** dans la closure, dont `llvm-21.1.8`
(4810 objets C++, > 2 h sous emulation x86 et incompatible avec le
`timeout-minutes: 150` du job CI ARM). Diagnostic par
`nix why-depends --derivation` / comparaison des references de drv.

Remplacement local (sans toucher au pin global ni aux paquets livres) :
- `flake.nix:25-43` : `swig451For` construit uniquement
  `pkgs/spike-kodi22/swig-4.5.1.nix` ; l'instance `pkgsFor` reste sur
  `swig-4.4.1`, donc `libapparmor` et le reste de la closure restent au cache
  (plus besoin de l'override `%new_copy_array`).
- `flake.nix:131-135` : `swig = swig451For system` passe au package spike.
- `pkgs/spike-kodi22/default.nix:251-257` : `cmakeFlags` filtre
  `-DSWIG_EXECUTABLE=` de `kodi-gbm` (`unwrapped.nix:432`) et pointe
  `-DSWIG_EXECUTABLE=${swig}/bin/swig`.
- `nix build --dry-run .#packages.x86_64-linux.kodi-22-spike` :
  **2 derivations a construire** (`ffmpeg9-v4l2request-spike` pour le nouveau
  `postPatch`, `kodi-22-spike`), contre ~4000 ; `nixfmt --check` : `EXIT=0`.

### 5.2 Premier bloquant de closure apres SWIG 4.5.1 : `LIBXSLT_LIBRARY-NOTFOUND`

`nix build -L .#packages.x86_64-linux.kodi-22-spike` sur le configure SWIG
4.5.1 : `-- XSLT enabled: Yes`, `configurePhase` reussi (85.8 s), puis
`ninja: error: 'LIBXSLT_LIBRARY-NOTFOUND', needed by 'kodi.bin', missing and
no known rule to make it` (`kodi22-x86-build4.log:9345`).

Cause : `libxslt-1.1.45-dev/lib/cmake/libxslt/libxslt-config.cmake` calcule
`PACKAGE_PREFIX_DIR` depuis le output `-dev` (qui n'a que `cmake/` et
`pkgconfig/`), puis `find_library(LIBXSLT_LIBRARY NAMES xslt HINTS
${LIBXSLT_LIBRARY_DIR} NO_DEFAULT_PATH)` → `LIBXSLT_LIBRARY-NOTFOUND`.
`FindXSLT.cmake:88` cree l'alias `kodi::XSLT` vers `LibXslt::LibXslt`, ce qui
propage le chemin invalide a `kodi.bin`.

Correctif (tour 1/2, spike uniquement,
`pkgs/spike-kodi22/default.nix:35,256-266`) : `libxslt` ajoute aux arguments,
`-DLIBXSLT_LIBRARY=${lib.getLib libxslt}/lib/libxslt.so` et
`-DLIBXSLT_EXSLT_LIBRARY=${lib.getLib libxslt}/lib/libexslt.so` dans
`cmakeFlags` (output `out` de libxslt, qui contient les `.so`).

### 5.3 Deuxieme bloquant de closure : telechargements libdvd* en sandbox

`kodi22-x86-build5.log` : `-- Packing curial.xbt ...` puis
`[104/1924] Fetching libdvdcss-1.5.0.tar.bz2` et
`Download of https://mirrors.kodi.tv/build-deps/sources/libdvdcss-1.5.0.tar.bz2
failed ("Could not resolve hostname")` (5 essais, `FAILED: ... download-retry`).
Kodi 22 construit `libdvdcss`/`libdvdread`/`libdvdnav` en interne via
`FindLibDvd{CSS,Read,Nav}.cmake` → `BUILD_DEP_TARGET()` →
`DownloadWithRetry.cmake`, reseau interdit en sandbox Nix. Les drapeaux
`-Dlibdvdcss_URL=...` de `kodi-gbm` 21.3 sont ignores par Kodi 22 (CMake les
signale « not used by the project »).

Correctif (tour 2/2, `pkgs/spike-kodi22/default.nix:36-56,286-290`) : les 3
archives sont prefetch hors sandbox par `fetchurl` avec les SHA512 exacts de
`tools/depends/target/libdvd*/LIBDVD*-VERSION` (1.5.0 / 7.0.1 / 7.0.0), puis
`-DLIBDVDCSS_FULL_URL=file://…`, `-DLIBDVDREAD_FULL_URL=file://…`,
`-DLIBDVDNAV_FULL_URL=file://…` (la branche `*_FULL_URL` de
`ModuleHelpers.cmake:238` n'est pas re-ecrite par
`get_filename_component(... ABSOLUTE)`, contrairement a `*_URL`).

Apres ce correctif, `kodi22-x86-build6.log` atteint **1924/1924**
(`[1924/1924] Linking CXX executable kodi.bin`, `buildPhase completed in
16 minutes 10 seconds`, y compris `build/swig/libpython_binding.a` et les 3
dependances internes libdvd*) puis echoue uniquement dans `checkPhase` :
`make: *** No rule to make target 'kodi-test'. Stop.` (cible heredee de
`kodi-gbm` 21.3, absente du build CMake/Ninja 22). Correctif final
(`pkgs/spike-kodi22/default.nix:293-303`) : neutraliser
uniquement `checkPhase` (tout en gardant `doCheck = true`, sinon
`nativeCheckInputs` / `gtest` disparait et `FindGtest.cmake:75` echoue au
configure). Les gardes restent couvertes par `checks.*.ffmpeg9-*` et `postPatch`.


### Collecte des sondes C `AFBC-DIAG-*` (branche `diag/afbc-drm-descriptor-20270102`)

`<loglevel>1</loglevel>` est obligatoire dans `advancedsettings.xml` :
`xbmc/cores/FFmpeg.cpp:97` retourne avant tout `av_log` (y compris
`AV_LOG_WARNING`) quand `m_logLevel <= LOG_LEVEL_NORMAL`. Sans cette
élévation, les sondes `AFBC-DIAG-DESC` côté FFmpeg sont muettes et la
corrélation FFmpeg↔Kodi est impossible.

Chaque image décodée dans le couple FFmpeg v4l2-request / Kodi reconstruit
ensemble porte un identifiant monotone `img=` attaché au
`V4L2RequestDescriptor` et propagé dans `AVDRMFrameDescriptor.diag_image_id`.
Ce champ est initialisé à zéro par `av_buffer_allocz()` dans ce couple, puis
renseigné par le décodeur v4l2-request. Les producteurs externes de
`AV_PIX_FMT_DRM_PRIME` ne sont pas tenus de le renseigner : `img=0` signifie
identité inconnue. Une image avec `img=0` ne produit aucune ligne de sonde et
ne consomme aucun budget.

L'identifiant est relevé à `geometry`, `finalized`, `fifo` (sortie de
`av_container_fifo_read`), `picture`, `descriptor`/`cache`/`AddFB2` et `plane`.
La sonde `commit` retrouve l'identifiant par le `FB_ID` vidéo mémorisé lors de
`PrepareBuffer()`. La jointure se fait d'abord sur `img=`, puis par comparaison
de la signature géométrique `sig=`, de la signature DRM seule `sig_drm=` et
de l'identité DMA-BUF `(dev, ino)`.

L'échantillonnage prend une seule décision par image, partagée entre les
sondes FFmpeg et Kodi à partir de `img=`. `GLOBAL_CAP = 96` est un budget de
décisions par image : au plus 96 images distinctes sont échantillonnées.
Chaque image retenue peut produire plusieurs lignes de détail. Les sondes
gardent 64 décisions récentes en anneau ; évincer une entrée ne recrédite
jamais le budget global. Une identité nulle ne crée pas d'entrée.

Sur `commit`, `gui_fb` et `video_fb` désignent les `FB_ID` effectifs des plans
GUI et vidéo dans la requête finalement soumise, distincts de `commit_fb_id`
(le FB GBM passé en argument). `video_src_*` décrit les valeurs et la présence
des propriétés `SRC_*` de `m_video_plane`; `submitted_src_*` décrit celles du
plan de sortie `outputPlane`. Les champs `test_ret`, `test_errno` et `fallback`
documentent le test `TEST_ONLY` et son éventuel repli.
