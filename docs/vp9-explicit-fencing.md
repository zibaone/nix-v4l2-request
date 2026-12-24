# Fencing explicite VPU↔GPU pour DRMPRIME — étude (approche #6)

> Note de conception — nix-v4l2-request — 2026-11-10.
> Objet : supprimer le compromis « fence EGL qui ne signale pas » / « fence native qui
> bloque » en faisant porter la synchronisation par le noyau, via les dma-buf.
> Voir aussi : la spec `docs/specs/drmprime-explicit-fencing.md` ; notes
> internes nixbian (plan média H616/H618, rapport P0 VP9, inventaire codecs).

## 1. Objectif

Sur le chemin VP9 cedrus → DRM PRIME → renderer GLES de Kodi, il n'existe
**aucun fencing implicite entre le VPU et le GPU**. Le buffer NV12 produit par
cedrus est exporté en dma-buf, importé par panfrost comme texture, puis réutilisé
par le VPU au frame suivant. Rien dans le noyau n'empêche le VPU d'écraser le
buffer pendant que le GPU le lit encore.

Kodi compense avec une fence EGL dans le renderer. Sur panfrost, cette fence
n'est pas fiable : `EGL_SYNC_FENCE_KHR` ne signale pas (47 timeouts/300 frames),
et la variante native (`EGL_SYNC_NATIVE_FENCE_ANDROID`) signale mais coûte 30-44 %
de `wa` (attente GPU dans le chemin chaud). Les deux extrêmes sont mauvais.

L'objectif est donc : **le VPU attend la fin de lecture GPU dans le noyau,
sans polling userspace, sans frame de latence supplémentaire.**

## 2. Le modèle dma-buf et les primitives disponibles

Le noyau fournit déjà tout ce qu'il faut côté UAPI :

- `struct dma_resv` : ensemble de fences attachées à un `dma_buf`
  (`dmabuf->resv`), avec des usages `KERNEL < WRITE < READ < BOOKKEEP`.
  Une requête `DMA_RESV_USAGE_READ` renvoie aussi les fences `WRITE` et
  `KERNEL` (commentaire de `include/linux/dma-resv.h`) — donc **toutes** les
  fences de synchronisation implicite.
- `sync_file` : fence exportable en fd (`sync_file_create`,
  `sync_file_get_fence`).
- `DMA_BUF_IOCTL_IMPORT_SYNC_FILE` / `DMA_BUF_IOCTL_EXPORT_SYNC_FILE`
  (`include/uapi/linux/dma-buf.h`, `CONFIG_SYNC_FILE`) : insertion d'un
  `sync_file` dans le `dma_resv` d'un dma-buf, avec l'usage READ ou WRITE.
  La documentation est explicite : ces ioctls servent à faire interopérer un
  producteur explicite (Vulkan, GL) avec « most media drivers/video » qui
  attendent de la synchronisation implicite. C'est exactement notre cas.

Côté V4L2, l'UAPI « in-fence » (`V4L2_BUF_FLAG_IN_FENCE`, `fence_fd`) a été
proposée par Gustavo Padovan (v8, 2018) mais **n'a jamais été fusionnée**. Un
RFC de 2026 (`media: videobuf2: opt-in dma_resv producer fences`) rouvre le
sujet, mais pour la direction inverse (producteur V4L2 → consommateur). On n'a
donc **pas besoin de nouvelle UAPI** : `IMPORT_SYNC_FILE` suffit côté
userspace, et le noyau doit simplement honorer le `dma_resv` avant d'écrire.

## 3. Architecture proposée

```
frame N :
  cedrus (VPU) écrit NV12 dans le buffer B (capture vb2, exporté dma-buf)
  ├─ VPU signale la fin d'écriture (déjà géré par vb2/irq)
  ▼
  ffmpeg récupère B en DRM PRIME, Kodi l'importe comme texture EGL
  ▼
  Kodi : draw GLES qui lit B
  ├─ CEGLFence::CreateGPUFence()      (native fence, après le draw)
  ├─ fd = CEGLFence::FlushFence()      (eglDupNativeFenceFDANDROID)
  ├─ ioctl(B.fd, DMA_BUF_IOCTL_IMPORT_SYNC_FILE, {READ, fd})
  └─ close(fd)
  ▼
  NeedBuffer(B) → true : Kodi rend B au décodeur
  ▼
frame N+1 :
  ffmpeg re-queue B dans la capture V4L2
  ▼
  cedrus, avant de programmer le VPU :
  └─ dma_resv_wait_timeout(B.resv, DMA_RESV_USAGE_READ, ...)
       → attend la fence READ du GPU (celle importée)
       → le VPU n'écrase B qu'une fois le GPU lecteur terminé
```

Propriétés :

- **zéro fence dans le chemin chaud Kodi** : plus de `IsSignaled()` par frame ;
- **zéro frame de latence** : le VPU démarre dès que le GPU a fini, pas au
  frame suivant ;
- **attente par interruption** dans le noyau (`dma_resv_wait_timeout`), pas de
  polling ;
- **sémantique correcte** : la fence importée couvre le draw qui a lu B
  (native fence créée juste après les commandes GL) ; le `dma_resv` est
  partagé entre l'export vb2 et l'import panfrost.

## 4. Patch Kodi (userspace)

Fichier : `xbmc/cores/VideoPlayer/VideoRenderers/HwDecRender/RendererDRMPRIMEGLES.cpp`.

Le matériel existe déjà dans `CEGLFence` (`xbmc/utils/EGLFence.cpp`) :

- `CreateGPUFence()` crée une fence native (`EGL_SYNC_NATIVE_FENCE_ANDROID`,
  sans fd) ;
- `FlushFence()` renvoie le fd (`eglDupNativeFenceFDANDROID`) et détruit
  l'EGL sync — le fd porte la fence.

Dans `CRendererDRMPRIMEGLES::Render`, juste après
`buf.fence->DestroyFence(); buf.fence->CreateFence();` (ligne ~392) :

```
buf.fence->CreateGPUFence();
int fd = buf.fence->FlushFence();
if (fd >= 0 && buf.videoBuffer)
{
  auto* desc = buf.videoBuffer->GetDescriptor();   // AVDRMFrameDescriptor
  for (int i = 0; i < desc->nb_objects; i++)
  {
    struct dma_buf_import_sync_file arg = { DMA_BUF_SYNC_READ, fd };
    ioctl(desc->objects[i].fd, DMA_BUF_IOCTL_IMPORT_SYNC_FILE, &arg);
  }
  close(fd);
}
```

Puis `NeedBuffer` (ligne 165) devient :

```
bool CRendererDRMPRIMEGLES::NeedBuffer(int index)
{
  return true;   // le noyau garantit l'ordre VPU/GPU via le dma_resv
}
```

Le fd du dma-buf est déjà dans `AVDRMFrameDescriptor` (`objects[i].fd`) ; il
n'y a pas de nouvelle structure à exposer.

Garde-fous :

- si `FlushFence()` échoue (panfrost ne sait pas exporter le fd), on retombe
  sur le comportement actuel (fence EGL) ou sur le N+1 ;
- ne pas importer deux fois la même fence pour le même buffer ;
- fermer le fd après l'ioctl : `IMPORT_SYNC_FILE` prend une référence sur la
  fence, le fd n'est plus nécessaire.

## 5. Patch noyau (cedrus)

Fichier : `drivers/staging/media/sunxi/cedrus/cedrus_dec.c` (ou
`cedrus_video.c`), dans le chemin du job m2m (`cedrus_device_run`), avant de
programmer le VPU :

```
struct vb2_v4l2_buffer *dst = v4l2_m2m_next_dst_buf(ctx->fh.m2m_ctx);
struct dma_buf *dbuf = dst->vb2_buf.planes[0].dbuf;   // NULL si non exporté
if (dbuf)
{
  long ret = dma_resv_wait_timeout(dbuf->resv, DMA_RESV_USAGE_READ,
                                   true, msecs_to_jiffies(500));
  if (ret == 0)
    dev_warn(dev->dev, "timeout waiting for GPU read fence\n");
  else if (ret < 0)
    /* -ERESTARTSYS : job annulé, laisser le m2m gérer */;
}
```

Points vérifiés dans le code réel :

- `struct vb2_plane` contient `struct dma_buf *dbuf` (videobuf2-core.h) ;
  il est renseigné par `VIDIOC_EXPBUF`, ce que fait ffmpeg pour DRMPRIME.
- cedrus utilise `vb2_dma_contig_memops` et `v4l2_m2m` ; le buffer capture est
  un `vb2_v4l2_buffer` dont `.vb2_buf.planes[0].dbuf` est le dma-buf exporté.
- `cedrus_device_run` tourne dans le kthread m2m, donc peut dormir.
- `dma_resv_wait_timeout(..., DMA_RESV_USAGE_READ, ...)` attend KERNEL+WRITE+READ
  (cf. commentaire de `dma-resv.h`) : c'est l'ensemble des fences implicites,
  dont la fence READ importée par Kodi.

Pourquoi pas dans `cedrus_buf_queue` : ce callback est appelé depuis l'ioctl
QBUF ; y dormir bloquerait l'appelant. Le job m2m est le bon contexte.

Pourquoi pas dans vb2-core : un helper générique serait plus propre en amont,
mais change la sémantique de qbuf pour tous les drivers. Le patch cedrus est
minimal et testable ; une version générique pourra suivre.

## 6. Sémantique et sûreté

- La native fence est créée **après** les commandes GL du draw ; elle couvre
  donc la lecture de B par le GPU.
- `DMA_BUF_IOCTL_IMPORT_SYNC_FILE` avec `DMA_BUF_SYNC_READ` ajoute la fence
  avec `DMA_RESV_USAGE_READ` (vérifié dans `drivers/dma-buf/dma-buf.c`).
- Le `dma_resv` est le même objet pour l'export vb2 et l'import panfrost :
  `vb2_plane.dbuf` et le fd de Kodi pointent le même `dma_buf`.
- Le VPU attend avant d'écrire ; le GPU n'est jamais lu pendant une écriture.
- `NeedBuffer=true` ne crée pas de course : le renderer ne réutilise pas B pour
  rendre, il le rend au décodeur, et le noyau bloque le décodeur tant que le
  GPU lit.

## 7. Cas limites

1. **Buffer non exporté** (`dbuf == NULL`) : pas d'attente, comportement
   actuel. Ne concerne pas le chemin DRMPRIME.
2. **Aucune fence dans le resv** : `dma_resv_wait_timeout` rend immédiatement.
3. **Fence qui ne signale jamais** : timeout 500 ms, warning, on continue
   (dégradation contrôlée, pas de blocage du décodeur).
4. **`FlushFence()` échoue** : fallback EGL/N+1, à instrumenter.
5. **Plusieurs plans** : cedrus n'en a qu'un ; la boucle sur `nb_objects`
   couvre les cas multi-dma-buf.
6. **Import en double** : à éviter (compter les imports par buffer, ou ne le
   faire qu'une fois par frame).
7. **Fin de stream / flush** : les fences en attente sont libérées avec les
   buffers ; `dma_resv` gère les fences non signalées à la destruction.

## 8. Coût, effort, risques

| Élément | Estimation |
|---|---|
| Patch Kodi | ~50 lignes, 1 jour avec tests |
| Patch cedrus | ~40 lignes, 1 jour avec tests |
| Build/test | 2 builds Kodi + 1 noyau, ~2 h de machine |
| Total | 2-4 jours |
| Risque principal | `eglDupNativeFenceFDANDROID` sur panfrost (le 0003 a déjà touché ce chemin ; le 0006 prouve que la fence native signale) |
| Risque secondaire | revue amont du patch cedrus (le RFC 2026 montre que le sujet est discuté) |

Performance attendue : `wa` proche de 0 (le VPU attend par IRQ, pas en poll),
`timeout waiting` = 0, fps 29-30, menus fluides.

## 9. Stratégie amont

Deux patchs indépendants :

1. **Kodi** : « RendererDRMPRIMEGLES: import the GPU read fence into the
   dma-buf ». Utilise l'UAPI dma-buf standard, documentée pour cet usage.
   Auto-suffisant, testable, sans dépendance noyau.
2. **cedrus** : « media: cedrus: wait for dma-buf read fences before writing
   capture buffers ». Petit, aligné sur le modèle explicite (la fence vient de
   userspace via l'UAPI dma-buf), et sur le RFC vb2 2026.

La doc noyau cite explicitement l'interop « explicit API ↔ media drivers/
video » comme cas d'usage de `IMPORT_SYNC_FILE` : c'est l'argument d'amont.

## 10. Plan de test

1. Build noyau + Kodi avec les deux patchs, déploiement `boot`.
2. Lecture du sample VP9 1080p : `timeout waiting` = 0, image, IRQ +300.
3. `vmstat 2 10` : `wa` < 5 %, `bi`/`bo` faibles.
4. Menus : navigation fluide pendant la lecture.
5. Vérification du resv : `/sys/kernel/debug/dma_buf/bufinfo` doit montrer une
   fence panfrost sur le buffer ; sinon `ftrace`/`dma_fence` events.
6. A/B : 0006 (lag) vs sans 0006 (pas d'image) vs #6.
7. Non-régressions H264/HEVC/VP8/MPEG2 (le chemin de release change pour tous
   les codecs DRMPRIME).

## 11. Replis

- Si le fd natif n'est pas exportable : **N+1** (release-after-next-present),
  zéro fence, une frame de latence.
- Si le patch cedrus est refusé en amont : garder le patch local + le N+1 en
  amont.
- Si le VPU attend trop (fence jamais signalée) : timeout + fallback N+1.

## 12. Références

- `include/uapi/linux/dma-buf.h` : `DMA_BUF_IOCTL_IMPORT_SYNC_FILE`,
  `DMA_BUF_IOCTL_EXPORT_SYNC_FILE`.
- `Documentation/driver-api/dma-buf.rst` : sémantique des usages READ/WRITE et
  interop explicite ↔ implicite.
- `include/linux/dma-resv.h` : ordre KERNEL<WRITE<READ<BOOKKEEP et requêtes.
- `include/media/videobuf2-core.h` : `struct vb2_plane.dbuf`.
- `drivers/staging/media/sunxi/cedrus/cedrus_video.c` : `vb2_dma_contig_memops`,
  `v4l2_m2m`.
- Kodi `xbmc/utils/EGLFence.{h,cpp}` : `CreateGPUFence`, `FlushFence`.
- Kodi `RendererDRMPRIMEGLES.cpp` : `Render` (ligne ~392), `NeedBuffer`
  (ligne ~165).
- linux-media : RFC « videobuf2: opt-in dma_resv producer fences » (avril 2026) ;
  patchset « V4L2 Explicit Synchronization » (Padovan, v8, 2018, non fusionné).

## 13. État vérifié — 2026-12-20 (audit transversal)

> Section datée ajoutée à l'étude §1–12. Les constats ci-dessous viennent de
> lecture de code et de l'historique Git ; **aucune campagne matérielle n'a été
> rejouée dans cette passe**. L'étude d'origine reste valable comme concep­tion.

### 13.1 P0 confirmés par lecture des fichiers

| ID | Fichier | Constat vérifié | Décision |
|---|---|---|---|
| P0-01 | `nixelec-sunxi64/patches/kernel/cedrus-wait-dst-fences.patch:42-46` | `dma_resv_wait_timeout(..., 500 ms)` renvoie `0` au timeout ; le code journalise puis `return 0` : le job est déclaré réussi | Timeout = `-ETIMEDOUT` ; vérifier que le scheduler `v4l2_m2m` marque le buffer en erreur et n'autorise pas sa réutilisation |
| P0-02 | `pkgs/kodi/patches/0005-drmprime-import-sync-file.patch:84-86` | `DMA_BUF_IOCTL_IMPORT_SYNC_FILE` en échec → `LOGWARNING` puis poursuite | Import partiel = échec logique ; pas de réutilisation tant que la protection n'est pas effective |
| P0-03 | même patch, `NeedBuffer()` | `return false` est **délibéré et mesuré** (11/11 : `true` gelait le pool avec OSD, rafales de `timeout waiting for buffer`) | Ne pas rétablir `true` ; suivre un état de synchronisation par buffer |

Commandes de vérification :

```
grep -n -A6 'timeout waiting for dst fences' nixelec-sunxi64/patches/kernel/cedrus-wait-dst-fences.patch
grep -n -A3 'DMA_BUF_IOCTL_IMPORT_SYNC_FILE' pkgs/kodi/patches/0005-drmprime-import-sync-file.patch
grep -n -A12 'bool.*NeedBuffer' pkgs/kodi/patches/0005-drmprime-import-sync-file.patch
```

### 13.2 Contrat de restitution (à vérifier, pas encore implémenté)

| État | Autorisation de réutilisation |
|---|---|
| Tous les objets DMA-BUF protégés | Après signalement des fences importées |
| Import partiel | Interdite |
| FD de fence invalide (`FlushFence`) | Interdite |
| Descripteur absent / vide | Interdite ; le repli EGL doit être un chemin distinct et explicite |
| Extension EGL absente | Interdite sans autre protection démontrée |
| Timeout noyau (`dma_resv_wait_timeout`) | Interdite ; job terminé en erreur |
| Aucun DMA-BUF exploitable | Repli explicitement validé, jamais confondu avec un succès |

Transitions à modéliser : `DECODER_WRITING → READY_FOR_GPU → GPU_READING → REUSABLE`.
Toute erreur mène à un état non réutilisable jusqu'à récupération sûre. Le
contrat doit préciser propriété du buffer, lecteurs simultanés, sens et durée
de vie des fences, et le chemin de récupération.

### 13.3 Politique par plateforme — ne pas mutualiser la garantie

- **Allwinner / Cedrus / DE33** : la protection est la fence GPU importée dans
  le `dma_resv` puis attendue côté producteur. Le patch Kodi 0005 et le patch
  Cedrus forment un couple indissociable.
- **Amlogic / `meson-amvdec`** : les patches VPU 0119–0123 n'ajoutent aucun
  mécanisme `dma_resv` / `IMPORT_SYNC_FILE` équivalent. Ne pas appliquer le
  patch 0005 tel quel sur cette famille ; définir une politique propre ou
  conserver un chemin de restitution sûr spécifique. La compression vidéo
  Amlogic (`AM21B/AM21C`, `DRM_FORMAT_MOD_AMLOGIC_FBC`) est distincte de
  l'AFBC ARM graphique (`meson_osd_afbcd`, GXM/G12A) et n'est pas encore
  transportée ici : aucun `AM21C` ni modifier Amlogic dans ce dépôt.
- Ce que l'on peut partager : identité plateforme, capacités annoncées,
  description des objets DRM PRIME, état du décodage, remontée d'erreurs et
  diagnostic. Les mécanismes de synchronisation restent propres à chaque
  producteur.

### 13.4 Niveaux de preuve

| Niveau | État au 20/12 |
|---|---|
| Lecture de code / historique Git | Confirmé (commandes ci-dessus) |
| Évaluation Nix locale | Non exécutée dans cet audit |
| CI distante | Partielle : `nixelec-sunxi64` `50676464104` en cours sur `8e9029b` ; job média non terminé |
| Campagne matérielle DMA-BUF | Non exécutée |
| Validation visuelle | Non exécutée |

### 13.5 Ce qui n'est pas encore une preuve

Un import de fence réussi dans les logs n'est pas la preuve que le GPU a fini
sa lecture au moment de la réécriture. La campagne A doit mesurer : GPU lent,
fence non signalée, fence en erreur, import partiel, timeout, arrêt Kodi puis
reprise — sur H618 puis sur N5.

### 13.6 Contrat commun de buffers compressés (orientation, non implémenté)

Les deux familles peuvent partager un contrat de transport sans partager leur
mécanisme : identité du producteur, modifier et layout déclarés, objets
DMA-BUF, état de synchronisation, erreurs et diagnostic. Les backends restent
propres : Allwinner AFBC/DE33/FBD d'un côté, Amlogic AMFBC/VD1 de l'autre.
Ce contrat ne doit pas être lu comme une équivalence de garanties : aucune
mesure matérielle AMFBC n'existe encore sur la N5.

### 13.7 Fusion du correctif EPERM — à faire (2026-12-23)

**Pas de PR pour le moment ; correctif non fusionné dans la lignée H618.**
La branche `zibaone/nix-v4l2-request:fix/eperm-drmprime-erreurs` (`32b69b8`,
18 commits uniques / 54 de retard sur `feat/h618-afbc-kodi`) et les forks
`zibaone/xbmc` (`636f16e`) / `zibaone/LibreELEC.tv` (`1589ad1`) sont poussés
sans PR ouverte. À faire : rapatriement sélectif `errno` + harnais T0–T22
sans réintroduire les six patchs H618 supprimés par cette branche, après
stabilisation et verdict visuel. Référentiel : `HavenOS/docs/DECISIONS.md` §G.
