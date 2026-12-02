#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <pthread.h>
#include <sys/socket.h>

#include "pub.h"
#include "../common/protocol.h"
#include "../common/logger.h"

// Envoie un message terminé par '\n' sur la socket du client
static void send_line(int sock, const char *msg) {
    char out[BUFFER_SIZE];
    size_t len = strlen(msg);

    if (len > 0 && msg[len - 1] == '\n') {
        snprintf(out, sizeof(out), "%s", msg);
    } else {
        snprintf(out, sizeof(out), "%s\n", msg);
    }

    send(sock, out, strlen(out), 0);
}

// Traite une commande unique reçue d'un client
static void handle_command(ClientConnecte *client, char *line) {
    // Supprime les retours chariot éventuels (\r)
    line[strcspn(line, "\r\n")] = '\0';
    if (strlen(line) == 0) {
        return;
    }

    // Découpage sur le premier '|' : cmd = commande, arg = reste du message
    char *cmd = line;
    char *arg = strchr(line, '|');
    if (arg != NULL) {
        *arg = '\0';
        arg++;
    }

    char resp[BUFFER_SIZE];
    char log_msg[BUFFER_SIZE + 128];

    // --- PSEUDO|<nom> ---
    if (strcmp(cmd, CMD_PSEUDO) == 0) {
        if (arg == NULL || strlen(arg) == 0) {
            send_line(client->socket_fd, RSP_ERROR "|Pseudo manquant");
            return;
        }
        strncpy(client->pseudo, arg, sizeof(client->pseudo) - 1);
        client->pseudo[sizeof(client->pseudo) - 1] = '\0';

        snprintf(log_msg, sizeof(log_msg), "Client #%d s'appelle maintenant '%s'",
                 client->id_client, client->pseudo);
        log_event("CLIENT", log_msg);
        send_line(client->socket_fd, RSP_OK "|Pseudo enregistre");
    }

    // --- GET_TABLES ---
    else if (strcmp(cmd, CMD_GET_TABLES) == 0) {
        memset(resp, 0, sizeof(resp));
        get_tables_status(resp, sizeof(resp));
        send_line(client->socket_fd, resp);
    }

    // --- JOIN|<id_table> ---
    else if (strcmp(cmd, CMD_JOIN) == 0) {
        if (arg == NULL) {
            send_line(client->socket_fd, RSP_ERROR "|ID de table manquant");
            return;
        }
        if (client->id_table != -1) {
            send_line(client->socket_fd, RSP_ERROR "|Vous etes deja a une table");
            return;
        }

        int id_table = atoi(arg);
        if (id_table < 0 || id_table >= NB_TABLES) {
            send_line(client->socket_fd, RSP_ERROR "|Table invalide");
            return;
        }

        // Appel bloquant possible (vote) géré par le Rôle 2
        if (join_table(client, id_table) == 0) {
            snprintf(log_msg, sizeof(log_msg), "'%s' (client #%d) a rejoint la table %d",
                     client->pseudo, client->id_client, id_table);
            log_event("CLIENT", log_msg);

            snprintf(resp, sizeof(resp), RSP_OK "|Table %d rejointe", id_table);
            send_line(client->socket_fd, resp);
        } else {
            send_line(client->socket_fd, RSP_ERROR "|Acces a la table refuse ou table pleine");
        }
    }

    // --- LEAVE_TABLE ---
    else if (strcmp(cmd, CMD_LEAVE_TABLE) == 0) {
        if (client->id_table == -1) {
            send_line(client->socket_fd, RSP_ERROR "|Vous n'etes a aucune table");
            return;
        }

        int ancienne_table = client->id_table;
        leave_table(client);
        client->boisson_choisie = -1;

        snprintf(log_msg, sizeof(log_msg), "'%s' (client #%d) a quitte la table %d",
                 client->pseudo, client->id_client, ancienne_table);
        log_event("CLIENT", log_msg);
        send_line(client->socket_fd, RSP_OK "|Table quittee");
    }

    // --- VOTE|YES ou VOTE|NO ---
    else if (strcmp(cmd, CMD_VOTE) == 0) {
        if (client->id_table == -1) {
            send_line(client->socket_fd, RSP_ERROR "|Vous devez etre a une table pour voter");
            return;
        }
        if (arg == NULL || (strcmp(arg, "YES") != 0 && strcmp(arg, "NO") != 0)) {
            send_line(client->socket_fd, RSP_ERROR "|Utilisez VOTE|YES ou VOTE|NO");
            return;
        }

        Table *t = &mon_pub.tables[client->id_table];
        pthread_mutex_lock(&t->mutex);
        t->dernier_vote = (strcmp(arg, "YES") == 0) ? 1 : -1;
        pthread_cond_broadcast(&t->cond_vote);
        pthread_mutex_unlock(&t->mutex);

        send_line(client->socket_fd, RSP_OK "|Vote pris en compte");
    }

    // --- CHAT|<message> ---
    else if (strcmp(cmd, CMD_CHAT) == 0) {
        if (client->id_table == -1) {
            send_line(client->socket_fd, RSP_ERROR "|Rejoignez une table pour discuter");
            return;
        }
        if (arg == NULL || strlen(arg) == 0) {
            send_line(client->socket_fd, RSP_ERROR "|Message vide");
            return;
        }

        snprintf(log_msg, sizeof(log_msg), "[Table %d] %s : %s",
                 client->id_table, client->pseudo, arg);
        log_event("CLIENT", log_msg);

        broadcast_chat(client->id_table, client->id_client, arg);
    }

    // --- GET_MENU ---
    else if (strcmp(cmd, CMD_GET_MENU) == 0) {
        pthread_mutex_lock(&mon_pub.mutex_stock);
        int offset = snprintf(resp, sizeof(resp), "%s", RSP_MENU);
        for (int i = 0; i < NB_PRODUITS; i++) {
            offset += snprintf(resp + offset, sizeof(resp) - (size_t)offset,
                               "|%d:%s(stock:%d)",
                               mon_pub.carte[i].id,
                               mon_pub.carte[i].nom,
                               mon_pub.carte[i].stock);
        }
        pthread_mutex_unlock(&mon_pub.mutex_stock);
        send_line(client->socket_fd, resp);
    }

    // --- CALL_WAITER ---
    else if (strcmp(cmd, CMD_CALL_WAITER) == 0) {
        if (client->id_table == -1) {
            send_line(client->socket_fd, RSP_ERROR "|Vous devez etre assis pour appeler un serveur");
            return;
        }

        Table *t = &mon_pub.tables[client->id_table];
        bool appel_valide = false;

        pthread_mutex_lock(&t->mutex);
        if (t->etat == TABLE_OCCUPEE || t->etat == TABLE_SERVIE) {
            t->etat = TABLE_ATTENTE_SERVEUR;
            appel_valide = true;
        }
        pthread_mutex_unlock(&t->mutex);

        if (!appel_valide) {
            send_line(client->socket_fd, RSP_ERROR "|Un serveur est deja en route ou en cours de service");
            return;
        }

        // Réveil d'un thread serveur (Rôle 3)
        pthread_mutex_lock(&mon_pub.mutex_appel_serveur);
        pthread_cond_signal(&mon_pub.cond_appel_serveur);
        pthread_mutex_unlock(&mon_pub.mutex_appel_serveur);

        snprintf(log_msg, sizeof(log_msg), "Table %d appelle un serveur (par %s)",
                 client->id_table, client->pseudo);
        log_event("CLIENT", log_msg);
        send_line(client->socket_fd, RSP_OK "|Un serveur arrive");
    }

    // --- READY|<id_boisson> ---
    else if (strcmp(cmd, CMD_READY) == 0) {
        if (client->id_table == -1) {
            send_line(client->socket_fd, RSP_ERROR "|Vous devez etre a une table pour commander");
            return;
        }
        if (arg == NULL) {
            send_line(client->socket_fd, RSP_ERROR "|ID boisson manquant");
            return;
        }

        int id_boisson = atoi(arg);
        if (id_boisson < 0 || id_boisson >= NB_PRODUITS) {
            send_line(client->socket_fd, RSP_ERROR "|Boisson inexistante");
            return;
        }

        Table *t = &mon_pub.tables[client->id_table];
        pthread_mutex_lock(&t->mutex);
        client->boisson_choisie = id_boisson;
        pthread_mutex_unlock(&t->mutex);

        snprintf(log_msg, sizeof(log_msg), "'%s' (table %d) a choisi la boisson %d (%s)",
                 client->pseudo, client->id_table, id_boisson, mon_pub.carte[id_boisson].nom);
        log_event("CLIENT", log_msg);

        snprintf(resp, sizeof(resp), RSP_OK "|Choix enregistre (%s)", mon_pub.carte[id_boisson].nom);
        send_line(client->socket_fd, resp);
    }

    // --- QUIT ---
    else if (strcmp(cmd, CMD_QUIT) == 0) {
        send_line(client->socket_fd, RSP_OK "|Au revoir");
        client->actif = false;
    }

    // --- Commande inconnue ---
    else {
        send_line(client->socket_fd, RSP_ERROR "|Commande inconnue");
    }
}

void* thread_client_handler(void *arg) {
    ClientConnecte *client = (ClientConnecte *)arg;
    char buffer[BUFFER_SIZE];
    char log_msg[128];

    send_line(client->socket_fd, RSP_OK "|Bienvenue au Pub");

    while (client->actif && mon_pub.pub_ouvert) {
        ssize_t n = recv(client->socket_fd, buffer, sizeof(buffer) - 1, 0);
        if (n <= 0) {
            // 0 = fermeture propre par le client, < 0 = erreur réseau
            break;
        }
        buffer[n] = '\0';

        // Un recv() TCP peut contenir plusieurs commandes séparées par '\n'
        char *saveptr = NULL;
        char *line = strtok_r(buffer, "\n", &saveptr);
        while (line != NULL && client->actif) {
            handle_command(client, line);
            line = strtok_r(NULL, "\n", &saveptr);
        }
    }

    // Nettoyage garanti (déconnexion propre ou brutale)
    client->actif = false;
    if (client->id_table != -1) {
        leave_table(client);
    }

    snprintf(log_msg, sizeof(log_msg), "Deconnexion de '%s' (client #%d)",
             client->pseudo, client->id_client);
    log_event("CLIENT", log_msg);

    close(client->socket_fd);
    free(client);
    return NULL;
}