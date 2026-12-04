# kodi-declarative — étude de design

> Statut : **design arrêté le 2026-11-26, zéro code**. Ce document ne modifie
> aucun paquet, module ou addon. Il décide d'une direction et des portes de
> sortie ; l'implémentation est un chantier séparé.
>
> Périmètre : le paquet `kodi` de ce dépôt (variante « declarative »), les
> options de `nixelec-kiosk`, et l'addon de réglages côté consommateur.
>
> Références : [`../README.md`](../README.md) §Le réglage qui commande tout,
> `nixelec-kiosk/modules/kodi-gbm.nix` (unité `kodi-settings`, `homeMenu.hidden`,
> `settingsLevel`), `HavenOS/docs/specs/havenos-settings.md` (D1–D15, frontière
> privilégiée), `HavenOS/docs/backlog-zero3.md` #29.

---

## 1. Constat

Trois mécanismes coexistent déjà, tous corrects localement mais aucun
n'est une source de vérité unique :

| Mécanisme | Où | Ce que ça fait | Limite |
|---|---|---|---|
| Patch de données `0002` | ce dépôt, `postPatch` | bascule le `<default>` de `videoplayer.useprimedecoder` dans `system/settings/linux.xml` + garde-fou `grep` | un seul réglage, écrit à la main |
| Unité `kodi-settings` | `nixelec-kiosk` | réécrit `guisettings.xml` et `addon_data/<id>/settings.xml` avant **chaque** démarrage | `xmlstarlet -u` est un no-op silencieux si le nœud manque ; gabarit minimal obligatoire ; `default="true"` à retirer ; `id` inconnu accepté sans effet |
| `homeMenu.hidden` | `nixelec-kiosk` | pose des booléens `homemenuno*` dans `addon_data/skin.estuary/settings.xml` | cache les entrées, n'en ajoute pas ; lié à Estuary |

Le module force aujourd'hui `settingsLevel = expert` : sur un kiosque, le
niveau « standard » masque des réglages utiles (cache vidéo, accélération
matérielle) et personne n'ouvrira l'interface pour les débloquer. Résultat :
l'interface offre des centaines de réglages dont la quasi-totalité ne doit pas
être touchée, et les quelques-uns qui comptent sont noyés.

L'étude `havenos-settings.md` a déjà arrêté la frontière privilégiée pour
l'addon de réglages (D3 = `wpa_cli` + groupe `wifi`, D4 = store age local,
D9 = secrets d'addons dans `addon_data`, D15 = helper root socket-activé).
**Cette frontière n'est pas réouverte ici.** Le présent document traite
uniquement de la *surface de réglages de Kodi lui-même*.

## 2. Question

Puisqu'on maintient déjà un Kodi patché, faut-il modifier Kodi pour obtenir
un « kodi-declarative » : un Kodi épuré, dont la majorité de la configuration
est déclarative, avec un mécanisme générique pour exposer les seuls paramètres
choisis comme modifiables par l'utilisateur — afin de simplifier les menus et
d'ajouter ceux qui manquent ?

**Réponse courte : oui aux données de définition de Kodi, non à son moteur
C++.** La transformation se fait dans `system/settings/*.xml`, qui est déjà
le point où vit le patch `0002`. Aucun patch de `CSettingsManager` n'est
nécessaire, donc aucun rebuild C++ de plus à chaque montée de Kodi.

## 3. Ce que Kodi offre déjà (et que l'on peut utiliser tel quel)

Vérifié dans `system/settings/settings.xml` de Kodi 21.3 (tag `21.3-Omega`) :

- chaque réglage porte `id`, `type`, `label`, `help`, `<default>`,
  `<constraints>` (options, minimum, maximum, pas) et `<control>` ;
- `<level>` va de 0 (basic) à 3 (expert). Le niveau **4 existe déjà** et est
  le niveau interne : Kodi l'utilise pour ses réglages cachés
  (`musiclibrary.exportfiletype` et alii, commentés « Hidden settings »).
  Mettre un réglage au niveau 4 le **masque de toute l'UI sans le supprimer**
  — le code qui lit l'id continue de fonctionner ;
- `<dependencies type="visible|enable">` et `<requirement>` permettent de
  conditionner l'affichage ;
- la hiérarchie `section → category → group` est présentationnelle : un
  réglage est référencé par son `id`, pas par sa catégorie. On peut donc
  regrouper des ids choisis dans une catégorie dédiée sans casser les
  consommateurs ;
- `guisettings.xml` est réécrit à l'arrêt, et un `<setting default="true">`
  fait ignorer le texte par Kodi — d'où les précautions de l'unité actuelle.

Côté API :

- `Settings.GetSettings` / `Settings.SetSettingValue` /
  `Settings.ResetSettingValue` (JSON-RPC) lisent, écrivent et **réinitialisent
  au défaut compilé** un réglage par id. C'est exactement le couple attendu
  « modifier / revenir au déclaratif » ;
- `Addons.SetAddonSettings` n'existe pas en Kodi 21 (noté dans
  `HavenOS/HANDOFF.md`, session 2026-11-08) : les réglages d'addons passent
  par l'addon lui-même (`xbmcaddon.setSetting`) et son propre écran ;
- la page d'accueil d'Estuary est un skin : masquer des entrées se fait déjà
  par booléens, **ajouter** des entrées demande un overlay de skin (données
  XML), pas du C++.

## 4. Décisions arrêtées

| ID | Décision | Raison |
|---|---|---|
| **K1** | `kodi-declarative` est une **variante de paquet** de `kodi-kiosk`, pas un fork du moteur de réglages. | Un patch C++ sur `CSettingsManager` se rebase à chaque bump de Kodi et change le store path ; les données, elles, se régénèrent et sont vérifiables par un `grep` comme le patch `0002`. Un patch, une couche. |
| **K2** | La source de vérité est un **manifeste Nix**, pas un XML édité à la main. Le XML de définitions est *généré* depuis ce manifeste. | Évite de remplacer un bricolage `xmlstarlet` par un bricolage `sed`. Le manifeste est la seule chose que l'on écrit. |
| **K3** | Tout réglage **non choisi** est mis au **niveau 4** (interne), jamais supprimé. | Kodi garde l'objet réglage, le code qui le lit ne casse pas, et la valeur est celle compilée. Réversible d'un simple changement de manifeste. |
| **K4** | Les réglages **choisis comme modifiables** sont regroupés dans une catégorie dédiée, au niveau 0, avec leurs contraintes d'origine. | `settingsLevel = basic` suffit : le menu « Réglages » devient court, sans déverrouillage expert. Ce sont les « menus nécessaires » ajoutés. |
| **K5** | Les valeurs déclaratives vivent dans les `<default>` compilés ; les overrides utilisateur vivent dans le `guisettings.xml` de Kodi, écrit via `Settings.SetSettingValue`. | Supprime l'écriture maison dans `userdata` au fonctionnement normal. Priorité : `override utilisateur > défaut Nix`. |
| **K6** | `ResetSettingValue` est le seul chemin de retour au déclaratif, et un `havenos settings reset` générique l'appelle pour tous les ids du manifeste. | Un seul implementeur du « retour à la normale », au lieu d'un `rm` de fichier dont on ne sait pas ce qu'il emporte. |
| **K7** | L'unité `kodi-settings` est conservée **uniquement comme migration** : sur un profil existant, elle retire les ids managés de `guisettings.xml` pour que les defaults compilés reprennent la main. Sur profil neuf, zéro intervention. | Les carte déployées ont des valeurs explicites héritées ; il faut une transition, mais pas un mécanisme permanent. |
| **K8** | L'addon de réglages rend le manifeste de façon **générique** (id, libellé Kodi, type, contraintes) ; aucune UI codée en dur par réglage. | C'est le « mécanisme générique pour modifier les paramètres users choisis » : ajouter un réglage = une ligne de manifeste, pas une branche de code. |
| **K9** | Les secrets et les réglages système privilégiés restent régis par `havenos-settings.md` (store age, `addonSettingsFile`, `havenos-configd`) ; ils ne passent **pas** par le manifeste Kodi. | Le store de Kodi est lisible par tous les addons ; un secret n'a pas sa place dans `guisettings.xml`. |
| **K10** | Pour les réglages d'addons, v1 = statu quo (`addonSettings` / `addonSettingsFile`) ; le manifeste ne couvre que les réglages cœur de Kodi. | Les defaults d'addons sont déjà déclaratifs dans leurs paquets respectifs ; les étendre demanderait de régénérer les `settings.xml` de tiers. |
| **K11** | Les entrées de menu ajoutées passent par un **overlay de skin généré** ; l'option `homeMenu.hidden` reste disponible pour les profils qui ne consomment pas la variante declarative. | Ajouter une entrée est un changement de skin, pas un changement de Kodi. |
| **K12** | `kodi-kiosk` reste la variante neutre et continue d'être publiée ; `kodi-declarative` s'ajoute, sans migration forcée des hôtes. | Deux store paths, deux builds CI ; changer le paquet d'un coup forcerait un rebuild aarch64 sous émulation sur les postes x86. |
| **K13** | `settingsLevel` passe à `basic` sur les profils declarative (au lieu de `expert`). | Conséquence directe de K3+K4 : tout ce qui doit être vu est au niveau 0. |
| **K14** | Aucune affirmation matérielle : la validation est évaluation + build + observation de l'UI, pas une preuve de lecture VPU. | Règle du workspace : un build vert n'est pas une validation matérielle. |

## 5. Architecture

### 5.1 Le manifeste

Une seule table, consommée par les trois étages. Chaque entrée porte :

| Champ | Rôle |
|---|---|
| `id` | identifiant Kodi (`filecache.memorysize`, `videoplayer.useprimedecoder`, …) |
| `mode` | `declarative` (valeur fixée, niveau 4) ou `user` (exposé, niveau 0) |
| `value` | valeur déclarative (pour les deux modes) |
| `type`, `constraints` | copiés de la définition amont, utilisés par l'UI pour valider |
| `label` | label numérique Kodi, pour garder les traductions |
| `category` | Pour les `user`, la catégorie du manifeste (ex. « Lecture », « Audio », « Réseau ») |
| `source` | chemin d'option Nix d'origine, pour la traçabilité et le message d'erreur |

`mode = declarative` est le cas par défaut de toute valeur posée par le
profil : elle cesse d'être modifiable depuis l'interface et devient un défaut
compilé. `mode = user` est une décision explicite, toujours accompagnée de son
type et de ses contraintes.

### 5.2 Chaîne de transformation

```text
                       manifeste Nix (source de vérité)
                                  │
        ┌─────────────────────────┼──────────────────────────┐
        ▼                         ▼                          ▼
  génération XML            addon settings             overlay skin
  system/settings/          resources/settings.xml      Home.xml
  section/category dédiée   (écran générique)           entrées ajoutées
        │                         │                          │
        ▼                         ▼                          ▼
  kodi-declarative          service.havenos.settings    skin overlay
  (postPatch + gate)        (JSON-RPC cœur,              (données, pas C++)
                             xbmcaddon pour l'addon)
```

**Au build** (`nix-v4l2-request`) : un patch de données, généré, applique à
`system/settings/settings.xml` et `linux.xml` les `<default>`, les
`<level>4</level>` et le regroupement des `user` dans une catégorie dédiée.
Un `postPatch` vérifie, pour chaque id du manifeste : présence exacte,
`<default>` final, `<level>` final, unicité de l'id, XML parsable. C'est le
même modèle que le garde-fou du patch `0002` : un patch de données peut
s'appliquer ailleurs sans échouer, donc on vérifie la valeur finale.

**Au démarrage** (consommateur) : profil neuf → rien à faire, les defaults
compilés sont corrects. Profil existant → l'unité de migration retire les ids
managés de `guisettings.xml` ; Kodi les retrouve sous forme de défauts.

**À l'usage** : l'addon lit `Settings.GetSettings`, affiche les seuls ids
`user` du manifeste, écrit avec `Settings.SetSettingValue`. Le « retour au
déclaratif » appelle `Settings.ResetSettingValue` sur le même id : Kodi
réutilise le défaut compilé, sans fichier maison à supprimer.

### 5.3 Précédence

```text
secret provisionné (addonSettingsFile / configd)  >  override utilisateur
    >  défaut compilé depuis le manifeste  >  défaut amont Kodi
```

C'est la généralisation de la règle déjà écrite dans `havenos-settings.md` §4
(`état runtime > import provisioning > ragenix > défaut Nix`), appliquée ici
aux réglages non secrets.

## 6. Ce qui disparaît / ce qui apparaît

| Disparaît du chemin normal | Apparaît |
|---|---|
| `xmlstarlet` sur `guisettings.xml` pour les valeurs déclaratives | un patch de données généré + son gate |
| `settingsLevel = expert` comme contournement | catégorie « Réglages » au niveau 0, `basic` |
| menaces de no-op silencieux sur nœud absent (`default="true"`, gabarit) | validation au build : id absent ou valeur fausse = échec de build |
| id inconnu écrit sans effet | id inconnu dans le manifeste = échec du gate |
| `homeMenu.hidden` comme seul levier de menu | overlay de skin généré, pour masquer **et** ajouter |
| lecture/écriture directe de `userdata` par une unité shell | `Settings.SetSettingValue` / `ResetSettingValue` |

Ce qui reste : les patches matériels `0001`, `0003`, `0004`, `0005`, le
fenêtrage, l'élagage, la frontière privilégiée de `havenos-settings.md`, et
les secrets provisionnés hors du store.

## 7. Portes de sortie (vérification du design)

1. **Gate de génération** : `nix flake check` échoue si un id du manifeste
   n'existe pas, est dupliqué, ou n'a pas le `<default>`/`<level>` attendu.
2. **Gate de parité** : `kodi-declarative` et `kodi-kiosk` construisent sur le
   runner ARM natif et publient leurs narinfos vérifiées (comme `kodi-kiosk`
   aujourd'hui) ; aucun consommateur ne bascule avant publication.
3. **Évaluation x86** : les toplevels des profils declarative s'évaluent sans
   builder ARM, par `nix eval ...drvPath`.
4. **Observation UI (carte)** : la page « Réglages » ne contient que les ids
   `user` ; un id `declarative` absent en expert comme en basic ;
   `Settings.GetSettings` rend la valeur déclarative sur profil neuf.
5. **Aller-retour (carte)** : modifier un id `user` depuis l'addon, le lire par
   JSON-RPC, appeler le reset générique, relire la valeur déclarative.
6. **Migration (carte)** : un profil pré-declarative avec une valeur explicite
   hostile retrouve la valeur déclarative au premier démarrage.
7. **Aucune régression** : menu d'accueil, CEC, décodage `DRMPRIME`, addons
   activés ; ces items sont observés, pas déclarés prouvés par le build.

## 8. Coûts et risques assumés

| Risque | Mitigation |
|---|---|
| Montée de Kodi 21 → 22 : le XML de définitions change et le patch généré ne s'applique plus | le gate échoue bruyamment au build ; le manifeste est revu à la lumière du nouveau XML, comme le sont aujourd'hui les patches `0001`–`0005` |
| Divergence de cache : le store path de Kodi change | construire et publier la variante sur le runner ARM avant tout changement de profil ; ne jamais annoncer 50 min pour un build local émulé |
| `<level>4</level>` mal interprété par une future version de Kodi | test 4 ci-dessus vérifie l'absence dans l'UI en expert ; le niveau 4 est déjà utilisé par Kodi lui-même |
| Un réglage `user` masqué par un `<requirement>` ou une `<dependency>` propre à la plateforme | ne pas mettre dans le manifeste un réglage à requirement matériel ; la porte 4 le détecte |
| Deux sources de vérité si un profil écrit encore `nixelec.kiosk.settings` pour un id `user` | l'option est rendue invalide à l'éval si un id figure dans les deux ; la migration ne touche que les ids `declarative` |
| Addons non fiables : tout addon peut modifier un réglage exposé | surface volontairement limitée aux ids `user`, pollables et réinitialisables ; la question de confiance plus large reste D3/D15 de l'étude settings |
| Un overlay de skin dérive avec Estuary | même discipline que les patches Kodi : gate sur l'entrée attendue, pas de recopie du skin complet |

## 9. Périmètre v1 / hors périmètre

**v1 (design)** : réglages cœur de Kodi, catégorie « Réglages » générée,
masquage par niveau 4, reset générique, migration des profils existants,
entrées de menu ajoutées via overlay de skin.

**Hors périmètre** : modification du moteur C++ de Kodi, COS des secrets
(déjà couvert), WPA3-SAE, Bluetooth, reprise du code de
`service.libreelec.settings`, configuration des addons tiers, preuve
matérielle du décodage, suppression de `kodi-kiosk`.

## 10. Relation avec les documents existants

- `HavenOS/docs/specs/havenos-settings.md` reste l'autorité pour la
  **frontière privilégiée** (D3, D4, D9, D15) et les secrets. Ce document ne
  la réécrit pas.
- `nixelec-kiosk/docs/contrat.md` reste l'autorité pour la séparation
  faits de carte / options du kiosque. Le manifeste est consommé côté
  profil, jamais publié par la couche carte.
- `nix-v4l2-request/README.md` reste l'autorité pour l'état mesuré du
  décodage ; ce document n'ajoute aucune mesure matérielle.

---

## 11. Critères d'acceptation du *design*

Le design est considéré arrêté lorsque :

1. la question « modifier Kodi ? » a une réponse explicite : **données oui,
   moteur non** (§2, K1) ;
2. la source de vérité est unique et nommée (manifeste, §5.1) ;
3. le mécanisme générique de modification utilisateur est défini sans coder
   d'UI par réglage (K8, §5.2) ;
4. la simplification des menus et l'ajout d'entrées ont chacun un chemin
   (K3/K4/K13 et K11) ;
5. les fronts avec l'existant sont tracés (K7 migration, K9/K10 secrets et
   addons, §10) ;
6. les portes de sortie sont mesurables avant tout build (§7).

Aucun de ces critères ne nécessite d'écrire du code. L'implémentation reste
une décision séparée, prise après arbitrage du coût de rebuild de la variante.
