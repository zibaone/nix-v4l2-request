# Kodi 21.3 et les buffers AFBC (AS01) — backport xbmc#24431

> **Statut** : patch commité, construit en x86_64 natif et en CI aarch64.
> **Lecture non mesurée** : le banc Zero 3 a été débranché du lien direct
> (carrier perdu le 2026-11-30 à 18:18:47). Voir §4 pour le protocole exact et
> §3 pour la limite noyau qui décidera du résultat.

## 1. Ce que le patch change

Deux patches dans `pkgs/kodi/patches/`, backport de la PR **xbmc/xbmc#24431**
« Dynamic Selection of DRM planes with GBM », fusionnée le 2024-10-09
(commit de fusion `bf45dda56f7db137303db478073c25e5e0a99cbb`). Aucun tag 21.x
ne la contient : les tags s'arrêtent à `21.3-Omega` — c'est un **backport**,
pas une montée de version.

| patch | commit amont | effet |
|---|---|---|
| `0006-gbm-dynamic-plane-selection.patch` | `cfb130d4` | `FindGuiPlane()` séparé de `FindVideoPlane(format, modifier)`, refaite pour chaque nouveau format ; `zpos` réordonné si la propriété existe et n'est pas immuable ; `CRendererDRMPRIME::Create()` demande le plan pour le couple du buffer |
| `0007-drmprime-crop-offsets.patch` | `ca63e568` | `AVFrame::crop_left/crop_top` → `VideoPicture::m_xOffset/m_yOffset` → `SRC_X`/`SRC_Y`, framebuffer agrandi de l'offset |

Sans le 0006, `CDRMUtils::FindPlanes()` fige le plan vidéo sur **NV12
linéaire** à l'initialisation ; `Create()` vérifie ensuite que ce plan-là
accepte le modificateur du buffer. Un buffer AFBC (`AS01`,
`DRM_FORMAT_MOD_ARM_AFBC(16x16 | SPARSE | SPLIT)`) est donc refusé et le rendu
direct abandonne.

**Adaptation Omega** (21.3 est en C++17, master en C++20) :
`CDRMObject::GetRangePropertyLimits()` rend un `std::optional<std::array<uint64_t, 2>>`
au lieu d'un `std::optional<std::span<uint64_t, 2>>` (`<span>` n'existe pas en
C++17) ; les deux bornes de `drmModePropertyRes::values` sont recopiées dans le
tableau. Les autres hunks s'appliquent exactement (le 0007 avec une ligne de
décalage dans `DVDVideoCodec.h`). Détail dans l'en-tête de chaque patch.

`pkgs/kodi/default.nix` garde l'application par cinq `grep` de `postPatch` :
`FindVideoPlane(format, modifier)` dans `Create()`, `std::array` dans
`DRMObject.h`, `FindGuiPlane` dans `DRMUtils.h`, `m_xOffset`, et
`buffer->GetXOffset() << 16`. Un patch appliqué à moitié laisserait l'ancien
`FindPlanes` en place et compilerait sans bruit.

## 2. Ce qu'il faut pour que le rendu direct accepte le buffer

`CDRMPlane::SupportsFormatAndModifier()` ne retient un modificateur non linéaire
que si le plan l'annonce dans sa propriété `IN_FORMATS`. Il faut donc un plan
DRM qui annonce `DRM_FORMAT_MOD_ARM_AFBC(...)` pour `DRM_FORMAT_YUV420_10BIT`.

Sur le noyau du banc (7.3.6), aucun ne le fait :

```
drivers/gpu/drm/sun4i/sun8i_ui_layer.c:243  sun8i_layer_modifiers[] = { LINEAR, INVALID }
drivers/gpu/drm/sun4i/sun8i_vi_layer.c:383  sun8i_layer_modifiers[] = { LINEAR, INVALID }
```

Le support existe pourtant côté Allwinner : `drm-sun4i-de3-Implement-AFBC-support.patch`
(Jernej Skrabec, `sun50i_afbc.c`) est dans l'archive `sunxi-6.12` de nixbian,
mais il n'a pas suivi la réécriture DE33 de la série 7.x (« drm/sun4i: Add
planes driver ») : la série Armbian `sunxi-7.3` (20 fichiers `patches.drm`)
n'en contient aucune trace.

Conséquence attendue sur la carte : `CDRMUtils::FindVideoPlane - Can not find
a Video Plane plane for format …, modifier …` dans `kodi.log`, puis repli sur
`drm_prime_gles` (import EGL). Faire afficher l'AFBC par un plan demande donc
un patch **noyau** (rebaser `sun50i_afbc.c` sur le driver de plans 7.x), hors
périmètre de ce dépôt.

## 3. Mesure sur la carte (à faire quand le lien est rebranché)

Prérequis : la carte en génération `system-7-link` (noyau 7.3.6 + série média),
le lien direct rétabli (dnsmasq « shared » de NetworkManager, bail en
`10.42.0.0/24`), et le kodi aarch64 du cache CI.

```sh
cd ~/src/nix-v4l2-request
# 1. kodi patché, depuis le cache CI, vers le store de la carte
nix copy --from https://nixelec.cachix.org \
  /nix/store/ywwmgms00pv5v9pv93709qjdc7ylgsbb-kodi-21.3 \
  --to ssh://root@10.42.0.65
# 2. échantillons (le /tmp de la carte est un tmpfs)
scp ~/.hermes/profiles/havenos/cache/scratch/h618-l0/samples/*.mp4 root@10.42.0.65:/tmp/
# 3. trois passes : référence P010, puis AFBC en rendu direct et en GLES
K=ywwmgms00pv5v9pv93709qjdc7ylgsbb-kodi-21.3
S=~/.hermes/profiles/havenos/cache/scratch/h618-l0/kodi-afbc.sh
KODI=/nix/store/$K MODE=p010 REND=direct $S
KODI=/nix/store/$K MODE=afbc REND=direct $S
KODI=/nix/store/$K MODE=afbc REND=gles   $S
```

Le script lance `kodi --windowing=gbm --standalone --debug <fichier>` avec
`HOME=/tmp/kodihome` (jamais `KODI_HOME`), `V4L2_REQUEST_AFBC=1` en mode afbc,
et `videoplayer.useprimerenderer=0` (direct) ou `1` (GLES) via un
`guisettings.xml` neuf. Il relève :

- l'horodatage `VideoPlayer::OpenFile` → `VideoPlayer: eof` (durée réelle),
- le delta du compteur d'IRQ `video-codec` (preuve que le VE a décodé),
- `CmaFree` avant/après,
- les lignes `selecting AFBC` / `pixelformat=`, `FindVideoPlane`,
  `using video plane`, et le renderer retenu.

Capture d'écran (le script laisse le webserver actif, `kodi:kodi` sur 8080) :

```sh
ssh -f -N -L 18080:127.0.0.1:8080 root@10.42.0.65
curl -u kodi:kodi -X POST http://127.0.0.1:18080/jsonrpc \
  -d '{"jsonrpc":"2.0","id":1,"method":"Input.ExecuteAction","params":{"action":"screenshot"}}'
scp root@10.42.0.65:/tmp/kodihome/.kodi/temp/screenshot*.png .
```

La capture ne prouve l'image que si le renderer est `drm_prime_gles` (la vidéo
est alors dans le framebuffer GL). En rendu **direct**, la vidéo vit sur un
plan séparé : la capture ne montre que l'interface — l'image du plan se vérifie
par `modetest`/`drm_info` sur le plan, ou à l'œil sur un écran.

## 4. Chiffres de référence à battre

Contenu : `4k_hevc_10b.mp4`, 3840×2160, 50 Hz, 400 images = **8 s**.

| chemin | durée pour 8 s | note |
|---|---|---|
| Kodi + P010 linéaire (référence actuelle) | **19 s** | mesuré avant ce backport |
| décodage AS01 seul (`ffmpeg -f null`) | **6,4 s** | 62,2 img/s, décodeur seul, sans rendu |
| attendu si le rendu suit le décodeur | ~6,4 s (soit 1,0× le temps réel) | à confirmer |
| temps réel | 8,0 s | 4K50 = 50 img/s |

Critères d'acceptation d'une passe : `AS01` dans la ligne `pixelformat=`,
+400 IRQ `video-codec` par passe (400 images), et une durée nettement sous
19 s. Une passe « trop rapide » sans delta d'IRQ est un pipeline vide, pas un
gain.

## 5. Statut

- Patch : commité sur `feat/h618-afbc-kodi`, construit en x86_64 natif
  (`nix build .#kodi`) et en CI aarch64 ; le binaire aarch64 du cache contient
  bien `CDRMUtils::FindGuiPlane`/`FindVideoPlane`.
- Lecture : **non mesurée**. Le lien direct du banc a été débranché le
  2026-11-30 à 18:18:47 (`r8152 … carrier off`, `NO-CARRIER`), la carte n'est
  plus joignable. Les 19 s / 6,4 s ci-dessus restent des références, pas des
  mesures de ce backport.
