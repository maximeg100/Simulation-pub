#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pub.h"
#include "protocol.h"
#include "logger.h"
#include <sys/socket.h>

// Initialise 10 tables du pub au démarrage du serveur.
  

void init_tables(void) {
    int i, j;

    for (i = 0; i < NB_TABLES; i++) {
        mon_pub.tables[i].id =i;
        mon_pub.tables[i].capacite_max = CAPACITE_TABLE;
        mon_pub.tables[i].nb_clients = 0;
        mon_pub.tables[i].etat= TABLE_LIBRE;
        mon_pub.tables[i].id_serveur_affecte =-1;
        mon_pub.tables[i].dernier_vote = 0;

        for (j =0; j < CAPACITE_TABLE; j++){
            mon_pub.tables[i].clients[j]= NULL;}

        //Initialisation mutex et de la variable de condition pour le vote
        pthread_mutex_init(&(mon_pub.tables[i].mutex) ,NULL);
        pthread_cond_init(&(mon_pub.tables[i].cond_vote), NULL);
    }
    log_event( "TABLES", "Initialisation des 10 tables terminee.");
}


// Construit la chaîne d'état des tables pour la commande GET_TABLES.
// format:TABLES_LIST|0:2/4|1:0/4|...
 
void get_tables_status(char *buffer, size_t max_len) {
    int i;
    char morceau[32];
    snprintf(buffer, max_len, "%s", RSP_TABLES);  // On commence la chaîne par le mot-clé du proto

    for (i = 0; i < NB_TABLES; i++) {
        Table *ma_table = &(mon_pub.tables[i]);
        pthread_mutex_lock(&(ma_table->mutex));
        snprintf(morceau, sizeof(morceau), "|%d:%d/%d", ma_table->id, ma_table->nb_clients, ma_table->capacite_max);
        pthread_mutex_unlock(&(ma_table->mutex));

        // On ajoute le morceau au buffer si on ne dépasse pas max_len
        if(strlen(buffer) + strlen(morceau) + 2 < max_len) {
            strcat(buffer, morceau);
        }
    }
    strcat(buffer, "\n");
}



 //un client peut rejoindre une table
 
int join_table(ClientConnecte *client, int id_table) {
    int i;
    char mon_message[BUFFER_SIZE];
    char mon_log[128];

    if (client == NULL || id_table < 0 || id_table >= NB_TABLES) { // Vérifications de base
        return -1;
    }

    // Si le client est déjà à une autre table, on le fait quitter d'abord
    if (client->id_table != -1) {
        leave_table(client);
    }

    Table *ma_table = &(mon_pub.tables[id_table]);
    pthread_mutex_lock(&(ma_table->mutex));

    // Vérifier si la table est pleine
    if (ma_table->nb_clients >= ma_table->capacite_max) {
        pthread_mutex_unlock (&(ma_table->mutex));
        return -1;
    }

    // CAS 1 : La table est vide -> le client s'assoit directement
    if (ma_table->nb_clients == 0) {
        ma_table-> clients[0] = client;
        ma_table->nb_clients = 1;
        ma_table->etat = TABLE_OCCUPEE;
        client->id_table = id_table;

        pthread_mutex_unlock(&(ma_table->mutex));

        snprintf(mon_log, sizeof(mon_log), "%s a rejoint la table %d (vide)", client->pseudo, id_table);
        log_event("TABLES", mon_log);
        return 0;
    }

    // CAS La table est déjà occupée -> on lance un vote auprès des clients assis
    ma_table->dernier_vote = 0; // 0 = en attente de réponse

    snprintf(mon_message, sizeof(mon_message), "%s|%d|%s\n",RSP_ASK_VOTE, client->id_client, client->pseudo);

    for (i = 0; i < ma_table->nb_clients; i++) {
        if (ma_table->clients[i] != NULL && ma_table->clients[i]->actif) {
            send(ma_table->clients[i]->socket_fd, mon_message, strlen(mon_message), 0);
        }
    }

    // On met le thread du client demandeur en attente juqu'a avoir les resultat du vote 
    while (ma_table->dernier_vote == 0 && mon_pub.pub_ouvert) {
        pthread_cond_wait(&(ma_table->cond_vote), &(ma_table->mutex));
    }

    // Vérification du résultat du vote
    if (ma_table->dernier_vote == 1 && ma_table->nb_clients < ma_table->capacite_max) {
        ma_table->clients[ma_table->nb_clients] = client;
        ma_table->nb_clients++;
        client->id_table =id_table;

        pthread_mutex_unlock(&(ma_table->mutex));

        snprintf(mon_log, sizeof(mon_log) , "%s accepte a la table %d apres vote!", client->pseudo, id_table);
        log_event("TABLES", mon_log);
        return 0;
    }

    // si erreur donc vote refusé ou table devenue pleine entre-temps
    pthread_mutex_unlock(&(ma_table->mutex));

    snprintf(mon_log, sizeof(mon_log), "%s refuse a la table %d.", client->pseudo, id_table);
    log_event("TABLES", mon_log);
    return -1;
}


// Retire un client de sa table actuelle. SI la table devient vide on la libere et passe a l'etat TABLE_LIBRE.

void leave_table(ClientConnecte *client) {
    int i, j;
    int id_table;
    char mon_log[128];

    if (client == NULL){
        return -1;
    }
    if (id_table < 0){
        return -1;
    }
    if (id_table >= NB_TABLES){
        return -1;
    }

    id_table = client->id_table;
    Table *ma_table = &(mon_pub.tables[id_table]);

    pthread_mutex_lock(&(ma_table->mutex));

    // On cherche le client dans le tableau de la table
    for (i = 0; i < ma_table->nb_clients; i++) {
        if (ma_table->clients[i] == client) {
            // On décale les clients suivants vers la gauche pour ne pas laisser de trou
            for (j = i; j < ma_table->nb_clients - 1; j++) {
                ma_table->clients[j] = ma_table->clients[j + 1];
            }
            ma_table->clients[ma_table->nb_clients - 1] = NULL;
            ma_table->nb_clients -= 1;
            break;
        }
    }

    // Si plus personne n'est assis on réinitialise la table et la met dans l'etat TABLE_LIBRE
    if (ma_table->nb_clients == 0){
        ma_table->etat = TABLE_LIBRE;
        ma_table->id_serveur_affecte = -1;
    }

    client->id_table = -1;
    client->boisson_choisie = -1;

    pthread_mutex_unlock(&(ma_table->mutex));

    snprintf(mon_log, sizeof(mon_log), "%s a quitte la table %d", client->pseudo, id_table);
    log_event("TABLES", mon_log);
}



//Envoie un message de chat à tous les clients sur une meme table donnée
// Format: CHAT_MSG|<pseudo>|<message>\n

void broadcast_chat(int id_table, int id_sender, const char *msg) {
    const char *pseudo_expediteur= "Inconnu";
    char mon_message[BUFFER_SIZE];
    int i;

    if (id_table < 0){
    return;
    }
    if (id_table >=NB_TABLES) {
        return;
    }
    if (msg == NULL){
        return;
    }

    Table *ma_table = &(mon_pub.tables[id_table]);
    pthread_mutex_lock(&(ma_table->mutex));

    // On récupère le pseudo de l'expéditeur parmi les clients de la table
    for (i = 0; i < ma_table->nb_clients; i++) {
        if (ma_table->clients[i] != NULL && ma_table->clients[i]->id_client == id_sender) {
            pseudo_expediteur = ma_table->clients[i]->pseudo;
            break;
        }
    }

    // Formatage du message 
    snprintf(mon_message, sizeof(mon_message), "%s|%s|%s\n", RSP_CHAT, pseudo_expediteur, msg);

    // Envoi à tous les clients de la table
    for (i = 0; i < ma_table->nb_clients; i++) {
        if (ma_table->clients[i] != NULL && ma_table->clients[i]->actif) {
            send(ma_table->clients[i]->socket_fd, mon_message, strlen(mon_message), 0);
        }
    }

    pthread_mutex_unlock(&(ma_table->mutex));
}