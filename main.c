/*
 * Name: [Your Name]
 * Assignment: CPE-2600 Lab 15 Final Project - Voting Machine
 * Section: [Your Section Number]
 * Description: Voting server & client terminal runner using AF_UNIX sockets,
 *              getopt arguments, signal handling, and vote tallying.
 */

#define _POSIX_C_SOURCE 200809L

#include "vote.h"

#include <errno.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static volatile sig_atomic_t g_running = 1;
static const char *g_sock_cleanup = NULL;

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static void print_usage(const char *prog) {
    fprintf(stderr,
            "Usage:\n"
            "  Server (tally booth): %s [-c candidates_file] [-o results_file] [-s sock_path]\n"
            "  Client (voter):       %s vote [-u username] [-s sock_path]\n"
            "  Options:\n"
            "    -c file   Candidates list file (default: %s)\n"
            "    -o file   Output results file (default: %s)\n"
            "    -s path   Unix domain socket path (default: %s)\n"
            "    -u name   Voter username in 'vote' mode (default: $USER)\n"
            "    -h        Show help\n",
            prog, prog, DEFAULT_CANDIDATES_FILE, DEFAULT_RESULTS_FILE, DEFAULT_SOCKET_PATH);
}

static char *xstrdup(const char *s) {
    if (!s) {
        return NULL;
    }
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (!p) {
        perror("malloc");
        return NULL;
    }
    memcpy(p, s, n);
    return p;
}

static ssize_t send_all(int fd, const void *buf, size_t len) {
    const char *p = buf;
    size_t rem = len;
    while (rem > 0) {
        ssize_t w = write(fd, p, rem);
        if (w < 0) {
            if (errno == EINTR) {
                continue;
            }
            return -1;
        }
        p += (size_t)w;
        rem -= (size_t)w;
    }
    return (ssize_t)len;
}

static void handle_voter_connection(int client_fd, election_t *el) {
    char ballot_prompt[2048];
    size_t pos = 0;

    pos += (size_t)snprintf(ballot_prompt + pos, sizeof(ballot_prompt) - pos,
                            "\n--- Ballot ---\n");
    for (size_t i = 0; i < el->candidate_count && pos < sizeof(ballot_prompt) - 128; i++) {
        pos += (size_t)snprintf(ballot_prompt + pos, sizeof(ballot_prompt) - pos,
                                "  %zu) %s\n", i + 1, el->candidates[i].name);
    }
    snprintf(ballot_prompt + pos, sizeof(ballot_prompt) - pos,
             "Enter choice (1-%zu) or 'q' to cancel: ", el->candidate_count);

    if (send_all(client_fd, ballot_prompt, strlen(ballot_prompt)) < 0) {
        return;
    }

    char line[MAX_LINE_LEN];
    ssize_t n = read(client_fd, line, sizeof(line) - 1);
    if (n <= 0) {
        return;
    }
    line[n] = '\0';

    /* Expected format from client: "VOTE <username> <pid> <choice>" */
    char uname[MAX_NAME_LEN];
    long raw_pid = 0;
    char choice_tok[32];

    if (sscanf(line, "VOTE %63s %ld %31s", uname, &raw_pid, choice_tok) != 3) {
        const char *err = "ERR Invalid ballot submission format.\n";
        send_all(client_fd, err, strlen(err));
        return;
    }

    pid_t vpid = (pid_t)raw_pid;
    if (strcmp(choice_tok, "q") == 0 || strcmp(choice_tok, "Q") == 0) {
        const char *msg = "INFO Ballot cancelled.\n";
        send_all(client_fd, msg, strlen(msg));
        return;
    }

    char *endptr = NULL;
    errno = 0;
    long choice_l = strtol(choice_tok, &endptr, 10);
    if (errno != 0 || endptr == choice_tok || *endptr != '\0') {
        const char *err = "ERR Please enter a valid candidate number.\n";
        send_all(client_fd, err, strlen(err));
        return;
    }

    int res = election_record_vote(el, uname, vpid, (int)choice_l);
    if (res == 0) {
        printf("[Booth] Recorded vote from %s (PID %ld) for #%ld (%s)\n",
               uname, (long)vpid, choice_l, el->candidates[choice_l - 1].name);
        fflush(stdout);

        const char *ok = "OK Vote recorded. Thank you!\n";
        send_all(client_fd, ok, strlen(ok));
    } else if (res == -2) {
        printf("[Booth] Rejected duplicate vote attempt from %s (PID %ld)\n",
               uname, (long)vpid);
        fflush(stdout);

        const char *dup = "ERR Duplicate vote rejected: you have already voted in this session.\n";
        send_all(client_fd, dup, strlen(dup));
    } else {
        const char *bad = "ERR Choice out of range.\n";
        send_all(client_fd, bad, strlen(bad));
    }
}

static int run_server(const app_config_t *cfg) {
    election_t el;
    if (election_init(&el) < 0) {
        return EXIT_FAILURE;
    }

    if (election_load_candidates(&el, cfg->candidates_file) < 0) {
        election_free(&el);
        return EXIT_FAILURE;
    }

    unlink(cfg->socket_path);
    int srv_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (srv_fd < 0) {
        perror("socket");
        election_free(&el);
        return EXIT_FAILURE;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(cfg->socket_path) >= sizeof(addr.sun_path)) {
        fprintf(stderr, "Error: socket path too long\n");
        close(srv_fd);
        election_free(&el);
        return EXIT_FAILURE;
    }
    strncpy(addr.sun_path, cfg->socket_path, sizeof(addr.sun_path) - 1);

    if (bind(srv_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind");
        close(srv_fd);
        election_free(&el);
        return EXIT_FAILURE;
    }

    if (listen(srv_fd, 16) < 0) {
        perror("listen");
        close(srv_fd);
        unlink(cfg->socket_path);
        election_free(&el);
        return EXIT_FAILURE;
    }

    g_sock_cleanup = cfg->socket_path;
    printf("Voting booth active on %s (%zu candidates loaded).\n",
           cfg->socket_path, el.candidate_count);
    printf("Press Ctrl+C to close polls, tally votes, and write '%s'.\n",
           cfg->results_file);
    fflush(stdout);

    while (g_running) {
        int client_fd = accept(srv_fd, NULL, NULL);
        if (client_fd < 0) {
            if (errno == EINTR) {
                continue;
            }
            perror("accept");
            break;
        }
        handle_voter_connection(client_fd, &el);
        close(client_fd);
    }

    printf("\nPolls closed.\n");
    election_print_summary(&el);
    if (election_write_results(&el, cfg->results_file) == 0) {
        printf("Saved final results to '%s'.\n", cfg->results_file);
    }

    close(srv_fd);
    unlink(cfg->socket_path);
    election_free(&el);
    return EXIT_SUCCESS;
}

static int run_voter_client(const char *username, const char *socket_path) {
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        perror("socket");
        return EXIT_FAILURE;
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    if (strlen(socket_path) >= sizeof(addr.sun_path)) {
        fprintf(stderr, "Error: socket path too long\n");
        close(fd);
        return EXIT_FAILURE;
    }
    strncpy(addr.sun_path, socket_path, sizeof(addr.sun_path) - 1);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("connect to voting booth");
        close(fd);
        return EXIT_FAILURE;
    }

    char buf[2048];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        fputs(buf, stdout);
        fflush(stdout);
    }

    char choice[64];
    if (fgets(choice, sizeof(choice), stdin) == NULL) {
        close(fd);
        return EXIT_FAILURE;
    }
    choice[strcspn(choice, "\r\n")] = '\0';

    char payload[MAX_LINE_LEN];
    snprintf(payload, sizeof(payload), "VOTE %s %ld %s\n",
             username, (long)getpid(), choice);

    if (send_all(fd, payload, strlen(payload)) < 0) {
        perror("write");
        close(fd);
        return EXIT_FAILURE;
    }

    n = read(fd, buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        fputs(buf, stdout);
        fflush(stdout);
    }

    close(fd);
    return EXIT_SUCCESS;
}

int main(int argc, char *argv[]) {
    app_config_t cfg = {
        .candidates_file = xstrdup(DEFAULT_CANDIDATES_FILE),
        .results_file = xstrdup(DEFAULT_RESULTS_FILE),
        .socket_path = xstrdup(DEFAULT_SOCKET_PATH)
    };

    const char *env_user = getenv("USER");
    char *username = xstrdup((env_user && env_user[0] != '\0') ? env_user : "voter");

    if (!cfg.candidates_file || !cfg.results_file || !cfg.socket_path || !username) {
        free(cfg.candidates_file);
        free(cfg.results_file);
        free(cfg.socket_path);
        free(username);
        return EXIT_FAILURE;
    }

    int opt;
    while ((opt = getopt(argc, argv, "c:o:s:u:h")) != -1) {
        switch (opt) {
            case 'c':
                free(cfg.candidates_file);
                cfg.candidates_file = xstrdup(optarg);
                break;
            case 'o':
                free(cfg.results_file);
                cfg.results_file = xstrdup(optarg);
                break;
            case 's':
                free(cfg.socket_path);
                cfg.socket_path = xstrdup(optarg);
                break;
            case 'u':
                free(username);
                username = xstrdup(optarg);
                break;
            case 'h':
                print_usage(argv[0]);
                free(cfg.candidates_file);
                free(cfg.results_file);
                free(cfg.socket_path);
                free(username);
                return EXIT_SUCCESS;
            default:
                print_usage(argv[0]);
                free(cfg.candidates_file);
                free(cfg.results_file);
                free(cfg.socket_path);
                free(username);
                return EXIT_FAILURE;
        }
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);

    int rc;
    if (optind < argc && strcmp(argv[optind], "vote") == 0) {
        rc = run_voter_client(username, cfg.socket_path);
    } else {
        rc = run_server(&cfg);
    }

    if (g_sock_cleanup != NULL) {
        unlink(g_sock_cleanup);
    }

    free(cfg.candidates_file);
    free(cfg.results_file);
    free(cfg.socket_path);
    free(username);
    return rc;
}