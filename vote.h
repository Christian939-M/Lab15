/*
 * Name: Christian Montoya
 * Assignment: CPE-2600 Lab 15 Final Project - Voting Machine
 * Section: 131
 */

#ifndef VOTE_H
#define VOTE_H

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

#define DEFAULT_CANDIDATES_FILE "candidates.txt"
#define DEFAULT_RESULTS_FILE    "results.txt"
#define DEFAULT_SOCKET_PATH     "/tmp/cpe2600_vote.sock"

#define MAX_NAME_LEN 64
#define MAX_LINE_LEN 256

typedef struct {
    char name[MAX_NAME_LEN];
    int votes;
} candidate_t;

typedef struct {
    char username[MAX_NAME_LEN];
    pid_t pid;
    int choice; /* 1-based candidate index */
} voter_record_t;

typedef struct {
    candidate_t *candidates;
    size_t candidate_count;
    size_t candidate_cap;

    voter_record_t *voters;
    size_t voter_count;
    size_t voter_cap;
} election_t;

typedef struct {
    char *candidates_file;
    char *results_file;
    char *socket_path;
} app_config_t;

/* Election state management */
int election_init(election_t *el);
void election_free(election_t *el);
int election_load_candidates(election_t *el, const char *path);
bool election_has_voted(const election_t *el, const char *username, pid_t pid);
int election_record_vote(election_t *el, const char *username, pid_t pid, int choice);
void election_print_summary(const election_t *el);
int election_write_results(const election_t *el, const char *path);

#endif