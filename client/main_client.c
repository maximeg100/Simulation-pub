/*
 * main_client.c
 * Client console de la simulation du pub.
 *
 * Le client utilise le protocole texte defini dans common/protocol.h.
 * Chaque commande et chaque reponse occupe une ligne terminee par '\n'.
 * Le thread principal lit le clavier et envoie les commandes ; le thread
 * secondaire recoit les lignes du serveur et les affiche.
 */
 
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <pthread.h>
#include <stdatomic.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

#include "protocol.h"

#define TAILLE_PSEUDO 32
#define TAILLE_LIGNE BUFFER_SIZE
#define ADRESSE_PAR_DEFAUT "127.0.0.1"

static atomic_int serveur_deconnecte = 0;

/* Supprime les espaces au debut et a la fin d'une chaine. */
static void nettoyer_saisie(char *texte)
{
    size_t debut = 0;
    size_t fin = strlen(texte);

    while (debut < fin && (texte[debut] == ' ' || texte[debut] == '\t'))
        debut++;

    while (fin > debut && (texte[fin - 1] == ' ' || texte[fin - 1] == '\t' ||
                           texte[fin - 1] == '\r' || texte[fin - 1] == '\n'))
        fin--;

    if (debut > 0)
        memmove(texte, texte + debut, fin - debut);

    texte[fin - debut] = '\0';
}

/* Lit une ligne complete. Retourne 1 si elle est valide, 0 en fin de saisie. */
static int lire_ligne(const char *invite, char *buffer, size_t taille)
{
    int caractere;
    size_t longueur;

    printf("%s", invite);
    fflush(stdout);

    if (fgets(buffer, (int)taille, stdin) == NULL)
        return 0;

    longueur = strlen(buffer);
    if (longueur > 0 && buffer[longueur - 1] != '\n' && !feof(stdin))
    {
        /* La saisie depasse le tampon : on vide le reste de la ligne. */
        while ((caractere = getchar()) != '\n' && caractere != EOF)
            ;
        fprintf(stderr, "Saisie trop longue (maximum %zu caracteres).\n", taille - 2);
        buffer[0] = '\0';
        return 1;
    }

    nettoyer_saisie(buffer);
    return 1;
}

/* Envoie tous les octets, meme si send() ne les transmet pas en une fois. */
static int envoyer_message(int socket_client, const char *message)
{
    size_t taille = strlen(message);
    size_t total_envoye = 0;

    while (total_envoye < taille)
    {
        ssize_t resultat = send(socket_client, message + total_envoye,
                                taille - total_envoye, 0);

        if (resultat < 0)
        {
            if (errno == EINTR)
                continue;
            perror("Erreur pendant send");
            return -1;
        }

        if (resultat == 0)
        {
            fprintf(stderr, "La connexion a ete interrompue pendant l'envoi.\n");
            return -1;
        }

        total_envoye += (size_t)resultat;
    }

    return 0;
}

/* Ajoute le separateur de ligne utilise par le protocole texte. */
static int envoyer_commande(int socket_client, const char *commande)
{
    char message[TAILLE_LIGNE + 2];
    int longueur = snprintf(message, sizeof(message), "%s\n", commande);

    if (longueur < 0 || (size_t)longueur >= sizeof(message))
    {
        fprintf(stderr, "Commande trop longue.\n");
        return -1;
    }

    return envoyer_message(socket_client, message);
}

/* Affiche les commandes definies dans common/protocol.h. */
static void afficher_aide(void)
{
    printf("\nCommandes disponibles :\n");
    printf("  GET_TABLES          Afficher les tables\n");
    printf("  JOIN|<id_table>     Rejoindre une table\n");
    printf("  LEAVE_TABLE         Quitter sa table\n");
    printf("  VOTE|YES ou VOTE|NO Repondre a une demande de vote\n");
    printf("  CHAT|<message>      Envoyer un message aux personnes de sa table\n");
    printf("  GET_MENU            Afficher la carte des boissons\n");
    printf("  CALL_WAITER         Appeler un serveur\n");
    printf("  READY|<id_boisson>  Indiquer que l'on est pret a commander\n");
    printf("  HELP                Afficher cette aide\n");
    printf("  QUIT                Quitter le pub\n\n");
}

/*
 * Thread de reception.
 * TCP est un flux : une reception peut contenir un morceau de ligne,
 * une ligne complete ou plusieurs lignes. On reconstruit donc les lignes.
 */
static void *recevoir_messages(void *argument)
{
    int socket_client = *(int *)argument;
    char fragment[TAILLE_LIGNE];
    char ligne[TAILLE_LIGNE];
    size_t position = 0;
    int ligne_trop_longue = 0;

    while (!atomic_load(&serveur_deconnecte))
    {
        ssize_t recus = recv(socket_client, fragment, sizeof(fragment), 0);

        if (recus > 0)
        {
            for (ssize_t i = 0; i < recus; i++)
            {
                if (fragment[i] == '\n')
                {
                    if (ligne_trop_longue)
                    {
                        printf("\n[Serveur] Une ligne trop longue a ete ignoree.\n");
                    }
                    else
                    {
                        if (position > 0 && ligne[position - 1] == '\r')
                            position--;
                        ligne[position] = '\0';
                        printf("\n[Serveur] %s\n", ligne);
                    }
                    fflush(stdout);
                    position = 0;
                    ligne_trop_longue = 0;
                }
                else if (!ligne_trop_longue)
                {
                    if (position < sizeof(ligne) - 1)
                        ligne[position++] = fragment[i];
                    else
                    {
                        ligne_trop_longue = 1;
                        position = 0;
                    }
                }
            }
        }
        else if (recus == 0)
        {
            if (position > 0 && !ligne_trop_longue)
            {
                ligne[position] = '\0';
                printf("\n[Serveur] %s\n", ligne);
            }
            printf("\nLe serveur a ferme la connexion.\n");
            atomic_store(&serveur_deconnecte, 1);
            break;
        }
        else
        {
            if (errno == EINTR)
                continue;
            if (!atomic_load(&serveur_deconnecte))
                perror("Erreur pendant recv");
            atomic_store(&serveur_deconnecte, 1);
            break;
        }
    }

    return NULL;
}

/* Retourne le numero du port si l'argument est valide. */
static int convertir_port(const char *texte, unsigned short *port)
{
    char *fin;
    long valeur;

    errno = 0;
    valeur = strtol(texte, &fin, 10);
    if (errno != 0 || *texte == '\0' || *fin != '\0' || valeur < 1 || valeur > 65535)
        return -1;

    *port = (unsigned short)valeur;
    return 0;
}

int main(int argc, char *argv[])
{
    int socket_client;
    int resultat_thread;
    int quitter = 0;
    int erreur_envoi = 0;
    unsigned short port = DEFAULT_PORT;
    const char *adresse_ip = ADRESSE_PAR_DEFAUT;
    struct sockaddr_in adresse_serveur;
    pthread_t thread_reception;
    char pseudo[TAILLE_PSEUDO];
    char commande[TAILLE_LIGNE];
    char message_pseudo[TAILLE_PSEUDO + sizeof(CMD_PSEUDO) + 2];

    if (argc > 3)
    {
        fprintf(stderr, "Utilisation : %s [adresse_IP] [port]\n", argv[0]);
        fprintf(stderr, "Exemple : %s 127.0.0.1 %d\n", argv[0], DEFAULT_PORT);
        return EXIT_FAILURE;
    }

    if (argc >= 2)
        adresse_ip = argv[1];

    if (argc == 3 && convertir_port(argv[2], &port) != 0)
    {
        fprintf(stderr, "Port invalide : %s\n", argv[2]);
        return EXIT_FAILURE;
    }

    /* Evite l'arret brutal du processus si le serveur ferme la socket. */
    signal(SIGPIPE, SIG_IGN);

    socket_client = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_client < 0)
    {
        perror("Erreur lors de la creation de la socket");
        return EXIT_FAILURE;
    }

    memset(&adresse_serveur, 0, sizeof(adresse_serveur));
    adresse_serveur.sin_family = AF_INET;
    adresse_serveur.sin_port = htons(port);

    if (inet_pton(AF_INET, adresse_ip, &adresse_serveur.sin_addr) != 1)
    {
        fprintf(stderr, "Adresse IPv4 invalide : %s\n", adresse_ip);
        close(socket_client);
        return EXIT_FAILURE;
    }

    printf("Connexion au serveur %s:%u...\n", adresse_ip, (unsigned int)port);
    if (connect(socket_client, (struct sockaddr *)&adresse_serveur,
                sizeof(adresse_serveur)) < 0)
    {
        perror("Erreur lors de la connexion");
        close(socket_client);
        return EXIT_FAILURE;
    }
    printf("Connexion reussie !\n");

    if (!lire_ligne("Choisissez votre pseudo : ", pseudo, sizeof(pseudo)))
    {
        close(socket_client);
        return EXIT_FAILURE;
    }

    if (pseudo[0] == '\0')
    {
        fprintf(stderr, "Le pseudo ne peut pas etre vide.\n");
        close(socket_client);
        return EXIT_FAILURE;
    }

    if (strchr(pseudo, '|') != NULL)
    {
        fprintf(stderr, "Le pseudo ne peut pas contenir le caractere '|'.\n");
        close(socket_client);
        return EXIT_FAILURE;
    }

    if (snprintf(message_pseudo, sizeof(message_pseudo), "%s|%s", CMD_PSEUDO, pseudo)
        >= (int)sizeof(message_pseudo) || envoyer_commande(socket_client, message_pseudo) < 0)
    {
        close(socket_client);
        return EXIT_FAILURE;
    }

    resultat_thread = pthread_create(&thread_reception, NULL,
                                     recevoir_messages, &socket_client);
    if (resultat_thread != 0)
    {
        fprintf(stderr, "Erreur pthread_create : %s\n", strerror(resultat_thread));
        shutdown(socket_client, SHUT_RDWR);
        close(socket_client);
        return EXIT_FAILURE;
    }

    afficher_aide();

    while (!quitter && !atomic_load(&serveur_deconnecte))
    {
        if (!lire_ligne("> ", commande, sizeof(commande)))
            break;

        if (commande[0] == '\0')
            continue;

        if (strcmp(commande, "HELP") == 0)
        {
            afficher_aide();
            continue;
        }

        if (envoyer_commande(socket_client, commande) < 0)
        {
            erreur_envoi = 1;
            break;
        }

        if (strcmp(commande, CMD_QUIT) == 0)
            quitter = 1;
    }

    /*
     * Fermeture propre : on cesse d'envoyer, mais on laisse le thread de
     * reception lire l'eventuelle derniere reponse du serveur (notamment
     * apres QUIT). En cas d'erreur d'envoi, on force la fermeture.
     */
    if (erreur_envoi || atomic_load(&serveur_deconnecte))
    {
        shutdown(socket_client, SHUT_RDWR);
        atomic_store(&serveur_deconnecte, 1);
    }
    else
    {
        shutdown(socket_client, SHUT_WR);
    }

    pthread_join(thread_reception, NULL);
    close(socket_client);

    printf("Client arrete.\n");
    return EXIT_SUCCESS;
}
