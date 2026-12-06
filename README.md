# Simulation Pub

Simulation distribuée en langage C sous Linux d'un pub dans lequel plusieurs clients interagissent simultanément avec le personnel de l'établissement (serveurs et barman) via une architecture client-serveur TCP et des threads POSIX.

---

## Structure et Rôle des Fichiers

### 1. Racine du Projet
- **`Makefile`** : Script d'automatisation de la compilation. Compile les exécutables `pub` et `client_app` avec les options `-Wall -Wextra -pthread`, crée automatiquement le dossier `logs/` et permet le nettoyage des binaires et traces (`make clean`).
- **`.gitignore`** : Fichier de configuration Git excluant les artefacts de compilation (`pub`, `client_app`, fichiers objets `.o`) ainsi que les journaux d'exécution (`logs/*.log`).
- **`README.md`** : Documentation générale du projet décrivant l'arborescence, le protocole réseau, la compilation et un exemple d'utilisation.

---

### 2. Module Commun (`common/`)
Contient le code partagé entre l'application serveur (`pub`) et l'application cliente (`client_app`).

- **`common/protocol.h`** : Contrat de communication réseau. Définit le port par défaut (`8080`), la taille des tampons (`1024` octets), ainsi que l'ensemble des mots-clés échangés sur les sockets TCP (`PSEUDO`, `GET_TABLES`, `JOIN`, `LEAVE_TABLE`, `VOTE`, `CHAT`, `GET_MENU`, `CALL_WAITER`, `READY`, `QUIT`, etc.).
- **`common/logger.h`** : Fichier d'en-tête du module de journalisation. Déclare les prototypes des fonctions d'initialisation, d'écriture sécurisée et de fermeture des fichiers de traces.
- **`common/logger.c`** : Implémentation du système d'historique thread-safe. Utilise un verrou (`pthread_mutex_t`) pour horodater et écrire de manière concurrente chaque événement à la fois sur la sortie standard et dans `logs/pub.log` sans collision d'écriture.

---

### 3. Module Serveur (`server/`)
Regroupe le cœur applicatif de la simulation du pub, la gestion des threads et la synchronisation concurrente.

- **`server/pub.h`** : En-tête central de l'architecture du serveur. Contient les constantes de dimensionnement (10 tables de 4 places, 3 serveurs, carte de 5 boissons), les énumérations d'états (`EtatTable` et `EtatServeur`), toutes les structures de données (`Table`, `ClientConnecte`, `Commande`, `Serveur`, `Pub`) ainsi que les verrous (`pthread_mutex_t`) et variables de condition (`pthread_cond_t`).
- **`server/main_pub.c`** : Point d'entrée de l'application serveur. Configure la gestion des signaux (`SIGINT`, `SIGPIPE`), ouvre la socket d'écoute TCP (`socket`, `bind`, `listen`), initialise l'état global du pub (tables, carte, stocks), démarre les threads permanents du personnel (barman et 3 serveurs) et gère la boucle d'accueil des nouvelles connexions (`accept`).
- **`server/client_handler.c`** : Gestionnaire individuel des connexions entrantes. Chaque client connecté possède un thread exécutant ce code pour lire les messages reçus sur la socket, découper les requêtes ligne par ligne autour de `\n` et appeler les fonctions métier associées.
- **`server/tables.c`** : Logique de la salle et du salon de discussion. Gère l'initialisation des 10 tables, le calcul des disponibilités, le mécanisme de vote d'acceptation pour intégrer une table déjà occupée, ainsi que la diffusion des messages (`CHAT`) entre clients assis à une même table.
- **`server/waiter.c`** : Comportement des serveurs (3 threads concurrents). Gère les déplacements en salle, la vérification de l'état de préparation des clients, la prise de commande groupée, la transmission au barman et la livraison des boissons.
- **`server/barman.c`** : Gestionnaire du bar (thread unique). Traite la file d'attente des commandes selon un modèle Producteur-Consommateur (FIFO), décrémente les stocks de manière exclusive, simule le temps de préparation des recettes et notifie le serveur assigné dès que la commande est prête.

---

### 4. Module Client (`client/`)
- **`client/main_client.c`** : Point d'entrée du client console (`client_app`). Assure la connexion TCP au serveur et fait tourner deux flux concurrents :
  1. Un thread d'écoute réseau en arrière-plan qui reconstruit les lignes reçues depuis le flux TCP et affiche en direct les messages du serveur (chat, demandes de vote, livraisons, alertes).
  2. Un thread principal de lecture clavier permettant à l'utilisateur de saisir son pseudo et d'envoyer ses commandes sans bloquer l'affichage.

---

## Compilation

Depuis la racine du projet, compiler le serveur et le client avec :

```bash
make
```

Il est également possible de compiler chaque binaire séparément :

```bash
make pub         # Génère l'exécutable serveur ./pub
make client      # Génère l'exécutable client ./client_app
```

Pour supprimer les exécutables et les fichiers de logs générés :

```bash
make clean
```

---

## Utilisation et Scénario Type

Ouvrir au moins deux terminaux : un pour le serveur et un par client connecté.

### 1. Démarrer le serveur (Terminal 1)
```bash
./pub
```
Le serveur écoute par défaut sur le port `8080` et enregistre tous les événements en direct dans `logs/pub.log`.

### 2. Lancer un client (Terminal 2)
Avec les valeurs par défaut (`127.0.0.1` sur le port `8080`) :
```bash
./client_app
```
Ou en précisant l'adresse IPv4 et le port :
```bash
./client_app 127.0.0.1 8080
```

### 3. Commandes disponibles côté client
Après avoir saisi un pseudonyme (envoyé automatiquement sous la forme `PSEUDO|<nom>`), l'utilisateur dispose des commandes suivantes :

* `GET_TABLES` : Affiche l'état d'occupation des 10 tables (`0:2/4`, etc.).
* `JOIN|<id_table>` : S'installe à la table demandée (ou déclenche un vote si elle est déjà occupée).
* `VOTE|YES` / `VOTE|NO` : Répond à une demande d'acceptation d'un nouveau convive à sa table.
* `CHAT|<message>` : Envoie un message aux clients assis à la même table.
* `GET_MENU` : Affiche la carte des boissons et les stocks restants.
* `READY|<id_boisson>` : Indique la boisson choisie pour la commande.
* `CALL_WAITER` : Appelle un serveur disponible à la table.
* `LEAVE_TABLE` : Quitte la table actuelle.
* `HELP` : Affiche l'aide des commandes locales.
* `QUIT` : Ferme proprement la session et déconnecte le client.