# Plan de port — Kodi 22.0rc2-Piers + FFmpeg 9.0.2 + v4l2-request

**Statut : préparation uniquement.** Aucun déploiement, aucune promotion, aucun bump de
HavenOS. Base d'inventaire : commit `9c9cefe76580ca8c5487d466d635578815ae90a8`
(`fix/eperm-selective-20261225`, lignée H618 `.28` 4K30), veille du 2026-12-15
(`HavenOS/HANDOFF.md:7214-7224`).

## 1. Constats vérifiés sur les sources amont

Sources téléchargées et testées localement (hors worktree, dans le scratch) :

| Source | URL | sha256 |
|---|---|---|
| Kodi `22.0rc2-Piers` (`d686683a55d5`) | `https://github.com/xbmc/xbmc/archive/refs/tags/22.0rc2-Piers.tar.gz` | `e704ca70bcccd41baf409f6d54119add52a03f34e6eea3f11c6304f1553b4397` |
| FFmpeg `9.0.2` | `https://ffmpeg.org/releases/ffmpeg-9.0.2.tar.xz` | `8c3850283eb25fa026482078a04051e0be17347b09ef81a0849bec15a96e002e` |

Méthode : `patch -p1 --dry-run --fuzz=0` (et application cumulative des patchs
qui passent) sur les deux arbres amont. Les statuts ci-dessous sont des résultats
d'exécution, pas des estimations.

Couplage obligatoire : `xbmc-22.0rc2-Piers/cmake/modules/FindFFMPEG.cmake:302`
exige `REQUIRED_FFMPEG_VERSION 9.0.2` (compatibilité API minimale 7.0.0). Kodi 22
ne peut donc pas conserver FFmpeg 6.1.6 (libavcodec 60) : les deux composants
doivent basculer ensemble. Kodi 22 compile en C++20
(`cmake/scripts/common/CompilerSettings.cmake:2`).

Ce qui est **déjà amont** dans Kodi 22 :

- `FindHWConfig()` (`DVDVideoCodecDRMPRIME.cpp:164`) accepte toute hw config
  `HW_DEVICE_CTX` ou `INTERNAL` dont le `pix_fmt` est supporté (DRM_PRIME inclus) :
  xbmc#25467 est mergé → **0001 devenu inutile** (le rebase est détecté « Reversed
  (or previously applied) »).
- `FindVideoPlane(format, modifier)` et `FindGuiPlane(format, modifier)`
  (`DRMUtils.h:72-73`, `DRMUtils.cpp:159,232`) : xbmc#24431 est mergé → l'essentiel
  de **0006** est amont ; les ajustements C++17 (`std::optional<std::array<…>>`)
  sont caducs en C++20.
- `settings/linux.xml:176,183,195` : `videoplayer.useprimedecoder`,
  `videoplayer.useprimedecoderforhw` et `useprimerenderer` existent toujours, mais
  il y a désormais **deux** interrupteurs de décodage PRIME ; ne pas confondre
  0002 (`useprimedecoder=true`) et l'amont `FindHWConfig()` qui lit
  `useprimedecoderforhw`.
- `DRMAtomic.cpp:112` demande `OUT_FENCE_PTR` **dans** `if (m_inFenceFd != -1)` et
  ne ferme toujours pas `m_outFenceFd` : la lacune de **0011** est intacte.
- `CDVDVideoCodecDRMPRIME::AddData()` (`DVDVideoCodecDRMPRIME.cpp:414-465`)
  renvoie toujours `false` sur toute erreur `avcodec_send_packet()` autre qu'
  `AVERROR_EOF`/`AVERROR_INVALIDDATA` → la boucle EPERM de **0017** reste requise.

### Note sur les effectifs de la série

Le mémo de veille parle de « 9 patchs FFmpeg » et « 11 patchs Kodi (0001–0011) ».
À `9c9cefe`, l'arbre contient en réalité **10** fichiers FFmpeg (`0001`–`0010`,
`0010` ajouté par `9194e6e`) et **16** fichiers Kodi (`0001`–`0013`, `0015`–`0017`)
plus **deux blocs d'instrumentation en ligne** dans `pkgs/kodi/default.nix`
(commentés « 0014 » et « 0015 » dans le `postPatch`). L'inventaire ci-dessous couvre
la série complète pour éviter de laisser un correctif H618 en arrière.

## 2. Décision d'architecture : quelle base FFmpeg 9 ?

Deux bases sont possibles, vérifiées contre FFmpeg 9.0.2 :

**Option A (recommandée) — rebaser notre série historique `HW_CONFIG_HWACCEL(1,0,0, DRM_PRIME, DRM, …)`.**
Les 10 patchs portent la machine d'état EPERM (`failed`, `error_logged`,
`output_streaming`, `capture_streaming`, `capture_queued`) dans `v4l2_request.c/.h`,
les règles AFBC H618 (`afbc_mode`, géométrie visible, rectangle COMPOSE), NV12M,
la sonde VP9 10 bits et `MAX_SLICES=800`. Le harnais T0–T22
(`tests/test-v4l2-request-errors.py`) extrait littéralement 9 fonctions par
marqueurs de `libavcodec/v4l2_request.c` : cette option **préserve T0–T22 et les
correctifs 4K30 `.28` sans les réécrire**. Coût : adaptations FFmpeg 9 listées
ci-dessous.

**Option B (convergence amont, à traiter en second temps) — migrer vers la série
LibreELEC / FFmpeg PR 20847** (`AV_HWDEVICE_TYPE_V4L2REQUEST` +
`AVV4L2RequestFramesContext`, 13 sous-patchs dans
`LibreELEC.tv/packages/multimedia/ffmpeg/patches/v4l2-request/0001-v4l2-request.patch`).
Test mesuré : cette série **ne s'applique pas non plus sur FFmpeg 9.0.2 vanille**
(échecs `configure`, `libavcodec/Makefile`, fichiers absents), car LibreELEC la
pose sur sa branche `chewitt/ffmpeg:armsoc-9.0.2` (FFmpeg 9.0.2 + commits Amlogic).
Elle changerait totalement l'architecture du hwaccel : T0–T22, `afbc_mode` et
`test-hwconfig.c` devraient être réécrits sur `hwcontext_v4l2request.c`. Intérêt :
alignement avec Kodi 22 + amont ; coût nettement supérieur et risque élevé sur la
stabilité 4K30 livrée.

**Recommandation : Option A pour le port `.28` → Kodi 22, Option B comme chantier
distinct après validation matérielle.** Le contrat `DRM_PRIME` / `HW_DEVICE_CTX`
de l'Option A est accepté par `FindHWConfig()` de Kodi 22 (désormais plus laxiste
qu'en 21.3), donc aucun obstacle côté Kodi.

## 3. Inventaire FFmpeg — patch par patch

Base testée : FFmpeg 9.0.2 vanille. En application directe, `0001` échoue sur
**21 hunks concernés** (17 rejetés + 4 ignorés, mesurés en rebase 3 voies par
Claude le 2026-12-25) : `configure`, `libavcodec/Makefile`, `h264_slice.c`,
`hwaccels.h`, `hwconfig.h`, `vp9.c`, et `libavcodec/hevcdec.c` **absent** →
`libavcodec/hevc/hevcdec.c`. Le décompte initial de « 17 hunks » ne comptait pas
les 4 hunks ignorés ; en rebase 3 voies, toute la série `0001`–`0010` passe avec
2 conflits triviaux, le travail réel étant l'adaptation des fichiers *nouveaux*
aux structures internes 9.0 (notamment HEVC). Aucun des patchs `0002`–`0010` ne
s'applique seul avant le rebase de `0001` (ils modifient les fichiers créés ou
patchés par `0001`).

| Patch | Rôle | Statut sur 9.0.2 | Cause précise / travail | Effort |
|---|---|---|---|---|
| `0001-v4l2-request-ffmpeg-6.1.6.patch` (5569 l.) | Jeu LibreELEC v4l2-request + **machine d'état EPERM T0–T22** | **À réécrire / rebaser lourd** | `configure` (6 hunks échoués : options/deps), `libavcodec/Makefile` (5 hunks), `libavcodec/hevcdec.c` **absent** → `libavcodec/hevc/hevcdec.c`, `hwaccels.h` / `hwconfig.h` / `HWACCEL_MAX` de `h264_slice.c` et `vp9.c` (listes de hwaccels 9.0), **API `FFHWAccel.start_frame` passée à 4 arguments** `(avctx, buf_ref, buf, buf_size)` (9.0 `hwaccel_internal.h:51`), internes H.264/HEVC/VP9. Les fichiers *nouveaux* `v4l2_request*.c/.h`, `libavutil/buffer.*`, `hwcontext_drm.c` s'ajoutent textuellement, mais les 5 hwaccels ne compilent pas sans adaptation des signatures. Conserver **à l'identique** la logique `failed`/`error_logged`/STREAMON-STREAMOFF/`capture_queued`. | 3–5 j |
| `0002-v4l2-request-nv12m-capture.patch` | Capture multi-plan NV12M (Amlogic GXL/GXM), + correctifs EPERM de `9c9cefe` | **Rebasable après 0001** | Touche `v4l2_request.c/.h` ; dépend des lignes de `0001`. Vérifier les 2 hunks EPERM ajoutés par `9c9cefe`. | 0,25 j |
| `0003-v4l2-request-vp9-probe-descriptor.patch` | Sonde VP9 avec descripteur 8 bits valide (meson-amvdec) | **À réécrire** | `0007` le remplace pour cedrus (descripteur 10 bits neutre) ; sur la base 9, ne conserver que `0007` ou fusionner les deux (sans régression GXL). | 0,25 j |
| `0004-v4l2-request-hevc-max-slices.patch` | `MAX_SLICES` 600 → 800 (meson-amvdec) | **Rebasable après 0001** | Un hunk sur `v4l2_request_hevc.c` (fichier créé par `0001`). | 0,1 j |
| `0005-v4l2-request-afbc-mode-par-flux.patch` | `afbc_mode=WxH` sur le hwdevice DRM, sélection par taille affichée, `V4L2_REQUEST_AFBC` ne veto plus un mode publié | **Rebasable après 0001** | Touche `v4l2_request.c`, `hwcontext_drm.c/.h`. Le test `afbc-hwdevice-opt` doit continuer de prouver la copie `afbc_mode` → `AVDRMDeviceContext`. | 0,5 j |
| `0006-v4l2-request-afbc-select-helper.patch` | Extraction pure `v4l2_request_afbc.h` pour le test `afbc-selection` | **Rebasable après 0005** | Touche `libavcodec/Makefile`, `v4l2_request.c`, nouveau `v4l2_request_afbc.h`. Indispensable au gate CI sans matériel. | 0,25 j |
| `0007-v4l2-request-vp9-probe-10bit.patch` | Sonde VP9 10 bits/4:2:0 (cedrus latche `bit_depth`) | **Rebasable après 0001** | Un hunk sur `v4l2_request_vp9.c` ; fusion avec `0003` à arbitrer. | 0,25 j |
| `0008-v4l2-request-afbc-visible-geometry.patch` | `avctx->width/height` + `crop_right/crop_bottom`, sélection taille affichée, + correctifs EPERM de `9c9cefe` | **Rebasable après 0005/0006** | `v4l2_request.c` + `v4l2_request_afbc.h`. Vérifier le hunk EPERM de `9c9cefe` et le test `afbc-selection` (cas 3840×1606 dans 3840×2160 → `crop_bottom=554`). | 0,5 j |
| `0009-v4l2-request-afbc-buffer-suit-le-mode.patch` | `S_FMT` AFBC aligné sur le mode du CRTC (stries horizontales si non) | **Rebasable après 0008** | `v4l2_request.c`. | 0,25 j |
| `0010-v4l2-request-afbc-compose.patch` | Lecture `COMPOSE`/`BOUNDS` noyau pour H.265 AFBC (décalage de 4 lignes) | **Rebasable après 0008** | `v4l2_request.c` ; sur 9.0.2 vanille, 11 hunks sur 12 passent en contexte mais le premier échoue : à réappliquer dans l'ordre de la série. | 0,25 j |

**Total FFmpeg : ~5,5–7,5 j** (hors compilation/tests matériel). Point d'arrêt
technique actuel : `0001` ; tant qu'il n'est pas rebasé, la série entière est
inappliquable.

## 4. Inventaire Kodi — patch par patch

Base testée : `xbmc-22.0rc2-Piers` (`d686683a55d5`). Les colonnes « isolement »
et « cumul » donnent le résultat `patch -p1 --dry-run --fuzz=0 --forward` ; les
patchs marqués OK ont été appliqués au fur et à mesure pour le test cumulé.

| Patch | Rôle | Statut sur 22.0rc2 | Cause précise / travail | Effort |
|---|---|---|---|---|
| `0001-DVDVideoCodecDRMPRIME-v4l2request-hwdevice.patch` | `FindHWConfig()` accepte DRM_PRIME sans `device_type == DRM` (xbmc#25467) | **Devenu inutile** | `patch` détecte « Reversed (or previously applied) » : mergé amont. **Supprimer** de la série 22. | 0 |
| `0002-linux-default-useprimedecoder.patch` | `videoplayer.useprimedecoder = true` | **Rebasable tel quel** | OK isolement et cumul. Attention : `useprimedecoderforhw` est un réglage distinct en 22 ; vérifier le défaut amont de ce dernier. | 0,1 j |
| `0003-gbm-async-fence-disable-env.patch` | Garde `KODI_GBM_DISABLE_ASYNC_FENCE` (fuite de fd sur panfrost/H618) | **À réécrire (petit)** | Hunk 1 OK (offset +1), hunk 2 échoue : `WinSystemGbmEGLContext.cpp:57-70` a été réécrit (`CEGLUtils::HasExtension` + `m_DRM->SupportsFencing()`). Réinsérer la garde avant création de `m_eglFence`. Indispensable : sinon `EGL_BAD_DISPLAY` après ~40 min. | 0,25 j |
| `0004-renderer-configure-timeout.patch` | `m_stateEvent.Wait(1000ms)` → `30000ms` | **Rebasable tel quel** | 1 hunk échoue uniquement sur offset : ligne 137 → 159 (`RenderManager.cpp`). Décalage mécanique. | 0,1 j |
| `0005-drmprime-import-sync-file.patch` | Import `DMA_BUF_IOCTL_IMPORT_SYNC_FILE` de la fence GPU dans le dma-buf | **À réécrire (moyen)** | Hunks 1 et 2 OK (offsets +4/+155), hunk 3 échoue vers `Render()` (déplacé ligne 449, deux chemins de rendu en 22). Adapter l'injection à `CRendererDRMPRIMEGLES::Render(unsigned int flags, int index)` et au `postPatch` de vérification. | 0,5 j |
| `0006-gbm-dynamic-plane-selection.patch` | Backport xbmc#24431 : `FindVideoPlane(format, modifier)`, `GetRangePropertyLimits`, `FindGuiPlane` | **Devenu inutile (en majeure partie)** | `FindVideoPlane(format, modifier)`, `FindGuiPlane(format, modifier)` et le filtrage par CRTC sont amont (`DRMUtils.h:72-73`, `DRMUtils.cpp:159,232`) ; le `std::optional<std::array<…>>` C++17 n'a plus lieu d'être en C++20. Vérifier si `DRMObject::GetRangePropertyLimits` existe déjà (à confirmer) avant de supprimer totalement. | 0,25 j (audit) |
| `0007-drmprime-crop-offsets.patch` | `m_xOffset/m_yOffset`, `SRC_X/SRC_Y` depuis le crop AFBC | **À réécrire / rebaser** | 4 hunks sur 6 passent, 2 échouent (`DVDVideoCodecDRMPRIME.cpp:118`, `VideoLayerBridgeDRMPRIME.cpp:188`) ; `m_xOffset` reste absent de `DVDVideoCodec.h` en 22 → le correctif AFBC est **toujours nécessaire**. Réécrire l'alimentation depuis `SetPictureParams()` et le calcul `SRC_X`. Mettre à jour les gardes `postPatch`. | 0,5 j |
| `0008-gbm-gui-plane-active-crtc.patch` | Restreindre `FindGuiPlane()` au CRTC du connecteur (H616 : 2 mixers, 1 HDMI) | **À réécrire** | `FindGuiPlane` amont itère désormais `m_encoder->GetPossibleCrtcs(m_crtcs, m_crtc)` et utilise `plane->Check(…, crtc, …)` (`DRMUtils.cpp:201-227`) : l'ancien hunk ne s'applique plus. Réintroduire le filtre `m_encoder->GetCrtcId()` / `crtc_offset > 0` dans la nouvelle boucle, sinon risque de GUI sur CRTC 66 sans sortie et de `flip_done timed out`. | 0,5 j |
| `0009-drmprime-preferer-plan-natif.patch` | Enregistrer `CRendererDRMPRIME` avant `CRendererDRMPRIMEGLES`, défaut `useprimerenderer=0` | **Rebasable tel quel** | OK isolement et cumul ; vérifier l'ordre d'enregistrement dans `WinSystemGbmGLESContext.cpp` (gardes `postPatch` à conserver). | 0,1 j |
| `0010-drmprime-10bits-large-vers-gles.patch` | 10 bits linéaire > 2560 renvoyé au GLES (scaler VI) | **Rebasable tel quel** | OK isolement et cumul ; AFBC exclu du garde-fou, à conserver pour 4K10. | 0,1 j |
| `0011-drmprime-fence-de-flip.patch` | `OUT_FENCE_PTR` systématique, `WaitFlipDone()` avant restitution du buffer | **À réécrire** | 3 hunks sur 4 échouent (`DRMAtomic.cpp:65,112`, `VideoLayerBridgeDRMPRIME.cpp:44`). 22 a `OUT_FENCE_PTR` uniquement sous `if (m_inFenceFd != -1)` et ne ferme pas `m_outFenceFd` ; la file `m_atomicRequestQueue` est nouvelle. Réécrire la demande hors du bloc `m_inFenceFd`, le drain `close(m_outFenceFd)` et l'attente bornée dans `Acquire()`. | 1 j |
| `0012-gbm-gui-blocking-fence.patch` | Attente de la fence GPU avant présentation du plan GUI | **À réécrire** | Hunk 1 OK, hunk 2 échoue (`WinSystemGbmGLESContext.cpp:145`) ; `CEGLFence` 22 a `CreateKMSFence`/`CreateGPUFence`/`WaitSyncGPU`/`WaitSyncCPU`. Réécrire sur l'API 22. | 0,5 j |
| `0013-drmprime-afbc-mode-par-flux.patch` | Publier le mode CRTC sur le hwdevice DRM (`afbc_mode`) | **Rebasable tel quel** | OK isolement et cumul. **Couplé à FFmpeg `0005`** : inutile / inerte tant que `0005` n'est pas porté. | 0,1 j |
| `0014` (en ligne `postPatch`) | Journal `AddFB2` (fourcc, taille, plans, modificateur, crop) | **À réécrire (en ligne)** | `substituteInPlace` sur `// add the video frame FB` dans `VideoLayerBridgeDRMPRIME.cpp` ; à vérifier après réécriture de `0007`/`0011`. | 0,25 j |
| `0015` (en ligne `postPatch`) | Journal `CRendererDRMPRIME::Create` (format, modificateur, `linear10`, `findPlane`) | **À réécrire (en ligne)** | `substituteInPlace` sur `uint64_t modifier = desc->objects[0].format_modifier;` et `if (!drm->FindVideoPlane(format, modifier))` ; vérifier les deux chaînes en 22. | 0,25 j |
| `0015-drmprime-ne-pas-epingle-le-buffer.patch` | `NeedBuffer()` ne retient pas le buffer affiché | **Rebasable tel quel** | OK isolement et cumul. | 0,05 j |
| `0016-pool-rendu-12.patch` | `NUM_BUFFERS` 6 → 12 | **Rebasable tel quel** | OK isolement et cumul ; à réévaluer avec les nouveaux pools 22 (`m_hwVideoBufferPool`, `CVideoBufferPoolDMA`, commits `cfd5fdb03ac1`, `76f18da8e2d2`, `ff6429871e6e`). | 0,1 j |
| `0017-drmprime-adddata-no-loop.patch` | `AddData()` ne renvoie plus `false` sur `-EPERM` (boucle infinie 56838) | **Rebasable tel quel** | OK isolement et cumul ; `git apply --check` sur `22.0rc2-Piers` déjà validé dans `HavenOS/HANDOFF.md:7949`. **Indispensable** : amont 22 garde le même `AddData`. | 0,1 j |

**Total Kodi : ~4,5–6 j** (dont ~1,5 j de réécritures de fencing/CRTC/crop).
Les 7 patchs réellement applicables tels quels sur 22.0rc2 sont :
`0002`, `0009`, `0010`, `0013`, `0015`, `0016`, `0017` (cumul vérifié sans conflit).

## 5. Estimation globale et séquencement

| Phase | Contenu | Effort |
|---|---|---|
| P0 | Rebase FFmpeg `0001` (configure, Makefile, `FFHWAccel.start_frame` 4 args, `hevc/hevcdec.c`, hwaccels) | 3–5 j |
| P1 | Réapplication `0002`–`0010` + vérification T0–T22 et `afbc-selection` | 1,5–2 j |
| P2 | Port Kodi `0003`, `0004`, `0005`, `0007`, `0008`, `0011`, `0012` + instrumentation 0014/0015 | 3–4 j |
| P3 | Intégration Nix (bump `src`, `postPatch`, `flake.nix`, `nix flake check`) + banc H618 4K30 | 2–3 j |
| **Total** | | **~10–14 j** |

Dépendances critiques : `0013` (Kodi) ↔ `0005` (FFmpeg) ; `0007`/`0011` (Kodi) ↔
`0008`/`0010` (FFmpeg) ; `0017` (Kodi) ↔ `0001` (FFmpeg, EPERM).

## 6. Risques pour `.28` 4K30 et EPERM T0–T22

1. **Régression 4K30 stable `.28` (`x0h08yd8…`)** : toute perte de `0003`
   (fuites de fences EGL → `EGL_BAD_DISPLAY` en ~40 min), `0008`/`0009` (choix du
   mauvais CRTC ou du renderer EGL → AFBC refusé), `0010` (10 bits large → lignes
   chaotiques du scaler VI), `0007`+`0008`/`0009` FFmpeg (crop et `S_FMT` AFBC →
   stries, zone rose sur VOD 3840×1606 dans un mode 4K) ou `0011` (buffer rendu
   avant flip → déchirure/écriture concurrente) casse la livraison. Critère de non-
   régression : 4K30 H.264 et HEVC AFBC (référence `docs/afbc-h618.md:185`,
   31,6 → 31,4 img/s, +240) sans stries ni bandes vertes, et 240 img sans fuite de fd.
2. **EPERM T0–T22** : la machine d'état vit dans `0001` (v4l2_request.c/.h) ; le
   harnais extrait 9 fonctions par marqueurs textuels précis
   (`v4l2_request_controls` … `v4l2_request_init_context`). Si le rebase `0001`
   renomme/déplace l'une de ces fonctions, le test C échoue à la compilation — c'est
   le signal voulu, **ne pas assouplir les marqueurs**. Le couplage avec `0017`
   (Kodi) reste obligatoire : `AddData` amont 22 boucle toujours sur `-EPERM`.
3. **API FFmpeg 9 / Kodi 22** : Kodi 22 lie libavcodec 62 ; `FindFFMPEG.cmake`
   rejette toute version < 9.0.2. Un `ffmpeg-v4l2request` non rebaser ne peut pas
   être testé en matériel avec Kodi 22, même si le Kodi 22 compile.
4. **Nix / cache** : le pin `cd4ea8d5…` fournit `kodi=21.3`, `ffmpeg=8.1.2`,
   `ffmpeg_6=6.1.6` (pas de `ffmpeg_9` ni de `kodi 22`). Le port doit passer par
   un `overrideAttrs` de `src` (ou un bump délibéré et isolé d'input), en gardant
   `nixpkgs` épinglé pour préserver la parité de cache ; un changement de pin
   recompilerait Kodi/mesa sous émulation pendant des heures.
   *Pièges Nix mesurés sur l'amorce* : (a) `unwrapped.nix` de nixpkgs construit
   `jsonSchemaBuilder` avec `sourceRoot = "${src.name}/tools/depends/native/JsonSchemaBuilder/src"`
   et suppose `src.name == "source"`, donc la source Kodi 22 doit venir de
   `fetchzip`/`fetchFromGitHub` (un `fetchurl` du tar.gz GitHub casse l'unpack) ;
   (b) les `configureFlags` de `ffmpeg` 8.1.2 contiennent `--disable-libcelt` et
   `--disable-libshaderc`, options supprimées du `configure` FFmpeg 9.0.2
   (`Unknown option`), à filtrer lors du bump.
5. **Pools DRMPRIME 22** : `m_hwVideoBufferPool`, `m_swVideoBufferPool` recreated
   sur `!IsCompatible`, `CVideoBufferPoolDMA` (commits `cfd5fdb03ac1`,
   `76f18da8e2d2`, `ff6429871e6e`) changent la durée de vie des buffers par
   rapport à 21.3 ; `0011`, `0015`, `0016` et la gestion de `buffer_error` doivent
   être réévalués sur le banc (crash de fermeture de flux visé par le backport
   `wt-kodi22-backport` d'un autre agent). **Aucune validation matérielle n'est
   revendiquée ici.**

## 7. Vérifications CI à prévoir

Gates existants à conserver et adapter (`flake.nix:checks`) :

- `formatting` (`nixfmt --check` sur `flake.nix`, `overlays/*.nix`, `pkgs/*/default.nix`).
- `hwconfig` (`test-hwconfig.c`) : mise à jour du contrat attendu — avec l'Option A,
  `HW_CONFIG_HWACCEL(1,0,0, DRM_PRIME, DRM, …)` reste inchangé ; `FindHWConfig()` 22
  l'accepte.
- `v4l2-errors` : **T0–T22 inchangés**, extracteur et template non assouplis.
- `afbc-fourcc` (`AS01`/`AS12` dans `libavcodec.so.*` + `afbc_mode` dans `libavutil.so.*`).
- `afbc-hwdevice-opt` (exécution réelle de `av_hwdevice_ctx_create()`).
- `afbc-selection` (cas purs sans matériel : P010 avant AS01, 3840×1606 →
  `crop_bottom=554`, refus de débordement du mode).
- `kodi-wayland-eval` (les deux variantes restent évaluables).
- `kiosk-closure` (parité du cache système élagué).

Gates nouveaux spécifiques au port 22 :

- `kodi22-postpatch-guard` : étendre les `grep`/`sed` de `pkgs/kodi/default.nix` aux
  réglages 22 (`useprimedecoder`, `useprimerenderer`, `KODI_GBM_DISABLE_ASYNC_FENCE`,
  `Wait(30000ms)`, `DMA_BUF_IOCTL_IMPORT_SYNC_FILE`, `FindVideoPlane(format, modifier)`,
  `m_xOffset`, `SRC_X` avec offset, `OUT_FENCE_PTR` hors `if (m_inFenceFd != -1)`,
  `close(m_outFenceFd)`, `WaitFlipDone()`).
- `ffmpeg9-hwaccel-abi` : vérifier à la compilation que les 5 hwaccels
  (`h264`, `hevc`, `mpeg2`, `vp8`, `vp9`) exposent `AV_PIX_FMT_DRM_PRIME` /
  `HW_DEVICE_CTX` / `AV_HWDEVICE_TYPE_DRM`.
- `ffmpeg9-source-version` : `ffmpeg -version | grep 9.0.2` et `REQUIRED_FFMPEG_VERSION`
  cohérent avec Kodi 22 ; `kodi -v` / `strings` ou `cmake` → `22.0rc2-Piers`.
- `ffmpeg9-nix-config` : vérifier que les `configureFlags` du pin ne contiennent
  plus `--disable-libcelt` / `--disable-libshaderc` et que la source FFmpeg 9.0.2
  se configure (`configure --help` / `nix build` de la base nue).
- `kodi22-nix-src` : `src.name == "source"` (fetchzip/fetchFromGitHub) pour que
  `jsonSchemaBuilder` construise correctement, et `kodi22-postpatch-guard` vérifie
  les 7 patchs appliqués.
- **Banc H618 (hors CI, avant promotion)** : lecture 4K30 H.264/HEVC AFBC 240 img
  (`docs/afbc-h618.md`), flux 56838 (`EPERM` sans boucle CPU, `HANDOFF.md:7729`),
  fermeture/relance de flux (pools 22), test 40 min de fuite de fences, contraste
  avec l'image livrée `.28`.

## 8. Amorce réalisée dans ce worktree (spike)

- Worktree `wt-kodi22-full-port`, branche `spike/kodi22-ffmpeg9-20261225` créée
  depuis `9c9cefe76580ca8c5487d466d635578815ae90a8`.
- Sources `kodi-22.0rc2-Piers` et `ffmpeg-9.0.2` bumpées dans un **jeu de paquets
  de spike séparé** (`pkgs/spike-kodi22/`), sans modifier les paquets livrés
  `kodi` / `ffmpeg-v4l2request` ni le pin `nixpkgs`.
- Premier passage : `kodi-22-spike` n'intègre que les **7 patchs Kodi vérifiés
  applicables sans conflit** sur `22.0rc2-Piers` (`0002`, `0009`, `0010`, `0013`,
  `0015`, `0016`, `0017`) ; les 10 autres (ou parties) sont documentés comme
  « à réécrire / devenus inutile » et **non forcés**.
- `ffmpeg-9-spike` bumpé à `9.0.2` **sans aucune patch de la série v4l2-request** :
  `0001` échoue à 17 hunks sur 9.0.2 et bloque toute la série. `configureFlags`
  hérités de 8.1.2 filtrés (`--disable-libcelt`, `--disable-libshaderc`).
- Vérifications réellement exécutées : `patch -p1 --dry-run --fuzz=0` sur les deux
  arbres amont (tableaux §3 et §4), `nix eval` des deux `drvPath`
  (`ffmpeg-9.0.2.drv`, `kodi-22.0rc2-Piers.drv`), `nix build
  .#checks.x86_64-linux.formatting` **réussi**. Un `checks.kodi22-spike-eval`
  temporaire a été retiré : l'interpolation de `.drvPath` dans une check
  entraînait un build de `ffmpeg-9.0.2` non encore porté. **Aucun build complet
  de Kodi 22 ni de FFmpeg 9 v4l2-request n'est annoncé comme réussi** ; aucune
  validation matérielle n'est revendiquée.

**Point d'arrêt exact :** P0 (rebase de `0001-v4l2-request-ffmpeg-6.1.6.patch`
sur l'API `FFHWAccel` 4 arguments + `libavcodec/hevc/hevcdec.c` + `configure`/
`Makefile` FFmpeg 9.0.2). Aucun patch FFmpeg v4l2-request n'est encore appliqué
dans le paquet de spike ; `kodi-22-spike` contient les 7 patchs rebasables mais
n'a pas fait l'objet d'un build complet ni d'une validation matérielle.
