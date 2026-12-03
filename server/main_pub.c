 #include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include "pub.h"
#include "../common/protocol.h"
#include "../common/logger.h"

// Variable globale partagée déclarée en extern dans pub.h
Pub mon_pub;

static int server_fd = -1;

// Gestion propre de l'arrêt avec Ctrl+C
static void handle_sigint(int sig) {
    (void)sig;
    mon_pub.pub_ouvert = false;
    if (server_fd != -1) {
        close(server_fd);
        server_fd = -1;
    }
}

// Initialisation de la carte, des stocks, des serveurs et des mutex/cond globaux
static void init_pub(void) {
    mon_pub.pub_ouvert = true;
    mon_pub.nb_commandes_attente = 0;

    pthread_mutex_init(&mon_pub.mutex_stock, NULL);
    pthread_mutex_init(&mon_pub.mutex_file_barman, NULL);
    pthread_cond_init(&mon_pub.cond_nouvelle_commande, NULL);
    pthread_mutex_init(&mon_pub.mutex_appel_serveur, NULL);
    pthread_cond_init(&mon_pub.cond_appel_serveur, NULL);

    // Initialisation de la carte des boissons (NB_PRODUITS = 5)
    Produit produits_init[NB_PRODUITS] = {
        {0, "Biere",       "Pression blonde",        2, 20},
        {1, "Mojito",      "Rhum, menthe, citron",   4, 15},
        {2, "Cola",        "Soda frais + glacons",   1, 30},
        {3, "Cocktail",    "Mix maison du barman",   5, 10},
        {4, "Eau",         "Eau plate ou gazeuse",   1, 50}
    };
    for (int i = 0; i < NB_PRODUITS; i++) {
        mon_pub.carte[i] = produits_init[i];
    }

    // Initialisation des structures Serveur
    for (int i = 0; i < NB_SERVEURS; i++) {
        mon_pub.serveurs[i].id = i;
        mon_pub.serveurs[i].etat = SERVEUR_DISPONIBLE;
        mon_pub.serveurs[i].commande_en_cours = NULL;
        pthread_mutex_init(&mon_pub.serveurs[i].mutex_notif, NULL);
        pthread_cond_init(&mon_pub.serveurs[i].cond_commande_prete, NULL);
    }

    // Initialisation des tables (codée par le Rôle 2 dans tables.c)
    init_tables();
}

static void destroy_pub(void) {
    pthread_mutex_destroy(&mon_pub.mutex_stock);
    pthread_mutex_destroy(&mon_pub.mutex_file_barman);
    pthread_cond_destroy(&mon_pub.cond_nouvelle_commande);
    pthread_mutex_destroy(&mon_pub.mutex_appel_serveur);
    pthread_cond_destroy(&mon_pub.cond_appel_serveur);

    for (int i = 0; i < NB_SERVEURS; i++) {
        pthread_mutex_destroy(&mon_pub.serveurs[i].mutex_notif);
        pthread_cond_destroy(&mon_pub.serveurs[i].cond_commande_prete);
    }
}

int main(int argc, char *argv[]) {
    int port = DEFAULT_PORT;
    if (argc >= 2) {
        port = atoi(argv[1]);
    }

    // Évite qu'un send() vers un client déconnecté ne tue le serveur
    signal(SIGPIPE, SIG_IGN);
    signal(SIGINT, handle_sigint);

    logger_init("logs/pub.log");
    log_event("MAIN", "Demarrage du serveur Pub...");

    init_pub();

    // 1. Création de la socket TCP (IPv4)
    server_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (server_fd < 0) {
        perror("socket");
        logger_close();
        return EXIT_FAILURE;
    }

    // Permet de relancer le serveur rapidement sur le même port
    int opt = 1;
    setsockopt(server_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    // 2. Configuration de l'adresse d'écoute (struct sockaddr_in)
    struct sockaddr_in server_addr;
    memset(&server_addr, 0, sizeof(server_addr));
    server_addr.sin_family = AF_INET;
    server_addr.sin_addr.s_addr = htonl(INADDR_ANY);
    server_addr.sin_port = htons((uint16_t)port);

    if (bind(server_fd, (struct sockaddr *)&server_addr, sizeof(server_addr)) < 0) {
        perror("bind");
        close(server_fd);
        logger_close();
        return EXIT_FAILURE;
    }

    if (listen(server_fd, 16) < 0) {
        perror("listen");
        close(server_fd);
        logger_close();
        return EXIT_FAILURE;
    }

    char log_msg[128];
    snprintf(log_msg, sizeof(log_msg), "Serveur en ecoute sur le port %d", port);
    log_event("MAIN", log_msg);

    // 3. Lancement des threads permanents (Rôle 3 : barman + 3 serveurs)
    pthread_t barman_thread;
    if (pthread_create(&barman_thread, NULL, thread_barman, NULL) != 0) {
        perror("pthread_create barman");
        close(server_fd);
        logger_close();
        return EXIT_FAILURE;
    }
    pthread_detach(barman_thread);

    for (int i = 0; i < NB_SERVEURS; i++) {
        if (pthread_create(&mon_pub.serveurs[i].thread, NULL, thread_serveur, &mon_pub.serveurs[i]) != 0) {
            perror("pthread_create serveur");
            close(server_fd);
            logger_close();
            return EXIT_FAILURE;
        }
        pthread_detach(mon_pub.serveurs[i].thread);
    }

    // 4. Boucle d'accueil des clients
    int next_client_id = 1;
    while (mon_pub.pub_ouvert) {
        struct sockaddr_in client_addr;
        socklen_t client_len = sizeof(client_addr);

        int client_fd = accept(server_fd, (struct sockaddr *)&client_addr, &client_len);
        if (client_fd < 0) {
            if (!mon_pub.pub_ouvert) {
                break; // Arrêt demandé via SIGINT
            }
            perror("accept");
            continue;
        }

        // Conversion de l'adresse IPv4 du client en chaîne (cours : inet_ntop)
        char client_ip[INET_ADDRSTRLEN];
        inet_ntop(AF_INET, &client_addr.sin_addr, client_ip, INET_ADDRSTRLEN);

        // Allocation de la structure ClientConnecte (libérée par thread_client_handler)
        ClientConnecte *client = malloc(sizeof(ClientConnecte));
        if (client == NULL) {
            perror("malloc");
            close(client_fd);
            continue;
        }

        client->id_client = next_client_id++;
        client->socket_fd = client_fd;
        snprintf(client->pseudo, sizeof(client->pseudo), "Client_%d", client->id_client);
        client->id_table = -1;
        client->boisson_choisie = -1;
        client->nb_consommations = 0;
        client->actif = true;

        snprintf(log_msg, sizeof(log_msg), "Nouvelle connexion #%d depuis %s:%d",
                 client->id_client, client_ip, ntohs(client_addr.sin_port));
        log_event("MAIN", log_msg);

        if (pthread_create(&client->thread, NULL, thread_client_handler, client) != 0) {
            perror("pthread_create client");
            close(client_fd);
            free(client);
            continue;
        }
        pthread_detach(client->thread);
    }

    log_event("MAIN", "Fermeture du serveur Pub.");
    if (server_fd != -1) {
        close(server_fd);
    }

    // Réveil du barman et des serveurs endormis avant la destruction des mutex
    pthread_mutex_lock(&mon_pub.mutex_file_barman);
    pthread_cond_broadcast(&mon_pub.cond_nouvelle_commande);
    pthread_mutex_unlock(&mon_pub.mutex_file_barman);

    pthread_mutex_lock(&mon_pub.mutex_appel_serveur);
    pthread_cond_broadcast(&mon_pub.cond_appel_serveur);
    pthread_mutex_unlock(&mon_pub.mutex_appel_serveur);

    destroy_pub();
    logger_close();
    return EXIT_SUCCESS;
}