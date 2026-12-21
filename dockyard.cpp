
#include "sync.h"
#include <cerrno>
#include <iomanip>

using namespace std;

sem_t gate;
sem_t berth_sem;
sem_t crane_sem;

pthread_mutex_t anchorage_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t berth_table_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t waitfor_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t log_mutex = PTHREAD_MUTEX_INITIALIZER;
pthread_mutex_t stats_mutex = PTHREAD_MUTEX_INITIALIZER;

pthread_mutex_t tug_mutex[MAX_TUGS];

Ship ships[MAX_SHIPS];
Storm storms[3];

int ship_count = 0;
int storm_count = 0;

int berth_occupied[MAX_BERTHS] = {0};

int anchorage_count = 0;
int cranes_count = 0;
int berths_count = 0;
int gate_closed = 0;
int berth_capacity = 0;
int crane_capacity = 0;
int anchorage_capacity = 0;
int background_stop = 0;
int storm_active_at_start = 0;
bool unsafe_mode = false;
string run_mode = "safe";
int tick_ms = 100;

timespec program_start;
long long event_sequence = 0;

int tug_holder[MAX_TUGS];
int ship_waiting_for[MAX_SHIPS];

HarborStats stats = {};

void initialize_resources(int berth_limit, int crane_limit)
{
    berth_capacity = berth_limit;
    crane_capacity = crane_limit;

    sem_init(&gate, 0, 1);
    sem_init(&berth_sem, 0, berth_limit);
    sem_init(&crane_sem, 0, crane_limit);

    for (int i = 0; i < MAX_TUGS; i++)
    {
        pthread_mutex_init(&tug_mutex[i], NULL);
        tug_holder[i] = -1;
    }

    for (int i = 0; i < MAX_SHIPS; i++)
    {
        ship_waiting_for[i] = -1;
    }

    stats.berths_used = 0;
    stats.cranes_used = 0;
    stats.anchorage_used = 0;

    stats.max_berths = 0;
    stats.max_cranes = 0;
    stats.max_anchorage = 0;

    stats.served = 0;
    stats.turned_away = 0;
    stats.stuck = 0;

    stats.total_berth_wait = 0;
}


bool read_number(const char *text, int &number)
{
    stringstream ss(text);
    char extra;

    if (!(ss >> number))
    {
        return false;
    }

    if (ss >> extra)
    {
        return false;
    }

    return true;
}

bool valid_ship_id(const string &id)
{
    if (id.length() < 2 || id[0] != 'S')
    {
        return false;
    }

    for (int i = 1; i < (int)id.length(); i++)
    {
        if (id[i] < '0' || id[i] > '9')
        {
            return false;
        }
    }

    int number;
    return read_number(id.substr(1).c_str(), number) && number > 0;
}

bool parse_input(ifstream &input)
{
    string line;
    int line_number = 0;

    while (getline(input, line))
    {
        line_number++;

        stringstream row(line);
        string first;

        if (!(row >> first) || first[0] == '#')
        {
            continue;
        }

        if (first == "STORM")
        {
            string start_text;
            string end_text;
            string extra;
            int start;
            int end;

            if (!(row >> start_text >> end_text) || row >> extra ||
                !read_number(start_text.c_str(), start) ||
                !read_number(end_text.c_str(), end) || start >= end ||
                storm_count >= 3)
            {
                cerr << "ERROR: Invalid input at line " << line_number << endl;
                return false;
            }

            for (int i = 0; i < storm_count; i++)
            {
                if (start < storms[i].end && storms[i].start < end)
                {
                    cerr << "ERROR: Invalid input at line " << line_number << endl;
                    return false;
                }
            }

            storms[storm_count].start = start;
            storms[storm_count].end = end;
            storm_count++;
        }
        else
        {
            string type;
            string arrival_text;
            string cargo_text;
            string tug_a_text;
            string tug_b_text;
            string extra;
            int arrival;
            int cargo;
            int tug_a;
            int tug_b;

            if (!(row >> type >> arrival_text >> cargo_text >> tug_a_text >> tug_b_text) || row >> extra ||
                !valid_ship_id(first) ||
                (type != "CARGO" && type != "TANKER" && type != "PASSENGER" && type != "EMERGENCY") ||
                !read_number(arrival_text.c_str(), arrival) || arrival < 0 || arrival > 100 ||
                !read_number(cargo_text.c_str(), cargo) || cargo < 1 || cargo > 10 ||
                !read_number(tug_a_text.c_str(), tug_a) || tug_a < 1 || tug_a > 4 ||
                !read_number(tug_b_text.c_str(), tug_b) || tug_b < 1 || tug_b > 4 ||
                tug_a == tug_b || ship_count >= MAX_SHIPS)
            {
                cerr << "ERROR: Invalid input at line " << line_number << endl;
                return false;
            }

            for (int i = 0; i < ship_count; i++)
            {
                if (ships[i].id == first)
                {
                    cerr << "ERROR: Invalid input at line " << line_number << endl;
                    return false;
                }
            }

            ships[ship_count].id = first;
            ships[ship_count].type = type;
            ships[ship_count].arrival = arrival;
            ships[ship_count].cargo = cargo;
            ships[ship_count].tug_a = tug_a;
            ships[ship_count].tug_b = tug_b;
            ships[ship_count].berth_number = -1;
            ships[ship_count].berth_wait = 0;
            ships[ship_count].has_arrived = 0;
            ships[ship_count].has_departed = 0;
            ships[ship_count].was_turned_away = 0;
            ship_count++;
        }
    }

    if (input.bad())
    {
        cerr << "ERROR: Could not read input file" << endl;
        return false;
    }

    for (int i = 0; i < storm_count; i++)
    {
        for (int j = i + 1; j < storm_count; j++)
        {
            if (storms[i].start > storms[j].start)
            {
                Storm swap = storms[i];
                storms[i] = storms[j];
                storms[j] = swap;
            }
        }
    }

    return true;
}

long long current_tick()
{
    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    long long elapsed_ns = (now.tv_sec - program_start.tv_sec) * 1000000000LL;
    elapsed_ns += now.tv_nsec - program_start.tv_nsec;

    return elapsed_ns / (tick_ms * 1000000LL);
}

void add_milliseconds(timespec &time, long long milliseconds)
{
    time.tv_sec += milliseconds / 1000;
    time.tv_nsec += (milliseconds % 1000) * 1000000;

    if (time.tv_nsec >= 1000000000)
    {
        time.tv_sec++;
        time.tv_nsec -= 1000000000;
    }
}

void sleep_until_tick(int target_tick)
{
    timespec target = program_start;
    add_milliseconds(target, (long long)target_tick * tick_ms);

    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    long long remaining_ns = (target.tv_sec - now.tv_sec) * 1000000000LL;
    remaining_ns += target.tv_nsec - now.tv_nsec;

    if (remaining_ns <= 0)
    {
        return;
    }

    timespec remaining;
    remaining.tv_sec = remaining_ns / 1000000000LL;
    remaining.tv_nsec = remaining_ns % 1000000000LL;

    while (nanosleep(&remaining, &remaining) == -1 && errno == EINTR)
    {
    }
}

void sleep_for_ticks(int ticks)
{
    if (ticks <= 0)
    {
        return;
    }

    timespec target;
    clock_gettime(CLOCK_MONOTONIC, &target);
    add_milliseconds(target, (long long)ticks * tick_ms);

    timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    long long remaining_ns = (target.tv_sec - now.tv_sec) * 1000000000LL;
    remaining_ns += target.tv_nsec - now.tv_nsec;

    while (remaining_ns > 0)
    {
        timespec remaining;
        remaining.tv_sec = remaining_ns / 1000000000LL;
        remaining.tv_nsec = remaining_ns % 1000000000LL;

        if (nanosleep(&remaining, &remaining) == 0 || errno != EINTR)
        {
            break;
        }

        clock_gettime(CLOCK_MONOTONIC, &now);
        remaining_ns = (target.tv_sec - now.tv_sec) * 1000000000LL;
        remaining_ns += target.tv_nsec - now.tv_nsec;
    }
}

long long log_event(const string &message)
{
    pthread_mutex_lock(&log_mutex);

    event_sequence++;
    long long tick = current_tick();
    cout << "[seq=" << event_sequence << " t=" << tick << "] "
         << message << endl;
    cout.flush();

    pthread_mutex_unlock(&log_mutex);
    return tick;
}

void update_berth_stats(int change)
{
    pthread_mutex_lock(&stats_mutex);

    berths_count += change;
    stats.berths_used = berths_count;

    if (stats.berths_used > stats.max_berths)
    {
        stats.max_berths = stats.berths_used;
    }

    pthread_mutex_unlock(&stats_mutex);
}

void update_crane_stats(int change)
{
    pthread_mutex_lock(&stats_mutex);

    cranes_count += change;
    stats.cranes_used = cranes_count;

    if (stats.cranes_used > stats.max_cranes)
    {
        stats.max_cranes = stats.cranes_used;
    }

    pthread_mutex_unlock(&stats_mutex);
}

void update_anchorage_stats(int count)
{
    pthread_mutex_lock(&stats_mutex);

    stats.anchorage_used = count;

    if (stats.anchorage_used > stats.max_anchorage)
    {
        stats.max_anchorage = stats.anchorage_used;
    }

    pthread_mutex_unlock(&stats_mutex);
}

void record_served(int wait_ticks)
{
    pthread_mutex_lock(&stats_mutex);
    stats.served++;
    stats.total_berth_wait += wait_ticks;
    pthread_mutex_unlock(&stats_mutex);
}

bool wait_semaphore(sem_t *semaphore)
{
    while (sem_wait(semaphore) == -1)
    {
        if (errno != EINTR)
        {
            return false;
        }
    }

    return true;
}

bool enter_anchorage(Ship *ship)
{
    pthread_mutex_lock(&anchorage_mutex);

    if (anchorage_count >= anchorage_capacity)
    {
        pthread_mutex_lock(&stats_mutex);
        stats.turned_away++;
        ship->was_turned_away = 1;
        pthread_mutex_unlock(&stats_mutex);
        log_event(ship->id + " TURNED-AWAY");
        pthread_mutex_unlock(&anchorage_mutex);
        return false;
    }

    anchorage_count++;
    update_anchorage_stats(anchorage_count);
    log_event(ship->id + " ANCHOR");

    pthread_mutex_unlock(&anchorage_mutex);
    return true;
}

bool take_berth(Ship *ship, long long arrival_tick)
{
    if (!wait_semaphore(&berth_sem))
    {
        return false;
    }

    pthread_mutex_lock(&berth_table_mutex);

    int berth = -1;
    for (int i = 0; i < berth_capacity; i++)
    {
        if (!berth_occupied[i])
            {
                berth_occupied[i] = 1;
                berth = i + 1;
                break;
            }
    }

    pthread_mutex_unlock(&berth_table_mutex);

    if (berth == -1)
    {
        sem_post(&berth_sem);
        return false;
    }

    ship->berth_number = berth;

    pthread_mutex_lock(&anchorage_mutex);
    anchorage_count--;
    update_anchorage_stats(anchorage_count);
    update_berth_stats(1);

    ostringstream details;
    details << ship->id << " BERTH " << berth;
    long long berth_tick = log_event(details.str());
    ship->berth_wait = (int)(berth_tick - arrival_tick);

    pthread_mutex_unlock(&anchorage_mutex);
    return true;
}

void depart_berth(Ship *ship)
{
    log_event(ship->id + " DEPART");

    pthread_mutex_lock(&berth_table_mutex);
    berth_occupied[ship->berth_number - 1] = 0;
    pthread_mutex_unlock(&berth_table_mutex);

    update_berth_stats(-1);
    pthread_mutex_lock(&stats_mutex);
    ship->has_departed = 1;
    pthread_mutex_unlock(&stats_mutex);
    record_served(ship->berth_wait);
    sem_post(&berth_sem);
}

void release_tug(int tug_number, int ship_index)
{
    pthread_mutex_lock(&waitfor_mutex);
    if (tug_holder[tug_number - 1] == ship_index)
    {
        tug_holder[tug_number - 1] = -1;
    }
    pthread_mutex_unlock(&waitfor_mutex);

    pthread_mutex_unlock(&tug_mutex[tug_number - 1]);
}

void use_tugs(Ship *ship, int ship_index, bool unsafe_mode, const string &tow_event)
{
    int first_tug = ship->tug_a;
    int second_tug = ship->tug_b;

    if (!unsafe_mode && first_tug > second_tug)
    {
        int swap = first_tug;
        first_tug = second_tug;
        second_tug = swap;
    }

    pthread_mutex_lock(&tug_mutex[first_tug - 1]);

    pthread_mutex_lock(&waitfor_mutex);
    tug_holder[first_tug - 1] = ship_index;
    pthread_mutex_unlock(&waitfor_mutex);

    sleep_for_ticks(1);

    pthread_mutex_lock(&waitfor_mutex);
    ship_waiting_for[ship_index] = second_tug - 1;

    ostringstream wait_message;
    wait_message << ship->id << " TUG-WAIT Tug-" << second_tug
                 << " (holding Tug-" << first_tug << ")";
    log_event(wait_message.str());
    pthread_mutex_unlock(&waitfor_mutex);

    pthread_mutex_lock(&tug_mutex[second_tug - 1]);

    pthread_mutex_lock(&waitfor_mutex);
    tug_holder[second_tug - 1] = ship_index;
    ship_waiting_for[ship_index] = -1;
    pthread_mutex_unlock(&waitfor_mutex);

    ostringstream tow_message;
    tow_message << ship->id << " " << tow_event << " Tug-" << first_tug
                << " Tug-" << second_tug;
    log_event(tow_message.str());

    sleep_for_ticks(1);

    release_tug(first_tug, ship_index);
    release_tug(second_tug, ship_index);
}

bool unload_cargo(Ship *ship)
{
    if (!wait_semaphore(&crane_sem))
    {
        return false;
    }

    update_crane_stats(1);
    log_event(ship->id + " UNLOAD");
    sleep_for_ticks(ship->cargo);
    log_event(ship->id + " UNLOAD-DONE");
    update_crane_stats(-1);
    sem_post(&crane_sem);

    return true;
}

void *ship_thread(void *argument)
{
    Ship *ship = (Ship *)argument;
    int ship_index = (int)(ship - ships);

    sleep_until_tick(ship->arrival);
    long long arrival_tick = log_event(ship->id + " ARRIVE");
    pthread_mutex_lock(&stats_mutex);
    ship->has_arrived = 1;
    pthread_mutex_unlock(&stats_mutex);

    if (!wait_semaphore(&gate))
    {
        return NULL;
    }

    log_event(ship->id + " GATE-PASS");
    sem_post(&gate);

    if (!enter_anchorage(ship))
    {
        return NULL;
    }

    if (!take_berth(ship, arrival_tick))
    {
        return NULL;
    }

    use_tugs(ship, ship_index, unsafe_mode, "TOW-IN");

    if (!unload_cargo(ship))
    {
        return NULL;
    }

    use_tugs(ship, ship_index, unsafe_mode, "TOW-OUT");
    depart_berth(ship);

    return NULL;
}

int should_stop_background()
{
    pthread_mutex_lock(&stats_mutex);
    int stop = background_stop;
    pthread_mutex_unlock(&stats_mutex);
    return stop;
}

void *storm_thread(void *)
{
    for (int i = 0; i < storm_count; i++)
    {
        sleep_until_tick(storms[i].start);

        if (!(i == 0 && storm_active_at_start))
        {
            if (!wait_semaphore(&gate))
            {
                return NULL;
            }

            pthread_mutex_lock(&stats_mutex);
            gate_closed = 1;
            log_event("HARBOR STORM-ON");
            pthread_mutex_unlock(&stats_mutex);
        }

        sleep_until_tick(storms[i].end);

        pthread_mutex_lock(&stats_mutex);
        log_event("HARBOR STORM-OFF");
        gate_closed = 0;
        sem_post(&gate);
        pthread_mutex_unlock(&stats_mutex);
        storm_active_at_start = 0;
    }

    return NULL;
}

void *monitor_thread(void *)
{
    int tick = 1;

    while (true)
    {
        sleep_until_tick(tick);

        if (should_stop_background())
        {
            return NULL;
        }

        if (tick % 5 != 0)
        {
            tick++;
            continue;
        }

        int berth_use;
        int crane_use;
        int anchor_use;
        int gate_is_closed;

        pthread_mutex_lock(&stats_mutex);
        berth_use = stats.berths_used;
        crane_use = stats.cranes_used;
        anchor_use = stats.anchorage_used;
        gate_is_closed = gate_closed;
        pthread_mutex_unlock(&stats_mutex);

        ostringstream status;
        status << "STATUS berths=" << berth_use << "/" << berth_capacity
               << " cranes=" << crane_use << "/" << crane_capacity
               << " anchorage=" << anchor_use << "/" << anchorage_capacity
               << " gate=" << (gate_is_closed ? "CLOSED" : "OPEN");
        log_event(status.str());

        tick += 5;
    }
}

bool find_deadlock_cycle(string &cycle)
{
    int holders[MAX_TUGS];
    int waiting[MAX_SHIPS];

    pthread_mutex_lock(&waitfor_mutex);
    for (int i = 0; i < MAX_TUGS; i++)
    {
        holders[i] = tug_holder[i];
    }
    for (int i = 0; i < MAX_SHIPS; i++)
    {
        waiting[i] = ship_waiting_for[i];
    }
    pthread_mutex_unlock(&waitfor_mutex);

    for (int start = 0; start < ship_count; start++)
    {
        int seen[MAX_SHIPS];
        int path_ships[MAX_SHIPS];
        int path_tugs[MAX_SHIPS];

        for (int i = 0; i < MAX_SHIPS; i++)
        {
            seen[i] = -1;
        }

        int path_length = 0;
        int current_ship = start;
        int cycle_start = -1;

        while (current_ship >= 0 && current_ship < ship_count && path_length < MAX_SHIPS)
        {
            if (seen[current_ship] != -1)
            {
                cycle_start = seen[current_ship];
                break;
            }

            int tug = waiting[current_ship];
            if (tug < 0 || tug >= MAX_TUGS)
            {
                break;
            }

            int holder = holders[tug];
            if (holder < 0 || holder >= ship_count)
            {
                break;
            }

            seen[current_ship] = path_length;
            path_ships[path_length] = current_ship;
            path_tugs[path_length] = tug;
            path_length++;
            current_ship = holder;
        }

        if (cycle_start != -1)
        {
            ostringstream details;
            details << ships[path_ships[cycle_start]].id;

            for (int i = cycle_start; i < path_length; i++)
            {
                int next_index = (i + 1 < path_length) ? i + 1 : cycle_start;
                int next_ship = path_ships[next_index];
                details << " -> Tug-" << path_tugs[i] + 1 << " (held by "
                        << ships[next_ship].id << ") -> " << ships[next_ship].id;
            }

            cycle = details.str();
            return true;
        }
    }

    return false;
}

void print_summary(bool deadlock, long long deadlock_tick)
{
    pthread_mutex_lock(&stats_mutex);

    if (deadlock)
    {
        int stuck = 0;
        for (int i = 0; i < ship_count; i++)
        {
            if (ships[i].has_arrived && !ships[i].has_departed && !ships[i].was_turned_away)
            {
                stuck++;
            }
        }
        stats.stuck = stuck;
    }

    int served = stats.served;
    int turned_away = stats.turned_away;
    int stuck = stats.stuck;
    int max_berths = stats.max_berths;
    int max_cranes = stats.max_cranes;
    int max_anchorage = stats.max_anchorage;
    double total_wait = stats.total_berth_wait;

    pthread_mutex_lock(&log_mutex);
    pthread_mutex_unlock(&stats_mutex);

    double average_wait = served == 0 ? 0.0 : total_wait / served;

    cout << "=== SUMMARY ===" << endl;
    cout << "Mode: " << run_mode << endl;
    cout << "Ships: " << ship_count << " (Served: " << served
         << ", Turned away: " << turned_away << ", Stuck: " << stuck << ")" << endl;
    cout << "Max berths in use: " << max_berths << "/" << berth_capacity << endl;
    cout << "Max cranes in use: " << max_cranes << "/" << crane_capacity << endl;
    cout << "Max anchorage: " << max_anchorage << "/" << anchorage_capacity << endl;
    cout << "Avg berth wait: " << fixed << setprecision(2) << average_wait << " ticks" << endl;
    if (deadlock)
    {
        cout << "Deadlock: detected at t=" << deadlock_tick << endl;
    }
    else
    {
        cout << "Deadlock: none" << endl;
    }
    cout.flush();

    if (deadlock)
    {
        exit(2);
    }

    pthread_mutex_unlock(&log_mutex);
}

void *watchdog_thread(void *)
{
    int tick = 1;

    while (true)
    {
        sleep_until_tick(tick);

        if (should_stop_background())
        {
            return NULL;
        }

        string cycle;
        if (find_deadlock_cycle(cycle))
        {
            long long detection_tick = log_event("WATCHDOG DEADLOCK " + cycle);
            print_summary(true, detection_tick);
        }

        tick++;
    }
}

int main(int argc, char *argv[])
{
    if (clock_gettime(CLOCK_MONOTONIC, &program_start) != 0)
    {
        cerr << "ERROR: Could not start clock" << endl;
        return 1;
    }

    if (argc != 6)
    {
        cerr << "ERROR: Invalid number of arguments" << endl;
        return 1;
    }

    string mode = argv[2];
    run_mode = mode;
    unsafe_mode = (mode == "unsafe");

    if (mode != "safe" && mode != "unsafe")
    {
        cerr << "ERROR: Mode must be safe or unsafe" << endl;
        return 1;
    }

    int berth_limit;
    int crane_limit;
    int anchorage_limit;

    if (!read_number(argv[3], berth_limit) ||
        !read_number(argv[4], crane_limit) ||
        !read_number(argv[5], anchorage_limit))
    {
        cerr << "ERROR: Invalid numeric argument" << endl;
        return 1;
    }

    if (berth_limit < 1 || berth_limit > 5 ||
        crane_limit < 1 || crane_limit > 5 ||
        anchorage_limit < 1 || anchorage_limit > 10)
    {
        cerr << "ERROR: Resource limit out of range" << endl;
        return 1;
    }

    char *tick_value = getenv("TICK_MS");

    if (tick_value != NULL)
    {
        if (!read_number(tick_value, tick_ms) ||
            tick_ms < 20 || tick_ms > 500)
        {
            cerr << "ERROR: Invalid TICK_MS" << endl;
            return 1;
        }
    }

    ifstream input(argv[1]);

    if (!input)
    {
        cerr << "ERROR: Cannot open ships log file" << endl;
        return 1;
    }

    if (!parse_input(input))
    {
        return 1;
    }

    anchorage_capacity = anchorage_limit;

    initialize_resources(berth_limit, crane_limit);

    if (storm_count > 0 && storms[0].start == 0)
    {
        if (!wait_semaphore(&gate))
        {
            cerr << "ERROR: Could not close harbor gate" << endl;
            return 1;
        }

        pthread_mutex_lock(&stats_mutex);
        gate_closed = 1;
        log_event("HARBOR STORM-ON");
        pthread_mutex_unlock(&stats_mutex);
        storm_active_at_start = 1;
    }

    pthread_t storm_controller;
    pthread_t monitor;
    pthread_t watchdog;

    if (pthread_create(&storm_controller, NULL, storm_thread, NULL) != 0 ||
        pthread_create(&monitor, NULL, monitor_thread, NULL) != 0 ||
        pthread_create(&watchdog, NULL, watchdog_thread, NULL) != 0)
    {
        cerr << "ERROR: Could not create background thread" << endl;
        exit(1);
    }

    for (int i = 0; i < ship_count; i++)
    {
        if (pthread_create(&ships[i].thread, NULL, ship_thread, &ships[i]) != 0)
        {
            cerr << "ERROR: Could not create ship thread" << endl;
            exit(1);
        }
    }

    for (int i = 0; i < ship_count; i++)
    {
        pthread_join(ships[i].thread, NULL);
    }

    pthread_join(storm_controller, NULL);

    pthread_mutex_lock(&stats_mutex);
    background_stop = 1;
    pthread_mutex_unlock(&stats_mutex);

    pthread_join(monitor, NULL);
    pthread_join(watchdog, NULL);

    print_summary(false, 0);

    sem_destroy(&gate);
    sem_destroy(&berth_sem);
    sem_destroy(&crane_sem);
    for (int i = 0; i < MAX_TUGS; i++)
    {
        pthread_mutex_destroy(&tug_mutex[i]);
    }
    pthread_mutex_destroy(&anchorage_mutex);
    pthread_mutex_destroy(&berth_table_mutex);
    pthread_mutex_destroy(&waitfor_mutex);
    pthread_mutex_destroy(&log_mutex);
    pthread_mutex_destroy(&stats_mutex);

    return 0;
}
