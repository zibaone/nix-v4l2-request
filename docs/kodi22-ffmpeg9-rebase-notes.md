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
(4730 lignes, 26 fichiers). Verification :

```sh
sha256sum /home/meh/.hermes/profiles/havenos/cache/scratch/k22-src/ffmpeg-9.0.2.tar.xz
# 8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e  ...
mkdir -p /tmp/ff9 && tar xf ffmpeg-9.0.2.tar.xz -C /tmp/ff9 --strip-components=1
cd /tmp/ff9 && patch -p1 --dry-run --fuzz=0 < pkgs/spike-kodi22/ffmpeg9-patches/0001-v4l2-request-ffmpeg-9.0.2.patch
# 26 `checking file ...`, 0 `FAILED`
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

### Deuxieme bloquant reel du build Kodi 22 (x86_64, sans materiel) — ARRET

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
Conformement a la regle de non-forcage, **on s'arrete ici** : ni patch force,
ni nouvelle dependance ajoutee a l'aveugle ; la suite (integration `exiv2`,
puis build complet et banc H618 4K30 .28) reste a traiter.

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
4. Les 8 elements « a reecrire » du cote Kodi (7 patchs + 2 blocs en ligne,
   `0004` etant un simple offset) sont reecrits et verifies `fuzz=0` ; le garde
   `0015` de `de9c737` etait inverse et a ete corrige.
