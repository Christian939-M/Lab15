/*
 * Name: Christian Montoya
 * Assignment: CPE-2600 Lab 15 Final Project - Voting Machine
 * Section: 131
 * Description: Candidate loading, voter deduplication, tallying, and file output.
 */

#define _POSIX_C_SOURCE 200809L

#include "vote.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define INITIAL_CAP 8

static void trim_newline(char *s) {
    if (!s) {
        return;
    }
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\n' || s[len - 1] == '\r')) {
        s[--len] = '\0';
    }
}

int election_init(election_t *el) {
    memset(el, 0, sizeof(*el));

    el->candidates = calloc(INITIAL_CAP, sizeof(candidate_t));
    el->voters = calloc(INITIAL_CAP, sizeof(voter_record_t));
    if (!el->candidates || !el->voters) {
        perror("calloc");
        election_free(el);
        return -1;
    }

    el->candidate_cap = INITIAL_CAP;
    el->voter_cap = INITIAL_CAP;
    return 0;
}

void election_free(election_t *el) {
    if (!el) {
        return;
    }
    free(el->candidates);
    free(el->voters);
    el->candidates = NULL;
    el->voters = NULL;
    el->candidate_count = 0;
    el->candidate_cap = 0;
    el->voter_count = 0;
    el->voter_cap = 0;
}

static int add_candidate(election_t *el, const char *name) {
    if (name[0] == '\0') {
        return 0;
    }

    if (el->candidate_count == el->candidate_cap) {
        size_t new_cap = el->candidate_cap * 2;
        candidate_t *grown = realloc(el->candidates, new_cap * sizeof(candidate_t));
        if (!grown) {
            perror("realloc candidates");
            return -1;
        }
        el->candidates = grown;
        el->candidate_cap = new_cap;
    }

    candidate_t *c = &el->candidates[el->candidate_count++];
    snprintf(c->name, sizeof(c->name), "%s", name);
    c->votes = 0;
    return 0;
}

int election_load_candidates(election_t *el, const char *path) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        perror("fopen candidates file");
        return -1;
    }

    char line[MAX_LINE_LEN];
    while (fgets(line, sizeof(line), fp) != NULL) {
        trim_newline(line);
        if (line[0] == '\0' || line[0] == '#') {
            continue;
        }
        if (add_candidate(el, line) < 0) {
            fclose(fp);
            return -1;
        }
    }

    fclose(fp);

    if (el->candidate_count == 0) {
        fprintf(stderr, "Error: no candidates found in '%s'\n", path);
        return -1;
    }

    return 0;
}

bool election_has_voted(const election_t *el, const char *username, pid_t pid) {
    for (size_t i = 0; i < el->voter_count; i++) {
        if (el->voters[i].pid == pid && strcmp(el->voters[i].username, username) == 0) {
            return true;
        }
    }
    return false;
}

int election_record_vote(election_t *el, const char *username, pid_t pid, int choice) {
    if (choice < 1 || (size_t)choice > el->candidate_count) {
        return -1;
    }
    if (election_has_voted(el, username, pid)) {
        return -2;
    }

    if (el->voter_count == el->voter_cap) {
        size_t new_cap = el->voter_cap * 2;
        voter_record_t *grown = realloc(el->voters, new_cap * sizeof(voter_record_t));
        if (!grown) {
            perror("realloc voters");
            return -1;
        }
        el->voters = grown;
        el->voter_cap = new_cap;
    }

    voter_record_t *vr = &el->voters[el->voter_count++];
    snprintf(vr->username, sizeof(vr->username), "%s", username);
    vr->pid = pid;
    vr->choice = choice;

    el->candidates[choice - 1].votes++;
    return 0;
}

static void format_results_stream(const election_t *el, FILE *out) {
    time_t now = time(NULL);
    struct tm tm_now;
    char time_str[64] = "unknown";
    if (now != (time_t)-1 && localtime_r(&now, &tm_now) != NULL) {
        strftime(time_str, sizeof(time_str), "%Y-%m-%d %H:%M:%S", &tm_now);
    }

    fprintf(out, "\n=== Election Results (%s) ===\n", time_str);
    fprintf(out, "Total ballots cast: %zu\n\n", el->voter_count);

    int max_votes = -1;
    for (size_t i = 0; i < el->candidate_count; i++) {
        double pct = 0.0;
        if (el->voter_count > 0) {
            pct = (100.0 * (double)el->candidates[i].votes) / (double)el->voter_count;
        }
        fprintf(out, "  [%zu] %-28s %3d votes (%.1f%%)\n",
                i + 1, el->candidates[i].name, el->candidates[i].votes, pct);
        if (el->candidates[i].votes > max_votes) {
            max_votes = el->candidates[i].votes;
        }
    }

    if (el->voter_count > 0 && max_votes >= 0) {
        fprintf(out, "\nLeading/Winner: ");
        bool first = true;
        for (size_t i = 0; i < el->candidate_count; i++) {
            if (el->candidates[i].votes == max_votes) {
                if (!first) {
                    fprintf(out, ", ");
                }
                fprintf(out, "%s", el->candidates[i].name);
                first = false;
            }
        }
        fprintf(out, " (%d votes)\n", max_votes);
    }

    fprintf(out, "\nAudit Log (username : PID -> candidate #):\n");
    for (size_t i = 0; i < el->voter_count; i++) {
        fprintf(out, "  %s : %ld -> #%d (%s)\n",
                el->voters[i].username,
                (long)el->voters[i].pid,
                el->voters[i].choice,
                el->candidates[el->voters[i].choice - 1].name);
    }
    fprintf(out, "==============================\n");
}

void election_print_summary(const election_t *el) {
    format_results_stream(el, stdout);
    fflush(stdout);
}

int election_write_results(const election_t *el, const char *path) {
    FILE *fp = fopen(path, "w");
    if (!fp) {
        perror("fopen results file");
        return -1;
    }
    format_results_stream(el, fp);
    fclose(fp);
    return 0;
}