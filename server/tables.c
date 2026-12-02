#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pub.h"
#include "protocol.h"
#include "logger.h"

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
// format: TABLES_LIST|0:2/4|1:0/4|...
 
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




 //un client peut rejoindre une table.
 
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
        pthread_mutex_unlock(&(ma_table->mutex));
        return -1;
    }

    // CAS 1 : La table est vide -> le client s'assoit directement
    if (ma_table->nb_clients == 0) {
        ma_table->clients[0] = client;
        ma_table->nb_clients = 1;
        ma_table->etat = TABLE_OCCUPEE;
        client->id_table = id_table;

        pthread_mutex_unlock(&(ma_table->mutex));

        snprintf(mon_log, sizeof(mon_log), "%s a rejoint la table %d (vide).", client->pseudo, id_table);
        log_event("TABLES", mon_log);
        return 0;
    }

    // CAS 2 : 

}