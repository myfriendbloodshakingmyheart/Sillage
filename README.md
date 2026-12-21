# Sillage

**Sillage** est un instrument (VST3, AU, application autonome, et objet Max `sillage~`) qui ne garde d'un son que sa résonance.

On charge un son, Sillage repère la fin de l'attaque, analyse la queue et en extrait les partiels. On choisit ensuite les partiels à garder, un par un ou par groupes, et on joue le résultat au clavier MIDI, sans l'attaque et sans clic.

Deux moteurs, mélangeables :

- **Filtré** : le vrai son, passé dans un filtre spectral qui ne laisse que les bandes autour des partiels choisis. Le grain naturel est conservé.
- **Synth** : une resynthèse additive des mêmes partiels, en sinusoïdes pures, qui suit l'enveloppe du son filtré.

## Utilisation

1. **Charger un son** (bouton ou glisser-déposer : WAV, AIFF, FLAC, OGG, MP3).
2. L'analyse se lance seule. La forme d'onde montre où commence la queue et où se trouve la boucle.
3. Dans le spectre, **clique un partiel** pour l'activer ou le couper, **glisse** pour en peindre plusieurs. Les boutons sélectionnent des groupes : tous, aucun, inverser, graves, médiums, aigus, harmoniques pairs ou impairs.
4. Joue au clavier. Avec **Note auto**, la fondamentale détectée est placée sur sa vraie touche : le clavier joue juste.

### Réglages

| Groupe | Réglage | Rôle |
|---|---|---|
| Analyse | Partiels | Nombre maximum de partiels gardés (jusqu'à 64) |
| | Début queue | Marge après le pic d'attaque, en ms |
| | Émergence | De combien un pic doit dépasser le bruit de fond, en dB |
| | Fréq. min / max | Plage de fréquences analysée |
| Son | Filtré / Synth | Dosage entre le son filtré et la resynthèse |
| | Résidu | Part du son d'origine gardée hors des partiels (1 = queue intacte) |
| | Bande | Largeur de la bande gardée autour de chaque partiel |
| | Contraste | Resynthèse : 0 = partiels au même niveau, 1 = niveaux naturels |
| | Largeur | Resynthèse : répartition des partiels dans la stéréo |
| | Boucle | La note tient tant que la touche est enfoncée |
| | Tenue | Compense la décroissance naturelle (drone stable) |
| Jeu | Attaque, Relâchement, Volume | Enveloppe et niveau |
| | Note de base / Note auto | Touche qui joue le son à sa hauteur d'origine |

## sillage~ pour Max

Le même moteur existe sous forme d'objet Max/MSP, `sillage~`, à utiliser directement dans tes patchs. Ouvre son patch d'aide pour tout essayer.

```
[buffer~ mon_son]
[sillage~ mon_son @partials 32 @mix 0.3]
```

| Message | Effet |
|---|---|
| `set <buffer~>` | Utilise ce buffer~ comme source. Sillage réanalyse tout seul quand on charge un nouveau son dedans |
| `analyze` | Relit le buffer~ et relance l'analyse |
| `note <hauteur> <vélocité>` ou `list` | Joue une note (vélocité 0 = relâchement), polyphonie de 16 voix |
| `bend <demi-tons>`, `flush` | Pitch bend, relâche toutes les notes |
| `all`, `none`, `invert`, `low`, `mid`, `high`, `even`, `odd` | Sélectionne des groupes de partiels |
| `select 1 3 5`, `toggle 2` | Choisit des partiels précis (1 = le plus grave) |
| `export <buffer~>` | Écrit les partiels choisis dans un buffer~ à 2 canaux (Hz, amplitude), puis envoie `npart N` : le format de `st_partials`, prêt pour un moteur additif en gen~ |
| `dump` | Renvoie toutes les informations |

Tous les réglages du plugin existent en attributs : `@partials`, `@tailstart`, `@prominence`, `@fmin`, `@fmax`, `@mix`, `@residual`, `@bandwidth`, `@contrast`, `@width`, `@loop`, `@sustain`, `@attack`, `@release`, `@gain`, `@autoroot`, `@root`.

Sorties : signal gauche, signal droit, et une sortie d'informations (`status`, `fundamental`, `tailstart`, `partials`, `selection`, `npart`).

### Installer sillage~

Télécharge **Sillage-Max-macOS** ou **Sillage-Max-Windows** dans l'onglet **Actions** de GitHub, puis copie le dossier dans `Documents/Max 9/Packages/Sillage` (ou `Max 8`). Relance Max : `sillage~` est disponible partout. Sur Mac, débloque-le une fois :

```bash
xattr -dr com.apple.quarantine ~/Documents/Max\ 9/Packages/Sillage
```

### Compiler sillage~

```bash
cmake -S max -B build-max -DMAX_SDK_PACKAGE_OUT_OF_TREE=ON
cmake --build build-max --config Release
```

Le paquet Max complet se trouve dans `build-max/package`. Le SDK Max est téléchargé automatiquement.

## Comment Sillage évite les clics

Un clic vient toujours d'une discontinuité dans le signal. Sillage en traite trois :

- **le début** : la queue commence sur un passage à zéro, avec un fondu d'entrée de 10 ms ;
- **la boucle** : un fondu enchaîné de 0,5 s est inscrit dans le son. Sa loi (gain constant ou puissance constante) dépend de la corrélation entre les deux segments raccordés ;
- **la fin** : fondu de sortie sans boucle, enveloppe de relâchement pour chaque note.

## Compiler

Il faut [CMake](https://cmake.org) 3.22 ou plus récent et un compilateur C++17 : Xcode sur Mac, Visual Studio 2022 sur Windows, GCC ou Clang sur Linux. JUCE est téléchargé automatiquement.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Les plugins sont dans `build/Sillage_artefacts/Release/` (`VST3`, `AU` sur Mac, `Standalone`). Copie-les dans le dossier de plugins de ton système :

- Mac : `~/Library/Audio/Plug-Ins/VST3` et `~/Library/Audio/Plug-Ins/Components`
- Windows : `C:\Program Files\Common Files\VST3`

Sur Linux, installe d'abord les dépendances listées dans `.github/workflows/build.yml`.

### Tests

```bash
cmake -S . -B build -DSILLAGE_BUILD_TESTS=ON
cmake --build build --target SillageTests
./build/SillageTests_artefacts/Release/SillageTests
```

Ils vérifient l'analyse (fréquences retrouvées à moins de 0,5 Hz), la transparence du filtre spectral, la suppression des partiels non choisis, la continuité de la boucle, et l'absence de clic dans les voix.

`SillagePluginCheck` (même option) teste le plugin complet : il génère un son, l'analyse, le joue en MIDI, enregistre le rendu et une capture de l'interface.

`Tests/max` pilote `sillage~` sans Max, grâce à une imitation de l'API Max : buffer~, attributs, messages, notes, audio et export (Linux ou macOS) :

```bash
B=chemin/vers/max-sdk-base/c74support
g++ -std=c++17 -pthread -DLINUX_VERSION -I$B -I$B/max-includes -I$B/msp-includes -ISource -ITests/max \
    Tests/max/*.cpp max/source/sillage~/sillage~.cpp Source/core/*.cpp -o ExternalCheck && ./ExternalCheck
```

### Compilation automatique

À chaque envoi sur GitHub, l'action `Build` compile Sillage pour macOS, Windows et Linux, lance les tests et publie les plugins ainsi que le paquet Max `sillage~` (macOS et Windows) dans l'onglet **Actions**.

Les plugins Mac compilés ainsi ne sont pas signés. Pour les utiliser, retire la quarantaine :

```bash
xattr -dr com.apple.quarantine ~/Library/Audio/Plug-Ins/VST3/Sillage.vst3
```

## Organisation du code

```
Source/
  core/                 cœur DSP en C++ pur, partagé par le plugin et sillage~
    Analyzer            détection de l'attaque, spectre moyen, plancher de bruit, pics, numéros d'harmoniques
    Renderer            filtre spectral (STFT), fondus, tenue, boucle sans couture
    Voice               une note : lecture interpolée + resynthèse additive, enveloppe
    Engine              instrument polyphonique complet, analyse en arrière-plan
  PluginProcessor       plugin JUCE : paramètres, état
  PluginEditor, ui/     interface du plugin
max/                    objet Max sillage~ et son patch d'aide
Tests/                  tests du cœur, du plugin complet et de sillage~
```

L'analyse et le rendu tournent sur un fil séparé. Le fil audio ne fait jamais d'allocation ni de libération de mémoire. Une amélioration du cœur profite à la fois au plugin et à `sillage~`.

## Licence

Sillage utilise [JUCE](https://juce.com), distribué sous licence AGPLv3 pour les projets open source. Sillage est donc publié sous **AGPLv3**. Ajoute le texte de la licence dans un fichier `LICENSE` (GitHub le propose à la création du dépôt).
