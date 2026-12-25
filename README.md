<img src="logo.svg" width="112" alt="Logo de My Voice">

# My Voice

Modificateur de voix pour micro.

**[Télécharger My Voice pour Windows](https://yrrrrr7.github.io/myvoice/MyVoice.exe)** (installation en un clic, mises à jour automatiques). Il existe aussi une [version web](https://yrrrrr7.github.io/myvoice/) pour Chrome et Edge.

- Le son est traité sur ton ordinateur. Rien n'est envoyé ni enregistré.
- Pour Discord et les jeux, installe [VB-CABLE](https://vb-audio.com/Cable/), envoie la voix vers « CABLE Input », puis choisis « CABLE Output » comme micro dans Discord.
- Les nouveautés arrivent toutes seules, environ une à deux minutes après leur publication.

## Modifier

| Fichier | Ce qu'il contient |
|---|---|
| `voix.json` | Les voix proposées à tout le monde |
| `style.css` | Les couleurs et les thèmes |
| `index.html`, `app.js` | La page et son fonctionnement |
| `src/windows/` | Le logiciel Windows. Pour publier une version : augmenter `VERSION` dans `version.h`, lancer `sh src/windows/compiler.sh`, envoyer `MyVoice.exe` et `version.json` |
| `src/` | Le traitement du son, à recompiler avec `sh src/compiler.sh` (demande `pip install ziglang`) |

Dans `voix.json` : `hauteur` de -12 à 12 demi-tons, `config` de 0 à 100 %, `basses` de -12 à 12 dB, `volume` de -20 à 20 dB, `clean` de 0 à 100 % (réglage automatique sur la voix et le micro).
