# Operation Dockyard

A multithreaded port traffic simulation in C++ using POSIX threads, mutexes and semaphores. It models ships competing for berths, cranes and tugboats, with safe and unsafe resource ordering modes.

## Build

On Linux or WSL, with a C++ compiler and POSIX threads available:

```bash
make
```

## Run

```bash
./dockyard logs/normal.log safe 3 2 2
./dockyard logs/deadlock.log safe 3 2 2
./dockyard logs/deadlock.log unsafe 3 2 2
```

Arguments are the input log, mode, berth count, crane count and anchorage capacity. The optional TICK_MS environment variable controls simulation speed. The unsafe deadlock example can exit with status 2.
