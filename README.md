# adIRC

Un client IRC moderne et multiplateforme (Windows, macOS, Linux), construit avec **Qt 6 / QML** et un cœur réseau en **C++20**.

L'objectif : reprendre les meilleures fonctions des clients IRC historiques (mIRC, HexChat, Quassel, Konversation…) dans une interface actuelle.

## Fonctionnalités

**Protocole**
- Connexion TLS, multi-serveurs, reconnexion automatique avec backoff, keepalive
- IRCv3 : `CAP LS 302`, SASL PLAIN, `server-time`, `message-tags`, `multi-prefix`, `echo-message`, `away-notify`, `account-notify`, `extended-join`, `chghost`, `cap-notify`, `batch`, `setname`, `userhost-in-names`
- ISUPPORT (`NETWORK`, `PREFIX`, `CHANTYPES`, `CHANMODES`), CTCP (`ACTION`, `VERSION`, `PING`, `TIME`)
- Anti-flood (token bucket), découpage automatique des messages longs (UTF-8)

**Interface**
- Thème sombre, couleurs de pseudo stables, codes mIRC (gras, italique, couleurs…) et liens cliquables
- Barre latérale avec compteurs de non-lus et mentions, liste des membres triée par rang
- Palette de navigation rapide (**Ctrl+K**), complétion des pseudos et canaux (**Tab**), historique de saisie (**↑/↓**)
- Bouton « retour en bas » quand on remonte l'historique

### Raccourcis

| Raccourci | Action |
|---|---|
| `Ctrl+K` | Aller à un canal / une conversation |
| `Alt+↑` / `Alt+↓` (ou `Ctrl+Tab`) | Buffer précédent / suivant |
| `Alt+A` | Prochain buffer non lu (mentions d'abord) |
| `Ctrl+N` | Ajouter un serveur |
| `Ctrl+W` | Fermer le buffer |
| `Tab` / `Shift+Tab` | Complétion |

Commandes : `/join /part /msg /query /me /notice /nick /topic /whois /away /back /mode /op /deop /voice /devoice /kick /invite /names /ctcp /quote /close /clear /reconnect /quit /help`. Toute commande inconnue est envoyée telle quelle au serveur.

## Compiler

Prérequis : **Qt 6.5+** (testé avec 6.8 LTS), **CMake 3.21+**, un compilateur C++20 (MSVC 2022, Clang, GCC 11+), Ninja recommandé.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/chemin/vers/Qt/6.8.3/<kit>
cmake --build build
ctest --test-dir build --output-on-failure
```

Sous Windows, lancer ces commandes depuis un « x64 Native Tools Command Prompt » (ou après `vcvars64.bat`), avec par exemple `-DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64`.

Pour produire un dossier autonome (Qt embarqué) sous Windows / macOS :

```bash
cmake --install build --prefix dist
```

## Intégration continue

Le workflow [`.github/workflows/build.yml`](.github/workflows/build.yml) compile et teste sur les trois plateformes à chaque push, puis produit :

- **Windows** : `adIRC-windows-x64.zip`
- **macOS** : `adIRC-macos-universal.dmg` (Apple Silicon + Intel, signature ad-hoc)
- **Linux** : `adIRC-linux-x86_64.AppImage`

Pousser un tag `v*` (ex. `git tag v0.1.0 && git push --tags`) crée une release GitHub avec ces trois fichiers.

## Architecture

```
src/core/   Protocole IRC, sans dépendance GUI (testable)
  ircmessage      Parsing / sérialisation, tags IRCv3
  ircconnection   Socket TLS, enregistrement, CAP, SASL, anti-flood, reconnexion
  ircformatter    Codes mIRC → HTML, détection des liens
src/app/    Modèles exposés au QML
  ircsession      Un réseau : messages → buffers, saisie → commandes
  buffer          Console serveur, canal ou conversation privée
  *model          Scrollback, liste des membres, liste des buffers
  clientcontroller  Singleton « Client » côté QML, persistance
qml/        Interface (Qt Quick Controls, style Basic personnalisé)
tests/      Tests unitaires (Qt Test)
```

## Feuille de route

- [ ] Logs SQLite + recherche plein texte (FTS5)
- [ ] Notifications système et badge dans la barre des tâches
- [ ] Mots de passe dans le trousseau système (QtKeychain) — ils sont actuellement stockés en clair dans les réglages
- [ ] `chathistory` / support des bouncers (soju, ZNC)
- [ ] Aperçu des liens et images
- [ ] Thème clair, réglages d'apparence
- [ ] Scripting (QJSEngine)
- [ ] Liste des canaux (`/list`) avec filtre, fenêtre de whois
- [ ] Traductions (fr, en)

## Licence

adIRC est un logiciel libre : vous pouvez le redistribuer et le modifier selon les termes de la
[GNU General Public License](LICENSE) publiée par la Free Software Foundation, version 3 ou
(à votre choix) toute version ultérieure (`GPL-3.0-or-later`).

Les paquets distribués embarquent les bibliothèques Qt, sous licence LGPL-3.0 ; leur code source
est disponible sur <https://download.qt.io/>.
