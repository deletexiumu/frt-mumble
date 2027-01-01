<p align="center"><img src="themes/Default/mumble.png" width="160" alt="Logo de l'alliance"></p>

<h1 align="center">frtble</h1>

<p align="center">Le client vocal de l'alliance pour macOS et Windows, basé sur Mumble.</p>

<p align="center"><a href="README.md">中文</a> · <a href="README.en.md">English</a> · <a href="README.ja.md">日本語</a> · <a href="README.ru.md">Русский</a> · <a href="README.es.md">Español</a> · Français · <a href="README.ko.md">한국어</a></p>

![Fenêtre principale](screenshots/main-en.png)

frtble est un fork du [Mumble original](https://github.com/mumble-voip/mumble), amélioré pour les flottes de l'alliance. Il se connecte aux serveurs Mumble ordinaires et permet de parler avec les personnes qui utilisent le client original.

## Installation

Téléchargez la dernière version depuis [Releases](https://github.com/deletexiumu/frt-mumble/releases/latest).

| Système | Fichier | Configuration requise |
| --- | --- | --- |
| macOS | `frtble-<version>.dmg` | Puce Apple, macOS 15 ou plus récent |
| Windows | `frtble-<version>-windows-x64.zip` | Windows 10 ou 11, 64 bits |

- **macOS** : ouvrez l'image disque et faites glisser frtble dans Applications. L'application n'est pas notariée par Apple. Si macOS bloque le premier lancement, choisissez « Ouvrir quand même » dans Réglages Système > Confidentialité et sécurité.
- **Windows** : rien à installer. Décompressez le zip dans un dossier où vous pouvez écrire (par exemple `D:\frtble`, pas dans Program Files) et lancez le `mumble.exe` qu'il contient. Il n'a pas de signature commerciale : si SmartScreen affiche un avertissement, choisissez « Informations complémentaires > Exécuter quand même ». Il ne touche pas au Mumble original. Les mises à jour ne téléchargent que ce qui a changé, sans installateur et sans droits d'administrateur. Une copie installée avec l'installateur de la 1.6 ou d'avant est déplacée dans `%LOCALAPPDATA%\Programs\frtble` lors de sa prochaine mise à jour.

Les serveurs favoris, les certificats et les réglages du Mumble original sont repris tels quels. Ensuite, les nouvelles versions se téléchargent en arrière-plan et s'installent quand vous quittez frtble.

## Différences avec le Mumble original

Voici les principaux changements. Toutes les améliorations et les bugs corrigés, avec la version qui les a apportés, figurent dans la [liste complète des différences](docs/vs-mumble.en.md) (en anglais).

### Salons et messages

- **Vous savez toujours où vous êtes** : une barre au-dessus de la liste indique votre salon actuel et ceux que vous écoutez. Ils sont aussi signalés dans la liste.
- **Les salons ne se déplient plus tout seuls** : au départ, seuls les salons qui vous concernent sont dépliés. Ce que vous dépliez ou repliez est mémorisé pour chaque serveur.
- **Les salons fréquents en un clic** : ajoutez des salons aux favoris ou choisissez parmi ceux que vous rejoignez ou écoutez souvent.
- **Les annonces restent visibles** : l'annonce du serveur est épinglée au-dessus du journal. Les allées et venues qui ne vous concernent pas sont masquées tant que vous n'affichez pas le journal complet.
- **Les salons écoutés sont conservés** : après avoir quitté, redémarré ou s'être reconnecté, les salons que vous écoutiez reviennent avec leur volume.
- Les résultats de recherche distinguent les salons de même nom.

### Voix et réduction du bruit

- RNNoise est utilisé par défaut. Il est environ 4 fois plus rapide qu'avant et son atténuation est limitée pour ne pas étouffer la voix.
- DeepFilterNet3 est disponible pour les environnements bruyants.
- Les utilisateurs dont le son contient de l'écho ou des saturations sont signalés automatiquement, et le survol de leur nom en indique la raison. Un clic droit permet de les couper pendant un moment ; la coupure se lève d'elle-même.
- Les bruits forts soudains (un coup sur le micro, des cris, de la saturation, du larsen) sont atténués à l'instant même pour protéger vos oreilles, et rien ne dépasse un niveau maximal réglable.

### Traduction en direct

- Traduit ce que disent les autres pendant qu'ils parlent, avec le nom de la personne.
- Maintenez un bouton et parlez pour obtenir le texte et la voix dans une autre langue.
- Un glossaire des termes d'EVE est inclus. Fonctionne avec Gemini, OpenAI, Grok, Qwen et des services auto-hébergés, avec votre propre clé d'API. Voir [Traduction en direct](docs/LiveTranslation.md) (en anglais).

### Overlay en jeu

- Fonctionne de nouveau sous macOS, par-dessus les jeux en mode fenêtré ou fenêtré sans bordure.
- Se déplace et se redimensionne pendant le jeu : laissez le curseur dessus puis, parmi les boutons qui apparaissent à côté, faites glisser celui du milieu ou cliquez sur + et −. Les clics ailleurs vont toujours au jeu. Cela ne fonctionne pas en plein écran exclusif sous Windows.
- Les utilisateurs sont regroupés par salon : vous voyez d'un coup d'œil où quelqu'un parle. L'alliance au début des noms est masquée pour garder l'overlay étroit.
- L'horloge et les FPS s'activent séparément, chacun avec sa police et sa couleur. Ils s'affichent au-dessus de la liste des utilisateurs et se déplacent avec elle.
- Affiche aussi les FPS des jeux sous macOS, ce qui demande l'autorisation d'enregistrement de l'écran.

### Bugs corrigés

34 bugs de l'original sont corrigés, dont les plantages quand quelqu'un s'en va ou lors de la déconnexion, l'absence de son après avoir rebranché un casque ou changé de périphérique audio, les salons repliés qui se dépliaient tout seuls, la perte des salons écoutés au redémarrage et le redémarrage nécessaire pour que le push-to-talk fonctionne après l'octroi de l'autorisation. Voir la [liste complète](docs/vs-mumble.en.md#bugs-of-the-original-that-are-fixed) (en anglais).

### Performances

Mesuré en décembre 2026, les deux versions avec les mêmes réglages et sur le même serveur de test (200 salons, 100 utilisateurs), sur un Mac avec Apple M4 Pro et un PC avec Ryzen 9 9955HX3D et Windows 11.

| Mesure | Mac avant | Mac après | Windows avant | Windows après |
| --- | --- | --- | --- | --- |
| CPU connecté sans parler (d'un cœur) | 22% | 1,2% | 4,9% | 0,2% |
| Mémoire | 69 Mo | 73 Mo | 45 Mo | 51 Mo |
| Démarrage | 1,6 s | 1,2 s | 1,0 s | 1,0 s |
| RNNoise, une trame (10 ms de son) | 470 µs | 107 µs | 354 µs | 78 µs |

### Mises à jour

- Recherche et installe les mises à jour automatiquement. Elles sont signées. Cela se désactive dans Réglages > Réseau.
- Le bouton de recherche de mises à jour, au bout de la barre d'outils, vérifie tout de suite s'il existe une nouvelle version.

### Ce qui a été retiré

- Seuls les clients macOS et Windows sont conservés. Pour le serveur ou Linux, utilisez le [Mumble original](https://github.com/mumble-voip/mumble).
- La réduction de bruit Speex. Les anciens réglages passent à RNNoise.
- Les fonctions dont l'alliance ne se sert pas : les plugins de jeux et l'audio positionnel, les backends audio JACK, PortAudio et ASIO, l'écran du Logitech G15 et les touches G, les raccourcis des manettes Xbox (les manettes fonctionnent toujours comme des périphériques ordinaires), la recherche de serveurs sur le réseau local et les statistiques d'utilisation anonymes et les rapports de plantage envoyés au Mumble original.

## Compilation

Voir les [instructions de compilation](docs/dev/build-instructions/README.md) et [Mises à jour et versions](docs/dev/updates.md) (en anglais).

## Origine et licence

frtble est basé sur [Mumble](https://www.mumble.info/) 1.7. Merci à [toutes les personnes qui ont contribué à Mumble](https://github.com/mumble-voip/mumble/graphs/contributors).

Le projet est publié sous la même licence BSD que l'original. Les droits d'auteur appartiennent à The Mumble Developers et aux contributeurs, le texte complet se trouve dans [LICENSE](LICENSE). Le logo de l'alliance n'est pas couvert par cette licence.
