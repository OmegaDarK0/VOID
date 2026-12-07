# Framework VOID (`v0.1.0-beta`)

*Lire dans une autre langue : [English](README.md)*

**VOID** est une couche d'abstraction plateforme (PAL) bas niveau et déterministe, écrite en **C17** strict et distribuée sous licence **LGPL-3.0**. Conçu comme le socle natif du moteur **SOUL**, VOID impose un modèle zéro allocation en runtime, une ABI C17 opaque (`extern "C"`) et une isolation totale vis-à-vis du système d'exploitation et des backends tiers.

## 1. Philosophie & Garanties Architecturales

VOID trace une frontière stricte entre la logique moteur/applicative et le système d'exploitation :

* **Zéro `malloc`/`free` en runtime :** Toutes les allocations proviennent d'une unique réservation de mémoire virtuelle OS, découpée en arènes linéaires déterministes protégées par spinlock (`VoidArena`).
* **ABI C17 Opaque :** Chaque handle (`VoidArena`, `VoidWindow`, `VoidTexture`, `VoidSound`, `VoidMusic`) est exposé derrière une façade `VOID_API` propre (`void.h`), sans jamais exposer les en-têtes OS ou tiers (`SDL2`, Win32, POSIX) au code C17/C++20 en aval.
* **Relocalisable par conception :** Chaque distribution embarque un lanceur natif léger (`VOID_Launcher`) à la racine qui résout son propre dossier, fixe le répertoire de travail, gère les surcharges `.ini` (`target`, `args`) et délègue l'exécution vers `bin/`.

## 2. Architecture & Particularités Techniques (`src/` — 16 fichiers)

Plutôt que d'encapsuler des appels OS/SDL un par un, chaque brique adopte des partis pris techniques pensés pour le *Data-Oriented Design* (DOD) et le temps réel :

### Arènes Mémoire (`memory.c`)
* **Réservation OS unique :** Réserve un seul bloc de mémoire virtuelle contigu (`VirtualAlloc` sous Windows, `mmap` sous POSIX) en tant que `ROOT_MASTER`, puis y découpe jusqu'à 16 sous-arènes enregistrées (`void_arena_suballoc`), chacune protégée par son propre spinlock atomique.
* **Cycles de vie en $O(1)$ :** Réinitialisation instantanée (`void_arena_reset`) et rollbacks imbriqués par portée (`VoidScope` via `void_arena_push` / `void_arena_pop`). Passer `NULL` cible automatiquement l'arène par défaut active (`void_memory_set_default_arena`).
* **Optimisations sommet de pile & Télémétrie :** `void_arena_realloc` redimensionne en place sans copie lorsque le bloc se trouve au sommet de l'arène ; `void_arena_memmove` promeut des données vers une autre arène et rembobine la source si elle était au sommet. Inclut des utilitaires chaînes sur arène (`strdup`, `strndup`, `sprintf`) et une télémétrie en base 2 IEC (`B`, `KiB`, `MiB`, `GiB`).

### Géométrie Vectorielle Zéro-Alloc & Rendu 2D (`gfx.c`, `render.c`, `texture.c`)
* **Tessellation vectorielle à 0 octet net (`gfx.c`) :** Les formes 2D accélérées matériellement (cercles, ellipses, anneaux, secteurs angulaires, capsules, rectangles arrondis, lignes épaisses, courbes de Bézier quadratiques, polygones réguliers, quads texturés) allouent leurs tampons temporaires dans un `VoidScope` immédiatement libéré après soumission. Le nombre de segments s'adapte dynamiquement au rayon (borné entre 16 et 256).
* **Triangulation de polygones concaves (`gfx.c`) :** Détecte automatiquement la convexité ; les formes convexes passent par un *triangle fan* rapide, tandis que les polygones concaves sont triangulés à la volée par **Ear Clipping** avec normalisation du sens d'enroulement.
* **VRAM, FBO & Alpha Prémultiplié (`texture.c`, `render.c`) :** Les handles opaques `VoidTexture` mettent en cache leurs dimensions dans l'arène et supportent le chargement depuis disque ou mémoire (`void_texture_load_from_memory`), le streaming de pixels RGBA32 (`update` / `update_rect`), les cibles de rendu FBO hors-écran (`void_texture_create_target` / `void_window_set_render_target`), le filtrage par texture (`NEAREST`, `LINEAR`, `BEST`), la mise à l'échelle logique et les modes de fusion en alpha prémultiplié (`VOID_BLEND_PREMULTIPLIED`, `VOID_BLEND_ADD_PREMULTIPLIED`).

### Journalisation Lock-Free & Terminal Interactif (`log.c`)
* **Ring Buffer sans allocation :** Tampon circulaire MPSC lock-free de 1024 entrées (messages de 256 octets) horodatées par ticks haute résolution, avec identifiant de thread et 6 niveaux de sévérité (`DEET`, `INFO`, `OK`, `WARN`, `ERROR!`, `FATAL!`).
* **En-têtes de session & Rotation automatique :** Écrit un en-tête complet (nom d'application, version, commit Git, mode de build, standard C, compilateur, OS/arch, cœurs CPU, PID), effectue une rotation automatique à `1 MiB`, purge les anciens fichiers (`max_files`, 10 par défaut) et gère les dossiers de logs cachés (`.logs` sous POSIX, `FILE_ATTRIBUTE_HIDDEN` sous Windows).
* **Console non-bloquante synchronisée :** `void_console_enable_input` / `void_console_poll_line` lisent `stdin` de façon asynchrone (`termios` + `poll` sous POSIX, Console Input API sous Windows). `void_log_flush()` efface puis redessine proprement l'invite `> ` en cours pour que les logs entrants ne corrompent jamais la saisie.

### Lanceur Relocalisable (`launcher.c`)
* **Point d'entrée autonome :** Résout son propre chemin exécutable (`GetModuleFileNameA` / `/proc/self/exe`), place le répertoire de travail à la racine de la distribution et exécute `bin/<cible>`.
* **Surcharge sans recompilation (`.ini`) :** Par défaut, retire `_Launcher` et `.exe` de son propre nom pour déduire le binaire dans `bin/`. Si un fichier `<NomDuStub>.ini` (prioritaire) ou `launcher.ini` (fallback) est présent à côté du lanceur, il surcharge la cible et préfixe les arguments par défaut avant de transmettre ceux de l'utilisateur :
  ```ini
  # Exemple : DroneWarfare.ini (à côté d'un lanceur renommé DroneWarfare)
  target = SOUL
  args = --module bin/libdrone_warfare.so
  ```

### Fichiers Natifs & Socle Hot-Reload (`file.c`, `library.c`)
* **Appels système directs (`file.c`) :** Contourne la mise en tampon `stdio` via `CreateFileA`/`ReadFile`/`WriteFile` (Windows) et `open(O_CLOEXEC)`/`read`/`write` (POSIX). `void_file_read` alloue directement dans l'arène par défaut avec un octet nul final (`'\0'`) et rembobine via `VoidScope` en cas d'erreur de lecture.
* **Briques de Hot-Reload (`file.c`, `library.c`) :** Associe `void_file_get_mtime` (précision nanoseconde), `void_file_copy` (tampon 16 KiB pour les copies temporaires non verrouillées) et le chargement dynamique multi-OS (`LoadLibraryA`/`dlopen`) pour recharger des modules/shards de gameplay à chaud.

### Fenêtrage & Périphériques HID (`window.c`, `input.c`)
* **Fenêtrage HighDPI (`window.c`) :** Création pilotée par masques de bits, accesseurs/mutateurs temps réel (plein écran bureau, sans bordure, redimensionnable, capture souris, minimisation/maximisation, visibilité du curseur) et détection par frame via `void_window_was_resized`.
* **HID sur front montant/descendant (`input.c`) :** États unifiés `pressed`, `just_pressed` et `just_released` pour clavier, souris et jusqu'à **4 manettes hot-plug** avec zones mortes redimensionnées (`0.15` par défaut) et vibrations haptiques. Les coordonnées souris sont converties en espace logique (`SDL_RenderWindowToLogical`), avec suivi précis de la molette et tampon UTF-8 par frame pour la saisie texte.

### Système, Temps, Concurrence & Audio Spatialisé (`core.c`, `time.c`, `thread.c`, `audio.c`)
* **Système & Temps (`core.c`, `time.c`) :** Détection des cœurs CPU logiques (`void_get_core_count`), entropie noyau 64 bits (`BCryptGenRandom` / `/dev/urandom`), ticks/compteurs monotones haute résolution et delta-time backend.
* **Concurrence (`thread.c`) :** Threads détachés, identifiants de thread, mise en veille, backoff matériel (`void_processor_pause`) et opérations atomiques 32 bits lock-free (`load`, `store`, `increment`, `decrement`, `compare`).
* **Audio Spatialisé 32 Canaux (`audio.c`) :** Lecture multi-codecs (`WAV`, `FLAC`, `MOD`, `MP3`, `OGG`) avec volume par canal, volume maître, contrôle musical et spatialisation 2D temps réel (panoramique 360° et atténuation par distance).

## 3. Plateformes Supportées & Profils de Build

VOID s'appuie sur un système de profils (`legacy` vs `enhanced`) pour concilier compatibilité OS étendue et runtimes modernes depuis un unique `Makefile`.

| OS Cible | Architectures | Profil `legacy` | Profil `enhanced` | Chaîne de compilation |
| :--- | :--- | :--- | :--- | :--- |
| **Linux** | `x86_64`, `x86` | `glibc 2.17` | `glibc 2.31+` | GCC |
| **Windows** | `x86_64`, `x86` | `msvcrt` | `ucrt` | MinGW-w64 GCC |

Les dépendances précompilées (`SDL2`, `SDL2_image`, `SDL2_mixer`) sont résolues automatiquement depuis `vendor/lib/<triplet>/`.

## 4. Compilation, Exécution & Packaging

### Variables de Build

| Variable | Valeurs | Défaut | Description |
| :--- | :--- | :--- | :--- |
| `OS` | `linux`, `windows` | OS hôte | Système d'exploitation cible. |
| `ARCH` | `x86_64`, `x86` | Arch hôte | Architecture CPU cible. |
| `MODE` | `debug`, `release` | `debug` | Debug (`-Og -g`, console) ou Release durci (`-O2`, PIE, RELRO, stack protection, `-mwindows`). |
| `TAG` | `legacy`, `enhanced`, *(libre)* | *(aucun)* | Suffixe de profil ; sélectionne `glibc 2.17` / `2.31` sous Linux et isole les répertoires de sortie. |
| `GLIBC` | ex. `2.17`, `2.31` | *(via `TAG`)* | Surcharge explicite du triplet `glibc` sous Linux. |
| `RUNTIME` | `msvcrt`, `ucrt` | `msvcrt` | Sélection du runtime C Windows (`x86_64`). |
| `ARGS` | Drapeaux de test | *(aucun)* | Arguments transmis à l'exécutable par `make run`. |

### Commandes Courantes

```bash
# Inspecter la toolchain, les répertoires et les drapeaux résolus
make info

# Compiler l'exécutable, la bibliothèque partagée (libVOID.so / VOID.dll) et le lanceur
make all

# Compiler uniquement la bibliothèque partagée ou le lanceur
make lib
make stub

# Cross-compiler pour Windows x86_64 (UCRT) en mode release depuis Linux
make OS=windows ARCH=x86_64 RUNTIME=ucrt TAG=enhanced MODE=release all

# Compiler Linux x86_64 pour le profil legacy (glibc 2.17)
make OS=linux ARCH=x86_64 TAG=legacy MODE=release all

# Exécuter le binaire (utilise Wine automatiquement lors de la cross-compilation Windows sous Linux)
make run
make run ARGS="all"

# Générer un dossier de distribution autonome et les archives .zip / .tar.gz dans dist/
make release

# Cibles de nettoyage
make clean      # Supprime les objets/dépendances pour la cible et le mode courants
make fclean     # Supprime tout l'arbre de build de la cible courante
make distclean  # Supprime les archives dans dist/
make purge      # Supprime à la fois build/ et dist/
```

### Suite de Tests & Sandbox Intégrée

L'exécutable de test (`src/main.c`) accepte des filtres par sous-système ou lance le bac à sable interactif par défaut :

```bash
./build/linux-x86_64/bin/VOID [system] [memory] [file] [thread] [render] [all]
```

### Structure de Distribution (`make release`)

```text
dist/VOID-0.1.0-beta-<os>-<arch>[-<tag>]/
├── VOID_Launcher[.exe]   # Point d'entrée relocalisable (CWD, lecture .ini, lancement bin/)
├── bin/
│   ├── VOID[.exe]        # Binaire principal
│   └── *.dll             # (Windows) VOID.dll et dépendances runtime
├── lib/
│   ├── libVOID.so        # (Linux) Bibliothèque partagée et .so vendor
│   └── libVOID.dll.a     # (Windows) Bibliothèque d'importation pour l'édition de liens
├── include/              # En-têtes publics C17 (void.h, voiddef.h)
├── assets/               # Ressources runtime (si présentes)
└── README.md
```

## 5. Démarrage Rapide Minimal (C17)

```c
#include "void.h"

int main(void) {
    if (!void_init()) return -1;

    VoidArena *root  = void_memory_init(64 * MiB);
    VoidArena *frame = void_arena_suballoc(root, "FRAME", 4 * MiB);

    VoidWindow *window = void_window_create(
        "VOID Quickstart",
        VOID_WINDOWPOS_CENTERED, VOID_WINDOWPOS_CENTERED,
        1280, 720,
        VOID_WINDOW_SHOWN | VOID_WINDOW_RESIZABLE,
        VOID_RENDER_ACCELERATED | VOID_RENDER_PRESENTVSYNC
    );

    void_memory_set_default_arena(frame);

    while (void_window_is_running(window)) {
        void_window_poll_events(window);
        if (void_window_should_close(window) || void_input_is_key_just_pressed(VOID_KEY_ESCAPE)) {
            void_window_close(window);
        }

        void_render_clear(window, 18, 18, 24, 255);
        void_gfx_draw_circle(window, 640.0f, 360.0f, 80.0f, 80, 200, 255, 255, true);
        void_render_present(window);

        void_log_flush();
        void_arena_reset(frame); // Nettoyage par frame en O(1)
    }

    void_memory_set_default_arena(NULL);
    void_window_destroy(window);
    void_exit();
    return 0;
}
```

## 6. Feuille de Route

### `v0.1.x` — Consolidation de la PAL & Bases ARM64 *(Branche actuelle)*

* [x] Micro-noyau C17 strict, arènes virtuelles hiérarchiques/scopées (`VoidArena` / `VoidScope`), et logger lock-free avec rotation de fichiers et console non-bloquante synchronisée.
* [x] Fenêtrage, rendu 2D, cibles FBO, géométrie vectorielle zéro-allocation (`gfx.c`), entrées en résolution logique, 4 manettes et audio spatialisé 32 canaux.
* [x] Entrées/sorties fichiers natives (`mtime`, copie, lecture sur arène), chargement dynamique pour le hot-reload, entropie matérielle 64 bits et lanceur relocalisable `VOID_Launcher` avec surcharges `.ini`.
* [x] Système de build multi-profils GCC / MinGW-w64 (`legacy` / `enhanced`) pour Linux & Windows (`x86_64`, `x86`) avec packaging release automatisé.
* [ ] **Support Linux `arm64`** via cross-compilation GCC intégrée au `Makefile` et au système de profils.
* [ ] **Support Windows `arm64`** (via MinGW-w64 GCC à mesure de sa maturité).

### `v0.2.0` — Pile OpenGL Native, Typographie & Intégration Clang *(Prochaine majeure)*

* [ ] **Migration de SDL2 vers une pile OpenGL native :** Remplacement de `SDL2`, `SDL2_image` et `SDL2_mixer` par une pile plus bas niveau (**OpenGL**, **GLFW**, **GLAD**, **OpenAL**) pour débloquer les shaders GLSL programmables, le batching VBO/VAO et le contrôle complet du rendu.
* [ ] **Typographie native (`FreeType`) :** Introduction de **FreeType** pour la rastérisation vectorielle de polices et la génération d'atlas de glyphes.
* [ ] **Intégration Clang/LLVM :** Support de premier plan pour Clang/LLVM aux côtés de GCC afin d'élargir la cross-compilation desktop, mobile, web et consoles.
* [ ] **Évolution du build (`CMake`) :** Introduction de **CMake** (en complément ou remplacement du `Makefile`) pour une intégration fluide avec **SOUL** et les IDE modernes.

### Horizon Long Terme

* [ ] **Architecture modulaire `*.void` :** Découpage en un noyau minimal `void-core` et des modules interchangeables à chaud (`gfx.void`, `audio.void`, `input.void`, `net.void`).
* [ ] **Conteneurs d'assets binaires (`assets.void`) :** Packs alignés mappés en mémoire pour un streaming sans surcoût vers la VRAM et les tampons audio.
* [ ] **RHI Multi-Backends & Cibles étendues :** Abstraction du rendu vers **Vulkan**, **DirectX 11/12** et **Metal**, ouvrant le portage vers **macOS / iOS**, **Android**, **WebAssembly** et consoles.

## 7. Licence

Le framework **VOID** est distribué sous licence **GNU Lesser General Public License v3.0 (LGPL-3.0)**.