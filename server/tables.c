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
            mon_pub.tables[i].clients[j]= NULL;
        }

        //Initialisation mutex et de la variable de condition pour le vote
        pthread_mutex_init(&(mon_pub.tables[i].mutex) ,NULL);
        pthread_cond_init(&(mon_pub.tables[i].cond_vote), NULL);
    }
    log_event( "TABLES", "Initialisation des 10 tables terminee.");
}

