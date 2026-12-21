
#ifndef SYNC_H
#define SYNC_H

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <pthread.h>
#include <semaphore.h>
#include <unistd.h>
#include <ctime>

#define MAX_SHIPS 30
#define MAX_TUGS 4
#define MAX_BERTHS 5

struct Ship
{
    std::string id;
    std::string type;

    int arrival;
    int cargo;

    int tug_a;
    int tug_b;

    int berth_number;
    int berth_wait;
    int has_arrived;
    int has_departed;
    int was_turned_away;

    pthread_t thread;
};

struct Storm
{
    int start;
    int end;
};

struct HarborStats
{
    int berths_used;
    int cranes_used;
    int anchorage_used;

    int max_berths;
    int max_cranes;
    int max_anchorage;

    int served;
    int turned_away;
    int stuck;

    double total_berth_wait;
};

extern sem_t gate;
extern sem_t berth_sem;
extern sem_t crane_sem;

extern pthread_mutex_t anchorage_mutex;
extern pthread_mutex_t berth_table_mutex;
extern pthread_mutex_t tug_mutex[MAX_TUGS];
extern pthread_mutex_t waitfor_mutex;
extern pthread_mutex_t log_mutex;
extern pthread_mutex_t stats_mutex;

extern Ship ships[MAX_SHIPS];
extern Storm storms[3];

extern int ship_count;
extern int storm_count;

extern int berth_occupied[MAX_BERTHS];

extern int anchorage_count;
extern int cranes_count;
extern int berths_count;
extern int gate_closed;

extern int tug_holder[MAX_TUGS];
extern int ship_waiting_for[MAX_SHIPS];

extern HarborStats stats;

#endif
