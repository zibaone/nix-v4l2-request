# Kodi 21.3 et les buffers AFBC (AS01) — backport xbmc#24431

> **Statut** : patch commité, CI aarch64 verte (run **46503798497**), **mesuré sur
> la Zero 3**. Le décodeur et la lecture suivent — 4K50 Main10 en **8,6 à 9,0 s**
> pour 8 s de contenu (400/400 images décodées) contre **16,7 à 17,3 s** en
> P010 — mais **aucune image n'est affichée** : ni plan DRM vidéo, ni import EGL
> du modificateur AFBC sur ce noyau. Détail et preuves en §4 et §5.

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

Sur le noyau du banc (7.3.6), **aucun plan n'existe pour la vidéo** : les six
plans du device Kodi sont RGB seulement, et n'annoncent que `LINEAR`.

```
$ modetest -M sun4i-drm -p        # carte, 2026-11-30
Planes:                           # 6 plans, tous RGB
  35  0x00000001  AB15 AB30 AB12 AB24 AR15 AR30 AR12 AR24 BG16 BG24 ...
  41  0x00000001  AB15 AB12 AB24 AR15 AR12 AR24 BG16 BG24 BA15 ...
  45  0x00000001  AB15 AB12 AB24 AR15 AR12 AR24 BG16 BG24 BA15 ...
  50  0x00000002  AB15 AB30 AB12 AB24 AR15 AR30 AR12 AR24 ...
  56  0x00000002  AB15 AB30 AB12 AB24 AR15 AR30 AR12 AR24 ...
  62  0x00000002  AB15 AB12 AB24 AR15 AR12 AR24 ...   (plan GUI retenu)
  IN_FORMATS de chaque plan : LINEAR(0x0) uniquement
```

Le support AFBC d'affichage existe pourtant côté Allwinner :
`drm-sun4i-de3-Implement-AFBC-support.patch` (Jernej Skrabec, `sun50i_afbc.c`,
250 lignes) est dans l'archive `sunxi-6.12` de nixbian, mais il n'a pas suivi
la réécriture DE33 de la série 7.x (« drm/sun4i: Add planes driver ») : la
série Armbian `sunxi-7.3` (20 fichiers `patches.drm`) n'en contient aucune
trace, et le driver de plans 7.x n'expose même pas de canal VI sur ce device.

Conséquence mesurée au démarrage de Kodi :

```
CDRMUtils::FindGuiPlane - using crtc: 66
CDRMUtils::FindGuiPlane - using gui plane 62
CDRMPlane::SupportsFormatAndModifier - format not supported: NV12
CDRMUtils::FindVideoPlane - Can not find a Video Plane plane for format 842094158, modifier 0
```

`842094158` = `0x3231564E` = `NV12` : il n'y a pas de plan vidéo, même
linéaire. `GetVideoPlane()` reste nul, donc `CRendererDRMPRIME` (« drm_prime »)
n'est même pas enregistré : Kodi utilise toujours `drm_prime_gles`, avec ou
sans ce backport. Le patch est nécessaire pour un noyau qui exposerait un plan
vidéo, il n'est pas suffisant ici.

## 3. Mesure sur la carte

Kodi est piloté par JSON-RPC (`Player.Open`, `Player.GetProperties`,
`GetActivePlayers`) parce que le passage du fichier en ligne de commande ne
déclenche pas la lecture sur ce build. Le script `kodi-rpc.sh` (scratch du banc)
fait tout : `HOME=/tmp/kodihome` (jamais `KODI_HOME`), `guisettings.xml` neuf
avec `services.webserver`, `debug.screenshotpath` et
`videoplayer.useprimerenderer`, puis `V4L2_REQUEST_AFBC=0|1` dans
l'environnement de Kodi.

```sh
cd ~/src/nix-v4l2-request
# kodi patché depuis le cache CI (aarch64), vers le store de la carte
nix copy --from https://nixelec.cachix.org --no-recursive --no-check-sigs \
  --to ssh://root@10.42.0.65 /nix/store/<hash>-kodi-21.3
scp ~/.hermes/profiles/havenos/cache/scratch/h618-l0/samples/*.mp4 root@10.42.0.65:/tmp/

KODI=/nix/store/<hash>-kodi-21.3 MODE=p010 REND=gles \
  ~/.hermes/profiles/havenos/cache/scratch/h618-l0/kodi-rpc.sh
KODI=/nix/store/<hash>-kodi-21.3 MODE=afbc REND=gles \
  ~/.hermes/profiles/havenos/cache/scratch/h618-l0/kodi-rpc.sh
```

`--no-recursive` suffit : les dépendances de Kodi sont déjà dans le store de la
carte (même pin nixpkgs) ; seul le chemin de sortie de Kodi change.

Chaque passe relève : durée réelle entre `Player.Open` et la fin de lecture,
delta du compteur d'IRQ `video-codec` (400 images = 400 IRQ), `CmaFree`, les
lignes de format/plan/renderer du `kodi.log`, et une capture d'écran
(`Input.ExecuteAction` action `screenshot`, chemin posé par
`debug.screenshotpath`).

## 4. Résultats mesurés (2026-11-30, Zero 3, 7.3.6 + série média)

Contenu : `4k_hevc_10b.mp4`, 3840×2160, 50 Hz, 400 images = **8 s**.

| passe | format décodeur | durée pour 8 s | IRQ `video-codec` | image |
|---|---|---|---|---|
| P010, rendu GLES | `P010` | 16,82 s (2,10×) | +288 | mire correcte |
| P010, rendu GLES | `P010` | 17,32 s (2,17×) | +288 | — |
| P010, rendu GLES | `P010` | 16,69 s (2,09×) | +288 | **mire correcte (capture)** |
| AFBC, rendu GLES | **`AS01`** | **8,67 s (1,08×)** | **+400** | écran noir |
| AFBC, rendu GLES | **`AS01`** | **8,95 s (1,12×)** | **+400** | — |
| AFBC, rendu GLES | **`AS01`** | **8,64 s (1,08×)** | **+400** | **écran noir (capture)** |
| AFBC, rendu direct | **`AS01`** | **8,64 s (1,08×)** | **+400** | écran noir |

Lecture :

- **Le décodeur suit désormais.** En AFBC, 400 IRQ pour 400 images et 8,6-9,0 s :
  Kodi n'est plus limité par le décodage, la lecture est au temps réel (le
  contenu fait 50 img/s). En P010, 288 IRQ seulement pour la même passe : Kodi
  a lâché 112 images et la lecture a duré le double.
- **La référence « 19 s » est confirmée en ordre de grandeur** : la même mesure
  donne 16,7-17,3 s selon la passe (méthode et build différents de la mesure
  d'origine, qui datait du P010 en 21.3 non patché). L'écart AFBC/P010 reste
  d'un facteur ~1,95.
- **Le format négocié est bien AFBC 10 bits.** Kodi journalise le refus du
  modificateur, pas un format linéaire :
  `CEGLImage::SupportsFormatAndModifier - modifier (ARM_BLOCK_SIZE=16x16,MODE=SPLIT|SPARSE) not supported for format (YU10)`.
  Ce message ne peut apparaître que sur un buffer `DRM_FORMAT_YUV420_10BIT`
  porteur du modificateur AFBC — c'est la preuve que le décodeur a négocié
  `AS01` et que le descripteur DRM est complet jusqu'à Kodi.
- **Aucune image.** Le plan vidéo n'existe pas (§2) et EGL refuse le
  modificateur ; le rendu retombe sur `CBaseRenderer::GetShaderFormat -
  unsupported format 179` (`AV_PIX_FMT_DRM_PRIME`), donc rien n'est dessiné.
  Les deux captures sont sans ambiguïté : en P010 la mire de test remplit
  l'écran (barres de couleur nettes), en AFBC l'écran est noir avec seulement
  l'OSD de debug. Ce n'est pas un défaut du backport : c'est l'absence de
  consommateur AFBC dans le noyau et dans le GPU.

## 5. Ce qui reste à faire pour afficher l'image

Builds et CI (2026-11-30) :

- x86_64 natif : `nix build .#kodi` vert, le binaire porte `FindGuiPlane` et
  `FindVideoPlane(j,m)`.
- aarch64 : run **46503798497** (workflow `build.yml`, `workflow_dispatch` sur
  `feat/h618-afbc-kodi`), 74 min, `build-aarch64` et `gate-x86_64` verts ;
  `kodi` (`ywwmgms00pv5v9pv93709qjdc7ylgsbb`) et `kodi-kiosk` poussés au cache
  `nixelec`, narinfo 200. Le binaire aarch64 du cache contient les mêmes
  marqueurs. La mesure ci-dessus a utilisé `fl80jdnd…` (run 46488098256), dont
  la source patchée est identique octet pour octet — seule la prose de l'en-tête
  du patch 0006 a changé entre les deux.

1. **Côté noyau** (le vrai verrou) : rebaser
   `drm-sun4i-de3-Implement-AFBC-support.patch` sur le driver de plans 7.x,
   exposer un canal VI (plan vidéo NV12/AFBC) et annoncer
   `DRM_FORMAT_MOD_ARM_AFBC` pour `YUV420_10BIT`. Le 0006 prendra alors le plan
   AFBC, et `drmModeAddFB2WithModifiers` recevra le modificateur.
2. **Côté GPU** (alternative) : un import EGL/panfrost de `YU10` + AFBC
   `SPLIT|SPARSE`. Mali-G31 + panfrost ne l'offre pas aujourd'hui ; ce serait
   une copie GPU par image, donc à mesurer avant de s'y engager.
3. **Tant que l'un des deux n'existe pas**, le service kiosque ne doit pas
   poser `V4L2_REQUEST_AFBC=1` : le gain de débit est réel mais l'écran est
   noir.
