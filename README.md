# adIRC

Un client IRC moderne et multiplateforme (Windows, macOS, Linux), construit avec **Qt 6 / QML** et un cœur réseau en **C++20**.

L'objectif : reprendre les meilleures fonctions des clients IRC historiques (mIRC, HexChat, Quassel, Konversation…) dans une interface actuelle.

Documentation utilisateur complète, en français et en anglais, avec des captures d'écran :
**<https://adrienl82.github.io/adIRC/manual/>** (sources dans [docs/manual](docs/manual/index.html)),
ouverte aussi dans adIRC par *Aide › Documentation* (`F1`).

## Fonctionnalités

**Protocole**
- Connexion TLS, multi-serveurs, reconnexion automatique avec backoff, keepalive
- Certificats TLS : un certificat que l'on ne peut pas vérifier (auto-signé…) est montré, et accepté par son empreinte ; certificat client (CertFP). Voir [Certificats TLS](#certificats-tls)
- **Proxy SOCKS5 ou HTTP**, par serveur (*Serveurs et canaux › Proxy*, ou dès la fenêtre *Se connecter à un réseau*), avec un compte s'il en demande un ; son mot de passe va dans le trousseau avec les autres. Le proxy trouve le serveur par son nom, sans requête DNS d'adIRC, comme le veut Tor (`127.0.0.1`, port 9050). Sans l'adresse du proxy, adIRC ne se connecte pas, plutôt que de se connecter directement. Le DCC ne passe pas par le proxy : accepter un fichier ou un chat direct se connecte directement à l'autre côté, et pour en proposer un, adIRC ne donne que l'adresse indiquée dans *Préférences › Transferts*, jamais une adresse trouvée seul.
- IRCv3 : `CAP LS 302`, SASL PLAIN, EXTERNAL et SCRAM-SHA-256/512, `server-time`, `message-tags` (`msgid`, `CLIENTTAGDENY`, réponses `+reply`, réactions `+draft/react`, saisie `+typing`), `multi-prefix`, `echo-message`, `away-notify`, `account-notify`, `extended-join`, `chghost`, `cap-notify`, `batch`, `setname`, `userhost-in-names`, `chathistory`, `draft/read-marker`, `draft/multiline`, `soju.im/bouncer-networks`, `standard-replies`, `draft/message-redaction`, `sts`, `draft/account-registration`, mode bot (`BOT`, tag `bot`)
- ISUPPORT (`NETWORK`, `PREFIX`, `CHANTYPES`, `CHANMODES`, `TOPICLEN`, `WHOX`), CTCP (`ACTION`, `VERSION`, `PING`, `TIME`)
- Ce que le réseau dit des membres (ident@hôte, nom réel, compte, absence) : `WHO`/`WHOX` discret en arrivant sur un canal (jusqu'à 500 membres), puis `userhost-in-names`, `extended-join`, `away-notify`, `account-notify`, `chghost`, `setname` et les réponses de `/whois`
- **Connexion sécurisée exigée** (IRCv3 STS) : un serveur joint en clair qui donne un port TLS est rejoint aussitôt en TLS sur ce port ; joint en TLS, sa durée est gardée par nom d'hôte (`[sts]` dans `adIRC.ini`, repartant à chaque connexion et à chaque déconnexion, effacée par `duration=0`) et, jusque-là, adIRC ne s'y connecte qu'en TLS sur ce port, quoi que disent les réglages (*Serveurs et canaux* l'indique). Un certificat qui ne peut pas être vérifié arrête alors la connexion sans proposer de lui faire confiance, et rien ne repart en clair. La capacité n'est jamais demandée (`CAP REQ`), un `CAP DEL` ne la retire pas.
- Anti-flood (token bucket), découpage automatique des messages longs (UTF-8)
- **Encodage par réseau** (*Serveurs et canaux › Encodage*) : UTF-8 par défaut, ou Windows-1252, ISO-8859-1 (Latin-1) ou ISO-8859-15 (Latin-9) pour un réseau ancien dont les utilisateurs écrivent encore ainsi ; le changement s'applique tout de suite, sans reconnexion. Une ligne écrite en UTF-8 est lue comme telle quel que soit l'encodage choisi, une autre dans cet encodage (en Windows-1252 sur un réseau en UTF-8). Ce qu'on écrit part dans l'encodage du réseau, noms de canaux compris ; un caractère qu'il n'a pas (un emoji, une lettre d'un autre alphabet) part en `?`, affiché ainsi dans la conversation, et une ligne le signale. Les tags IRCv3 restent en UTF-8. Les réseaux d'un bouncer suivent l'encodage du bouncer, les chats DCC celui du réseau d'où ils viennent.
- Pseudo déjà pris à la connexion (souvent par votre propre fantôme après une coupure) : adIRC se connecte en `pseudo_`, puis reprend votre pseudo dès qu'il se libère (départ du fantôme, `MONITOR`, ou vérification `ISON` chaque minute). Un pseudo choisi avec `/nick` n'est jamais remplacé.

**Interface**
- **En français ou en anglais** : la langue du système (l'anglais si ce n'est ni l'une ni l'autre), ou celle choisie dans *Préférences › Fenêtre › Langue*, appliquée tout de suite ; les messages déjà affichés et l'historique restent dans la langue où ils ont été écrits. Les libellés de l'interface sont cités ici en français. Voir [Traductions](#traductions).
- **Thème sombre ou clair** (*Affichage › Thème*, ou *Préférences › Fenêtre*) : sombre par défaut, clair, ou celui du système (*Celui du système*), suivi dès qu'il change. Les pseudos gardent leur couleur, en plus foncé sur fond clair ; les liens, le code et les résultats de recherche suivent le thème.
- Couleurs de pseudo stables, codes mIRC (gras, italique, couleurs…) et liens cliquables
- **Aperçu des liens** : au survol d'un message qui contient un lien, le bouton *Aperçu* affiche dessous le titre, la description et l'image de la page, l'image elle-même en réduction, ou le nom, le type et la taille d'un autre fichier (pour les trois premiers liens du message). Rien n'est chargé avant ce clic ; le site voit alors l'adresse IP, comme quand on ouvre le lien. adIRC n'envoie ni cookie ni page d'origine (`Referer`), ne lit que le début d'une page (1 Mo au plus) et les images de 10 Mo au plus, et ne suit pas une redirection de `https` vers `http`, ni d'un site vers le réseau local. Un clic sur l'aperçu ouvre le lien, *Masquer l'aperçu* le referme. Réglage : *Préférences › Messages › Proposer un aperçu des liens*.
- Le `code` entre accents graves, comme en Markdown, s'affiche en police à chasse fixe sur un fond à part, sans les accents graves, sans lien ni mise en forme à l'intérieur (``` ``a ` b`` ``` pour un code qui contient un accent grave)
- Barre de menus (*adIRC*, *Serveur*, *Affichage*, *Aide*) et menu contextuel (clic droit) sur les serveurs et les canaux ; le clic du milieu ferme un canal
- **Préférences** (*adIRC › Préférences…*, **Ctrl+P**) : tous les réglages de l'interface au même endroit, appliqués tout de suite.
  - *Fenêtre* : langue, thème, zone de notification, canaux en liste à gauche ou en onglets, liste des membres et son ordre.
  - *Messages* : taille du texte, police à chasse fixe, heure sur 24 heures (avec ou sans secondes), sur 12 heures ou cachée, pseudos colorés ou non, aperçu des liens, arrivées et départs, avec un aperçu ; plusieurs lignes d'un coup, vérification de l'orthographe (dictionnaire, mots ajoutés), qui écrit.
  - *Notifications* : quand et comment alerter, le nombre sur l'icône d'adIRC, et l'essai ; les mots à surligner et les pseudos qui ne surlignent jamais.
  - *Absence* : signaler l'absence aux serveurs après quelques minutes sans clavier ni souris, le message d'absence, ce qui a été dit entre-temps au retour.
  - *Transferts* : dossier des fichiers reçus, adresse et ports pour le DCC, DCC passif.
  - *Historique* : le garder ou non, exporter une conversation, dossier du profil.
  - *Scripts* : les scripts du dossier `scripts`, chacun activé ou non, avec son état, ses commandes, ses événements et sa dernière erreur ; les recharger, ouvrir le dossier.

  Les menus *adIRC* et *Affichage* gardent les réglages les plus courants.
- Deux dispositions, au choix dans le menu *Affichage* :
  - **liste à gauche** : arbre repliable par serveur (chevron ou double-clic) ; les serveurs ont leur propre fond, et un serveur replié affiche le total des non-lus et mentions de ses canaux ;
  - **onglets en bas**, groupés par serveur.
- Dialogue *Serveurs et canaux* (**Ctrl+,**, ou menu *adIRC*) : nom, adresse, port, TLS, connexion au démarrage, pseudo, canaux, **commandes à la connexion** (ex. `msg NickServ IDENTIFY …`, `msg Q@CServe.quakenet.org AUTH …`, envoyées avant de rejoindre les canaux, ni affichées ni enregistrées, `$me` y étant remplacé par le pseudo ; quand l'une d'elles identifie auprès d'un service, les canaux attendent sa réponse, cinq secondes au plus), SASL, mot de passe serveur (gardés dans le trousseau du système, voir [Mots de passe](#mots-de-passe)), certificat client, proxy, encodage. Les changements s'appliquent tout de suite : canaux rejoints ou quittés, reconnexion proposée si l'adresse, l'identité ou le proxy change.
- La liste des canaux se tient à jour : rejoindre ou quitter un canal l'ajoute ou le retire des canaux rejoints à la connexion.
- **Canaux réservés aux comptes identifiés** (+r, courants sur QuakeNet et Undernet) : un canal qui refuse l'entrée faute d'identification est rejoint dès l'identification faite (`/msg Q@CServe.quakenet.org AUTH …`, `/msg X@channels.undernet.org login …`, `/msg NickServ IDENTIFY …`, ou quand le serveur annonce la connexion au compte). Pour un canal où l'on n'est pas, la liste des membres le dit, avec la raison du refus quand le serveur l'a donnée (identification, canal plein, sur invitation, bannissement, mot de passe…) et un bouton *Rejoindre*. Un message à `pseudo@serveur` s'affiche dans la conversation avec le pseudo, où arrive sa réponse.
- **Canaux du réseau** (*Serveur › Liste des canaux…*, **Ctrl+L**, `/list` ou clic droit sur un serveur) : tous les canaux, avec leur nombre de membres et leur sujet, triés par membres ou par nom (clic sur le titre de la colonne). On cherche dans les noms et les sujets (tous les mots tapés), avec un minimum de membres ; double-clic ou **Entrée** pour rejoindre, et les canaux où l'on est déjà sont cochés. La liste arrive au fur et à mesure, même avec des dizaines de milliers de canaux, puis reste en mémoire : *Actualiser* la redemande, et si le serveur refuse (trop tôt après la précédente), la liste affichée reste. `/list` accepte les filtres du serveur (`/list >100`, `/list #linux*`).
- Compteurs de non-lus et mentions, séparateurs de jour
- **Ordre des membres** (le bouton au-dessus de la liste, *Affichage › Trier les membres* ou *Préférences › Fenêtre*) : par statut (opérateurs, voix, puis les autres, par nom dans chaque groupe), par statut en sections (*Opérateurs — 3*, *Voix — 2*, *Membres — 40*, et propriétaires, administrateurs, demi-opérateurs selon le réseau), par nom, ou les présents d'abord (les absents à la fin). Un rang donné ou retiré, une absence ou un retour déplacent aussitôt la personne ; la complétion des pseudos garde l'ordre par statut.
- **Membres** : au survol, ce que le réseau dit de chacun (rangs, ident@hôte, nom réel, compte, message d'absence) ; les absents sont grisés. Clic droit : conversation privée, whois et, pour les opérateurs du canal, donner ou retirer un rang (`+q +a +o +h +v` selon le serveur, ceux qu'on a le droit de donner), kick, ban (`*!*@hôte`), kick et ban.
- **Bots** (mode bot d'IRCv3) : un badge *bot* à côté du pseudo dans les membres et sur ses messages, pour qui envoie le tag `bot` ou porte le drapeau `BOT` dans `WHO` ; les lecteurs d'écran le disent aussi. Les lignes reprises des logs n'ont pas le badge.
- **Réglages du canal** (`/channel`, clic sur le nom ou le sujet du canal en haut de la conversation, *Serveur › Réglages du canal…* ou clic droit sur le canal) : chaque changement part tout de suite au serveur et s'affiche une fois fait, comme ceux des autres opérateurs ; ce que le serveur refuse s'affiche en bas de la fenêtre.
  - *Sujet* : le modifier avec sa mise en forme (**Ctrl+B**, **Ctrl+I**, **Ctrl+U**…), **Entrée** pour l'appliquer ; qui l'a défini et quand, et le nombre d'octets que le serveur garde (`TOPICLEN`).
  - *Modes* : des interrupteurs pour `+n`, `+t`, `+i` et `+m`, la clé (`+k`) et le nombre maximal de membres (`+l`), puis les autres modes du canal avec leur sens.
  - *Bannissements*, *Exceptions aux bannissements*, *Exceptions à l'invitation* (`+b`, `+e`, `+I`, selon ce que le réseau connaît) : chaque masque avec qui l'a posé et quand, les plus récents en tête, une recherche dans les longues listes ; ajouter un masque, ou le retirer au survol.
  - Sans être opérateur, on voit tout sans pouvoir le changer, sauf le sujet s'il n'est pas protégé ; une liste refusée (les exceptions sont souvent réservées aux opérateurs) est redemandée quand on le devient. Ce que la fenêtre demande au serveur n'encombre pas la conversation, alors que `/mode #canal +b` tapé à la main affiche la liste.
- **Suggestions pendant la saisie** : `/` liste les commandes avec leur syntaxe, puis leurs arguments (canaux, membres avec leurs infos, modes avec leur sens, requêtes CTCP) ; `@` propose les membres, `:` et deux lettres les emoji (`:smil`). **↑/↓** pour choisir, **Tab** ou **Entrée** pour compléter, **Échap** pour fermer.
- **Son pseudo à gauche de la zone de saisie** : un double-clic l'écrit sur place ; **Entrée** le change (`/nick`), **Échap** ou un clic ailleurs y renonce. Hors connexion, c'est celui de la prochaine connexion. Un pseudo refusé (déjà pris, invalide) est signalé là où il a été demandé.
- **Emoji** : bouton 🙂 dans la barre de saisie, par catégorie, récents ou recherche par nom (en anglais) ; un clic insère l'emoji et laisse la boîte ouverte.
- **Une conversation dans sa propre fenêtre** (clic droit sur un canal ou une conversation privée, *Ouvrir dans une nouvelle fenêtre*) : ses messages et sa zone de saisie dans une fenêtre à part, pour en suivre deux côte à côte ; la fenêtre principale la liste toujours. Tant qu'elle est ouverte, ses messages ne comptent pas comme non lus ni ne notifient, et ils sont marqués lus (serveur et autres clients compris) quand elle est au premier plan. **Ctrl+W** la ferme.
- **Ligne « Nouveaux messages »** : quand tu quittes un canal ou la fenêtre d'adIRC, ce qui arrive ensuite est précédé d'une ligne rouge, qui reste en place jusqu'à ce que tu repartes. Si elle est plus haut que l'écran, un bouton « ↑ N nouveaux messages » y ramène.
- **Bouncers (soju, ZNC) et historique du serveur** : ce qui a été dit pendant l'absence apparaît à sa place dans chaque conversation, une seule fois, même après un redémarrage d'adIRC. Avec soju ou un serveur qui garde l'historique (IRCv3 `chathistory`, comme Ergo), adIRC le demande à partir de la dernière ligne enregistrée, jusqu'à 1 000 messages par conversation. Avec ZNC, il demande à son module *playback* ce qui est arrivé depuis ou, sans ce module, écarte de ce que ZNC rejoue ce qui était déjà là. Les messages privés reçus entre-temps ouvrent leur conversation, les notices des services vont dans la console. Ces lignes comptent comme non lues, après la ligne « Nouveaux messages », sans notification ; les requêtes CTCP, les offres DCC, les personnes ignorées et les messages d'identification n'en font pas partie.
- **Ce qui a été lu, partagé entre appareils** : avec soju ou Ergo (IRCv3 `draft/read-marker`), une conversation lue sur un autre client du même compte (Goguma sur le téléphone, gamja…) n'est plus comptée comme non lue dans adIRC, son nombre disparaît de l'icône, et la ligne « Nouveaux messages » descend après ce qui y a été lu. Ce qui est lu dans adIRC (la conversation affichée, fenêtre au premier plan) l'est aussi pour les autres clients. L'historique rejoué au retour ne compte comme non lu qu'à partir de là où on s'était arrêté, quel que soit l'appareil.
- **Les réseaux d'un bouncer soju** : chacun apparaît à part, sous le bouncer dans la liste des canaux, avec ses canaux, ses membres et son historique, comme une connexion directe (`soju.im/bouncer-networks`, une fois identifié au bouncer avec SASL). Son point dit où en est le bouncer : vert sur le réseau, orange pendant qu'il s'y connecte, rouge quand il ne le peut pas, la raison en info-bulle. Les réseaux s'ajoutent, se modifient et se suppriment depuis adIRC (menu du bouncer ou d'un réseau, menu *Serveur*), pour tous les clients du bouncer ; ce que le bouncer refuse s'affiche dans la fenêtre, avec sa raison. Chaque réseau se connecte avec les réglages du bouncer, et se déconnecte ou se reconnecte avec lui.
- **Réponses standard du serveur** (IRCv3 `standard-replies` : FAIL, WARN, NOTE, chez Ergo, InspIRCd, UnrealIRCd…) : seule leur explication s'affiche, en rouge pour un échec, en orange pour un avertissement, dans la console et aussi dans la conversation où la commande a été tapée, ou dans le canal qu'elles concernent. Un pseudo réservé à un autre compte (Ergo) est signalé comme un pseudo refusé, là où il a été demandé, et la reprise automatique du pseudo n'en affiche rien.
- **Réponses et réactions** : au survol d'un message, *Répondre* le rappelle au-dessus de la saisie (« Réponse à alice ») et le message envoyé ensuite y répond (IRCv3 `+reply`) ; **Échap** ou ✕ y renonce. Une réponse montre en une ligne, au-dessus d'elle, le message auquel elle répond : un clic y mène et le fait ressortir un instant. Une réponse à l'un de ses propres messages compte comme une mention. *Réagir* propose 👍 ❤️ 😂 😮 😢 🎉, et tous les autres emoji avec « … » (IRCv3 `+draft/react`). Les réactions s'affichent sous le message avec leur nombre, qui a réagi au survol ; un clic sur l'une d'elles ajoute la sienne ou la retire. Réponses et réactions sont gardées dans les logs et reviennent au redémarrage. Il faut un serveur qui transmet les tags des clients et donne un identifiant à chaque message (`message-tags`, `msgid` : soju, Ergo…) ; les boutons n'apparaissent que là. Les réactions faites pendant qu'adIRC n'était pas connecté ne sont pas récupérées.
- **Suppression de messages** (IRCv3 `draft/message-redaction`, chez Ergo…) : au survol de l'un de ses messages, *Supprimer* le retire après confirmation, une fois que le serveur l'accepte ; un opérateur du canal le trouve aussi sur les messages des autres. Un message supprimé laisse place à « Message supprimé », avec qui l'a supprimé quand ce n'est pas son auteur, et la raison donnée ; son texte quitte aussi les logs, la recherche et les mentions, et un export indique qu'il a été supprimé. Un refus du serveur s'affiche dans la conversation.
- **Plusieurs lignes d'un coup** : **Shift+Entrée** ajoute une ligne, et un collage de plusieurs lignes les garde toutes. Au-delà de 3 lignes, adIRC demande avant de les envoyer : *Envoyer*, *Sur une seule ligne* (jointes par des espaces) ou *Annuler* pour les reprendre. Là où le serveur accepte les messages de plusieurs lignes (IRCv3 `draft/multiline`, Ergo par exemple), elles partent en un seul message, lignes vides comprises, et une ligne trop longue n'est plus coupée en plusieurs messages ; les messages de plusieurs lignes reçus s'affichent d'un bloc, retraits compris. Ailleurs, chaque ligne est un message à part, sans les lignes vides. Une ligne qui commence par `/` reste une commande, exécutée à sa place (`//` pour envoyer une ligne qui commence par `/`). Réglage : *Préférences › Messages › Demander avant d'envoyer plus de 3 lignes d'un coup*.
- **Vérification de l'orthographe** : une vague rouge souligne les mots qui ne sont pas dans le dictionnaire, une fois écrits (le mot en cours de frappe attend qu'on le quitte). Un clic droit sur l'un d'eux, ou **Shift+F10** et la touche *Menu* pour le mot au curseur, propose ce qu'il pourrait être (six suggestions au plus, un clic le remplace), *Ajouter au dictionnaire* ou *Ignorer* jusqu'à la fermeture d'adIRC ; le même menu coupe, copie, colle et sélectionne tout, coupe ou remet la vérification et choisit le dictionnaire. Sont laissés de côté les pseudos (le sien, ceux des membres du canal, celui de l'interlocuteur), les liens et les adresses, les canaux, les commandes (le texte de `/me` ou `/msg` est vérifié), le code entre accents graves, les mots en capitales ou avec des chiffres ou des capitales à l'intérieur, et ceux d'une autre écriture que celle du dictionnaire. Les élisions (`l'`, `d'`, `jusqu'`) et les mots composés sont vérifiés partie par partie. Le dictionnaire suit la langue de l'interface, sauf choix contraire ; ce sont ceux du système : le vérificateur de Windows (langues ajoutées à Windows), celui de macOS, Hunspell sous Linux (paquets `hunspell-fr`, `hunspell-en-us`…). Les mots ajoutés restent dans `adIRC.ini`, jamais dans le dictionnaire du système. Réglages : *Préférences › Messages › Vérifier l'orthographe de ce que j'écris*, *Dictionnaire* et les mots ajoutés, un par ligne.
- **Qui écrit** (IRCv3 `typing`) : sous le champ de saisie, *alice est en train d'écrire…* indique qui écrit dans la conversation (jusqu'à trois pseudos, au-delà *Plusieurs personnes sont en train d'écrire…*), jusqu'à l'arrivée de son message, son départ ou son arrêt (6 secondes sans nouvelles, ou texte effacé). Les autres voient de la même façon qu'on leur écrit, jamais quoi : adIRC le signale (`TAGMSG` avec `+typing`) au début, toutes les 3 secondes pendant l'écriture, après 5 secondes d'arrêt, et quand le champ est vidé ou qu'on passe à une autre conversation. Rien n'est signalé pour une commande, dans un canal modéré où l'on ne peut pas parler, ni à une personne dont adIRC ignore si elle est connectée. Ces notifications ne partent que si la connexion est libre : elles ne retardent jamais un message et attendent 2 secondes après chacun ; une erreur du serveur qui leur répond n'est pas affichée, et plus rien n'est alors signalé à ce destinataire jusqu'au message suivant. Il faut un serveur qui transmet les tags des clients (`message-tags`) et ne refuse pas celui-ci (`CLIENTTAGDENY`). Réglages : *Préférences › Messages › Montrer qui est en train d'écrire* et *Montrer aux autres quand j'écris*.
- **Notifications** : quand on mentionne ton pseudo (ou un de tes [mots à surligner](#mots-surlignés-et-amis)) ou qu'on t'écrit en privé dans une conversation que tu n'as pas sous les yeux, et quand un ami se connecte. Fenêtre en arrière-plan : notification du système, bouton d'adIRC qui clignote dans la barre des tâches et son ; fenêtre au premier plan (une autre conversation est affichée) : le son seulement. Un clic sur la notification ouvre la conversation. L'historique rejoué par un bouncer ne déclenche rien, et une même conversation n'alerte pas plus d'une fois toutes les 5 secondes. Réglages dans *adIRC › Notifications* (*Les essayer* pour essayer).
  - Par conversation : clic droit sur un canal ou une conversation privée, puis *Notifications* : *Tous les messages*, *Seulement les mentions* ou *Coupées* ; le choix qui suit les réglages est marqué *par défaut*. Avec *Tous les messages*, chaque message alerte et compte sur l'icône d'adIRC ; avec *Seulement les mentions*, une conversation privée n'alerte que si le pseudo y est mentionné. Une conversation coupée n'alerte jamais et ne compte pas comme non lue ; elle est marquée 🔕 dans la liste, les onglets et en haut de la fenêtre. Le choix est gardé dans le profil, même après avoir quitté le canal ou fermé la conversation.
  - Windows : les notifications jouent elles-mêmes le son du système, réglable dans *Paramètres › Système › Notifications › adIRC* ; le son d'adIRC est « Notification de message instantané » du thème sonore de Windows. Aucun son pendant un jeu, une vidéo ou une présentation en plein écran.
  - Linux : les notifications passent par l'icône de la zone de notification (StatusNotifierItem) ; sous GNOME, il faut l'extension *AppIndicator*. Le son est celui du thème (`canberra-gtk-play`, sinon `pw-play` ou `paplay`).
- **Nombre sur l'icône** : les mentions et les messages privés pas encore lus s'affichent en nombre sur l'icône d'adIRC : sur son bouton dans la barre des tâches (Windows), sur l'icône du Dock (macOS), sur l'icône de la zone de notification (Windows, Linux) et, sous Linux, sur le lanceur quand le bureau le montre (KDE Plasma, Ubuntu Dock, Dash to Dock). Ils comptent comme pour les notifications : les mentions si *Quand on mentionne mon pseudo* est coché, les messages privés si *Pour les messages privés* l'est, sauf pour une conversation qui a son propre réglage (une conversation coupée ne compte pas). Lire la conversation les retire ; ce qui arrive dans la conversation affichée pendant que la fenêtre est en arrière-plan compte jusqu'à ce que tu y reviennes. Réglage : *adIRC › Notifications › Leur nombre sur l'icône d'adIRC*, ou *Préférences › Notifications*.
- **Mentions** (**Ctrl+Shift+M**, *Affichage › Mentions*, ou le bouton @ en haut, qui affiche le nombre de mentions et de messages privés non lus) : un panneau liste, sur tous les réseaux et du plus récent au plus ancien, les messages qui contiennent le pseudo ou un mot surligné et les messages privés reçus ; il reprend les 200 plus récents des logs, puis ajoute ceux qui arrivent, même pendant qu'il est fermé. Un clic ouvre la conversation et y fait ressortir le message un instant. Si la conversation ne l'affiche plus (message trop ancien, conversation fermée), le panneau le montre au milieu des lignes qui l'entourent, avec *Ouvrir* pour ouvrir la conversation. **↑/↓** et **Entrée** parcourent la liste au clavier, **Échap** revient à la liste puis ferme le panneau. Sans logs (`logging/enabled=false`), seuls ceux reçus depuis le démarrage sont listés.
- **Liens** (**Ctrl+Shift+L**, *Affichage › Liens*, ou le bouton 🔗 en haut) : un panneau liste les liens publiés dans la conversation affichée, du plus récent au plus ancien (web, `ftp://`, `irc://`), avec qui les a publiés et quand ; il reprend les 500 derniers messages avec un lien des logs, puis ajoute ceux qui arrivent, et suit la conversation affichée. Un clic ouvre le lien dans le navigateur, *Afficher* retrouve son message (dans la conversation, ou au milieu des lignes des logs qui l'entourent), *Copier* le met dans le presse-papiers. Un filtre garde les liens dont l'adresse, l'auteur ou le message contient un texte. Un message supprimé emporte ses liens.
- **Créer un compte** (clic droit sur le réseau, *Créer un compte…*) : là où le réseau crée lui-même les comptes (IRCv3 `draft/account-registration`, chez Ergo), avec une adresse e-mail s'il en demande une, un mot de passe (longueur minimale annoncée par le serveur) et, quand il envoie un code, sa vérification (`VERIFY`) ; ailleurs, par NickServ (`REGISTER <mot de passe> <adresse>`, ses réponses affichées dans la fenêtre). Le compte créé, adIRC s'y connecte ensuite à chaque connexion (SASL, mot de passe dans le trousseau) ; le mot de passe n'est jamais affiché ni gardé dans les logs.
- **Liens `irc://` et `ircs://`** : un clic sur `irc://irc.libera.chat/%23linux` (dans une conversation, le panneau des liens ou l'historique) l'ouvre dans adIRC. Sur un réseau d'adIRC (même serveur, même nom de réseau ou même domaine), adIRC s'y connecte si besoin, rejoint le canal (avec sa clé, `?key=`) et l'affiche ; `,isuser` ouvre la conversation avec la personne, un lien sans canal la console du serveur. Pour un réseau inconnu, la fenêtre *Se connecter à un réseau* s'ouvre déjà remplie (serveur, port, TLS pour `ircs`, canal), sans rien connecter de lui-même ; un mot de passe dans le lien n'est jamais utilisé. Format du brouillon *draft-butcher-irc-url* (`%23` ou `#` pour le canal, préfixe du serveur ajouté s'il manque), `ircs` sur le port 6697 par défaut. `adIRC irc://…` fait de même, dans l'adIRC déjà ouvert s'il tourne. *Préférences › Messages › Ouvrir les liens irc:// avec adIRC* en fait le programme du système pour ces liens, avec son profil (Windows : clés `irc` et `ircs` de `HKEY_CURRENT_USER\Software\Classes` ; Linux : un fichier `.desktop` rendu par défaut avec `xdg-mime`) ; décoché, adIRC retire ce qu'il a écrit, jamais l'enregistrement d'un autre programme.
- **Absence automatique** : après 10 minutes sans clavier ni souris, adIRC signale l'absence aux serveurs (`AWAY`), avec le message choisi (*Absent* par défaut), que les autres voient avec le pseudo ; le pseudo passe en gris à gauche de la saisie et dans les membres. Au retour devant l'ordinateur, adIRC signale le retour, et un encadré *Pendant votre absence* liste les conversations où quelque chose a été dit entre-temps : celles qui mentionnent le pseudo et les privées d'abord, puis les plus actives, avec leur nombre de messages ; un clic en ouvre une. Les conversations coupées sont laissées de côté. Une absence signalée avec `/away message` reste jusqu'à `/back`, et est signalée de nouveau à chaque connexion ; `/away` seul reprend le message choisi. Les réponses du serveur à l'absence automatique ne sont pas affichées. Le temps sans clavier ni souris vient du système (Windows, macOS ; sous Linux, GNOME, ou KDE sous X11), sinon du temps sans utiliser adIRC. Réglages : *Préférences › Absence* (délai de 1 à 1440 minutes, message, signalement aux serveurs, récapitulatif).
- **Zone de notification** : la croix ferme la fenêtre, mais adIRC reste connecté, avec son icône dans la zone de notification (à côté de l'horloge). Un clic sur l'icône rouvre la fenêtre ; clic droit, *Quitter* pour quitter, comme *adIRC › Quitter* (**Ctrl+Q**). Pour que la croix quitte adIRC, décocher *adIRC › Fermer dans la zone de notification*. Sous macOS, adIRC reste dans le Dock (*Rester ouvert quand la fenêtre est fermée*) ; sans zone de notification (Linux sans StatusNotifierItem), la croix quitte.
- **Ignorer quelqu'un** : `/ignore pseudo` ou `/ignore *!*@hôte` (jokers `*` et `?`), suivi si besoin de ce qu'il faut ignorer : `channel private notice ctcp invite dcc` (tout, sinon). `/ignore` seul affiche la liste, `/unignore` retire. Aussi dans le menu d'un membre (*Ignorer*, par son hôte quand il est connu, ou *Ne plus ignorer*) et dans *Serveurs et canaux* (section *Ignorés*, une ligne par masque). Une liste par réseau. Ce qui est ignoré n'est ni affiché, ni enregistré, ni notifié, et les requêtes CTCP restent sans réponse.
- **Mots surlignés et amis** : des mots, des jokers ou des expressions régulières qui surlignent un message comme ton pseudo, des bots qui ne surlignent jamais ; une liste d'amis, suivis sur tous les réseaux, avec une alerte quand ils se connectent. Voir [Mots surlignés et amis](#mots-surlignés-et-amis).
- **Qui est-ce ?** (`/whois pseudo`, ou *Qui est-ce ?* dans le menu d'un membre) : une fenêtre avec ce que le serveur dit de la personne : présence ou message d'absence, adresse (et la vraie quand le serveur la donne), compte, canaux (un clic y mène, ou les rejoint), serveur, inactivité, connexion depuis, connexion sécurisée et empreinte de son certificat, opérateur, bot. Boutons *Écrire*, *Ajouter aux amis* et *Actualiser*. Pour un pseudo que personne n'utilise, la fenêtre le dit, et propose de l'ajouter aux amis pour savoir quand il arrive. Le `/whois` d'un canal ou d'un masque (`*`, `?`) s'affiche dans la console du serveur.
- **Arrivées et départs** (*Affichage › Arrivées et départs*) : tous, seulement ceux des personnes qui ont parlé dans les 10 dernières minutes (arrivées, départs, déconnexions et changements de pseudo), ou aucun. Les tiens restent toujours affichés, et le réglage s'applique aussi à l'historique.
- **Netsplits** : quand deux serveurs du réseau perdent leur lien, les personnes de l'autre côté quittent toutes à la fois, avec le nom des deux serveurs pour raison. Elles disparaissent aussitôt de la liste des membres, et chaque canal les nomme en une seule ligne, une seconde et demie après la dernière : « Netsplit (irc.a.net ↔ irc.b.net) : alice, bob et carol ont quitté le réseau ». Leur retour s'affiche de même (« Fin du netsplit… sont de retour »), suivi des modes que le serveur leur rend. Au-delà de 15 personnes, la ligne nomme les 12 premières et compte les autres. Une conversation privée garde sa propre ligne. Ces lignes restent affichées avec *seulement ceux qui ont parlé*, sont masquées avec *aucun*, et vont dans les logs. Les lots IRCv3 `netsplit` et `netjoin` sont pris en compte quand le serveur en envoie.
- Survoler l'heure d'un message affiche la date complète. La ligne entre les pseudos et le texte, visible au survol, se déplace pour régler la largeur de la colonne des pseudos (double-clic : largeur par défaut).
- Palette de navigation rapide (**Ctrl+K**), complétion des pseudos et canaux (**Tab**), historique de saisie (**↑/↓**)
- **Mise en forme** : gras, italique, souligné (**Ctrl+B**, **Ctrl+I**, **Ctrl+U**) et les couleurs mIRC, avec un aperçu dans la zone de saisie, qui s'agrandit avec le message. Voir [Mise en forme](#mise-en-forme).
- Bouton « retour en bas » quand on remonte l'historique
- **Clavier et lecteurs d'écran** : **F6** passe d'une partie de la fenêtre à la suivante (conversations, messages, zone de saisie, membres), **Shift+F6** revient en arrière. Dans chacune, les flèches, *Début* et *Fin* se déplacent sans quitter la liste ; *Entrée* ouvre le menu d'un message (répondre, réagir, afficher le message auquel il répond, copier son texte, le supprimer) ou une conversation avec un membre ; **Shift+F10** ou la touche *Menu* ouvre le menu de ce sur quoi est le clavier, *Échap* revient à la zone de saisie. Les lecteurs d'écran (NVDA, JAWS, le Narrateur, VoiceOver, Orca) disent le nom de chaque bouton et de chaque champ, une conversation avec ce qui l'attend (messages à lire, mention, notifications coupées), un message avec son auteur, ce à quoi il répond, ses réactions et son heure, un membre avec son rang et son absence. Quand adIRC est au premier plan, les nouveaux messages sont lus à mesure : ceux de la conversation affichée (ni les siens, ni les arrivées et départs, ni l'historique rejoué par un bouncer) et, ailleurs, ceux qui alertent, avec le lieu ; un flot est lu en trois lignes, puis le nombre des autres. Réglage : *Préférences › Notifications › Lecteur d'écran* (tout, seulement ce qui est pour soi, ou rien).

**Fichiers et chats directs (DCC)**
- **Rien n'arrive sans ton accord** : un fichier ou un chat proposé s'annonce dans la conversation avec la personne et dans le panneau *Transferts* (**Ctrl+T**, *Affichage › Transferts* ou le bouton ⇅ en haut), qui s'ouvre tout seul : *Accepter* ou *Refuser*. Les offres en attente sont limitées (3 par personne, 20 en tout), et `/ignore pseudo dcc` fait disparaître celles de quelqu'un.
- **Recevoir** : le fichier va dans le dossier de *Préférences › Transferts* (Téléchargements par défaut), sous un nom sans danger : ni chemin, ni caractères interdits, ni nom réservé de Windows. Si le nom est déjà pris, il devient « nom (2) ». Pendant le transfert, le fichier se termine par `.part`. Un transfert coupé reprend où il s'était arrêté quand la personne propose de nouveau le fichier (*Reprendre*, ou *Recommencer* pour tout recommencer). Avant d'accepter, adIRC vérifie qu'il reste assez de place.
- **Envoyer** : clic droit sur un pseudo › *Envoyer un fichier…*, glisser des fichiers sur la conversation avec la personne, ou `/dcc send pseudo [fichier]`.
- **Chat direct** : *Discuter en direct (DCC)* dans le menu d'un membre ou `/dcc chat pseudo`. La conversation « =pseudo » passe d'un ordinateur à l'autre sans passer par le serveur, et `/me` y fonctionne.
- Le panneau montre la progression, le débit, le temps restant et les erreurs ; *Afficher dans le dossier* montre le fichier reçu.
- **Connexion** : pour recevoir tes fichiers, l'autre côté se connecte à toi. adIRC lui donne l'adresse de ton ordinateur, ou, derrière une box, celle que le serveur voit. Il faut alors rediriger vers ton ordinateur les ports choisis dans *Préférences › Transferts*. Derrière un proxy, seule l'adresse indiquée dans ces préférences est donnée. Sinon, le **DCC passif** demande à l'autre côté d'ouvrir la connexion. Les offres passives reçues fonctionnent aussi : c'est alors adIRC qui attend la connexion.
- Compatible avec mIRC, HexChat et les autres : `DCC SEND`, `DCC CHAT`, `RESUME`/`ACCEPT`, DCC passif (jeton), `REJECT`.

**Logs et recherche**
- Toutes les conversations sont enregistrées dans une base SQLite ; au démarrage, chaque canal retrouve ses 200 dernières lignes.
- Recherche plein texte (FTS5) dans le canal, le réseau ou partout (**Ctrl+F**, **Ctrl+Shift+F**) : accents et casse ignorés, dernier mot incomplet accepté, `"phrase exacte"`, `from:pseudo`. Un clic sur un résultat montre la conversation autour, et *Ouvrir* ouvre le canal.
- Ne sont pas enregistrés : les messages d'information et le MOTD, les notices du serveur, les commandes à la connexion, ni vos messages d'identification (`IDENTIFY`, `LOGIN`, `AUTH`…).
- **Export d'une conversation** (*Exporter la conversation…* dans le menu d'un canal ou d'une conversation privée, *adIRC › Exporter une conversation…* ou *Préférences › Historique*) : son historique écrit dans un fichier texte, ou dans une page web à ouvrir dans un navigateur, sur toute la période, aujourd'hui, les 7 ou 30 derniers jours, ou d'un jour à un autre. Le nombre de lignes s'affiche avant l'export, et les arrivées, départs et changements de pseudo peuvent être laissés de côté. Le texte donne l'heure de chaque ligne et un titre pour chaque jour, sans les codes de mise en forme ; la page web garde les couleurs, le gras, les liens et le code, avec les pseudos dans leur couleur et les mentions surlignées. Le fichier proposé porte le nom de la conversation, de son réseau et de ses jours, dans le dossier du dernier export.
- **Import de la configuration d'un autre client** (*adIRC › Importer depuis un autre client…*, ou depuis la fenêtre *Se connecter à un réseau*) : HexChat, mIRC, KVIrc, irssi, WeeChat, Konversation ou XChat, au choix en haut de la fenêtre, ceux présents sur l'ordinateur en premier (*Choisir son dossier…* pour un autre emplacement, un mIRC portable par exemple). Sont repris les réseaux avec leur serveur, pseudo, nom réel, canaux et commandes à la connexion (et leur encodage, depuis HexChat et XChat), les amis et les mots à surligner. La fenêtre coche les réseaux utilisés (connexion au démarrage, favori, canaux, commandes, mot de passe, logs, dernier serveur de mIRC…) ; les autres réseaux de la liste du client s'affichent à la demande, et ceux déjà dans adIRC ne sont pas importés une deuxième fois. **Jamais un mot de passe** : ni ceux des réseaux, ni les commandes qui en contiennent (`IDENTIFY`, `PASS`, `%p`…), ni les canaux à clé ; la fenêtre, puis la console de chaque réseau, disent quoi saisir et où (*Serveurs et canaux* : le mot de passe SASL du compte, ou `/msg NickServ IDENTIFY` dans les commandes à la connexion là où le réseau n'a pas SASL). Les réseaux importés ne se connectent pas d'eux-mêmes, car l'autre client est peut-être encore connecté avec le même pseudo : *Se connecter maintenant* connecte ceux que l'autre client connectait au démarrage.
  - **HexChat** : sa liste de réseaux (`servlist.conf`), les amis (`notify.conf`), la liste des ignorés (`ignore.conf`, sur tous les réseaux), les mots à surligner et les pseudos qui ne surlignent jamais (`hexchat.conf`). Les exceptions de la liste des ignorés et les pseudos toujours surlignés n'ont pas d'équivalent dans adIRC.
  - **mIRC** : le pseudo, le nom complet, le nom d'utilisateur (celui d'identd, ou de l'adresse e-mail) et le dernier serveur (`mirc.ini`), la liste des serveurs (`servers.ini` ; port TLS `+6697`, plages `6660-6669`), les favoris à rejoindre à la connexion, sur leur réseau ou sur tous (`channels.ini`, ou `[chanfolder]` avant mIRC 7.69), le *Perform* (`perform.ini`), la liste de notification et les mots à surligner. mIRC garde les mots de passe des serveurs encodés avec leur méthode de connexion : adIRC sait seulement qu'il y en a un, et le signale. Les commandes du *Perform* gardent `$me` ; celles qui utilisent d'autres identifiants ou variables de mIRC (`$network`, `%var`), et les mots à surligner en expression régulière, sont écartés et signalés. La liste des ignorés de mIRC n'est pas reprise.
  - **KVIrc** : sa base de serveurs (`serverdb.kvc`) avec, pour chaque réseau, son serveur courant, le pseudo, le nom d'utilisateur et le nom réel (ceux du serveur, sinon ceux du réseau, sinon ceux des options, `main.kvc`), les canaux à rejoindre et les commandes à la connexion et à l'identification : celles du réseau, du serveur et de l'identité par défaut (`identities.kvc`), que KVIrc exécute sur tous les réseaux. Des utilisateurs enregistrés (`reguserdb.kvc`) : la liste de notification, les ignorés (sur tous les réseaux, pour ce que cochent leurs cases) et ceux dont les messages ne surlignent jamais. Les mots à surligner (`main.kvc`). KVIrc garde les mots de passe en clair (serveurs, SASL, règles NickServ) : adIRC n'en reprend aucun, il note seulement qu'il y en a un. Les commandes en script KVS (`$fonction`, `%variable`, blocs `{ }`, `if(…)`, commandes de modules comme `dcc.send`) sont écartées et signalées, les commentaires ignorés. Le dossier de KVIrc est celui que donne `kvirc4.ini` dans le dossier de l'utilisateur (`~/.kvirc4.rc` sous Linux et macOS), sinon `%APPDATA%\KVIrc4` ou `~/.config/KVIrc`.
  - **irssi** : son fichier `config` (`~/.irssi/config`), avec les serveurs regroupés par réseau (*chatnet*) et celui qu'irssi connecte au démarrage ; le pseudo, le nom d'utilisateur et le nom réel du réseau, sinon ceux des réglages (`settings`) ; son mode utilisateur et ses commandes à la connexion (`autosendcmd`) ; les canaux à rejoindre ; la liste de notification ; les ignorés, pour ce qu'adIRC sait ignorer (messages, notices, CTCP, invitations, DCC ; `NOHILIGHT` devient « ne surligne jamais ») ; les mots à surligner, les expressions régulières en `/…/`. irssi garde les mots de passe en clair (serveurs, SASL, commandes) : adIRC n'en reprend aucun, il note seulement qu'il y en a un. Dans les commandes, `$N` devient `$me` et `/wait` est retiré ; celles qui utilisent d'autres expandos d'irssi (`$C`, `$0`…) ou n'ont de sens que dans irssi (`/window`, `/eval`…) sont écartées et signalées, comme les commandes envoyées à l'entrée d'un canal, les ignorés limités à un réseau, à des canaux, à un texte ou à une durée, et les masques dont les messages sont toujours surlignés.
  - **WeeChat** : ses serveurs (`irc.conf`, dans `~/.config/weechat`, ou `~/.weechat` avant WeeChat 3.2), tous cochés puisque WeeChat n'en propose aucun de lui-même ; pour chacun, comme le fait WeeChat, sa valeur, sinon celle de `[server_default]` : l'adresse et le port (la première de `addresses`), TLS, le pseudo (le premier de `nicks`), le nom d'utilisateur, le nom réel, le mode utilisateur, les commandes à la connexion (`command`), les canaux à rejoindre (`autojoin`) et la liste de notification (`notify`). Les ignorés d'`irc.conf` : WeeChat les écrit en expressions régulières, reprises quand ce sont des masques (`/ignore add`). Les mots à surligner et l'expression régulière de `weechat.conf` (en `/…/`), avec les mots qu'`irc.conf` ajoute dans les canaux. WeeChat garde les mots de passe dans `irc.conf` ou dans `sec.conf` (`${sec.data.nom}`) : adIRC n'en reprend aucun et ne lit jamais `sec.conf`, il note seulement qu'il y en a un. Dans les commandes, `$nick` devient `$me` et `/wait` perd son délai ; celles qui utilisent les expressions de WeeChat (`${…}`, `$channel`, `$server`) ou n'ont de sens que dans WeeChat (`/buffer`, `/set`…) sont écartées et signalées, comme les ignorés d'un seul serveur ou canal, les mots à surligner sensibles à la casse (`(?-i)`) et les étiquettes (`highlight_tags`).
  - **Konversation** : ses réseaux (`konversationrc`, dans `%LOCALAPPDATA%` sous Windows, `~/.config` ailleurs), dans l'ordre de sa liste, avec leur premier serveur, leurs canaux à rejoindre et leurs commandes à la connexion, et le pseudo, le nom d'utilisateur et le nom réel de leur identité ; ceux que Konversation propose à tout le monde (libera, freenode autrefois, avec `#konversation`) ne sont cochés que s'ils ont servi. La liste de notification de chaque réseau, la liste des ignorés (pour ce que cochent ses cases) et les mots à surligner : Konversation les trouve n'importe où dans le message, comme adIRC trouve `*mot*` ; ses expressions régulières en `/…/`. Konversation garde les mots de passe en clair (identités, serveurs, canaux) : adIRC n'en reprend aucun, il note seulement qu'il y en a un, et la façon dont Konversation se connectait (SASL, NickServ, mot de passe du serveur, certificat client). Dans les commandes, `%nick` devient `$me`, et les lignes que Konversation envoyait telles quelles au serveur passent par `/quote` quand adIRC les lirait comme une de ses commandes ; les commandes propres à Konversation (`/amsg`, `/exec`…), les alias et les codes de mise en forme (`%B`…) sont écartés et signalés, comme les exceptions de la liste des ignorés et les mots à surligner limités à certains onglets ou qui ne font que colorer la ligne.
  - **XChat** (XChat 2, et XChat-WDK avant qu'il devienne HexChat) : sa liste de réseaux (`servlist_.conf`, dans `%APPDATA%\X-Chat 2` sous Windows, `~/.xchat2` ailleurs), avec le serveur sélectionné de chaque réseau (sans port indiqué, `6667`, ou `9999` en SSL, comme le fait XChat), le pseudo, le nom d'utilisateur et le nom réel du réseau, sinon les globaux (`xchat.conf`), les canaux à rejoindre et les commandes à la connexion ; les réseaux de la liste fournie avec XChat ne sont cochés que s'ils ont servi (connexion au démarrage, favori, canaux, commandes, mot de passe, logs). Les amis (`notify.conf`), la liste des ignorés (`ignore.conf`, sur tous les réseaux), les mots à surligner et les pseudos qui ne surlignent jamais (`xchat.conf`). XChat garde les mots de passe en clair (serveur, NickServ) : adIRC n'en reprend aucun, il note seulement qu'il y en a un. Les commandes à la connexion sont reprises comme XChat les exécute : ses commandes utilisateur (`/umode`, `/j`, `/m`…, ou celles de `commands.conf`) remplies, `%n` devenant `$me`, et les lignes envoyées telles quelles au serveur passent par `/quote` quand adIRC les lirait comme une de ses commandes ; celles qui utilisent ce qui est propre à XChat (`/allchan`, `/exec`, `/timer`, `%c`…) sont écartées et signalées, comme les exceptions de la liste des ignorés et les pseudos toujours surlignés.
- **Commandes personnelles** (`/alias`, *Préférences › Scripts*) : un nom qui lance d'autres commandes, comme tapées dans la conversation, plusieurs séparées par ` | ` ; `$1` à `$9` pour les mots donnés, `$1-` pour tous à partir du premier, `$me` pour son pseudo, `$chan` pour la conversation. `/alias` les liste ou en crée une (`/alias hi say Hello $1!`), `/unalias` en retire une ; `/say` envoie un texte tel quel. Les commandes d'adIRC gardent leur nom ; une commande qui s'appelle elle-même s'arrête au bout de 5 niveaux. Proposées pendant la saisie, gardées dans `adIRC.ini` (`[aliases]`) ; l'import depuis HexChat ou XChat reprend leurs commandes utilisateur (`%2` → `$1`, `&2` → `$1-`, `%c`, `%n`).
- **Scripts en JavaScript** : des fichiers `.js` dans le dossier `scripts` du profil, chargés au démarrage, réagissent aux messages et aux événements des réseaux, ajoutent des commandes, répondent et affichent des informations. Chacun tourne à part, sans accès aux fichiers ni au réseau, et ne voit jamais un mot de passe ; un script qui tourne plus de 5 secondes d'affilée est arrêté. *Préférences › Scripts* les active ou les désactive, `/scripts` les liste. Voir [Scripts](#scripts).
- **Import des logs HexChat** : `adIRC --import-hexchat` (sous Windows : `start /wait adIRC.exe --import-hexchat`) ajoute à vos logs les conversations enregistrées par HexChat, canaux et messages privés ; l'historique apparaît dans les canaux et dans la recherche. Les textes de HexChat en anglais et en français sont compris. Ne sont pas importés : les onglets serveur, les services (NickServ, X, Q…) et vos messages d'identification. Seules les lignes plus anciennes que ce qu'adIRC a enregistré lui-même dans le même canal sont importées, pour ne rien avoir en double. Relancer l'import n'ajoute que ce qui est nouveau ; `adIRC --remove-imported-logs` retire tout ce qui a été importé. Si HexChat n'est pas à sa place habituelle (`%APPDATA%\HexChat`, `~/.config/hexchat`), donner son dossier après l'option.

### Raccourcis

| Raccourci | Action |
|---|---|
| `Ctrl+K` | Aller à un canal / une conversation |
| `Alt+↑` / `Alt+↓` (ou `Ctrl+Tab`) | Buffer précédent / suivant (en sautant les canaux des serveurs repliés) |
| `Alt+A` | Prochain buffer non lu (mentions d'abord) |
| `Ctrl+F` | Chercher dans les logs du buffer |
| `Ctrl+Shift+F` | Chercher dans tous les logs |
| `Ctrl+J` | Rejoindre un canal |
| `Ctrl+L` | Canaux du réseau |
| `Ctrl+N` | Ajouter un serveur |
| `Ctrl+,` | Serveurs et canaux |
| `Ctrl+P` | Préférences |
| `Ctrl+T` | Transferts (fichiers et chats directs) |
| `Ctrl+Shift+M` | Mentions et messages privés, sur tous les réseaux |
| `Ctrl+Shift+L` | Liens publiés dans la conversation |
| `Ctrl+W` | Fermer le buffer |
| `F6` / `Shift+F6` | Partie suivante / précédente de la fenêtre : conversations, messages, zone de saisie, membres |
| `Shift+F10` / `Menu` | Le menu de ce sur quoi est le clavier : zone de saisie, conversation, message, membre |
| `Ctrl+Q` | Quitter (la croix laisse adIRC dans la zone de notification) |
| `F1` | La documentation, dans le navigateur |
| `Tab` / `Shift+Tab` | Complétion (avec les suggestions ouvertes : compléter / suggestion précédente) |
| `Échap` | Fermer les suggestions |
| `Ctrl+B` / `Ctrl+I` / `Ctrl+U` | Gras / italique / souligné |
| `Ctrl+R` / `Ctrl+O` | Couleurs inversées / texte normal |
| `Ctrl+Shift+K` | Styles et couleurs |
| `Shift+Entrée` | Une ligne de plus (un message de plus, sauf là où le serveur accepte les messages de plusieurs lignes) |

Commandes : `/join /part /msg /query /me /notice /nick /topic /channel /whois /away /back /mode /op /deop /voice /devoice /kick /invite /names /ctcp /quote /list /motd /who /ignore /unignore /notify /unnotify /friends /scripts /dcc /close /clear /reconnect /quit /help` ; taper `/` les liste avec leur syntaxe, avec celles des [scripts](#scripts). Toute commande inconnue est envoyée telle quelle au serveur.

### Mise en forme

Le message en cours se met en forme avec les codes de mIRC, que les autres clients comprennent :

- **Ctrl+B** gras, **Ctrl+I** italique, **Ctrl+U** souligné, **Ctrl+R** couleurs inversées, **Ctrl+O** texte normal. Sur une sélection, le style s'applique au texte choisi, et le refaire l'enlève ; sans sélection, à ce qui est tapé ensuite.
- Le bouton **A** de la zone de saisie, ou **Ctrl+Shift+K** (Ctrl+K reste la navigation rapide), ouvre la palette : les styles, dont barré et chasse fixe, et les 16 couleurs de mIRC pour le texte et pour le fond (*Par défaut* : la couleur du thème). Au clavier : les flèches, puis Entrée.
- Dans la zone de saisie, chaque code est un petit signe discret (␂ gras, ␃ couleur, ␏ normal…) qui s'efface comme un caractère, et le texte est déjà dans son style ; les numéros d'une couleur sont posés sur elle. Un texte collé garde ses codes mIRC.
- Chaque ligne (**Shift+Entrée** en ajoute une) part comme un message à part, où la mise en forme repart de zéro.
- Un fond sans couleur de texte est écrit en noir ou en blanc, selon ce qui se lit le mieux, ici comme dans les messages reçus.

### Profil : réglages et logs

Tout tient dans un dossier, le profil : les réglages (`adIRC.ini`, un fichier texte) et les logs (`logs.sqlite`).

| Windows | macOS | Linux |
|---|---|---|
| `%APPDATA%\adIRC` | `~/Library/Application Support/adIRC` | `~/.config/adIRC` |

Le dossier est affiché dans *Aide › À propos d'adIRC* et dans *Préférences › Historique*, qui l'ouvre. Pour ne rien enregistrer dans les logs : *Préférences › Historique* (ou `[logging]` `enabled=false` dans `adIRC.ini`), pris en compte au démarrage suivant.

**Autre profil (mode portable)** : `adIRC --profile <dossier>` range réglages et logs directement dans `<dossier>`, à la place du profil habituel, sans y toucher. Pratique pour tester, ou pour emporter adIRC sur une clé USB.

**Un adIRC par profil** : relancer adIRC (raccourci, menu Démarrer) ramène la fenêtre de celui qui tourne déjà, même s'il est dans la zone de notification, au lieu de se connecter une deuxième fois. Pendant qu'il tourne, le profil contient un fichier `adIRC.lock`. Deux profils différents (`--profile`) peuvent tourner en même temps.

### Mots de passe

Les mots de passe des serveurs (serveur, SASL, proxy) et les commandes à la connexion, qui contiennent souvent un `IDENTIFY`, sont rangés dans le trousseau du système : le Gestionnaire d'identification sous Windows, le Trousseau sous macOS, le Secret Service (GNOME Keyring, KeePassXC…) ou KWallet sous Linux. `adIRC.ini` indique seulement qu'ils y sont (`keychain=true`). Ceux qu'une version précédente d'adIRC avait laissés en clair dans `adIRC.ini` passent dans le trousseau au lancement suivant.

- **Sans trousseau**, ils restent en clair dans `adIRC.ini`, comme avant, ce que signale le dialogue *Serveurs et canaux* ; si le trousseau les refuse, ils y restent aussi, et la console du serveur le dit.
- **Chaque profil a son identifiant** (`[profile]` `id=` dans `adIRC.ini`), qui préfixe ses entrées dans le trousseau : deux profils (`--profile`) ne mélangent pas leurs mots de passe.
- **Introuvables** (profil copié sur un autre ordinateur, entrée effacée, accès au trousseau refusé) : adIRC ne se connecte pas à ce serveur sans eux, ce qu'un bouncer ou un réseau qui exige SASL refuserait de toute façon, et le dit dans sa console. Le dialogue *Serveurs et canaux* permet de les saisir à nouveau ou de les oublier ; *Se connecter* se connecte sans eux.
- Retirer un serveur efface aussi son entrée du trousseau.
- **Un œil à droite de chaque champ de mot de passe** (serveur, SASL, proxy) l'affiche en clair, pour vérifier ce qui a été tapé, et le masque à nouveau d'un second clic ; il est de nouveau masqué à la prochaine ouverture du dialogue.

**Le mot de passe SASL ne part pas sur le réseau** quand celui-ci propose SCRAM-SHA-512 ou SCRAM-SHA-256 : adIRC prouve qu'il le connaît, sans l'envoyer, et le serveur doit à son tour prouver qu'il le connaît aussi. Si le serveur refuse SCRAM pour ce compte, adIRC essaie PLAIN, qui envoie le mot de passe ; si le serveur ne fait pas sa preuve, adIRC abandonne sans essayer PLAIN, et la console le dit.

### Certificats TLS

**Un certificat que l'on ne peut pas vérifier** (auto-signé, fait pour un autre nom, expiré) : adIRC ne se connecte pas, et ouvre une fenêtre qui montre ce certificat (pour qui et par qui il a été délivré, ses dates, les noms qu'il couvre, son empreinte SHA-256) et pourquoi il n'a pas pu être vérifié. *Approuver et se connecter* l'accepte pour ce serveur : ce certificat précis, et aucun autre, ce qui vaut mieux que d'accepter tous les certificats non vérifiés. Son empreinte est gardée dans `adIRC.ini` (`trustedCertificates`).

- Si le serveur en présente un autre plus tard, la fenêtre revient, avec un avertissement : il a pu être renouvelé, mais quelqu'un peut aussi intercepter la connexion.
- En attendant la réponse, adIRC n'essaie pas de se reconnecter : le certificat serait refusé à chaque fois. *Se connecter* refait un essai, et la fenêtre revient.
- Le dialogue *Serveurs et canaux* dit si des certificats ont été acceptés ainsi pour un serveur ; *Oublier* les oublie.

**Certificat client (CertFP)** : dans *Serveurs et canaux › Authentification*, un fichier PEM qui contient le certificat et sa clé privée, fait par exemple ainsi :

```bash
openssl req -x509 -new -newkey rsa:4096 -sha256 -days 1096 -nodes -keyout moi.pem -out moi.pem
```

Avec une connexion TLS, adIRC le présente au serveur et s'identifie avec lui (SASL EXTERNAL) quand le réseau le permet, avant le compte et le mot de passe SASL, qui servent alors de repli. Une fois connecté, `/msg NickServ CERT ADD` l'associe à votre compte. Le fichier est relu à chaque connexion ; s'il ne peut pas servir, adIRC ne se connecte pas et dit pourquoi (dans la console, et sous le champ du dialogue). Les clés RSA marchent partout ; les clés EC seulement avec OpenSSL, c'est-à-dire sous Linux. Une clé protégée par une phrase de passe n'est pas prise en charge.

### Mots surlignés et amis

**Mots à surligner** (*Préférences › Notifications › Mettre en évidence*) : en plus de ton pseudo, un message qui contient l'un de ces mots est surligné, compte comme une mention dans la liste des canaux et alerte comme elle. Un mot par ligne :

- des mots entiers, sans tenir compte de la casse : `adIRC` surligne « j'utilise ADIRC » mais pas « adircd » ;
- des jokers : `*` pour n'importe quels caractères d'un même mot, `?` pour un seul (`release*` trouve « releases ») ;
- plusieurs mots sur une ligne se suivent (`bonne nuit`) ;
- une ligne écrite `/comme ceci/` est une expression régulière, trouvée n'importe où dans le message (`/build (failed|broken)/`) ; celles qui ne sont pas valables sont signalées sous la liste, et ignorées.

Les codes de couleur et de mise en forme ne gênent pas : un pseudo ou un mot en couleur est trouvé. *Jamais de la part de* : des pseudos ou des masques `pseudo!ident@hôte` (jokers `*` et `?`), un par ligne, dont les messages ne surlignent jamais, même avec ton pseudo : bots, services, flux RSS. Le tout est gardé dans `adIRC.ini` (`[highlights]`).

**Amis** : `/notify pseudo` en ajoute un (plusieurs à la fois si besoin), `/unnotify pseudo` ou `/notify -pseudo` en retire, `/notify` seul les liste avec leur présence sur ce réseau. Aussi dans le menu d'un membre (*Ajouter aux amis*, *Retirer des amis*) et dans la fenêtre *Affichage › Amis* (ou `/friends`), qui montre sur quels réseaux chacun est connecté ; un double-clic ou *Écrire* ouvre une conversation avec lui.

- La liste est la même pour tous les réseaux (`[friends]` dans `adIRC.ini`).
- adIRC les suit avec `MONITOR` quand le serveur le permet (le serveur prévient aussitôt), sinon avec `ISON` chaque minute ; ce qu'ils font dans tes canaux (arrivée, départ, changement de pseudo) compte aussi, tout de suite.
- Une fois connecté, la console du serveur dit en une ligne lesquels sont là. Ensuite, chaque arrivée et chaque départ y est écrit, et aussi dans la conversation privée avec cette personne si elle est ouverte.
- **Alerte** quand un ami se connecte (*Préférences › Notifications › Quand un ami arrive en ligne*) : une notification si la fenêtre est en arrière-plan, et le son. Pas pour ceux déjà là à la connexion, et une seule pour plusieurs arrivées rapprochées (le retour de tout le monde après un netsplit).

### Scripts

Les scripts sont des fichiers JavaScript (`.js`) placés dans le dossier `scripts` du profil (`%APPDATA%\adIRC\scripts` sous Windows), chargés au démarrage par ordre de nom. Après une modification, `/scripts reload` (ou *Recharger les scripts* dans *Préférences › Scripts*) les recharge ; `/scripts` les liste avec leur état, leurs commandes, les événements qu'ils écoutent et leur dernière erreur. *Préférences › Scripts* active ou désactive chacun, aussi pour les démarrages suivants (`[scripts]` `disabled=` dans `adIRC.ini`).

Chaque script a son propre moteur JavaScript (QJSEngine, ECMAScript 7) : ses variables ne se mélangent pas à celles des autres. Il n'a accès ni aux fichiers, ni au réseau, ni à l'interface, et ne voit jamais un mot de passe : seulement ce que décrit l'API ci-dessous. Un script qui tourne plus de 5 secondes d'affilée (une boucle sans fin) est arrêté. Une erreur s'affiche dans la fenêtre ouverte avec sa ligne, la même au plus une fois par minute, et le script continue ; une erreur au chargement l'arrête. Le moteur n'a ni `async`/`await` ni `Promise` (retiré, car ses fonctions s'exécuteraient hors de la surveillance du temps) : `setTimeout` et les événements en tiennent lieu.

Exemple, `scripts/bonjour.js` :

```js
// Répond à !bonjour, accueille ceux qui arrivent dans #adirc, compte les bonjours
let bonjours = irc.storage.get("bonjours", 0)

irc.on("message", e => {
    if (e.text === "!bonjour") {
        irc.storage.set("bonjours", ++bonjours)
        e.reply("Bonjour " + e.nick + " ! (" + bonjours + " depuis le début)")
    }
})

irc.on("join", e => {
    if (!e.self && e.channel === "#adirc")
        setTimeout(() => e.network.say(e.channel, "Bienvenue " + e.nick), 2000)
})

irc.command("bonjours", e => e.print(bonjours + " bonjours"), { description: "Le nombre de bonjours" })
```

**`irc`**

- `irc.on(type, fonction)` appelle `fonction(e)` à chaque événement de ce type ; `irc.off(type, fonction)` arrête.
- `irc.command(nom, fonction, { usage, description })` ajoute la commande `/nom` (lettres, chiffres, `_` et `-`), proposée par les suggestions après `/` et listée par `/help`. Une commande d'adIRC ou d'un autre script ne peut pas être reprise. `fonction(e)` reçoit `e.network`, `e.window` (la fenêtre où elle est tapée, `""` pour la console), `e.channel`, `e.args` (le texte après la commande), `e.argv` (ses mots), `e.print(texte)` (une ligne affichée dans cette fenêtre) et `e.reply(texte)` (un message envoyé dans cette fenêtre, sauf la console). Elle fonctionne aussi hors connexion.
- `irc.networks` : les réseaux ; `irc.network(nom)` : l'un d'eux, par son nom (`null` s'il n'y en a pas).
- `irc.current` : la fenêtre ouverte, `{ network, window, type }`, `type` valant `console`, `channel` ou `query`.
- `irc.print(texte)` : une ligne dans la fenêtre ouverte, sans l'envoyer ; `irc.execute(ligne)` : comme si elle était tapée dans la fenêtre ouverte (`/join #adirc`, ou un message).
- `irc.storage.get(clé, défaut)`, `set(clé, valeur)`, `remove(clé)`, `keys()` : ce que le script garde d'un démarrage à l'autre, des valeurs JSON (1 Mo par script, dans `scripts/data/<script>.json`).
- `irc.script` : le nom du fichier ; `irc.version` : la version d'adIRC.

**Un réseau** (`e.network`, `irc.networks`…) : `id`, `name`, `host`, `port`, `tls`, `nick`, `connected`, `channels` (les canaux rejoints) ; `say(cible, texte)` (un message par ligne du texte), `action(cible, texte)` (comme `/me`), `notice(cible, texte)`, `ctcp(cible, requête, arguments)`, `join(canal, clé)`, `part(canal, raison)`, `send(ligne)` (une ligne IRC telle quelle), `execute(ligne, fenêtre)` (comme tapée dans cette fenêtre, la console sinon), `print(texte, fenêtre)` (une ligne affichée, dans la console sinon), `users(canal)` (les membres : `nick`, `prefix`, `modes`, `user`, `host`, `account`, `realName`, `away`), `isChannel(nom)`.

**Les événements** : `e.type`, `e.network` et, pour ceux qui viennent de quelqu'un, `e.nick`, `e.user`, `e.host`, `e.self` (vrai pour soi-même) et `e.time` (une `Date`).

| Type | En plus |
|---|---|
| `message` | `target`, `channel` (`""` en privé), `window`, `text`, `action` (`/me`), `private`, `highlight`, `server`, `msgid`, `tags` ; `e.reply(texte)` répond dans le canal, ou en privé |
| `notice` | les mêmes, sans `reply` |
| `ctcp` | `target`, `channel`, `command` (`VERSION`, `PING`…), `args` ; `e.reply(texte)` envoie la réponse CTCP (adIRC répond déjà à `VERSION`, `PING`, `TIME` et `CLIENTINFO`) |
| `join` | `channel` ; `account` et `realName` quand le serveur les donne (`extended-join`) |
| `part` | `channel`, `reason` |
| `quit` | `reason`, `channels` (ceux où était la personne), `netsplit` |
| `kick` | `channel`, `kicked`, `kickedSelf`, `reason` |
| `nick` | `newNick`, `channels` |
| `topic` | `channel`, `topic` |
| `mode` | `target`, `channel` (`""` pour un mode d'utilisateur), `modes` (`+o`), `args` |
| `invite` | `channel` |
| `connect`, `disconnect` | la connexion établie, ou perdue |
| `raw` | chaque ligne reçue : `line`, `command`, `params`, `source`, `tags` ; sans l'authentification SASL ni ses propres messages d'identification renvoyés par le serveur |
| `unload` | le script s'arrête (désactivé, rechargé, ou adIRC qui quitte) |

Ses propres messages ne déclenchent ni `message` ni `notice` (un script ne se répond pas à lui-même), pas plus que ceux des personnes ignorées ni l'historique rejoué par un bouncer.

**Le reste** : `console.log`, `info`, `debug`, `warn` et `error` écrivent dans la fenêtre ouverte, précédés du nom du script ; `setTimeout`, `setInterval`, `clearTimeout` et `clearInterval` fonctionnent comme dans un navigateur (1 000 minuteries par script).

## Compiler

Prérequis : **Qt 6.5+** (testé avec 6.8 LTS), **CMake 3.21+**, un compilateur C++20 (MSVC 2022, Clang, GCC 11+), Ninja recommandé.

Le trousseau passe par [QtKeychain](https://github.com/frankosterfeld/qtkeychain) 0.18.0, que CMake télécharge à la configuration et compile avec adIRC ; sans accès réseau, `-DFETCHCONTENT_SOURCE_DIR_QTKEYCHAIN=<dossier>` désigne une copie de ses sources. Sous Linux, il faut aussi `libsecret-1-dev` (Debian, Ubuntu ; `libsecret-devel` ailleurs) : sans elle, les mots de passe ne peuvent aller que dans KWallet.

La vérification de l'orthographe passe par le vérificateur du système sous Windows et macOS, et par Hunspell sous Linux : `libhunspell-dev` (Debian, Ubuntu), trouvée par `pkg-config` ; sans elle, adIRC se compile sans vérification de l'orthographe.

Les traductions se compilent avec les outils Linguist de Qt, installés avec Qt (sous Linux : `qt6-l10n-tools` et `qt6-tools-dev`) ; sans eux, adIRC n'est qu'en anglais.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=/chemin/vers/Qt/6.8.3/<kit>
cmake --build build
ctest --test-dir build --output-on-failure
```

Sous Windows, lancer ces commandes depuis un « x64 Native Tools Command Prompt » (ou après `vcvars64.bat`), avec par exemple `-DCMAKE_PREFIX_PATH=C:/Qt/6.8.3/msvc2022_64`.

Plus simple sous Windows : **`run.bat`** compile (de façon incrémentale) puis lance adIRC. Il cherche Qt dans `C:\Qt\6.8.3\msvc2022_64` (sinon `set QT_DIR=…` avant) et transmet ses arguments, par exemple `run.bat --profile D:\adirc-test`.

Pour produire un dossier autonome (Qt embarqué) sous Windows / macOS :

```bash
cmake --install build --prefix dist
```

### Installeur Windows (.msi)

Pour Windows, les releases proposent `adIRC-windows-x64.msi`, construit en local par [`packaging/windows/build-msi.ps1`](packaging/windows/build-msi.ps1) à partir du dossier autonome, avec ce que Windows fournit (l'API de Windows Installer et `makecab`), sans WiX ni autre outil :

```bat
cmake --install build --prefix C:/adirc-stage/adIRC
powershell -ExecutionPolicy Bypass -File packaging\windows\build-msi.ps1 -Stage C:\adirc-stage\adIRC
```

Le paquet installe adIRC pour tous les utilisateurs dans `Program Files\adIRC`, avec un raccourci dans le menu Démarrer, et remplace la version déjà installée (le même `UpgradeCode` d'une version à l'autre) ; une version plus ancienne ne s'installe pas par-dessus une plus récente. Il reprend le dossier autonome, sauf les pilotes SQL de Qt autres que SQLite et `vc_redist.x64.exe`, qu'un paquet ne peut pas lancer : le runtime Visual C++ (`msvcp140*.dll`, `vcruntime140*.dll`) est copié à côté d'`adIRC.exe`, depuis le dossier des redistribuables de Visual Studio. Le chemin des sources est compilé dans adIRC (le manuel d'une version non installée) : une release se compile depuis un chemin neutre, par exemple une lettre de lecteur donnée aux sources avec `subst`.

### Traductions

Les textes de l'interface sont écrits en anglais dans le code (`qsTr()`, `tr()`) ; chaque langue a son fichier `translations/adirc_<langue>.ts`, compilé dans adIRC. Après avoir ajouté ou changé un texte :

```bash
lupdate src qml -ts translations/adirc_fr.ts -locations none -no-obsolete
```

puis traduire ce qui est nouveau avec Qt Linguist (`linguist translations/adirc_fr.ts`). Le test `tst_translations` vérifie que chaque texte est traduit, avec les mêmes `%1`, et que le fichier suit les sources. Une nouvelle langue : `-ts translations/adirc_<code>.ts` (`de`, `es`…), et elle apparaît d'elle-même dans les préférences.

### Documentation

Le manuel ([`docs/manual`](docs/manual/index.html)) est un site statique, sans serveur : une page HTML par sujet dans `docs/manual/en` et `docs/manual/fr`, avec les mêmes sections (les mêmes `id`) d'une langue à l'autre, et les captures d'écran dans `docs/manual/images/<langue>`. Après avoir changé une page, `python docs/make_search_index.py` refait l'index de la recherche (`search-index.js`). Le test `tst_manual` vérifie que chaque lien, image et ancre existe, et que les deux langues ont les mêmes pages et les mêmes sections.

GitHub Pages publie le dossier `docs` de `main` (`docs/.nojekyll` : les fichiers tels quels, sans Jekyll ; `docs/index.html` mène au manuel) : chaque push sur `main` met à jour <https://adrienl82.github.io/adIRC/manual/>.

`cmake --install` le copie avec adIRC : `docs/manual` à côté de `bin` sous Windows, `adIRC.app/Contents/Resources/docs/manual` sous macOS, `share/doc/adirc/manual` sous Linux. *Aide › Documentation* (`F1`) l'ouvre dans le navigateur, dans la langue de l'interface ; compilé sans être installé, adIRC ouvre celui des sources.

## Intégration continue

Pour économiser les minutes de CI (sur un dépôt privé, une minute macOS en compte 10 et une minute Windows 2), **rien n'est compilé sur GitHub à chaque push** : on compile et on teste en local (`run.bat`, `ctest`).

Le workflow [`build.yml`](.github/workflows/build.yml) compile, teste et produit les paquets des trois plateformes **seulement pour un tag `v*`** (une release) ou lancé à la main (*Actions › Build › Run workflow*) :

- **Windows** : `adIRC-windows-x64.zip`, le dossier autonome ; dans la release, l'[installeur `.msi`](#installeur-windows-msi) construit en local le remplace (`gh release upload`, puis `gh release delete-asset` pour le `.zip`)
- **macOS** : `adIRC-macos-universal.dmg` (Apple Silicon + Intel, signature ad-hoc)
- **Linux** : `adIRC-linux-x86_64.AppImage`

Pousser un tag `v*` (ex. `git tag v0.1.0 && git push --tags`) crée une release GitHub avec ces trois fichiers.

## Architecture

```
src/core/   Protocole IRC, sans dépendance GUI (testable)
  ircmessage      Parsing / sérialisation, tags IRCv3
  textencoding    Encodage d'un réseau : UTF-8, Windows-1252, ISO-8859-1, ISO-8859-15 ; lecture, écriture, caractères absents
  ircurl          Liens irc:// et ircs:// : serveur, port, canal ou pseudo, clé ; le réseau qui y répond
  stspolicies     Politiques STS des serveurs (IRCv3) : port, durée, échéance, par nom d'hôte
  aliases         Commandes personnelles (/alias) : $1, $1-, $me, $chan, plusieurs commandes
  ircconnection   Socket TLS (directe ou par un proxy SOCKS5/HTTP), certificats acceptés, enregistrement,
                  CAP, SASL, anti-flood, reconnexion, présence des amis et du pseudo à reprendre (MONITOR, ISON)
  clientcertificate  Certificat client (CertFP) : le fichier PEM, sa clé RSA ou EC
  scram           SASL SCRAM (RFC 5802, 7677) : la preuve du mot de passe et celle du serveur, SASLprep
  ircformatter    Codes mIRC → HTML aux couleurs du thème, détection des liens ; la mise en forme dans la saisie (gras, couleurs…)
  logstore        Base SQLite des logs, recherche FTS5 (repli sur LIKE) ; l'identifiant des messages,
                  celui auquel ils répondent, leurs réactions, leur suppression (sans leur texte)
  hexchatlog      Import des logs HexChat
  clientconfig    Réglages d'un autre client, tels qu'adIRC les reprend, sans mot de passe ; la liste des clients
  hexchatconfig   Réglages de HexChat : réseaux, amis, ignorés, mots à surligner
  mircconfig      Réglages de mIRC : serveurs, favoris, Perform, liste de notification, mots à surligner
  kvircconfig     Réglages de KVIrc : réseaux, identité par défaut, utilisateurs enregistrés, mots à surligner
  irssiconfig     Réglages d'irssi : serveurs par réseau, canaux, notification, ignorés, mots à surligner
  weechatconfig   Réglages de WeeChat : serveurs et leurs valeurs par défaut, canaux, notification, ignorés, mots à surligner
  konversationconfig  Réglages de Konversation (format KConfig) : réseaux, identités, canaux, notification, ignorés, mots à surligner
  xchatconfig     Réglages enregistrés par XChat 2 : réseaux, commandes utilisateur, amis, ignorés, mots à surligner
  ignorelist      Masques ignorés (nick!user@host, jokers) et ce qu'ils couvrent
  highlighter     Mots à surligner (jokers, expressions régulières) et pseudos qui ne surlignent jamais
  dcc             Requêtes DCC (lecture, écriture), adresses, noms de fichiers sans danger
  whois           Réponses à WHOIS (311 à 318) rassemblées en une fiche
  channelmodes    Modes de canal : leur sorte (CHANMODES, PREFIX), lecture d'un changement de modes
  netsplit        Netsplits : les deux serveurs dans la raison d'un QUIT
  typing          Notifications de saisie (IRCv3 +typing) : en train d'écrire, en pause, fini ; quand les envoyer
  away            Absence : départ et retour d'après le temps sans clavier ni souris, ce qui a été manqué entre-temps
  logexport       Une conversation des logs écrite en texte ou en page web, jour par jour
  spelltext       Orthographe : les mots d'un message à vérifier, sans pseudos, liens, commandes ni code
src/app/    Modèles exposés au QML
  ircsession      Un réseau : messages → buffers, saisie → commandes, réglages ; les netsplits en une ligne ;
                  les canaux rejoints après l'identification (Q, X, NickServ), et ceux refusés faute d'elle ;
                  ce qui a été lu, ici ou sur un autre appareil (MARKREAD) ; réponses (+reply) et réactions
                  (TAGMSG +draft/react), ce que le serveur transmet (CLIENTTAGDENY) ; les messages de plusieurs
                  lignes (draft/multiline), envoyés et reçus d'un bloc ; les messages supprimés (REDACT)
  buffer          Console serveur, canal ou conversation privée ; ses non-lus, jusqu'où elle a été lue,
                  ses notifications (tous les messages, mentions, coupées), le message auquel on répond
  *model          Scrollback (avec le message auquel chaque réponse répond, les réactions), liste des membres,
                  liste des buffers
  messagefilter   Le scrollback affiché, sans les arrivées et départs masqués
  membersortmodel La liste des membres dans l'ordre choisi : statut, sections (rang de chacun), nom, présents d'abord
  messagelog      logstore dans un thread dédié, écritures groupées
  logsearch       Recherche dans les logs et contexte d'un résultat
  loglinelist     Une liste de lignes des logs : montrées dans leur conversation, ou dans leur contexte tiré des logs
  mentionlist     Mentions et messages privés de tous les réseaux : les plus récents des logs, puis en direct
  linklist        Liens publiés dans une conversation : ceux des logs et de ses lignes, puis en direct ; le filtre
  notifier        Notifications : quand alerter, son du système ; mots à surligner
  announcer       Ce qu'un lecteur d'écran lit à mesure : la conversation affichée, ce qui est pour soi ailleurs, les flots résumés
  idlemonitor     Le temps sans clavier ni souris, compté par le système quand il le donne
  autoaway        L'absence automatique : AWAY envoyé aux serveurs, puis le récapitulatif au retour
  conversationexport  L'export d'une conversation : période, format, arrivées et départs, nombre de lignes
  spellchecker    Vérification de l'orthographe : dictionnaire choisi, mots ajoutés ou ignorés, suggestions
  spellbackend_*  Les dictionnaires du système : Windows (ISpellChecker), macOS (NSSpellChecker), Hunspell
  mentionbadge    Le nombre sur l'icône d'adIRC : ce qui compte, l'icône de la zone de notification
  inputformatter  La saisie : aperçu de la mise en forme, commandes de style et de couleur, codes collés
  linkpreviewer   Aperçus des liens : page (titre, description, image), image ou fichier, sans cookies et dans des limites
  channellist*    Canaux du réseau (LIST) reçus par lots, recherche et tri
  masklistmodel   Bannissements et exceptions d'un canal (+b, +e, +I) : réponse du serveur, changements en direct, recherche
  dcctransfer     Un fichier ou un chat direct : connexion, accusés de réception, reprise
  dccmanager      Les transferts : offres, réponses, dossier, réglages [dcc]
  singleinstance  Un adIRC par profil : le relancer ramène sa fenêtre, et lui donne le lien irc:// reçu
  linkhandler     adIRC comme programme des liens irc:// du système (Windows, Linux), à la demande
  secretstore     Le trousseau du système (QtKeychain) : lire, écrire, effacer une entrée
  serversecrets   Mots de passe et commandes à la connexion : trousseau, à défaut adIRC.ini
  certificateinfo Un certificat tel que les fenêtres le montrent
  language        Langue de l'interface : celle du système ou celle choisie, textes d'adIRC et de Qt
  manual          Le manuel installé avec adIRC (docs/manual) : où le trouver, sa page dans la langue de l'interface
  scriptmanager   Les scripts : un moteur JavaScript (QJSEngine) par script, leurs événements, commandes,
                  minuteries et données gardées ; ceux qui tournent trop longtemps arrêtés (un thread de surveillance)
  scriptapi.js    L'API des scripts (irc, console, minuteries), chargée avant chacun
  clientcontroller  Singleton « Client » côté QML, persistance
qml/        Interface (Qt Quick Controls, style Basic personnalisé)
translations/  Traductions de l'interface (Qt Linguist)
tests/      Tests unitaires (Qt Test)
docs/       Documentation utilisateur (manuel HTML, en français et en anglais) et son index de recherche
```

## Feuille de route

- [x] Logs SQLite + recherche plein texte (FTS5)
- [x] Import des logs HexChat
- [x] Menus, dialogue serveurs et canaux, liste à gauche ou onglets en bas
- [x] Notifications système, son et clignotement de la barre des tâches
- [x] Nombre de mentions et de messages privés sur l'icône d'adIRC (barre des tâches, Dock, zone de notification)
- [x] Notifications par conversation : tous les messages, seulement les mentions, ou coupées
- [x] Panneau des mentions et des messages privés, sur tous les réseaux, un clic menant au message
- [x] Liens publiés dans une conversation (URL grabber) : listés, filtrés, ouverts, copiés ou retrouvés
- [x] Mots de passe dans le trousseau système (QtKeychain)
- [x] `chathistory` / support des bouncers (soju, ZNC), sans doublons quand l'historique est rejoué
- [x] Ce qui a été lu partagé avec les autres appareils (`draft/read-marker` : soju, Ergo)
- [x] Réseaux d'un bouncer soju affichés à part, ajoutés, modifiés et supprimés depuis adIRC (`soju.im/bouncer-networks`)
- [x] Réponses standard IRCv3 (FAIL, WARN, NOTE) affichées lisiblement, là où la commande a été donnée
- [x] Suppression de ses messages (`draft/message-redaction`), retirés aussi des logs
- [x] Import de la configuration HexChat, sans les mots de passe
- [x] Import de la configuration mIRC, sans les mots de passe
- [x] Import de la configuration KVIrc, sans les mots de passe
- [x] Import de la configuration irssi, sans les mots de passe
- [x] Import de la configuration WeeChat, sans les mots de passe
- [x] Import de la configuration Konversation, sans les mots de passe
- [x] Import de la configuration XChat, sans les mots de passe
- [ ] Import de la configuration d'autres clients : AdiIRC
- [x] Aperçu des liens et images, chargé seulement sur demande
- [x] Préférences : fenêtre, apparence des messages, notifications, logs, scripts
- [x] Thème clair, ou celui du système
- [x] Scripts en JavaScript (QJSEngine) : événements, commandes, minuteries, données gardées
- [x] Liste des canaux (`/list`) avec recherche et tri
- [x] DCC : fichiers (reprise, DCC passif) et chats directs
- [x] Certificats TLS : auto-signé accepté par son empreinte, certificat client (CertFP, SASL EXTERNAL)
- [x] Mots à surligner (jokers, expressions régulières), liste d'amis avec alerte à leur connexion
- [x] Mise en forme au clavier (Ctrl+B, Ctrl+I, Ctrl+U) et palette des couleurs mIRC
- [x] Fenêtre de whois
- [x] Réglages d'un canal : sujet, modes, bannissements et exceptions
- [x] Netsplits regroupés en une ligne, au départ comme au retour
- [x] Proxy SOCKS5 ou HTTP par serveur (Tor), son mot de passe dans le trousseau
- [x] SASL SCRAM-SHA-256/512 : le mot de passe ne part pas sur le réseau
- [x] Réponses et réactions (`+reply`, `+draft/react`), gardées dans les logs
- [x] Messages de plusieurs lignes (`draft/multiline`), et une question avant d'envoyer plus de 3 lignes d'un coup
- [x] Canaux réservés aux comptes identifiés (+r) rejoints après l'identification (Q, X, NickServ)
- [x] Pseudo à gauche de la zone de saisie, changé d'un double-clic
- [x] Membres triés par statut, en sections, par nom ou présents d'abord
- [x] Vérification de l'orthographe avec les dictionnaires du système (Hunspell sous Linux)
- [x] Interface en français et en anglais
- [x] Accessibilité : lecteurs d'écran (NVDA, JAWS, Narrateur, VoiceOver, Orca), tout au clavier (F6, menus)
- [x] Encodage par réseau (Windows-1252, Latin-1, Latin-9) pour les réseaux anciens
- [x] Liens `irc://` et `ircs://` ouverts dans adIRC, et adIRC programme du système pour eux (à la demande)
- [x] IRCv3 STS : la connexion sécurisée exigée par le serveur, sans retour en clair
- [x] Créer un compte depuis adIRC (`draft/account-registration`, sinon NickServ), puis s'y connecter par SASL
- [x] Bots signalés (mode bot d'IRCv3)
- [x] Commandes personnelles (`/alias`), reprises de HexChat et XChat à l'import
- [x] Une conversation dans sa propre fenêtre

## Licence

adIRC est un logiciel libre : vous pouvez le redistribuer et le modifier selon les termes de la
[GNU General Public License](LICENSE) publiée par la Free Software Foundation, version 3 ou
(à votre choix) toute version ultérieure (`GPL-3.0-or-later`).

Les paquets distribués embarquent les bibliothèques Qt, sous licence LGPL-3.0 ; leur code source
est disponible sur <https://download.qt.io/>. Ils embarquent aussi
[QtKeychain](https://github.com/frankosterfeld/qtkeychain), sous licence BSD-3-Clause, dont la
notice est installée avec celle d'adIRC (dossier `licenses`). Le paquet Windows embarque aussi le
runtime Visual C++ de Microsoft (`msvcp140*.dll`, `vcruntime140*.dll`), redistribuable selon les
termes de licence de Visual Studio.
